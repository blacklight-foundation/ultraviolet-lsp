void LspServer::DidOpen(const llvm::json::Object* params) {
  if (params == nullptr) {
    return;
  }
  const auto* text_document = params->getObject("textDocument");
  if (text_document == nullptr) {
    return;
  }
  const auto uri = GetString(*text_document, "uri");
  const auto text = GetString(*text_document, "text");
  if (!uri.has_value() || !text.has_value()) {
    return;
  }
  const auto path = tooling::FileUriToPath(*uri);
  if (!path.has_value()) {
    return;
  }
  const auto version = GetInteger(*text_document, "version").value_or(0);
  if (const auto existing = documents_.FindByUri(*uri)) {
    if (version <= existing->version) {
      Log("ignored non-incrementing textDocument/didOpen for " + *uri);
      return;
    }
    documents_.ChangeFull(*uri, version, *text);
  } else {
    documents_.Open(*uri, *path, version, *text);
  }
  AnalyzePathOrPublishNoManifest(*uri, *path);
}

void LspServer::DidChange(const llvm::json::Object* params) {
  if (params == nullptr) {
    return;
  }
  const auto uri = TextDocumentUri(params);
  if (!uri.has_value()) {
    return;
  }
  const auto* text_document = params->getObject("textDocument");
  const auto version = text_document != nullptr
                           ? GetInteger(*text_document, "version")
                           : std::nullopt;
  if (!version.has_value()) {
    return;
  }
  const auto* changes = params->getArray("contentChanges");
  if (changes == nullptr || changes->empty()) {
    return;
  }
  const auto existing = documents_.FindByUri(*uri);
  if (!existing.has_value()) {
    return;
  }
  if (*version <= existing->version) {
    Log("ignored non-incrementing textDocument/didChange for " + *uri);
    return;
  }
  const auto text = ApplyContentChanges(existing->text_utf8, *changes);
  if (!text.has_value()) {
    return;
  }
  documents_.ChangeFull(*uri, *version, *text);
  if (const auto path = tooling::FileUriToPath(*uri)) {
    AnalyzePathOrPublishNoManifest(*uri, *path);
  }
}

void LspServer::DidSave(const llvm::json::Object* params) {
  if (params != nullptr) {
    const auto uri = TextDocumentUri(params);
    const auto text = GetString(*params, "text");
    if (uri.has_value() && text.has_value()) {
      if (const auto existing = documents_.FindByUri(*uri)) {
        documents_.ChangeFull(*uri, existing->version, *text);
      }
    }
  }
  if (const auto uri = TextDocumentUri(params)) {
    if (const auto path = tooling::FileUriToPath(*uri)) {
      AnalyzePathOrPublishNoManifest(*uri, *path);
    }
  } else {
    AnalyzeAndPublish();
  }
}

void LspServer::DidClose(const llvm::json::Object* params) {
  const auto uri = TextDocumentUri(params);
  if (!uri.has_value()) {
    return;
  }
  const auto overlay = documents_.FindByUri(*uri);
  if (!overlay.has_value()) {
    return;
  }
  documents_.Close(*uri);
  llvm::json::Object publish;
  publish["uri"] = *uri;
  publish["version"] = overlay->version;
  publish["diagnostics"] = llvm::json::Array();
  SendNotification("textDocument/publishDiagnostics", std::move(publish));
  AnalyzeAndPublish();
}

void LspServer::DidChangeConfiguration(const llvm::json::Object* params) {
  if (workspace_configuration_supported_) {
    RequestWorkspaceConfiguration();
    return;
  }

  const TargetProfileSetting setting =
      TargetProfileSettingFromConfiguration(params);
  if (ApplyTargetProfileSetting(setting)) {
    AnalyzeAndPublish();
  }
}

bool LspServer::ApplyTargetProfileSetting(
    const TargetProfileSetting& setting) {
  if (!setting.present) {
    return false;
  }
  if (!setting.valid) {
    Log("ignored invalid targetProfile setting: " + setting.raw_value);
    return false;
  }
  if (server_options_.target_profile == setting.value) {
    return false;
  }

  server_options_.target_profile = setting.value;
  return true;
}

void LspServer::DidChangeWorkspaceFolders(const llvm::json::Object* params) {
  if (params == nullptr) {
    return;
  }
  const auto* event = params->getObject("event");
  if (event == nullptr) {
    return;
  }

  bool removed_project = false;
  std::vector<std::filesystem::path> added_manifest_roots;
  if (const auto* removed = event->getArray("removed")) {
    for (const auto& folder_value : *removed) {
      const auto* folder = folder_value.getAsObject();
      if (folder == nullptr) {
        continue;
      }
      const auto uri = GetString(*folder, "uri");
      if (!uri.has_value()) {
        continue;
      }
      const auto path = tooling::FileUriToPath(*uri);
      if (!path.has_value()) {
        continue;
      }
      const std::string key = tooling::PathKey(*path);
      const auto manifest_root = ManifestRootForPath(*path);
      workspace_roots_.erase(
          std::remove_if(workspace_roots_.begin(), workspace_roots_.end(),
                         [&](const std::filesystem::path& root) {
                           return tooling::PathKey(root) == key;
                         }),
          workspace_roots_.end());
      const std::string project_key =
          manifest_root.has_value() ? tooling::PathKey(*manifest_root) : key;
      {
        std::lock_guard<std::mutex> lock(state_mutex_);
        removed_project =
            projects_by_root_.erase(project_key) > 0 || removed_project;
      }
      {
        std::lock_guard<std::mutex> lock(analysis_mutex_);
        ++analysis_generations_[project_key];
        pending_analyses_.erase(
            std::remove_if(pending_analyses_.begin(), pending_analyses_.end(),
                           [&](const PendingAnalysis& pending) {
                             return pending.root_key == project_key;
                           }),
            pending_analyses_.end());
      }
    }
  }

  if (const auto* added = event->getArray("added")) {
    for (const auto& folder_value : *added) {
      const auto* folder = folder_value.getAsObject();
      if (folder == nullptr) {
        continue;
      }
      const auto uri = GetString(*folder, "uri");
      if (!uri.has_value()) {
        continue;
      }
      const auto path = tooling::FileUriToPath(*uri);
      if (!path.has_value()) {
        continue;
      }
      const std::filesystem::path root = tooling::NormalizePath(*path);
      const std::string key = tooling::PathKey(root);
      const auto existing =
          std::find_if(workspace_roots_.begin(), workspace_roots_.end(),
                       [&](const std::filesystem::path& item) {
                         return tooling::PathKey(item) == key;
                       });
      if (existing == workspace_roots_.end()) {
        workspace_roots_.push_back(root);
      }
      if (const auto manifest_root = ManifestRootForPath(root)) {
        added_manifest_roots.push_back(*manifest_root);
      }
    }
  }

  if (removed_project) {
    AnalyzeAndPublish();
    RequestClientRefreshes();
    return;
  }

  for (const auto& manifest_root : added_manifest_roots) {
    ScheduleProjectAnalysis(manifest_root);
  }
}

void LspServer::DidChangeProjectFiles() {
  AnalyzeAndPublish();
}

void LspServer::DidCancelRequest(const llvm::json::Object* params) {
  (void)params;
}

void LspServer::DidSetTrace(const llvm::json::Object* params) {
  const auto value = params != nullptr ? GetString(*params, "value")
                                      : std::nullopt;
  if (!value.has_value() || *value == "off") {
    trace_mode_ = TraceMode::Off;
    return;
  }
  if (*value == "messages") {
    trace_mode_ = TraceMode::Messages;
    SendTraceLog("trace enabled");
    return;
  }
  if (*value == "verbose") {
    trace_mode_ = TraceMode::Verbose;
    SendTraceLog("trace enabled", "verbose");
    return;
  }
}
