def require_semantic_type_and_range_features(session, uri, source):
    semantic_tokens = require_success(
        session.request(
            "textDocument/semanticTokens/full",
            {"textDocument": text_document(uri)},
        ),
        "textDocument/semanticTokens/full",
    )
    token_data = semantic_tokens.get("data", [])
    if not token_data or len(token_data) % 5 != 0:
        raise RuntimeError(f"unexpected semantic tokens: {semantic_tokens}")
    result_id = semantic_tokens.get("resultId")
    if not isinstance(result_id, str) or not result_id:
        raise RuntimeError(f"semantic tokens omitted resultId: {semantic_tokens}")
    semantic_delta = require_success(
        session.request(
            "textDocument/semanticTokens/full/delta",
            {
                "textDocument": text_document(uri),
                "previousResultId": result_id,
            },
        ),
        "textDocument/semanticTokens/full/delta",
    )
    if semantic_delta.get("resultId") != result_id or semantic_delta.get("edits") != []:
        raise RuntimeError(f"unexpected semantic token delta: {semantic_delta}")

    range_tokens = require_success(
        session.request(
            "textDocument/semanticTokens/range",
            {
                "textDocument": text_document(uri),
                "range": {
                    "start": {"line": 0, "character": 0},
                    "end": {"line": 5, "character": 0},
                },
            },
        ),
        "textDocument/semanticTokens/range",
    )
    range_data = range_tokens.get("data", [])
    if not range_data or len(range_data) % 5 != 0:
        raise RuntimeError(f"unexpected range semantic tokens: {range_tokens}")

    empty_range_position = position_of(source, "NumberBox {")
    empty_range_tokens = require_success(
        session.request(
            "textDocument/semanticTokens/range",
            {
                "textDocument": text_document(uri),
                "range": {
                    "start": empty_range_position,
                    "end": empty_range_position,
                },
            },
        ),
        "textDocument/semanticTokens/range",
    )
    if empty_range_tokens.get("data") != []:
        raise RuntimeError(
            f"semantic tokens used an inclusive range end: {empty_range_tokens}"
        )

    invalid_range_tokens = require_success(
        session.request(
            "textDocument/semanticTokens/range",
            {
                "textDocument": text_document(uri),
                "range": {
                    "start": {"line": 0, "character": 999},
                    "end": {"line": 999, "character": 0},
                },
            },
        ),
        "textDocument/semanticTokens/range",
    )
    if invalid_range_tokens.get("data") != []:
        raise RuntimeError(
            f"semantic tokens accepted invalid range: {invalid_range_tokens}"
        )

    type_position = position_of(source, ") -> NumberBox", len(") -> "))
    type_definition = require_success(
        session.request(
            "textDocument/typeDefinition",
            {"textDocument": text_document(uri), "position": type_position},
        ),
        "textDocument/typeDefinition",
    )
    type_link = require_single_location_link(type_definition, "textDocument/typeDefinition")
    if type_link.get("targetUri") != uri:
        raise RuntimeError(f"type definition targeted wrong file: {type_definition}")
    record_line = position_of(source, "NumberBox {")["line"]
    if range_start_line(type_link.get("targetSelectionRange", {})) != record_line:
        raise RuntimeError(f"type definition missed NumberBox: {type_definition}")

    value_type_definition = require_success(
        session.request(
            "textDocument/typeDefinition",
            {
                "textDocument": text_document(uri),
                "position": position_of(source, "return box", len("return ")),
            },
        ),
        "textDocument/typeDefinition",
    )
    value_type_link = require_single_location_link(
        value_type_definition,
        "textDocument/typeDefinition",
    )
    if value_type_link.get("targetUri") != uri:
        raise RuntimeError(f"value type definition targeted wrong file: {value_type_definition}")
    if range_start_line(value_type_link.get("targetSelectionRange", {})) != record_line:
        raise RuntimeError(f"value type definition missed NumberBox: {value_type_definition}")

    derived = require_success(
        session.request(
            "textDocument/prepareTypeHierarchy",
            {
                "textDocument": text_document(uri),
                "position": position_of(source, "DerivedService <:"),
            },
        ),
        "textDocument/prepareTypeHierarchy",
    )
    if len(derived) != 1 or derived[0].get("name") != "DerivedService":
        raise RuntimeError(f"unexpected derived hierarchy item: {derived}")
    supertypes = require_success(
        session.request("typeHierarchy/supertypes", {"item": derived[0]}),
        "typeHierarchy/supertypes",
    )
    if [item.get("name") for item in supertypes] != ["ServiceBase"]:
        raise RuntimeError(f"unexpected supertypes: {supertypes}")
    tampered_derived = dict(derived[0])
    tampered_derived["data"] = dict(derived[0]["data"])
    tampered_derived["data"]["uri"] = uri.replace("Main.uv", "MissingType.uv")
    tampered_supertypes = require_success(
        session.request("typeHierarchy/supertypes", {"item": tampered_derived}),
        "typeHierarchy/supertypes tampered origin",
    )
    if tampered_supertypes:
        raise RuntimeError(f"supertypes accepted stale origin: {tampered_supertypes}")

    base = require_success(
        session.request(
            "textDocument/prepareTypeHierarchy",
            {
                "textDocument": text_document(uri),
                "position": position_of(source, "ServiceBase {}"),
            },
        ),
        "textDocument/prepareTypeHierarchy",
    )
    if len(base) != 1 or base[0].get("name") != "ServiceBase":
        raise RuntimeError(f"unexpected base hierarchy item: {base}")
    subtypes = require_success(
        session.request("typeHierarchy/subtypes", {"item": base[0]}),
        "typeHierarchy/subtypes",
    )
    if [item.get("name") for item in subtypes] != ["DerivedService"]:
        raise RuntimeError(f"unexpected subtypes: {subtypes}")
    tampered_base = dict(base[0])
    tampered_base["data"] = dict(base[0]["data"])
    tampered_base["data"]["uri"] = uri.replace("Main.uv", "MissingBase.uv")
    tampered_subtypes = require_success(
        session.request("typeHierarchy/subtypes", {"item": tampered_base}),
        "typeHierarchy/subtypes tampered origin",
    )
    if tampered_subtypes:
        raise RuntimeError(f"subtypes accepted stale origin: {tampered_subtypes}")

    folding_ranges = require_success(
        session.request("textDocument/foldingRange", {"textDocument": text_document(uri)}),
        "textDocument/foldingRange",
    )
    if len(folding_ranges) < 2:
        raise RuntimeError(f"unexpected folding ranges: {folding_ranges}")
    selection_ranges = require_success(
        session.request(
            "textDocument/selectionRange",
            {
                "textDocument": text_document(uri),
                "positions": [position_of(source, "result", len("res"))],
            },
        ),
        "textDocument/selectionRange",
    )
    if len(selection_ranges) != 1 or selection_range_depth(selection_ranges[0]) < 2:
        raise RuntimeError(f"unexpected selection ranges: {selection_ranges}")

    end_selection_ranges = require_success(
        session.request(
            "textDocument/selectionRange",
            {
                "textDocument": text_document(uri),
                "positions": [position_of(source, "return result", len("return result"))],
            },
        ),
        "textDocument/selectionRange",
    )
    if text_for_range(source, end_selection_ranges[0].get("range", {})) == "result":
        raise RuntimeError(f"selection range included word end: {end_selection_ranges}")

    invalid_selection_ranges = require_success(
        session.request(
            "textDocument/selectionRange",
            {
                "textDocument": text_document(uri),
                "positions": [{"line": 999, "character": 0}],
            },
        ),
        "textDocument/selectionRange",
    )
    if invalid_selection_ranges != [None]:
        raise RuntimeError(
            f"invalid position returned selection ranges: {invalid_selection_ranges}"
        )


def require_rename_signature_and_hint_features(session, uri, source):
    call_position = position_of(source, "add(1, 2)")
    prepare_rename = require_success(
        session.request(
            "textDocument/prepareRename",
            {"textDocument": text_document(uri), "position": call_position},
        ),
        "textDocument/prepareRename",
    )
    if prepare_rename.get("placeholder") != "add":
        raise RuntimeError(f"unexpected prepareRename result: {prepare_rename}")
    rename = require_success(
        session.request(
            "textDocument/rename",
            {
                "textDocument": text_document(uri),
                "position": call_position,
                "newName": "sumValues",
            },
        ),
        "textDocument/rename",
    )
    edits = rename.get("changes", {}).get(uri, [])
    if len(edits) < 2 or not all(edit.get("newText") == "sumValues" for edit in edits):
        raise RuntimeError(f"unexpected rename edits: {rename}")
    if not all(text_for_range(source, edit.get("range", {})) == "add" for edit in edits):
        raise RuntimeError(f"rename edits were not narrowed: {rename}")

    call_end_position = position_of(source, "add(1, 2)", len("add"))
    prepare_at_end = require_success(
        session.request(
            "textDocument/prepareRename",
            {"textDocument": text_document(uri), "position": call_end_position},
        ),
        "textDocument/prepareRename",
    )
    if prepare_at_end is not None:
        raise RuntimeError(f"prepareRename included range end: {prepare_at_end}")
    rename_at_end = require_success(
        session.request(
            "textDocument/rename",
            {
                "textDocument": text_document(uri),
                "position": call_end_position,
                "newName": "sumValues",
            },
        ),
        "textDocument/rename",
    )
    if rename_at_end.get("changes") != {}:
        raise RuntimeError(f"rename included range end: {rename_at_end}")

    signature = require_success(
        session.request(
            "textDocument/signatureHelp",
            {
                "textDocument": text_document(uri),
                "position": position_of(source, "add(1, 2)", len("add(1, ")),
            },
        ),
        "textDocument/signatureHelp",
    )
    signatures = signature.get("signatures", [])
    if not signatures or "add" not in signatures[0].get("label", ""):
        raise RuntimeError(f"unexpected signature help: {signature}")
    if signature.get("activeParameter") != 1:
        raise RuntimeError(f"unexpected active signature parameter: {signature}")

    inlay_hints = require_success(
        session.request(
            "textDocument/inlayHint",
            {"textDocument": text_document(uri), "range": document_range(source)},
        ),
        "textDocument/inlayHint",
    )
    labels = {hint.get("label") for hint in inlay_hints}
    if not {"left:", "right:"}.issubset(labels):
        raise RuntimeError(f"unexpected inlay hints: {inlay_hints}")
    first_argument_position = position_of(source, "add(1, 2)", len("add("))
    empty_range_hints = require_success(
        session.request(
            "textDocument/inlayHint",
            {
                "textDocument": text_document(uri),
                "range": {
                    "start": first_argument_position,
                    "end": first_argument_position,
                },
            },
        ),
        "textDocument/inlayHint",
    )
    if empty_range_hints:
        raise RuntimeError(f"inlay hints used an inclusive range end: {empty_range_hints}")
    invalid_range_hints = require_success(
        session.request(
            "textDocument/inlayHint",
            {
                "textDocument": text_document(uri),
                "range": {
                    "start": {"line": 999, "character": 0},
                    "end": {"line": 999, "character": 1},
                },
            },
        ),
        "textDocument/inlayHint",
    )
    if invalid_range_hints:
        raise RuntimeError(f"inlay hints accepted invalid range: {invalid_range_hints}")
    left_hint = next((hint for hint in inlay_hints if hint.get("label") == "left:"), None)
    if left_hint is None or not isinstance(left_hint.get("data"), dict):
        raise RuntimeError(f"left inlay hint was not resolvable: {inlay_hints}")
    if "symbolUri" not in left_hint["data"]:
        raise RuntimeError(f"left inlay hint omitted symbol URI: {left_hint}")
    resolved = require_success(
        session.request("inlayHint/resolve", left_hint),
        "inlayHint/resolve",
    )
    tooltip = resolved.get("tooltip", {})
    tooltip_value = tooltip.get("value") if isinstance(tooltip, dict) else ""
    if "add(left: i32, right: i32)" not in tooltip_value or "left: i32" not in tooltip_value:
        raise RuntimeError(f"unexpected resolved inlay hint tooltip: {resolved}")

    tampered_hint = dict(left_hint)
    tampered_hint.pop("tooltip", None)
    tampered_hint["data"] = dict(left_hint["data"])
    tampered_hint["data"]["uri"] = uri.replace("Main.uv", "MissingHint.uv")
    tampered_resolved = require_success(
        session.request("inlayHint/resolve", tampered_hint),
        "inlayHint/resolve tampered origin",
    )
    if "tooltip" in tampered_resolved:
        raise RuntimeError(f"inlay hint resolve accepted stale origin: {tampered_resolved}")
