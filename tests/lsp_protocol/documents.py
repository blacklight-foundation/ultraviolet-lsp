def initialize(
    session,
    root_uri,
    hierarchical_document_symbols=True,
    location_links=True,
    target_profile="aarch64-darwin",
    workspace_folders=None,
):
    if workspace_folders is None:
        workspace_folders = [
            {
                "uri": root_uri,
                "name": "LspProtocolFixture",
            }
        ]

    text_document_capabilities = {
        "completion": {
            "completionItem": {
                "snippetSupport": True,
            },
        },
    }
    if location_links:
        text_document_capabilities.update(
            {
                "declaration": {"linkSupport": True},
                "definition": {"linkSupport": True},
                "implementation": {"linkSupport": True},
                "typeDefinition": {"linkSupport": True},
            }
        )
    if hierarchical_document_symbols:
        text_document_capabilities["documentSymbol"] = {
            "hierarchicalDocumentSymbolSupport": True
        }

    result = require_success(
        session.request(
            "initialize",
            {
                "processId": None,
                "rootUri": root_uri,
                "workspaceFolders": workspace_folders,
                "capabilities": {
                    "textDocument": text_document_capabilities,
                    "general": {
                        "positionEncodings": ["utf-16"],
                    },
                    "workspace": {
                        "configuration": True,
                        "semanticTokens": {
                            "refreshSupport": True,
                        },
                        "inlayHint": {
                            "refreshSupport": True,
                        },
                        "codeLens": {
                            "refreshSupport": True,
                        },
                        "diagnostics": {
                            "refreshSupport": True,
                        },
                        "didChangeWatchedFiles": {
                            "dynamicRegistration": True,
                        },
                    },
                },
            },
        ),
        "initialize",
    )
    require_capabilities(result.get("capabilities", {}))
    session.notify("initialized", {})
    answer_initialized_server_requests(session, target_profile)


def open_document(session, uri, text):
    open_document_with_version(session, uri, text, 1)


def open_document_with_version(session, uri, text, version):
    session.notify(
        "textDocument/didOpen",
        {
            "textDocument": {
                "uri": uri,
                "languageId": "ultraviolet",
                "version": version,
                "text": text,
            },
        },
    )


def change_document(session, uri, version, text):
    session.notify(
        "textDocument/didChange",
        {
            "textDocument": {
                "uri": uri,
                "version": version,
            },
            "contentChanges": [{"text": text}],
        },
    )


def change_document_without_version(session, uri, text):
    session.notify(
        "textDocument/didChange",
        {
            "textDocument": {
                "uri": uri,
            },
            "contentChanges": [{"text": text}],
        },
    )


def change_document_range(session, uri, version, edit_range, text):
    session.notify(
        "textDocument/didChange",
        {
            "textDocument": {
                "uri": uri,
                "version": version,
            },
            "contentChanges": [
                {
                    "range": edit_range,
                    "text": text,
                }
            ],
        },
    )


def save_document(session, uri, text):
    session.notify(
        "textDocument/didSave",
        {
            "textDocument": {
                "uri": uri,
            },
            "text": text,
        },
    )


def close_document(session, uri):
    session.notify(
        "textDocument/didClose",
        {
            "textDocument": {
                "uri": uri,
            },
        },
    )


def request_document_symbols(session, uri):
    return require_success(
        session.request(
            "textDocument/documentSymbol",
            {"textDocument": text_document(uri)},
        ),
        "textDocument/documentSymbol",
    )


def wait_for_workspace_symbol(session, name):
    deadline = time.monotonic() + REQUEST_TIMEOUT_SECONDS
    while time.monotonic() < deadline:
        workspace_symbols = require_success(
            session.request("workspace/symbol", {"query": name}),
            "workspace/symbol",
        )
        if any(symbol.get("name") == name for symbol in workspace_symbols):
            return workspace_symbols
        time.sleep(0.1)
    raise RuntimeError(f"workspace symbol was not indexed: {name}")


def require_workspace_symbol_absent(session, name):
    deadline = time.monotonic() + REQUEST_TIMEOUT_SECONDS
    last_symbols = []
    while time.monotonic() < deadline:
        workspace_symbols = require_success(
            session.request("workspace/symbol", {"query": name}),
            "workspace/symbol",
        )
        last_symbols = workspace_symbols
        if not any(symbol.get("name") == name for symbol in workspace_symbols):
            return
        time.sleep(0.1)
    raise RuntimeError(f"workspace symbol remained indexed: {last_symbols}")


def require_workspace_symbol_uri_absent(session, name, uri):
    deadline = time.monotonic() + REQUEST_TIMEOUT_SECONDS
    last_symbols = []
    while time.monotonic() < deadline:
        workspace_symbols = require_success(
            session.request("workspace/symbol", {"query": name}),
            "workspace/symbol",
        )
        last_symbols = workspace_symbols
        if not any(
            symbol.get("name") == name
            and symbol.get("location", {}).get("uri") == uri
            for symbol in workspace_symbols
        ):
            return
        time.sleep(0.1)
    raise RuntimeError(f"workspace symbol URI remained indexed: {last_symbols}")


def require_no_manifest_diagnostic(diagnostics, context):
    if not any(
        "No Ultraviolet.toml" in diagnostic.get("message", "")
        for diagnostic in diagnostics
    ):
        raise RuntimeError(f"{context} did not report missing manifest: {diagnostics}")


def selection_range_depth(selection_range):
    depth = 0
    current = selection_range
    while isinstance(current, dict):
        depth += 1
        current = current.get("parent")
    return depth


def require_text_document_diagnostic(session, uri, previous_result_id=None):
    params = {
        "textDocument": text_document(uri),
    }
    if previous_result_id is not None:
        params["previousResultId"] = previous_result_id
    return require_success(
        session.request(
            "textDocument/diagnostic",
            params,
        ),
        "textDocument/diagnostic",
    )


def require_workspace_diagnostic(session, previous_result_ids=None):
    return require_success(
        session.request(
            "workspace/diagnostic",
            {
                "previousResultIds": previous_result_ids or [],
            },
        ),
        "workspace/diagnostic",
    )


def require_clean_workspace_diagnostics(session, uri, label="source"):
    workspace_report = require_workspace_diagnostic(session)
    matching = [
        item for item in workspace_report.get("items", []) if item.get("uri") == uri
    ]
    if not matching:
        raise RuntimeError(
            f"workspace diagnostics did not include {label}: {workspace_report}"
        )
    if matching[0].get("kind") != "full" or matching[0].get("items") != []:
        raise RuntimeError(f"unexpected workspace diagnostics: {workspace_report}")
    workspace_result_id = matching[0].get("resultId")
    if not isinstance(workspace_result_id, str) or not workspace_result_id:
        raise RuntimeError(f"workspace diagnostics omitted resultId: {workspace_report}")
    cached_workspace_report = require_workspace_diagnostic(
        session, [{"uri": uri, "value": workspace_result_id}]
    )
    cached_matching = [
        item
        for item in cached_workspace_report.get("items", [])
        if item.get("uri") == uri
    ]
    if not cached_matching:
        raise RuntimeError(
            f"cached workspace diagnostics did not include {label}: "
            f"{cached_workspace_report}"
        )
    if (
        cached_matching[0].get("kind") != "unchanged"
        or cached_matching[0].get("resultId") != workspace_result_id
    ):
        raise RuntimeError(
            f"workspace diagnostics did not return unchanged: {cached_workspace_report}"
        )


def require_clean_pull_diagnostics(session, uri):
    document_report = require_text_document_diagnostic(session, uri)
    if document_report.get("kind") != "full" or document_report.get("items") != []:
        raise RuntimeError(f"unexpected document diagnostics: {document_report}")
    document_result_id = document_report.get("resultId")
    if not isinstance(document_result_id, str) or not document_result_id:
        raise RuntimeError(f"document diagnostics omitted resultId: {document_report}")
    unchanged_document_report = require_text_document_diagnostic(
        session, uri, document_result_id
    )
    if (
        unchanged_document_report.get("kind") != "unchanged"
        or unchanged_document_report.get("resultId") != document_result_id
    ):
        raise RuntimeError(
            f"document diagnostics did not return unchanged: {unchanged_document_report}"
        )

    require_clean_workspace_diagnostics(session, uri)


def require_pull_diagnostic_code(session, uri, code):
    document_report = require_text_document_diagnostic(session, uri)
    document_codes = {item.get("code") for item in document_report.get("items", [])}
    if code not in document_codes:
        raise RuntimeError(f"document diagnostics did not include {code}: {document_report}")
    document_result_id = document_report.get("resultId")
    if not isinstance(document_result_id, str) or not document_result_id:
        raise RuntimeError(f"document diagnostics omitted resultId: {document_report}")
    unchanged_document_report = require_text_document_diagnostic(
        session, uri, document_result_id
    )
    if (
        unchanged_document_report.get("kind") != "unchanged"
        or unchanged_document_report.get("resultId") != document_result_id
    ):
        raise RuntimeError(
            f"document diagnostics did not return unchanged: {unchanged_document_report}"
        )

    workspace_report = require_workspace_diagnostic(session)
    matching = [
        item for item in workspace_report.get("items", []) if item.get("uri") == uri
    ]
    if not matching:
        raise RuntimeError(f"workspace diagnostics did not include source: {workspace_report}")
    workspace_codes = {item.get("code") for item in matching[0].get("items", [])}
    if code not in workspace_codes:
        raise RuntimeError(f"workspace diagnostics did not include {code}: {workspace_report}")
    workspace_result_id = matching[0].get("resultId")
    if not isinstance(workspace_result_id, str) or not workspace_result_id:
        raise RuntimeError(f"workspace diagnostics omitted resultId: {workspace_report}")
    cached_workspace_report = require_workspace_diagnostic(
        session, [{"uri": uri, "value": workspace_result_id}]
    )
    cached_matching = [
        item
        for item in cached_workspace_report.get("items", [])
        if item.get("uri") == uri
    ]
    if not cached_matching:
        raise RuntimeError(
            f"cached workspace diagnostics did not include source: {cached_workspace_report}"
        )
    if (
        cached_matching[0].get("kind") != "unchanged"
        or cached_matching[0].get("resultId") != workspace_result_id
    ):
        raise RuntimeError(
            f"workspace diagnostics did not return unchanged: {cached_workspace_report}"
        )

