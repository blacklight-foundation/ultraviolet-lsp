def require_orphan_document_lifecycle(
    session,
    orphan_root,
    orphan_uri,
    orphan_source,
    orphan_changed_source,
):
    open_document(session, orphan_uri, orphan_source)
    orphan_publish = wait_for_diagnostic_publish_params(session, orphan_uri)
    if orphan_publish.get("version") != 1:
        raise RuntimeError(f"orphan diagnostics omitted version 1: {orphan_publish}")
    require_no_manifest_diagnostic(
        orphan_publish.get("diagnostics", []),
        "orphan open",
    )

    change_document(session, orphan_uri, 2, orphan_changed_source)
    orphan_publish = wait_for_diagnostic_publish_params(session, orphan_uri)
    if orphan_publish.get("version") != 2:
        raise RuntimeError(f"orphan diagnostics omitted version 2: {orphan_publish}")

    save_document(session, orphan_uri, orphan_changed_source)
    orphan_publish = wait_for_diagnostic_publish_params(session, orphan_uri)
    if orphan_publish.get("version") != 2:
        raise RuntimeError(f"orphan save diagnostics changed version: {orphan_publish}")

    unopened_uri = (orphan_root / "NeverOpened.uv").as_uri()
    close_document(session, unopened_uri)
    require_no_message(session, 0.5, "close for unopened document")


def require_external_project_close_removes_symbols(session, extra_source_uri, source):
    open_document(session, extra_source_uri, source)
    wait_for_workspace_symbol(session, "extraValue")
    close_document(session, extra_source_uri)
    require_workspace_symbol_absent(session, "extraValue")


def require_file_operation_updates(session, workspace_root):
    created_path = workspace_root / "Source" / "CreatedByOperation.uv"
    require_empty_workspace_edit(
        require_success(
            session.request(
                "workspace/willCreateFiles",
                {"files": [{"uri": created_path.as_uri()}]},
            ),
            "workspace/willCreateFiles",
        ),
        "workspace/willCreateFiles",
    )
    created_path.write_text(procedure_source("createdByOperation"), encoding="utf-8")
    session.notify(
        "workspace/didCreateFiles",
        {"files": [{"uri": created_path.as_uri()}]},
    )
    wait_for_workspace_symbol(session, "createdByOperation")

    renamed_path = workspace_root / "CreatedByOperation.uv"
    require_empty_workspace_edit(
        require_success(
            session.request(
                "workspace/willRenameFiles",
                {
                    "files": [
                        {
                            "oldUri": created_path.as_uri(),
                            "newUri": renamed_path.as_uri(),
                        }
                    ]
                },
            ),
            "workspace/willRenameFiles",
        ),
        "workspace/willRenameFiles",
    )
    created_path.rename(renamed_path)
    session.notify(
        "workspace/didRenameFiles",
        {
            "files": [
                {
                    "oldUri": created_path.as_uri(),
                    "newUri": renamed_path.as_uri(),
                }
            ]
        },
    )
    require_workspace_symbol_absent(session, "createdByOperation")

    deleted_path = workspace_root / "Source" / "DeletedByOperation.uv"
    deleted_path.write_text(procedure_source("deletedByOperation"), encoding="utf-8")
    session.notify(
        "workspace/didCreateFiles",
        {"files": [{"uri": deleted_path.as_uri()}]},
    )
    wait_for_workspace_symbol(session, "deletedByOperation")
    require_empty_workspace_edit(
        require_success(
            session.request(
                "workspace/willDeleteFiles",
                {"files": [{"uri": deleted_path.as_uri()}]},
            ),
            "workspace/willDeleteFiles",
        ),
        "workspace/willDeleteFiles",
    )
    deleted_path.unlink()
    session.notify(
        "workspace/didDeleteFiles",
        {"files": [{"uri": deleted_path.as_uri()}]},
    )
    require_workspace_symbol_absent(session, "deletedByOperation")

    require_overlay_close_reloads_disk(session, workspace_root)
    require_watched_file_updates(session, workspace_root)


def require_overlay_close_reloads_disk(session, workspace_root):
    close_path = workspace_root / "Source" / "CloseOverlay.uv"
    close_path.write_text(procedure_source("diskAfterClose"), encoding="utf-8")
    session.notify(
        "workspace/didCreateFiles",
        {"files": [{"uri": close_path.as_uri()}]},
    )
    wait_for_workspace_symbol(session, "diskAfterClose")
    open_document(
        session,
        close_path.as_uri(),
        procedure_source("overlayBeforeClose"),
    )
    wait_for_workspace_symbol(session, "overlayBeforeClose")
    require_workspace_symbol_absent(session, "diskAfterClose")
    close_document(session, close_path.as_uri())
    wait_for_workspace_symbol(session, "diskAfterClose")
    require_workspace_symbol_absent(session, "overlayBeforeClose")


def require_watched_file_updates(session, workspace_root):
    watched_path = workspace_root / "Source" / "WatchedByFilesystem.uv"
    watched_path.write_text(procedure_source("watchedByFilesystem"), encoding="utf-8")
    session.notify(
        "workspace/didChangeWatchedFiles",
        {"changes": [{"uri": watched_path.as_uri(), "type": 1}]},
    )
    wait_for_workspace_symbol(session, "watchedByFilesystem")
    watched_path.unlink()
    session.notify(
        "workspace/didChangeWatchedFiles",
        {"changes": [{"uri": watched_path.as_uri(), "type": 3}]},
    )
    require_workspace_symbol_absent(session, "watchedByFilesystem")


def require_workspace_folder_updates(session, extra_uri, extra_source_uri, source):
    session.notify(
        "workspace/didChangeWorkspaceFolders",
        {
            "event": {
                "added": [{"uri": extra_uri, "name": "ExtraWorkspace"}],
                "removed": [],
            }
        },
    )
    wait_for_workspace_symbol(session, "extraValue")
    open_document(session, extra_source_uri, source)
    session.refresh_methods.clear()
    session.notify(
        "workspace/didChangeWorkspaceFolders",
        {
            "event": {
                "added": [],
                "removed": [{"uri": extra_uri, "name": "ExtraWorkspace"}],
            }
        },
    )
    wait_for_refresh_methods(session, REFRESH_METHODS)
    wait_for_workspace_symbol(session, "extraValue")
    close_document(session, extra_source_uri)
    require_workspace_symbol_absent(session, "extraValue")
