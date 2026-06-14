llvm::json::Value LspServer::HandleInitialize(
    const llvm::json::Object* params) {
  workspace_roots_.clear();
  declaration_link_support_ =
      ClientSupportsLocationLinks(params, "declaration");
  definition_link_support_ = ClientSupportsLocationLinks(params, "definition");
  implementation_link_support_ =
      ClientSupportsLocationLinks(params, "implementation");
  type_definition_link_support_ =
      ClientSupportsLocationLinks(params, "typeDefinition");
  hierarchical_document_symbol_support_ =
      ClientSupportsHierarchicalDocumentSymbols(params);
  workspace_edit_document_changes_support_ =
      ClientSupportsWorkspaceEditDocumentChanges(params);
  completion_snippet_support_ =
      ClientSupportsCompletionSnippets(params);
  watched_files_dynamic_registration_ =
      ClientSupportsWatchedFileDynamicRegistration(params);
  workspace_configuration_supported_ =
      ClientSupportsWorkspaceConfiguration(params);
  semantic_token_refresh_supported_ =
      ClientSupportsWorkspaceRefresh(params, "semanticTokens");
  inlay_hint_refresh_supported_ =
      ClientSupportsWorkspaceRefresh(params, "inlayHint");
  code_lens_refresh_supported_ =
      ClientSupportsWorkspaceRefresh(params, "codeLens");
  diagnostic_refresh_supported_ =
      ClientSupportsWorkspaceRefresh(params, "diagnostics");
  pending_workspace_configuration_request_id_.reset();
  if (params != nullptr) {
    if (const auto folders = params->getArray("workspaceFolders")) {
      for (const auto& folder : *folders) {
        if (const auto* first = folder.getAsObject()) {
          if (const auto uri = GetString(*first, "uri")) {
            if (const auto path = tooling::FileUriToPath(*uri)) {
              workspace_roots_.push_back(tooling::NormalizePath(*path));
            }
          }
        }
      }
    }
    if (workspace_roots_.empty()) {
      if (const auto root_uri = GetString(*params, "rootUri")) {
        if (const auto path = tooling::FileUriToPath(*root_uri)) {
          workspace_roots_.push_back(tooling::NormalizePath(*path));
        }
      }
    }
    if (workspace_roots_.empty()) {
      if (const auto root_path = GetString(*params, "rootPath")) {
        workspace_roots_.push_back(tooling::NormalizePath(*root_path));
      }
    }
  }
  if (workspace_roots_.empty()) {
    workspace_roots_.push_back(
        tooling::NormalizePath(std::filesystem::current_path()));
  }

  llvm::json::Array token_types;
  for (const auto& token_type : SemanticTokenTypes()) {
    token_types.emplace_back(token_type);
  }
  llvm::json::Array token_modifiers;
  for (const auto& token_modifier : SemanticTokenModifiers()) {
    token_modifiers.emplace_back(token_modifier);
  }
  llvm::json::Object legend;
  legend["tokenTypes"] = std::move(token_types);
  legend["tokenModifiers"] = std::move(token_modifiers);

  llvm::json::Object semantic_tokens;
  semantic_tokens["legend"] = std::move(legend);
  semantic_tokens["full"] = llvm::json::Object{
      {"delta", true},
  };
  semantic_tokens["range"] = true;

  llvm::json::Object workspace_folders;
  workspace_folders["supported"] = true;
  workspace_folders["changeNotifications"] = true;

  llvm::json::Object workspace;
  workspace["workspaceFolders"] = std::move(workspace_folders);
  workspace["fileOperations"] = llvm::json::Object{
      {"willCreate", FileOperationRegistrationOptions()},
      {"willRename", FileOperationRegistrationOptions()},
      {"willDelete", FileOperationRegistrationOptions()},
      {"didCreate", FileOperationRegistrationOptions()},
      {"didRename", FileOperationRegistrationOptions()},
      {"didDelete", FileOperationRegistrationOptions()},
  };

  llvm::json::Object text_document_sync;
  text_document_sync["openClose"] = true;
  text_document_sync["change"] = static_cast<std::int64_t>(2);
  text_document_sync["willSaveWaitUntil"] = true;
  text_document_sync["save"] = llvm::json::Object{
      {"includeText", true},
  };

  llvm::json::Object capabilities;
  capabilities["positionEncoding"] = "utf-16";
  capabilities["textDocumentSync"] = std::move(text_document_sync);
  capabilities["hoverProvider"] = true;
  capabilities["declarationProvider"] = true;
  capabilities["definitionProvider"] = true;
  capabilities["implementationProvider"] = true;
  capabilities["typeDefinitionProvider"] = true;
  capabilities["typeHierarchyProvider"] = true;
  capabilities["monikerProvider"] = true;
  capabilities["documentSymbolProvider"] = true;
  capabilities["documentLinkProvider"] = llvm::json::Object{
      {"resolveProvider", true},
  };
  capabilities["workspaceSymbolProvider"] = llvm::json::Object{
      {"resolveProvider", true},
  };
  capabilities["documentHighlightProvider"] = true;
  capabilities["linkedEditingRangeProvider"] = true;
  capabilities["referencesProvider"] = true;
  capabilities["completionProvider"] = llvm::json::Object{
      {"resolveProvider", true},
      {"triggerCharacters", llvm::json::Array{".", ":", "~"}},
  };
  capabilities["codeActionProvider"] = llvm::json::Object{
      {"codeActionKinds", llvm::json::Array{"quickfix"}},
      {"resolveProvider", true},
  };
  capabilities["codeLensProvider"] = llvm::json::Object{
      {"resolveProvider", true},
  };
  capabilities["diagnosticProvider"] = llvm::json::Object{
      {"identifier", "ultraviolet"},
      {"interFileDependencies", true},
      {"workspaceDiagnostics", true},
  };
  capabilities["renameProvider"] = llvm::json::Object{
      {"prepareProvider", true},
  };
  capabilities["signatureHelpProvider"] = llvm::json::Object{
      {"triggerCharacters", llvm::json::Array{"(", ","}},
      {"retriggerCharacters", llvm::json::Array{","}},
  };
  capabilities["inlayHintProvider"] = llvm::json::Object{
      {"resolveProvider", true},
  };
  capabilities["foldingRangeProvider"] = true;
  capabilities["selectionRangeProvider"] = true;
  capabilities["documentFormattingProvider"] = true;
  capabilities["documentRangeFormattingProvider"] = true;
  capabilities["documentOnTypeFormattingProvider"] = llvm::json::Object{
      {"firstTriggerCharacter", "\n"},
      {"moreTriggerCharacter", llvm::json::Array{"}"}},
  };
  capabilities["callHierarchyProvider"] = true;
  capabilities["semanticTokensProvider"] = std::move(semantic_tokens);
  capabilities["workspace"] = std::move(workspace);

  llvm::json::Object server_info;
  server_info["name"] = "uv-lsp";
  server_info["version"] = ultraviolet::driver::GetVersionString();

  llvm::json::Object result;
  result["capabilities"] = std::move(capabilities);
  result["serverInfo"] = std::move(server_info);
  return result;
}
