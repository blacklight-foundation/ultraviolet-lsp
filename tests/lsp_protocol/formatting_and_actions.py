def require_formatting(session, uri, messy_source, formatted_source):
    edits = require_success(
        session.request(
            "textDocument/formatting",
            {
                "textDocument": text_document(uri),
                "options": {
                    "tabSize": 4,
                    "insertSpaces": True,
                },
            },
        ),
        "textDocument/formatting",
    )
    if len(edits) != 1 or edits[0].get("newText") != formatted_source:
        raise RuntimeError(f"unexpected document formatting edits: {edits}")

    will_save_edits = require_success(
        session.request(
            "textDocument/willSaveWaitUntil",
            {
                "textDocument": text_document(uri),
                "reason": 1,
            },
        ),
        "textDocument/willSaveWaitUntil",
    )
    if (
        len(will_save_edits) != 1
        or will_save_edits[0].get("newText") != formatted_source
    ):
        raise RuntimeError(f"unexpected save-time formatting edits: {will_save_edits}")

    messy_line = "        return left + right   "
    range_edits = require_success(
        session.request(
            "textDocument/rangeFormatting",
            {
                "textDocument": text_document(uri),
                "range": range_of(messy_source, messy_line),
                "options": {
                    "tabSize": 4,
                    "insertSpaces": True,
                },
            },
        ),
        "textDocument/rangeFormatting",
    )
    if len(range_edits) != 1 or range_edits[0].get("newText") != (
        "    return left + right\n"
    ):
        raise RuntimeError(f"unexpected range formatting edits: {range_edits}")

    return_line = position_of(messy_source, "return left + right")["line"]
    invalid_range_edits = require_success(
        session.request(
            "textDocument/rangeFormatting",
            {
                "textDocument": text_document(uri),
                "range": {
                    "start": {"line": return_line, "character": 999},
                    "end": {"line": return_line, "character": 1000},
                },
                "options": {
                    "tabSize": 4,
                    "insertSpaces": True,
                },
            },
        ),
        "textDocument/rangeFormatting",
    )
    if invalid_range_edits:
        raise RuntimeError(f"range formatting accepted invalid range: {invalid_range_edits}")

    on_type_edits = require_success(
        session.request(
            "textDocument/onTypeFormatting",
            {
                "textDocument": text_document(uri),
                "position": position_of(messy_source, "return left + right"),
                "ch": "\n",
                "options": {
                    "tabSize": 4,
                    "insertSpaces": True,
                },
            },
        ),
        "textDocument/onTypeFormatting",
    )
    if len(on_type_edits) != 1 or on_type_edits[0].get("newText") != (
        "    return left + right\n"
    ):
        raise RuntimeError(f"unexpected on-type formatting edits: {on_type_edits}")

    invalid_character_edits = require_success(
        session.request(
            "textDocument/onTypeFormatting",
            {
                "textDocument": text_document(uri),
                "position": {"line": return_line, "character": 999},
                "ch": "\n",
                "options": {
                    "tabSize": 4,
                    "insertSpaces": True,
                },
            },
        ),
        "textDocument/onTypeFormatting",
    )
    if invalid_character_edits:
        raise RuntimeError(
            f"on-type formatting accepted invalid position: {invalid_character_edits}"
        )

    unadvertised_trigger_edits = require_success(
        session.request(
            "textDocument/onTypeFormatting",
            {
                "textDocument": text_document(uri),
                "position": position_of(messy_source, "return left + right"),
                "ch": ";",
                "options": {
                    "tabSize": 4,
                    "insertSpaces": True,
                },
            },
        ),
        "textDocument/onTypeFormatting",
    )
    if unadvertised_trigger_edits:
        raise RuntimeError(
            f"on-type formatting accepted unadvertised trigger: "
            f"{unadvertised_trigger_edits}"
        )


def change_target_profile_configuration(session, uri, target_profile):
    session.refresh_methods.clear()
    session.notify(
        "workspace/didChangeConfiguration",
        {
            "settings": {
                "targetProfile": "invalid-profile-for-pull-clients",
            },
        },
    )
    while True:
        message = session.reader.next()
        if session.handle_server_request(message):
            continue
        if message.get("method") == "workspace/configuration":
            answer_workspace_configuration_request(session, message, target_profile)
            break
        raise RuntimeError(
            f"configuration change produced unexpected message: {message}"
        )
    diagnostics = wait_for_diagnostic_publish(session, uri)
    wait_for_refresh_methods(session, REFRESH_METHODS)
    if diagnostics:
        raise RuntimeError(
            f"expected clean diagnostics after configuration change: {diagnostics}"
        )


def require_code_action(session, uri, diagnostic):
    actions = require_success(
        session.request(
            "textDocument/codeAction",
            {
                "textDocument": text_document(uri),
                "range": diagnostic["range"],
                "context": {
                    "diagnostics": [diagnostic],
                    "only": ["quickfix"],
                },
            },
        ),
        "textDocument/codeAction",
    )
    matching_actions = [
        action
        for action in actions
        if action.get("kind") == "quickfix"
        and action.get("edit", {})
        .get("changes", {})
        .get(uri, [{}])[0]
        .get("newText")
        == "public"
    ]
    if not matching_actions:
        raise RuntimeError(f"unexpected code actions: {actions}")
    matching_action = matching_actions[0]
    if not matching_action.get("diagnostics"):
        raise RuntimeError(f"code action omitted source diagnostic: {actions}")
    if not matching_action.get("data"):
        raise RuntimeError(f"code action omitted resolve data: {actions}")
    fixits = diagnostic.get("data", {}).get("fixits", [])
    if not fixits or not isinstance(fixits[0], dict):
        raise RuntimeError(f"diagnostic omitted fix-it data: {diagnostic}")

    unresolved_action = dict(matching_action)
    unresolved_action.pop("edit", None)
    resolved_action = require_success(
        session.request("codeAction/resolve", unresolved_action),
        "codeAction/resolve",
    )
    resolved_edit = (
        resolved_action.get("edit", {})
        .get("changes", {})
        .get(uri, [{}])[0]
    )
    if resolved_edit.get("newText") != "public":
        raise RuntimeError(f"resolved code action omitted edit: {resolved_action}")
    if not resolved_action.get("diagnostics"):
        raise RuntimeError(
            f"resolved code action omitted source diagnostic: {resolved_action}"
        )

    invalid_action = dict(unresolved_action)
    invalid_action["data"] = dict(unresolved_action["data"])
    invalid_action["data"]["range"] = {
        "start": {"line": 999, "character": 0},
        "end": {"line": 999, "character": 1},
    }
    invalid_resolved_action = require_success(
        session.request("codeAction/resolve", invalid_action),
        "codeAction/resolve",
    )
    if invalid_resolved_action.get("edit") is not None:
        raise RuntimeError(
            f"resolved code action accepted invalid range: {invalid_resolved_action}"
        )

    missing_file_action = dict(unresolved_action)
    missing_file_action["data"] = dict(unresolved_action["data"])
    missing_file_action["data"]["uri"] = uri.replace("Main.uv", "MissingFix.uv")
    missing_file_action["data"]["range"] = {
        "start": {"line": 0, "character": 0},
        "end": {"line": 0, "character": 0},
    }
    missing_file_resolved_action = require_success(
        session.request("codeAction/resolve", missing_file_action),
        "codeAction/resolve",
    )
    if missing_file_resolved_action.get("edit") is not None:
        raise RuntimeError(
            f"resolved code action accepted missing file: {missing_file_resolved_action}"
        )

    invalid_initial_fixit = dict(fixits[0])
    invalid_initial_fixit["range"] = {
        "start": {"line": 999, "character": 0},
        "end": {"line": 999, "character": 1},
    }
    invalid_initial_diag = dict(diagnostic)
    invalid_initial_diag["data"] = {"fixits": [invalid_initial_fixit]}
    invalid_initial_actions = require_success(
        session.request(
            "textDocument/codeAction",
            {
                "textDocument": text_document(uri),
                "range": diagnostic["range"],
                "context": {
                    "diagnostics": [invalid_initial_diag],
                    "only": ["quickfix"],
                },
            },
        ),
        "textDocument/codeAction invalid fix-it range",
    )
    if invalid_initial_actions:
        raise RuntimeError(
            f"code action accepted invalid fix-it range: {invalid_initial_actions}"
        )

    missing_file_fixit = dict(fixits[0])
    missing_file_fixit["uri"] = uri.replace("Main.uv", "MissingFix.uv")
    missing_file_fixit["range"] = {
        "start": {"line": 0, "character": 0},
        "end": {"line": 0, "character": 0},
    }
    missing_file_diag = dict(diagnostic)
    missing_file_diag["data"] = {"fixits": [missing_file_fixit]}
    missing_file_actions = require_success(
        session.request(
            "textDocument/codeAction",
            {
                "textDocument": text_document(uri),
                "range": diagnostic["range"],
                "context": {
                    "diagnostics": [missing_file_diag],
                    "only": ["quickfix"],
                },
            },
        ),
        "textDocument/codeAction missing fix-it file",
    )
    if missing_file_actions:
        raise RuntimeError(f"code action accepted missing fix-it file: {missing_file_actions}")

    rejected_actions = require_success(
        session.request(
            "textDocument/codeAction",
            {
                "textDocument": text_document(uri),
                "range": diagnostic["range"],
                "context": {
                    "diagnostics": [diagnostic],
                    "only": ["source.organizeImports"],
                },
            },
        ),
        "textDocument/codeAction",
    )
    if rejected_actions:
        raise RuntimeError(f"code action ignored context.only: {rejected_actions}")


