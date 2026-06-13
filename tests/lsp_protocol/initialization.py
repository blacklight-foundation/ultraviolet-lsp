def answer_initialized_server_requests(session, target_profile):
    saw_watched_file_registration = False
    saw_workspace_configuration = False
    while not (saw_watched_file_registration and saw_workspace_configuration):
        message = session.reader.next()
        if session.handle_server_request(message):
            continue
        method = message.get("method")
        if method == "client/registerCapability":
            params = message.get("params", {})
            registrations = params.get("registrations", [])
            matching = [
                registration
                for registration in registrations
                if registration.get("method") == "workspace/didChangeWatchedFiles"
            ]
            if not matching:
                raise RuntimeError(f"watched file registration missing: {message}")
            watchers = matching[0].get("registerOptions", {}).get("watchers", [])
            globs = {watcher.get("globPattern") for watcher in watchers}
            if "**/*.uv" not in globs or "**/Ultraviolet.toml" not in globs:
                raise RuntimeError(f"unexpected watched file registration: {message}")
            if not all(watcher.get("kind") == 7 for watcher in watchers):
                raise RuntimeError(
                    f"watched file registration omitted event kinds: {message}"
                )
            session.respond(message["id"], None)
            saw_watched_file_registration = True
            continue
        if method == "workspace/configuration":
            answer_workspace_configuration_request(session, message, target_profile)
            saw_workspace_configuration = True
            continue
        raise RuntimeError(f"unexpected initialized server request: {message}")


def answer_workspace_configuration_request(session, message, target_profile):
    params = message.get("params", {})
    items = params.get("items", [])
    sections = [item.get("section") for item in items]
    if sections != ["ultraviolet.languageServer"]:
        raise RuntimeError(f"unexpected workspace configuration request: {message}")
    session.respond(message["id"], [{"targetProfile": target_profile}])


def require_capabilities(capabilities):
    if capabilities.get("positionEncoding") != "utf-16":
        raise RuntimeError("initialize response did not advertise UTF-16 positions")

    required_true = [
        "declarationProvider",
        "hoverProvider",
        "definitionProvider",
        "implementationProvider",
        "monikerProvider",
        "documentSymbolProvider",
        "documentHighlightProvider",
        "linkedEditingRangeProvider",
        "referencesProvider",
        "foldingRangeProvider",
        "selectionRangeProvider",
        "documentFormattingProvider",
        "documentRangeFormattingProvider",
        "callHierarchyProvider",
        "typeHierarchyProvider",
    ]
    for name in required_true:
        if capabilities.get(name) is not True:
            raise RuntimeError(f"initialize response did not advertise {name}")

    required_objects = [
        "completionProvider",
        "codeActionProvider",
        "codeLensProvider",
        "diagnosticProvider",
        "documentLinkProvider",
        "renameProvider",
        "signatureHelpProvider",
        "inlayHintProvider",
        "documentOnTypeFormattingProvider",
        "semanticTokensProvider",
    ]
    for name in required_objects:
        if not isinstance(capabilities.get(name), dict):
            raise RuntimeError(f"initialize response did not advertise {name}")
    completion_provider = capabilities.get("completionProvider", {})
    if completion_provider.get("resolveProvider") is not True:
        raise RuntimeError("initialize response did not advertise completion resolve")
    code_action_provider = capabilities.get("codeActionProvider", {})
    if "quickfix" not in code_action_provider.get("codeActionKinds", []):
        raise RuntimeError("initialize response did not advertise quickfix actions")
    if code_action_provider.get("resolveProvider") is not True:
        raise RuntimeError("initialize response did not advertise Code Action resolve")
    code_lens_provider = capabilities.get("codeLensProvider", {})
    if code_lens_provider.get("resolveProvider") is not True:
        raise RuntimeError("initialize response did not advertise CodeLens resolve")
    document_link_provider = capabilities.get("documentLinkProvider", {})
    if document_link_provider.get("resolveProvider") is not True:
        raise RuntimeError("initialize response did not advertise document link resolve")
    semantic_tokens_provider = capabilities.get("semanticTokensProvider", {})
    semantic_full = semantic_tokens_provider.get("full", {})
    if (
        not isinstance(semantic_full, dict)
        or semantic_full.get("delta") is not True
    ):
        raise RuntimeError("initialize response did not advertise semantic token delta")

    text_document_sync = capabilities.get("textDocumentSync", {})
    if not isinstance(text_document_sync, dict):
        raise RuntimeError("initialize response did not advertise document sync options")
    if text_document_sync.get("openClose") is not True:
        raise RuntimeError("initialize response did not advertise document open/close sync")
    if text_document_sync.get("change") != 2:
        raise RuntimeError("initialize response did not advertise incremental document sync")
    if text_document_sync.get("willSaveWaitUntil") is not True:
        raise RuntimeError("initialize response did not advertise save-time formatting")
    save = text_document_sync.get("save", {})
    if not isinstance(save, dict) or save.get("includeText") is not True:
        raise RuntimeError("initialize response did not advertise save text sync")
    if capabilities.get("typeDefinitionProvider") is not True:
        raise RuntimeError("initialize response did not advertise typeDefinitionProvider")
    workspace_symbol_provider = capabilities.get("workspaceSymbolProvider", {})
    if (
        not isinstance(workspace_symbol_provider, dict)
        or workspace_symbol_provider.get("resolveProvider") is not True
    ):
        raise RuntimeError("initialize response did not advertise workspace symbol resolve")
    on_type_formatting = capabilities.get("documentOnTypeFormattingProvider", {})
    if (
        on_type_formatting.get("firstTriggerCharacter") != "\n"
        or "}" not in on_type_formatting.get("moreTriggerCharacter", [])
    ):
        raise RuntimeError("initialize response did not advertise on-type formatting")
    inlay_hint_provider = capabilities.get("inlayHintProvider", {})
    if inlay_hint_provider.get("resolveProvider") is not True:
        raise RuntimeError("initialize response did not advertise inlay hint resolve")
    workspace = capabilities.get("workspace", {})
    workspace_folders = workspace.get("workspaceFolders", {})
    if workspace_folders.get("supported") is not True:
        raise RuntimeError("initialize response did not advertise workspace folders")
    file_operations = workspace.get("fileOperations", {})
    for operation in [
        "willCreate",
        "willRename",
        "willDelete",
        "didCreate",
        "didRename",
        "didDelete",
    ]:
        registration = file_operations.get(operation, {})
        filters = registration.get("filters", [])
        globs = {
            item.get("pattern", {}).get("glob")
            for item in filters
            if isinstance(item, dict)
        }
        if "**/*.uv" not in globs or "**/Ultraviolet.toml" not in globs:
            raise RuntimeError(
                f"initialize response did not advertise {operation} file filters"
            )


def require_empty_workspace_edit(edit, method):
    if not isinstance(edit, dict):
        raise RuntimeError(f"{method} did not return a WorkspaceEdit: {edit}")
    if edit.get("changes", {}) != {}:
        raise RuntimeError(f"{method} returned unexpected changes: {edit}")
    if edit.get("documentChanges", []) != []:
        raise RuntimeError(f"{method} returned unexpected document changes: {edit}")


def text_document(uri):
    return {"uri": uri}


def position_at(text, offset):
    line = text.count("\n", 0, offset)
    line_start = text.rfind("\n", 0, offset)
    character = offset if line_start < 0 else offset - line_start - 1
    return {"line": line, "character": character}


def position_at_utf16(text, offset):
    line = text.count("\n", 0, offset)
    line_start = text.rfind("\n", 0, offset)
    line_start_offset = 0 if line_start < 0 else line_start + 1
    character = len(text[line_start_offset:offset].encode("utf-16-le")) // 2
    return {"line": line, "character": character}


def position_of(text, needle, add=0):
    return position_at(text, text.index(needle) + add)


def position_of_after_utf16(text, anchor, needle, add=0):
    anchor_offset = text.index(anchor)
    offset = text.index(needle, anchor_offset) + add
    return position_at_utf16(text, offset)


def range_of(text, needle, replacement_length=None, add=0):
    start_offset = text.index(needle) + add
    length = len(needle) if replacement_length is None else replacement_length
    return {
        "start": position_at(text, start_offset),
        "end": position_at(text, start_offset + length),
    }


def document_range(text):
    return {
        "start": {"line": 0, "character": 0},
        "end": position_at(text, len(text)),
    }
