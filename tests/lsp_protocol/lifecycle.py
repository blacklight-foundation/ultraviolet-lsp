def require_protocol_lifecycle(server, root_uri, post_shutdown_uri, post_shutdown_text):
    session = LspSession(server)
    try:
        session.send_raw_json_body('{"jsonrpc":"2.0","id":1,"method":')
        parse_error = session.reader.next()
        require_error_code(parse_error, "malformed JSON body", -32700)
        if parse_error.get("id") is not None:
            raise RuntimeError(
                f"parse error response did not use null id: {parse_error}"
            )
        session.send_raw_json_body("true")
        invalid_value = session.reader.next()
        require_error_code(invalid_value, "non-object JSON-RPC message", -32600)
        if invalid_value.get("id") is not None:
            raise RuntimeError(
                f"invalid request response did not use null id: {invalid_value}"
            )
        session.send_payload(
            {
                "id": 1003,
                "method": "workspace/symbol",
                "params": {"query": "add"},
            }
        )
        invalid_version = wait_for_response(session, 1003)
        require_error_code(
            invalid_version,
            "request without JSON-RPC version",
            -32600,
        )
        session.send_payload(
            {
                "jsonrpc": "1.0",
                "id": 1004,
                "method": "workspace/symbol",
                "params": {"query": "add"},
            }
        )
        wrong_version = wait_for_response(session, 1004)
        require_error_code(wrong_version, "wrong JSON-RPC version", -32600)
        session.send_payload(
            {
                "jsonrpc": "2.0",
                "id": {"invalid": True},
                "method": "workspace/symbol",
                "params": {"query": "add"},
            }
        )
        invalid_id = session.reader.next()
        require_error_code(invalid_id, "invalid request id", -32600)
        if invalid_id.get("id") is not None:
            raise RuntimeError(
                f"invalid id response did not use null id: {invalid_id}"
            )

        session.notify("$/setTrace", {"value": "messages"})
        session.notify("$/cancelRequest", {"id": 1000})
        require_no_message(session, 0.5, "notification before initialize")
        early_shutdown = session.request("shutdown", None)
        require_error_code(early_shutdown, "shutdown before initialize", -32002)
        before_initialize = session.request("workspace/symbol", {"query": "add"})
        require_error_code(before_initialize, "request before initialize", -32002)
        initialize(session, root_uri)
        duplicate_initialize = session.request(
            "initialize",
            {
                "processId": None,
                "rootUri": root_uri,
                "capabilities": {},
            },
        )
        require_error_code(duplicate_initialize, "duplicate initialize", -32600)
        wait_for_workspace_symbol(session, "add")
        session.notify("$/setTrace", {"value": "messages"})
        wait_for_log_trace(session, "trace enabled")
        session.notify("$/setTrace", {"value": "verbose"})
        wait_for_log_trace(session, "trace enabled", "verbose")
        session.notify("$/setTrace", {"value": "off"})
        session.notify("$/cancelRequest", {"id": 1000})
        reused = require_success(
            session.request_with_id(
                1000,
                "workspace/symbol",
                {"query": "add"},
            ),
            "request after unknown cancellation",
        )
        if not any(symbol.get("name") == "add" for symbol in reused):
            raise RuntimeError(
                f"cancellation notification poisoned later request id: {reused}"
            )
        string_id_result = require_success(
            session.request_with_id(
                "string-request-id",
                "workspace/symbol",
                {"query": "add"},
            ),
            "string request id",
        )
        if not any(symbol.get("name") == "add" for symbol in string_id_result):
            raise RuntimeError(
                f"string request id did not return workspace symbol: "
                f"{string_id_result}"
            )
        missing = require_success(
            session.request_with_id(
                1001,
                "workspace/symbol",
                {"query": "notPresent"},
            ),
            "empty workspace symbol query",
        )
        if missing:
            raise RuntimeError(f"unexpected symbols for absent query: {missing}")
        unsupported = session.request_with_id(
            1000,
            "workspace/unknownMethod",
            {},
        )
        require_error_code(unsupported, "unsupported method", -32601)
        session.send_payload(
            {
                "jsonrpc": "2.0",
                "id": 1002,
                "params": {},
            }
        )
        invalid_request = wait_for_response(session, 1002)
        require_error_code(invalid_request, "invalid request object", -32600)

        shutdown = session.request("shutdown", None)
        require_success(shutdown, "shutdown")
        rejected = session.request("workspace/symbol", {"query": "add"})
        require_error_code(rejected, "request after shutdown", -32600)
        repeated_shutdown = session.request("shutdown", None)
        require_error_code(repeated_shutdown, "repeated shutdown", -32600)
        initialize_after_shutdown = session.request(
            "initialize",
            {
                "processId": None,
                "rootUri": root_uri,
                "capabilities": {},
            },
        )
        require_error_code(
            initialize_after_shutdown,
            "initialize after shutdown",
            -32600,
        )
        open_document(session, post_shutdown_uri, post_shutdown_text)
        require_no_message(session, 0.5, "notification after shutdown")
        session.exit_after_shutdown()
    except BaseException:
        session.kill()
        raise


def require_position_encoding_negotiation(server, root_uri):
    session = LspSession(server)
    try:
        rejected = session.request(
            "initialize",
            {
                "processId": None,
                "rootUri": root_uri,
                "capabilities": {
                    "general": {
                        "positionEncodings": ["utf-8"],
                    },
                },
            },
        )
        require_error_code(rejected, "unsupported position encoding", -32602)
        session.exit_without_shutdown()
    except BaseException:
        session.kill()
        raise


def require_exit_without_shutdown(server):
    session = LspSession(server)
    try:
        session.exit_without_shutdown()
    except BaseException:
        session.kill()
        raise


def require_oversized_frame_rejected(server):
    session = LspSession(server)
    try:
        session.send_raw_bytes(b"Content-Length: 67108865\r\n\r\n")
        too_large = session.reader.next()
        require_error_code(too_large, "oversized JSON-RPC frame", -32700)
        if too_large.get("id") is not None:
            raise RuntimeError(
                f"oversized frame response did not use null id: {too_large}"
            )
        assert session.process.stdin is not None
        session.process.stdin.close()
        return_code = session.process.wait(timeout=10)
        if return_code != 1:
            stderr = session.process.stderr.read().decode("utf-8", errors="replace")
            raise RuntimeError(
                f"oversized frame exit returned {return_code}: {stderr}"
            )
    except BaseException:
        session.kill()
        raise


def require_semantic_token_delta_after_edit(server, root_uri, source_uri, source):
    session = LspSession(server)
    try:
        initialize(session, root_uri)
        wait_for_workspace_symbol(session, "add")
        open_document(session, source_uri, source)
        wait_for_diagnostic_publish(session, source_uri)

        full = require_success(
            session.request(
                "textDocument/semanticTokens/full",
                {"textDocument": text_document(source_uri)},
            ),
            "textDocument/semanticTokens/full",
        )
        result_id = full.get("resultId")
        if not isinstance(result_id, str) or not result_id:
            raise RuntimeError(f"semantic tokens omitted resultId: {full}")

        edited = source.replace("useAdd", "useAddTokenEdited", 1)
        change_document(session, source_uri, 2, edited)
        wait_for_diagnostic_publish(session, source_uri)

        delta = require_success(
            session.request(
                "textDocument/semanticTokens/full/delta",
                {
                    "textDocument": text_document(source_uri),
                    "previousResultId": result_id,
                },
            ),
            "textDocument/semanticTokens/full/delta",
        )
        if delta.get("resultId") == result_id:
            raise RuntimeError(
                f"semantic token delta resultId did not change after edit: {delta}"
            )
        edits = delta.get("edits")
        if not isinstance(edits, list) or not edits:
            raise RuntimeError(
                f"expected a non-empty semantic token delta after an edit: {delta}"
            )
        first_edit = edits[0]
        if (
            not isinstance(first_edit.get("start"), int)
            or not isinstance(first_edit.get("deleteCount"), int)
            or not isinstance(first_edit.get("data"), list)
        ):
            raise RuntimeError(f"malformed semantic token delta edit: {delta}")
        session.close()
    except BaseException:
        session.kill()
        raise


def require_large_document_handling(server):
    with tempfile.TemporaryDirectory(prefix="uv-lsp-large-") as workspace:
        root = Path(workspace).resolve()
        source_root = root / "Source"
        source_root.mkdir()
        manifest = "\n".join(
            [
                "[[assembly]]",
                'name = "LspLargeFixture"',
                'kind = "library"',
                'root = "Source"',
                "",
                "[build]",
                "incremental = false",
                "progress = false",
                "",
                "[toolchain]",
                'target_profile = "x86_64-win64"',
                "",
            ]
        )
        (root / "Ultraviolet.toml").write_text(manifest, encoding="utf-8")
        procedure_count = 300
        large_source = (
            "//! Large LSP fixture.\n\n"
            + "\n\n".join(
                f"public procedure large{index}() -> i32 {{\n    return {index}\n}}"
                for index in range(procedure_count)
            )
            + "\n"
        )
        large_path = source_root / "Main.uv"
        large_path.write_text(large_source, encoding="utf-8")
        root_uri = root.as_uri()
        large_uri = large_path.as_uri()

        session = LspSession(server)
        try:
            initialize(session, root_uri)
            wait_for_workspace_symbol(session, "large0")
            open_document(session, large_uri, large_source)
            wait_for_diagnostic_publish(session, large_uri)

            symbols = request_document_symbols(session, large_uri)
            names = {symbol.get("name") for symbol in symbols}
            if "large0" not in names or f"large{procedure_count - 1}" not in names:
                raise RuntimeError(
                    f"large document outline was incomplete: {len(names)} symbols"
                )

            full = require_success(
                session.request(
                    "textDocument/semanticTokens/full",
                    {"textDocument": text_document(large_uri)},
                ),
                "textDocument/semanticTokens/full (large)",
            )
            data = full.get("data", [])
            if not data or len(data) % 5 != 0:
                raise RuntimeError(
                    f"large document produced malformed semantic tokens: {len(data)}"
                )

            range_tokens = require_success(
                session.request(
                    "textDocument/semanticTokens/range",
                    {
                        "textDocument": text_document(large_uri),
                        "range": {
                            "start": {"line": 0, "character": 0},
                            "end": {"line": 12, "character": 0},
                        },
                    },
                ),
                "textDocument/semanticTokens/range (large)",
            )
            if not range_tokens.get("data"):
                raise RuntimeError("large document range tokens were empty")
            session.close()
        except BaseException:
            session.kill()
            raise


def require_empty_workspace_folders_root_uri_fallback(server, root_uri):
    session = LspSession(server)
    try:
        initialize(session, root_uri, workspace_folders=[])
        wait_for_workspace_symbol(session, "add")
        session.close()
    except BaseException:
        session.kill()
        raise

