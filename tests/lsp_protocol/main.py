def main(argv):
    if len(argv) != 2:
        print("usage: lsp_protocol_driver.py <uv-lsp>", file=sys.stderr)
        return 2

    server = Path(argv[1])
    if not server.exists():
        print(f"server does not exist: {server}", file=sys.stderr)
        return 2

    with tempfile.TemporaryDirectory(
        prefix="uv-lsp-protocol-"
    ) as workspace, tempfile.TemporaryDirectory(
        prefix="uv-lsp-orphan-"
    ) as orphan_workspace:
        workspace_root = Path(workspace).resolve()
        orphan_root = Path(orphan_workspace).resolve()
        source_path, source, fixit_source, math_path = write_workspace(workspace_root)
        extra_root = workspace_root / "ExtraWorkspace"
        extra_source_path = write_extra_workspace(extra_root)
        extra_source = extra_source_path.read_text(encoding="utf-8")
        duplicate_root = workspace_root / "DuplicateWorkspace"
        duplicate_source_path = write_duplicate_workspace(duplicate_root)
        orphan_path = orphan_root / "Loose.uv"
        orphan_source = procedure_source("looseWithoutManifest")
        orphan_changed_source = procedure_source("changedWithoutManifest")
        orphan_path.write_text(orphan_source, encoding="utf-8")
        root_uri = workspace_root.as_uri()
        source_uri = source_path.as_uri()
        math_uri = math_path.as_uri()
        extra_uri = (extra_root / "Source").as_uri()
        extra_source_uri = extra_source_path.as_uri()
        duplicate_uri = (duplicate_root / "Source").as_uri()
        duplicate_source_uri = duplicate_source_path.as_uri()
        orphan_uri = orphan_path.as_uri()

        legacy_session = LspSession(server)
        try:
            initialize(
                legacy_session,
                root_uri,
                hierarchical_document_symbols=False,
                location_links=False,
            )
            wait_for_workspace_symbol(legacy_session, "add")
            legacy_symbols = request_document_symbols(legacy_session, source_uri)
            if not legacy_symbols:
                raise RuntimeError("legacy document symbols were empty")
            if not all("location" in symbol for symbol in legacy_symbols):
                raise RuntimeError(
                    f"legacy document symbols omitted locations: {legacy_symbols}"
                )
            if any("selectionRange" in symbol for symbol in legacy_symbols):
                raise RuntimeError(
                    f"legacy document symbols used hierarchical shape: {legacy_symbols}"
                )
            require_legacy_navigation_locations(
                legacy_session,
                source_uri,
                source,
                math_uri,
            )
        finally:
            legacy_session.close()

        require_position_encoding_negotiation(server, root_uri)
        require_exit_without_shutdown(server)
        require_oversized_frame_rejected(server)
        require_empty_workspace_folders_root_uri_fallback(server, root_uri)
        require_semantic_token_delta_after_edit(
            server, root_uri, source_uri, source
        )
        require_large_document_handling(server)
        require_protocol_lifecycle(server, root_uri, orphan_uri, orphan_source)

        session = LspSession(server)
        try:
            initialize(session, root_uri)
            wait_for_workspace_symbol(session, "add")
            require_clean_workspace_diagnostics(session, math_uri, "closed clean source")

            require_orphan_document_lifecycle(
                session,
                orphan_root,
                orphan_uri,
                orphan_source,
                orphan_changed_source,
            )
            require_external_project_close_removes_symbols(
                session,
                extra_source_uri,
                extra_source,
            )
            require_file_operation_updates(session, workspace_root)
            require_workspace_folder_updates(
                session,
                extra_uri,
                extra_source_uri,
                extra_source,
            )

            require_multi_root_workspace_symbol_resolution(
                session,
                source_uri,
                duplicate_uri,
                duplicate_source_uri,
            )

            require_primary_document_flow(
                session,
                workspace_root,
                source_uri,
                source,
                fixit_source,
                math_uri,
            )

            session.close()
        except BaseException:
            session.kill()
            raise
    return 0
