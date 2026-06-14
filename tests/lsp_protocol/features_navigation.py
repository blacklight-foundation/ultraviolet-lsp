def require_feature_results(session, uri, source, math_uri):
    require_symbol_navigation_features(session, uri, source)
    require_reference_lens_and_call_features(session, uri, source)
    require_module_features(session, uri, source, math_uri)
    require_completion_and_outgoing_call_features(session, uri, source)
    require_semantic_type_and_range_features(session, uri, source)
    require_rename_signature_and_hint_features(session, uri, source)


def require_symbol_navigation_features(session, uri, source):
    symbols = request_document_symbols(session, uri)
    symbol_names = {symbol.get("name") for symbol in symbols}
    if not {"add", "useAdd", "NumberBox"}.issubset(symbol_names):
        raise RuntimeError(f"unexpected document symbols: {symbols}")
    if not all("range" in symbol and "selectionRange" in symbol for symbol in symbols):
        raise RuntimeError(f"document symbols were not hierarchical: {symbols}")
    number_box = next(symbol for symbol in symbols if symbol.get("name") == "NumberBox")
    if "value" not in {child.get("name") for child in number_box.get("children", [])}:
        raise RuntimeError(f"NumberBox children were not nested: {symbols}")

    call_position = position_of(source, "add(1, 2)")
    add_decl_line = position_of(source, "add(left")["line"]
    hover = require_success(
        session.request(
            "textDocument/hover",
            {"textDocument": text_document(uri), "position": call_position},
        ),
        "textDocument/hover",
    )
    hover_text = hover.get("contents", {}).get("value", "")
    if "procedure" not in hover_text or "left: i32" not in hover_text:
        raise RuntimeError(f"unexpected hover: {hover}")

    for method in [
        "textDocument/declaration",
        "textDocument/definition",
        "textDocument/implementation",
    ]:
        result = require_success(
            session.request(
                method,
                {"textDocument": text_document(uri), "position": call_position},
            ),
            method,
        )
        link = require_single_location_link(result, method)
        if link.get("targetUri") != uri:
            raise RuntimeError(f"{method} did not target source file: {result}")
        if range_start_line(link.get("targetSelectionRange", {})) != add_decl_line:
            raise RuntimeError(f"{method} did not target add declaration: {result}")
        if range_start_line(link.get("originSelectionRange", {})) != call_position["line"]:
            raise RuntimeError(f"{method} omitted origin selection: {result}")

    unicode_position = position_of_after_utf16(source, "let café", "add(1, 2)")
    unicode_definition = require_success(
        session.request(
            "textDocument/definition",
            {"textDocument": text_document(uri), "position": unicode_position},
        ),
        "textDocument/definition",
    )
    unicode_link = require_single_location_link(
        unicode_definition,
        "textDocument/definition",
    )
    if range_start_line(unicode_link.get("targetSelectionRange", {})) != add_decl_line:
        raise RuntimeError(f"Unicode definition missed add: {unicode_definition}")

    monikers = require_success(
        session.request(
            "textDocument/moniker",
            {"textDocument": text_document(uri), "position": call_position},
        ),
        "textDocument/moniker",
    )
    if not any(
        moniker.get("scheme") == "ultraviolet"
        and moniker.get("unique") == "project"
        and moniker.get("kind") == "export"
        and "add" in moniker.get("identifier", "")
        for moniker in monikers
    ):
        raise RuntimeError(f"unexpected monikers: {monikers}")

    workspace_symbols = require_success(
        session.request("workspace/symbol", {"query": "add"}),
        "workspace/symbol",
    )
    add_symbol = next(
        (symbol for symbol in workspace_symbols if symbol.get("name") == "add"),
        None,
    )
    if add_symbol is None:
        raise RuntimeError(f"unexpected workspace symbols: {workspace_symbols}")
    resolved = require_success(
        session.request("workspaceSymbol/resolve", add_symbol),
        "workspaceSymbol/resolve",
    )
    if resolved.get("location", {}).get("uri") != uri:
        raise RuntimeError(f"workspace symbol resolved to wrong file: {resolved}")
    if "symbolId" not in resolved.get("data", {}):
        raise RuntimeError(f"workspace symbol resolve omitted data: {resolved}")


def require_workspace_symbol_resolve_uses_uri(session, left_uri, right_uri):
    expected_uris = {left_uri, right_uri}
    deadline = time.monotonic() + REQUEST_TIMEOUT_SECONDS
    last_symbols = []
    while time.monotonic() < deadline:
        workspace_symbols = require_success(
            session.request("workspace/symbol", {"query": "add"}),
            "workspace/symbol",
        )
        last_symbols = workspace_symbols
        found_uris = {
            symbol.get("location", {}).get("uri")
            for symbol in workspace_symbols
            if symbol.get("name") == "add"
        }
        if expected_uris.issubset(found_uris):
            break
        time.sleep(0.1)
    else:
        raise RuntimeError(f"duplicate workspace symbols were absent: {last_symbols}")

    for expected_uri in expected_uris:
        symbol = next(
            item
            for item in last_symbols
            if item.get("name") == "add"
            and item.get("location", {}).get("uri") == expected_uri
        )
        resolved = require_success(
            session.request("workspaceSymbol/resolve", symbol),
            "workspaceSymbol/resolve",
        )
        if resolved.get("location", {}).get("uri") != expected_uri:
            raise RuntimeError(f"workspace symbol resolved across roots: {resolved}")
        if resolved.get("data", {}).get("uri") != expected_uri:
            raise RuntimeError(f"workspace symbol resolve omitted URI: {resolved}")

        tampered = dict(symbol)
        tampered["data"] = dict(symbol["data"])
        tampered["data"]["uri"] = expected_uri.replace("Main.uv", "Missing.uv")
        tampered_resolved = require_success(
            session.request("workspaceSymbol/resolve", tampered),
            "workspaceSymbol/resolve",
        )
        if tampered_resolved.get("data", {}).get("uri") != tampered["data"]["uri"]:
            raise RuntimeError(
                f"workspace symbol resolved from stale URI: {tampered_resolved}"
            )


def require_plain_location(result, method):
    if not isinstance(result, dict):
        raise RuntimeError(f"{method} did not return a Location: {result}")
    if "targetUri" in result or "targetRange" in result:
        raise RuntimeError(f"{method} returned a LocationLink: {result}")
    if not isinstance(result.get("uri"), str) or "range" not in result:
        raise RuntimeError(f"{method} Location was incomplete: {result}")
    return result


def require_legacy_navigation_locations(session, uri, source, math_uri):
    call_position = position_of(source, "add(1, 2)")
    add_decl_line = position_of(source, "add(left")["line"]
    for method in [
        "textDocument/declaration",
        "textDocument/definition",
        "textDocument/implementation",
    ]:
        location = require_plain_location(
            require_success(
                session.request(
                    method,
                    {"textDocument": text_document(uri), "position": call_position},
                ),
                method,
            ),
            method,
        )
        if location.get("uri") != uri:
            raise RuntimeError(f"{method} Location targeted wrong file: {location}")
        if range_start_line(location.get("range", {})) != add_decl_line:
            raise RuntimeError(f"{method} Location missed add: {location}")

    module_position = position_of(source, "Math::multiply")
    for method in ["textDocument/declaration", "textDocument/definition"]:
        location = require_plain_location(
            require_success(
                session.request(
                    method,
                    {"textDocument": text_document(uri), "position": module_position},
                ),
                method,
            ),
            method,
        )
        if location.get("uri") != math_uri:
            raise RuntimeError(f"{method} module Location targeted wrong file: {location}")
        if range_start_line(location.get("range", {})) != 0:
            raise RuntimeError(f"{method} module Location missed file root: {location}")

    type_location = require_plain_location(
        require_success(
            session.request(
                "textDocument/typeDefinition",
                {
                    "textDocument": text_document(uri),
                    "position": position_of(source, ") -> NumberBox", len(") -> ")),
                },
            ),
            "textDocument/typeDefinition",
        ),
        "textDocument/typeDefinition",
    )
    record_line = position_of(source, "NumberBox {")["line"]
    if type_location.get("uri") != uri:
        raise RuntimeError(f"type Location targeted wrong file: {type_location}")
    if range_start_line(type_location.get("range", {})) != record_line:
        raise RuntimeError(f"type Location missed NumberBox: {type_location}")


def require_multi_root_workspace_symbol_resolution(
    session,
    source_uri,
    duplicate_uri,
    duplicate_source_uri,
):
    session.notify(
        "workspace/didChangeWorkspaceFolders",
        {
            "event": {
                "added": [{"uri": duplicate_uri, "name": "DuplicateWorkspace"}],
                "removed": [],
            }
        },
    )
    require_workspace_symbol_resolve_uses_uri(
        session,
        source_uri,
        duplicate_source_uri,
    )
    session.refresh_methods.clear()
    session.notify(
        "workspace/didChangeWorkspaceFolders",
        {
            "event": {
                "added": [],
                "removed": [{"uri": duplicate_uri, "name": "DuplicateWorkspace"}],
            }
        },
    )
    wait_for_refresh_methods(session, REFRESH_METHODS)
    require_workspace_symbol_uri_absent(session, "add", duplicate_source_uri)


def require_reference_lens_and_call_features(session, uri, source):
    call_position = position_of(source, "add(1, 2)")
    add_decl_line = position_of(source, "add(left")["line"]
    highlights = require_success(
        session.request(
            "textDocument/documentHighlight",
            {"textDocument": text_document(uri), "position": call_position},
        ),
        "textDocument/documentHighlight",
    )
    if len(highlights) < 2:
        raise RuntimeError(f"unexpected highlights: {highlights}")
    highlight_kinds = {highlight.get("kind") for highlight in highlights}
    if not highlight_kinds.issubset({2, 3}):
        raise RuntimeError(f"document highlights used unexpected kinds: {highlights}")
    if 3 not in highlight_kinds:
        raise RuntimeError(f"document highlights omitted the write declaration: {highlights}")

    linked = require_success(
        session.request(
            "textDocument/linkedEditingRange",
            {
                "textDocument": text_document(uri),
                "position": position_of(source, "return result", len("return res")),
            },
        ),
        "textDocument/linkedEditingRange",
    )
    expected_ranges = {
        range_key(range_of(source, "result:", replacement_length=len("result"))),
        range_key(
            range_of(
                source,
                "return result",
                replacement_length=len("result"),
                add=len("return "),
            )
        ),
    }
    if {range_key(item) for item in linked.get("ranges", [])} != expected_ranges:
        raise RuntimeError(f"unexpected linked editing ranges: {linked}")

    exported_linked = require_success(
        session.request(
            "textDocument/linkedEditingRange",
            {"textDocument": text_document(uri), "position": call_position},
        ),
        "textDocument/linkedEditingRange",
    )
    if exported_linked is not None:
        raise RuntimeError(f"exported symbol allowed linked editing: {exported_linked}")

    references = require_success(
        session.request(
            "textDocument/references",
            {
                "textDocument": text_document(uri),
                "position": call_position,
                "context": {"includeDeclaration": True},
            },
        ),
        "textDocument/references",
    )
    if len(references) < 2:
        raise RuntimeError(f"unexpected references: {references}")

    code_lenses = require_success(
        session.request("textDocument/codeLens", {"textDocument": text_document(uri)}),
        "textDocument/codeLens",
    )
    add_lens = next(
        (
            lens
            for lens in code_lenses
            if range_start_line(lens.get("range", {})) == add_decl_line
            and lens.get("data", {}).get("symbolId")
        ),
        None,
    )
    if add_lens is None:
        raise RuntimeError(f"CodeLens omitted add declaration: {code_lenses}")
    resolved_lens = require_success(
        session.request("codeLens/resolve", add_lens),
        "codeLens/resolve",
    )
    command = resolved_lens.get("command", {})
    if command.get("title") != "3 references":
        raise RuntimeError(f"unexpected CodeLens title: {resolved_lens}")
    if command.get("command") != "uv-lsp.showReferences":
        raise RuntimeError(f"unexpected CodeLens command: {resolved_lens}")

    tampered_lens = dict(add_lens)
    tampered_lens["data"] = dict(add_lens["data"])
    tampered_lens["data"]["uri"] = uri.replace("Main.uv", "MissingLens.uv")
    tampered_resolved_lens = require_success(
        session.request("codeLens/resolve", tampered_lens),
        "codeLens/resolve tampered origin",
    )
    if "command" in tampered_resolved_lens:
        raise RuntimeError(f"CodeLens resolve accepted stale origin: {tampered_resolved_lens}")

    prepared = require_success(
        session.request(
            "textDocument/prepareCallHierarchy",
            {"textDocument": text_document(uri), "position": call_position},
        ),
        "textDocument/prepareCallHierarchy",
    )
    if not prepared or prepared[0].get("name") != "add":
        raise RuntimeError(f"unexpected prepare call hierarchy: {prepared}")
    incoming = require_success(
        session.request("callHierarchy/incomingCalls", {"item": prepared[0]}),
        "callHierarchy/incomingCalls",
    )
    callers = {call.get("from", {}).get("name") for call in incoming}
    if not {"useAdd", "makeBox"}.issubset(callers):
        raise RuntimeError(f"unexpected incoming calls: {incoming}")
    if not all(call.get("fromRanges") for call in incoming):
        raise RuntimeError(f"incoming calls omitted source ranges: {incoming}")
    tampered_call_item = dict(prepared[0])
    tampered_call_item["data"] = dict(prepared[0]["data"])
    tampered_call_item["data"]["uri"] = uri.replace("Main.uv", "MissingCall.uv")
    tampered_incoming = require_success(
        session.request("callHierarchy/incomingCalls", {"item": tampered_call_item}),
        "callHierarchy/incomingCalls tampered origin",
    )
    if tampered_incoming:
        raise RuntimeError(f"incoming calls accepted stale origin: {tampered_incoming}")
