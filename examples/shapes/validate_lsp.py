#!/usr/bin/env python3
"""Drive uv-lsp against the Shapes sample project and check core LSP features.

Usage:
    python validate_lsp.py [path-to-uv-lsp]

If no server path is given, the script looks for the binary under the
repository's build directories. It exits non-zero if any check fails.
"""
from __future__ import annotations

import json
import queue
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path


HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[1]
SOURCE_DIR = HERE / "Source"
MAIN_PATH = SOURCE_DIR / "Main.uv"
GEOMETRY_PATH = SOURCE_DIR / "Geometry" / "Main.uv"

TIMEOUT_SECONDS = 30
TARGET_PROFILE = "x86_64-win64"
REFRESH_METHODS = {
    "workspace/semanticTokens/refresh",
    "workspace/inlayHint/refresh",
    "workspace/codeLens/refresh",
    "workspace/diagnostic/refresh",
}


def default_server() -> Path | None:
    executable = "uv-lsp.exe" if sys.platform == "win32" else "uv-lsp"
    candidates = [
        REPO_ROOT / "build-ninja" / "out" / "Release" / executable,
        REPO_ROOT / "build" / "out" / "Release" / executable,
        REPO_ROOT / "build" / "out" / "Debug" / executable,
    ]
    return next((path for path in candidates if path.is_file()), None)


def encode(payload: dict) -> bytes:
    body = json.dumps(payload).encode("utf-8")
    return f"Content-Length: {len(body)}\r\n\r\n".encode("ascii") + body


class Client:
    def __init__(self, server: Path) -> None:
        self.process = subprocess.Popen(
            [str(server), "--stdio"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        self.messages: queue.Queue = queue.Queue()
        self.next_id = 1
        self.diagnostics: dict[str, list] = {}
        threading.Thread(target=self._reader, daemon=True).start()

    def _reader(self) -> None:
        stream = self.process.stdout
        try:
            while True:
                length = None
                while True:
                    line = stream.readline()
                    if line == b"":
                        raise EOFError("server closed stdout")
                    if line in (b"\r\n", b"\n"):
                        break
                    name, _, value = line.decode("ascii").partition(":")
                    if name.strip().lower() == "content-length":
                        length = int(value.strip())
                if length is None:
                    raise RuntimeError("missing Content-Length header")
                body = stream.read(length)
                self.messages.put(json.loads(body.decode("utf-8")))
        except BaseException as error:  # noqa: BLE001 - surfaced to main thread
            self.messages.put(error)

    def _send(self, payload: dict) -> None:
        assert self.process.stdin is not None
        self.process.stdin.write(encode(payload))
        self.process.stdin.flush()

    def notify(self, method: str, params) -> None:
        self._send({"jsonrpc": "2.0", "method": method, "params": params})

    def _answer_server_request(self, message: dict) -> None:
        method = message.get("method")
        result = None
        if method == "workspace/configuration":
            # Behave like a default editor that does not pin a target profile, so
            # the server must resolve one from the manifest or the host default.
            items = message.get("params", {}).get("items", [])
            result = [{} for _ in items]
        self._send({"jsonrpc": "2.0", "id": message["id"], "result": result})

    def _pump(self) -> dict:
        item = self.messages.get(timeout=TIMEOUT_SECONDS)
        if isinstance(item, BaseException):
            raise item
        if item.get("method") == "textDocument/publishDiagnostics":
            params = item.get("params", {})
            self.diagnostics[params.get("uri")] = params.get("diagnostics", [])
            return self._pump()
        if "id" in item and "method" in item:
            self._answer_server_request(item)
            return self._pump()
        return item

    def request(self, method: str, params):
        request_id = self.next_id
        self.next_id += 1
        self._send(
            {"jsonrpc": "2.0", "id": request_id, "method": method, "params": params}
        )
        while True:
            message = self._pump()
            if message.get("id") == request_id:
                if "error" in message:
                    raise RuntimeError(f"{method} failed: {message['error']}")
                return message.get("result")

    def wait_for_diagnostics(self, uri: str) -> list:
        deadline_messages = 0
        while uri not in self.diagnostics:
            self._answer_or_collect()
            deadline_messages += 1
            if deadline_messages > 1000:
                raise RuntimeError(f"no diagnostics published for {uri}")
        return self.diagnostics[uri]

    def wait_for_workspace_symbol(self, name: str) -> list:
        deadline = time.monotonic() + TIMEOUT_SECONDS
        while time.monotonic() < deadline:
            result = self.request("workspace/symbol", {"query": name})
            if isinstance(result, list) and any(
                item.get("name") == name for item in result
            ):
                return result
            time.sleep(0.1)
        raise RuntimeError(f"workspace symbol was not indexed in time: {name}")

    def _answer_or_collect(self) -> None:
        item = self.messages.get(timeout=TIMEOUT_SECONDS)
        if isinstance(item, BaseException):
            raise item
        if item.get("method") == "textDocument/publishDiagnostics":
            params = item.get("params", {})
            self.diagnostics[params.get("uri")] = params.get("diagnostics", [])
        elif "id" in item and "method" in item:
            self._answer_server_request(item)

    def shutdown(self) -> None:
        try:
            self.request("shutdown", None)
            self.notify("exit", None)
        finally:
            try:
                self.process.wait(timeout=10)
            except Exception:
                self.process.kill()


def position_of(text: str, anchor: str, offset: int = 0) -> dict:
    index = text.index(anchor) + offset
    prefix = text[:index]
    line = prefix.count("\n")
    character = index - (prefix.rfind("\n") + 1)
    return {"line": line, "character": character}


def doc(uri: str) -> dict:
    return {"textDocument": {"uri": uri}}


CHECKS: list[tuple[str, bool, str]] = []


def check(name: str, ok: bool, detail: str = "") -> None:
    CHECKS.append((name, ok, detail))
    status = "PASS" if ok else "FAIL"
    line = f"  [{status}] {name}"
    if detail:
        line += f" - {detail}"
    print(line)


def initialize_session(client: "Client", root_uri: str, name: str) -> dict:
    return client.request(
        "initialize",
        {
            "processId": None,
            "rootUri": root_uri,
            "workspaceFolders": [{"uri": root_uri, "name": name}],
            "capabilities": {
                "general": {"positionEncodings": ["utf-16"]},
                "textDocument": {
                    "completion": {"completionItem": {"snippetSupport": True}},
                    "documentSymbol": {"hierarchicalDocumentSymbolSupport": True},
                    "definition": {"linkSupport": True},
                },
                "workspace": {
                    "configuration": True,
                    "diagnostics": {"refreshSupport": True},
                },
            },
        },
    )


def validate_host_default_fallback(server: Path) -> None:
    """A project without a [toolchain] target profile must still index, relying
    on the server's host-default fallback (the bug the user reported)."""
    with tempfile.TemporaryDirectory(prefix="uv-lsp-noprofile-") as workspace:
        root = Path(workspace).resolve()
        source = root / "Source"
        source.mkdir()
        (root / "Ultraviolet.toml").write_text(
            "\n".join(
                [
                    "[[assembly]]",
                    'name = "NoProfile"',
                    'kind = "library"',
                    'root = "Source"',
                    "",
                    "[build]",
                    "incremental = false",
                    "progress = false",
                    "",
                ]
            ),
            encoding="utf-8",
        )
        main_text = (
            "//! Project without a pinned target profile.\n\n"
            "public procedure answer() -> i32 {\n    return 42\n}\n"
        )
        main_path = source / "Main.uv"
        main_path.write_text(main_text, encoding="utf-8")
        main_uri = main_path.as_uri()
        root_uri = root.as_uri()

        client = Client(server)
        try:
            initialize_session(client, root_uri, "NoProfile")
            client.notify("initialized", {})
            client.notify(
                "textDocument/didOpen",
                {
                    "textDocument": {
                        "uri": main_uri,
                        "languageId": "ultraviolet",
                        "version": 1,
                        "text": main_text,
                    }
                },
            )
            client.wait_for_workspace_symbol("answer")
            symbols = client.request("textDocument/documentSymbol", doc(main_uri))
            names = collect_symbol_names(symbols)
            check(
                "no-profile project still indexes (host-default fallback)",
                "answer" in names,
                f"symbols={sorted(names)}",
            )
            client.shutdown()
        except BaseException as error:  # noqa: BLE001 - record as a failed check
            client.process.kill()
            check("no-profile project still indexes (host-default fallback)", False, str(error))


def main(argv: list[str]) -> int:
    server = Path(argv[1]) if len(argv) > 1 else default_server()
    if server is None or not server.is_file():
        print("uv-lsp binary not found; build it or pass its path", file=sys.stderr)
        return 2

    main_text = MAIN_PATH.read_text(encoding="utf-8")
    main_uri = MAIN_PATH.as_uri()
    geometry_uri = GEOMETRY_PATH.as_uri()
    root_uri = HERE.as_uri()

    print(f"Validating Ultraviolet LSP using: {server}")
    print(f"Sample project: {HERE}")

    client = Client(server)
    try:
        init = client.request(
            "initialize",
            {
                "processId": None,
                "rootUri": root_uri,
                "workspaceFolders": [{"uri": root_uri, "name": "Shapes"}],
                "capabilities": {
                    "general": {"positionEncodings": ["utf-16"]},
                    "textDocument": {
                        "completion": {"completionItem": {"snippetSupport": True}},
                        "documentSymbol": {"hierarchicalDocumentSymbolSupport": True},
                        "definition": {"linkSupport": True},
                    },
                    "workspace": {
                        "configuration": True,
                        "diagnostics": {"refreshSupport": True},
                    },
                },
            },
        )
        caps = init.get("capabilities", {})
        check(
            "initialize advertises server capabilities",
            isinstance(caps, dict) and caps.get("hoverProvider") is True,
            f"serverInfo={init.get('serverInfo')}",
        )
        client.notify("initialized", {})
        client.notify(
            "textDocument/didOpen",
            {
                "textDocument": {
                    "uri": main_uri,
                    "languageId": "ultraviolet",
                    "version": 1,
                    "text": main_text,
                }
            },
        )

        # Wait until the background analysis has produced a symbol index before
        # exercising index-backed features (mirrors how editors poll).
        client.wait_for_workspace_symbol("makeRectangle")
        check("workspace/symbol indexes the project", True, "makeRectangle indexed")

        published = client.wait_for_diagnostics(main_uri)
        check(
            "clean push diagnostics for a valid file",
            published == [],
            f"{published}",
        )

        pull = client.request(
            "textDocument/diagnostic", {"textDocument": {"uri": main_uri}}
        )
        check(
            "clean pull diagnostics report",
            pull.get("kind") == "full" and pull.get("items") == [],
            f"kind={pull.get('kind')} items={len(pull.get('items', []))}",
        )

        symbols = client.request("textDocument/documentSymbol", doc(main_uri))
        names = collect_symbol_names(symbols)
        expected = {
            "Rectangle",
            "ShapeReport",
            "makeRectangle",
            "describeRectangle",
            "reportArea",
            "sampleReport",
        }
        check(
            "documentSymbol returns the outline",
            expected.issubset(names),
            f"missing={sorted(expected - names)}",
        )

        hover = client.request(
            "textDocument/hover",
            {
                "textDocument": {"uri": main_uri},
                "position": position_of(main_text, "rectangleArea(shape.width"),
            },
        )
        hover_value = (hover or {}).get("contents", {}).get("value", "")
        check(
            "hover resolves a cross-module procedure",
            "rectangleArea" in hover_value and "procedure" in hover_value,
            hover_value.replace("\n", " ")[:80],
        )

        definition = client.request(
            "textDocument/definition",
            {
                "textDocument": {"uri": main_uri},
                "position": position_of(main_text, "rectangleArea(shape.width"),
            },
        )
        target_uri = definition_target(definition)
        check(
            "definition jumps to the Geometry module",
            target_uri == geometry_uri,
            f"target={target_uri}",
        )

        references = client.request(
            "textDocument/references",
            {
                "textDocument": {"uri": main_uri},
                "position": position_of(main_text, "makeRectangle(width"),
                "context": {"includeDeclaration": True},
            },
        )
        check(
            "references finds the declaration and call site",
            isinstance(references, list) and len(references) >= 2,
            f"count={len(references) if isinstance(references, list) else 'n/a'}",
        )

        completion = client.request(
            "textDocument/completion",
            {
                "textDocument": {"uri": main_uri},
                "position": position_of(
                    main_text, "return describeRectangle(shape)", len("return desc")
                ),
            },
        )
        items = (completion or {}).get("items", [])
        labels = {item.get("label") for item in items}
        check(
            "completion offers project symbols",
            "describeRectangle" in labels,
            f"items={len(items)}",
        )

        tokens = client.request("textDocument/semanticTokens/full", doc(main_uri))
        data = (tokens or {}).get("data", [])
        check(
            "semanticTokens/full returns encoded tokens",
            bool(data) and len(data) % 5 == 0 and isinstance(tokens.get("resultId"), str),
            f"ints={len(data)}",
        )

        prepared = client.request(
            "textDocument/prepareCallHierarchy",
            {
                "textDocument": {"uri": main_uri},
                "position": position_of(main_text, "describeRectangle(shape: Rectangle)"),
            },
        )
        check(
            "prepareCallHierarchy resolves a callable",
            isinstance(prepared, list)
            and bool(prepared)
            and prepared[0].get("name") == "describeRectangle",
            f"{[p.get('name') for p in prepared] if isinstance(prepared, list) else prepared}",
        )

        folding = client.request("textDocument/foldingRange", doc(main_uri))
        check(
            "foldingRange returns ranges",
            isinstance(folding, list) and len(folding) >= 1,
            f"count={len(folding) if isinstance(folding, list) else 'n/a'}",
        )

        client.shutdown()
    except BaseException as error:  # noqa: BLE001 - report and fail
        client.process.kill()
        print(f"\nvalidation aborted: {error}", file=sys.stderr)
        return 1

    validate_host_default_fallback(server)

    failures = [name for name, ok, _ in CHECKS if not ok]
    print()
    if failures:
        print(f"FAILED {len(failures)}/{len(CHECKS)} checks: {failures}")
        return 1
    print(f"All {len(CHECKS)} LSP checks passed.")
    return 0


def collect_symbol_names(symbols) -> set:
    names: set = set()
    for symbol in symbols or []:
        names.add(symbol.get("name"))
        names |= collect_symbol_names(symbol.get("children"))
    return names


def definition_target(result):
    if isinstance(result, list) and result:
        first = result[0]
        return first.get("targetUri") or first.get("uri")
    if isinstance(result, dict):
        return result.get("targetUri") or result.get("uri")
    return None


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
