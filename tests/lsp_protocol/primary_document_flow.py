def require_primary_document_flow(
    session,
    workspace_root,
    source_uri,
    source,
    fixit_source,
    math_uri,
):
    open_document(session, source_uri, source)
    publish = wait_for_diagnostic_publish_params(session, source_uri)
    if publish.get("version") != 1:
        raise RuntimeError(f"publish diagnostics omitted version 1: {publish}")
    diagnostics = publish.get("diagnostics", [])
    if diagnostics:
        raise RuntimeError(f"expected clean source diagnostics: {diagnostics}")
    require_clean_pull_diagnostics(session, source_uri)
    change_target_profile_configuration(session, source_uri, "x86_64-win64")

    require_feature_results(session, source_uri, source, math_uri)
    require_formatting_flow(session, source_uri, source)
    require_incremental_document_flow(session, source_uri, source)
    require_fixit_flow(session, source_uri, fixit_source)
    require_manifest_delete_flow(session, workspace_root, source_uri)


def require_formatting_flow(session, source_uri, source):
    messy_source = source.replace(
        "    return left + right",
        "        return left + right   ",
        1,
    )
    change_document(session, source_uri, 2, messy_source)
    publish = wait_for_diagnostic_publish_params(session, source_uri)
    if publish.get("version") != 2:
        raise RuntimeError(f"publish diagnostics omitted version 2: {publish}")
    diagnostics = publish.get("diagnostics", [])
    if diagnostics:
        raise RuntimeError(
            f"expected clean formatting fixture diagnostics: {diagnostics}"
        )
    require_formatting(session, source_uri, messy_source, source)

    change_document(session, source_uri, 3, source)
    diagnostics = wait_for_diagnostic_publish(session, source_uri)
    if diagnostics:
        raise RuntimeError(f"expected clean restored diagnostics: {diagnostics}")


def require_incremental_document_flow(session, source_uri, source):
    change_document_without_version(
        session,
        source_uri,
        procedure_source("missingVersionCorruption"),
    )
    change_document(
        session,
        source_uri,
        3,
        procedure_source("sameVersionCorruption"),
    )
    change_document(
        session,
        source_uri,
        2,
        procedure_source("staleVersionCorruption"),
    )
    change_document_range(
        session,
        source_uri,
        4,
        {
            "start": {"line": 999, "character": 0},
            "end": {"line": 999, "character": 0},
        },
        procedure_source("invalidRangeCorruption"),
    )
    open_document_with_version(
        session,
        source_uri,
        procedure_source("duplicateOpenCorruption"),
        1,
    )
    change_document_range(
        session,
        source_uri,
        5,
        range_of(source, "useAdd"),
        "useSum",
    )
    publish = wait_for_diagnostic_publish_params(session, source_uri)
    if publish.get("version") != 5:
        raise RuntimeError(f"incremental diagnostics used wrong version: {publish}")
    diagnostics = publish.get("diagnostics", [])
    if diagnostics:
        raise RuntimeError(f"expected clean incremental diagnostics: {diagnostics}")
    require_clean_pull_diagnostics(session, source_uri)

    symbols = request_document_symbols(session, source_uri)
    symbol_names = {symbol.get("name") for symbol in symbols}
    if "useSum" not in symbol_names or "useAdd" in symbol_names:
        raise RuntimeError(f"incremental change was not analyzed: {symbols}")
    for corrupt_name in [
        "invalidRangeCorruption",
        "missingVersionCorruption",
        "sameVersionCorruption",
        "staleVersionCorruption",
        "duplicateOpenCorruption",
    ]:
        if corrupt_name in symbol_names:
            raise RuntimeError(f"{corrupt_name} corrupted document state: {symbols}")


def require_fixit_flow(session, source_uri, fixit_source):
    change_document(session, source_uri, 6, fixit_source)
    publish = wait_for_diagnostic_publish_params(session, source_uri)
    if publish.get("version") != 6:
        raise RuntimeError(f"publish diagnostics omitted version 6: {publish}")
    diagnostics = publish.get("diagnostics", [])
    fixit_diag = next(
        (
            diag
            for diag in diagnostics
            if diag.get("code") == "E-SRC-0520" and diag.get("data", {}).get("fixits")
        ),
        None,
    )
    if fixit_diag is None:
        raise RuntimeError(f"expected fixable diagnostic: {diagnostics}")
    require_pull_diagnostic_code(session, source_uri, "E-SRC-0520")
    require_code_action(session, source_uri, fixit_diag)


def require_manifest_delete_flow(session, workspace_root, source_uri):
    manifest_path = workspace_root / "Ultraviolet.toml"
    manifest_path.unlink()
    session.notify(
        "workspace/didDeleteFiles",
        {"files": [{"uri": manifest_path.as_uri()}]},
    )
    manifest_delete_publish = wait_for_diagnostic_publish_params(
        session,
        source_uri,
    )
    if manifest_delete_publish.get("version") != 6:
        raise RuntimeError(
            f"manifest delete diagnostics changed version: {manifest_delete_publish}"
        )
    require_no_manifest_diagnostic(
        manifest_delete_publish.get("diagnostics", []),
        "manifest delete",
    )
    require_workspace_symbol_absent(session, "add")
