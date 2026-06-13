#!/usr/bin/env python3
import json
import queue
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path


REQUEST_TIMEOUT_SECONDS = 30
REFRESH_METHODS = {
    "workspace/semanticTokens/refresh",
    "workspace/inlayHint/refresh",
    "workspace/codeLens/refresh",
    "workspace/diagnostic/refresh",
}


def encode_message(payload):
    body = json.dumps(payload, separators=(",", ":")).encode("utf-8")
    header = f"content-length: {len(body)}\r\n\r\n".encode("ascii")
    return header + body


def read_message(stream):
    content_length = None
    while True:
        line = stream.readline()
        if line == b"":
            raise RuntimeError("server closed stdout before a complete response")
        if line in (b"\r\n", b"\n"):
            break
        name, _, value = line.decode("ascii").partition(":")
        if name.lower() == "content-length":
            content_length = int(value.strip())
    if content_length is None:
        raise RuntimeError("response missing Content-Length header")
    body = stream.read(content_length)
    if len(body) != content_length:
        raise RuntimeError("server closed stdout in the middle of a response")
    return json.loads(body.decode("utf-8"))


def send_message(process, payload):
    assert process.stdin is not None
    process.stdin.write(encode_message(payload))
    process.stdin.flush()


def send_raw_body(process, body):
    assert process.stdin is not None
    header = f"Content-Length: {len(body)}\r\n\r\n".encode("ascii")
    process.stdin.write(header + body)
    process.stdin.flush()


def send_raw_bytes(process, payload):
    assert process.stdin is not None
    process.stdin.write(payload)
    process.stdin.flush()


class MessageReader:
    def __init__(self, stream):
        self._stream = stream
        self._messages = queue.Queue()
        self._thread = threading.Thread(target=self._run, daemon=True)
        self._thread.start()

    def _run(self):
        while True:
            try:
                self._messages.put(("message", read_message(self._stream)))
            except BaseException as error:
                self._messages.put(("error", error))
                return

    def next(self, timeout=REQUEST_TIMEOUT_SECONDS):
        kind, value = self._messages.get(timeout=timeout)
        if kind == "error":
            raise value
        return value


class LspSession:
    def __init__(self, server):
        self.process = subprocess.Popen(
            [str(server), "--stdio"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        assert self.process.stdout is not None
        self.reader = MessageReader(self.process.stdout)
        self.next_id = 1
        self.refresh_methods = []

    def notify(self, method, params):
        send_message(
            self.process,
            {
                "jsonrpc": "2.0",
                "method": method,
                "params": params,
            },
        )

    def request(self, method, params):
        request_id = self.next_id
        self.next_id += 1
        return self.request_with_id(request_id, method, params)

    def request_with_id(self, request_id, method, params):
        send_message(
            self.process,
            {
                "jsonrpc": "2.0",
                "id": request_id,
                "method": method,
                "params": params,
            },
        )
        return wait_for_response(self, request_id)

    def send_payload(self, payload):
        send_message(self.process, payload)

    def send_raw_json_body(self, body):
        if isinstance(body, str):
            body = body.encode("utf-8")
        send_raw_body(self.process, body)

    def send_raw_bytes(self, payload):
        send_raw_bytes(self.process, payload)

    def respond(self, request_id, result):
        send_message(
            self.process,
            {
                "jsonrpc": "2.0",
                "id": request_id,
                "result": result,
            },
        )

    def handle_server_request(self, message):
        method = message.get("method")
        if method not in REFRESH_METHODS:
            return False
        if "id" not in message:
            raise RuntimeError(f"refresh request omitted id: {message}")
        self.refresh_methods.append(method)
        self.respond(message["id"], None)
        return True

    def close(self):
        shutdown = self.request("shutdown", None)
        if "result" not in shutdown:
            raise RuntimeError(f"invalid shutdown response: {shutdown}")
        self.exit_after_shutdown()

    def exit_after_shutdown(self):
        self.notify("exit", None)
        assert self.process.stdin is not None
        self.process.stdin.close()
        return_code = self.process.wait(timeout=10)
        if return_code != 0:
            stderr = self.process.stderr.read().decode("utf-8", errors="replace")
            raise RuntimeError(f"server exited with {return_code}: {stderr}")

    def exit_without_shutdown(self):
        self.notify("exit", None)
        assert self.process.stdin is not None
        self.process.stdin.close()
        return_code = self.process.wait(timeout=10)
        if return_code != 1:
            stderr = self.process.stderr.read().decode("utf-8", errors="replace")
            raise RuntimeError(
                f"server exit before shutdown returned {return_code}: {stderr}"
            )

    def kill(self):
        if self.process.poll() is None:
            self.process.kill()


def wait_for_response(session, response_id):
    while True:
        message = session.reader.next()
        if session.handle_server_request(message):
            continue
        if message.get("id") == response_id:
            return message


def wait_for_diagnostic_publish_params(session, uri):
    while True:
        message = session.reader.next()
        if session.handle_server_request(message):
            continue
        if message.get("method") != "textDocument/publishDiagnostics":
            continue
        params = message.get("params", {})
        if params.get("uri") == uri:
            return params


def wait_for_diagnostic_publish(session, uri):
    return wait_for_diagnostic_publish_params(session, uri).get("diagnostics", [])


def wait_for_refresh_methods(session, methods):
    expected = set(methods)
    while not expected.issubset(set(session.refresh_methods)):
        message = session.reader.next()
        if session.handle_server_request(message):
            continue


def wait_for_log_trace(session, expected_message, expected_verbose=None):
    while True:
        message = session.reader.next()
        if session.handle_server_request(message):
            continue
        if message.get("method") != "$/logTrace":
            continue
        params = message.get("params", {})
        if params.get("message") != expected_message:
            raise RuntimeError(f"unexpected trace message: {message}")
        if expected_verbose is None:
            if "verbose" in params:
                raise RuntimeError(f"unexpected verbose trace payload: {message}")
        elif params.get("verbose") != expected_verbose:
            raise RuntimeError(f"unexpected verbose trace payload: {message}")
        return params


def require_no_message(session, timeout, context):
    deadline = time.monotonic() + timeout
    while True:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            return
        try:
            message = session.reader.next(timeout=remaining)
        except queue.Empty:
            return
        if session.handle_server_request(message):
            continue
        raise RuntimeError(f"{context} produced an unexpected message: {message}")


def require_success(response, method):
    if "error" in response:
        raise RuntimeError(f"{method} failed: {response['error']}")
    if "result" not in response:
        raise RuntimeError(f"{method} returned no result: {response}")
    return response["result"]


def require_error_code(response, method, code):
    error = response.get("error")
    if not isinstance(error, dict):
        raise RuntimeError(f"{method} did not return an error: {response}")
    if error.get("code") != code:
        raise RuntimeError(f"{method} returned the wrong error: {response}")


def require_single_location_link(result, method):
    if not isinstance(result, list) or len(result) != 1:
        raise RuntimeError(f"{method} did not return one LocationLink: {result}")
    link = result[0]
    if not isinstance(link, dict):
        raise RuntimeError(f"{method} returned a non-object LocationLink: {result}")
    for key in ["targetUri", "targetRange", "targetSelectionRange"]:
        if key not in link:
            raise RuntimeError(
                f"{method} LocationLink did not include {key}: {link}"
            )
    return link


def range_start_line(range_object):
    return range_object.get("start", {}).get("line")


def range_key(range_object):
    start = range_object.get("start", {})
    end = range_object.get("end", {})
    return (
        (start.get("line"), start.get("character")),
        (end.get("line"), end.get("character")),
    )


def offset_at_position(text, position):
    offset = 0
    for _ in range(position["line"]):
        offset = text.index("\n", offset) + 1
    return offset + position["character"]


def text_for_range(text, range_object):
    start = offset_at_position(text, range_object["start"])
    end = offset_at_position(text, range_object["end"])
    return text[start:end]

