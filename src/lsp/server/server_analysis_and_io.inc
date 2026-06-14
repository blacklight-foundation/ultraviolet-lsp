void LspServer::AnalyzeAndPublish() {
  std::set<std::string> roots;
  for (const auto& workspace_root : workspace_roots_) {
    if (const auto root = ManifestRootForPath(workspace_root)) {
      roots.insert(tooling::PathKey(*root));
    }
  }
  for (const auto& overlay : documents_.Overlays()) {
    if (const auto root = ManifestRootForPath(overlay.path)) {
      roots.insert(tooling::PathKey(*root));
    }
  }

  std::unordered_set<std::string> removed_root_keys;
  {
    std::lock_guard<std::mutex> lock(state_mutex_);
    for (auto it = projects_by_root_.begin(); it != projects_by_root_.end();) {
      if (roots.find(it->first) == roots.end()) {
        removed_root_keys.insert(it->first);
        it = projects_by_root_.erase(it);
      } else {
        ++it;
      }
    }
  }
  if (!removed_root_keys.empty()) {
    {
      std::lock_guard<std::mutex> lock(analysis_mutex_);
      for (const auto& root_key : removed_root_keys) {
        ++analysis_generations_[root_key];
      }
      pending_analyses_.erase(
          std::remove_if(pending_analyses_.begin(), pending_analyses_.end(),
                         [&](const PendingAnalysis& pending) {
                           return removed_root_keys.contains(pending.root_key);
                         }),
          pending_analyses_.end());
    }
    RequestClientRefreshes();
  }

  for (const auto& root_key : roots) {
    bool scheduled = false;
    for (const auto& workspace_root : workspace_roots_) {
      const auto root = ManifestRootForPath(workspace_root);
      if (root.has_value() && tooling::PathKey(*root) == root_key) {
        ScheduleProjectAnalysis(*root);
        scheduled = true;
        break;
      }
    }
    if (scheduled) {
      continue;
    }
    for (const auto& overlay : documents_.Overlays()) {
      const auto root = ManifestRootForPath(overlay.path);
      if (root.has_value() && tooling::PathKey(*root) == root_key) {
        ScheduleProjectAnalysis(*root);
        break;
      }
    }
  }
  PublishDiagnosticsForOpenDocuments();
}

void LspServer::ScheduleProjectAnalysis(
    const std::filesystem::path& project_root) {
  tooling::ToolingAnalysisOptions options;
  options.project_root = tooling::NormalizePath(project_root);
  options.target_profile = server_options_.target_profile;
  // Supply a host-default fallback so analysis never aborts at the "no target
  // profile" check (which would leave the language service index empty and every
  // index-backed feature dead). The analyzer still prefers an explicit setting
  // and then the manifest's own profile over this fallback.
  options.fallback_target_profile = HostDefaultTargetProfile();
  const auto overlays = OverlaysForRoot(options.project_root);
  const std::string root_key = tooling::PathKey(options.project_root);

  {
    std::lock_guard<std::mutex> lock(analysis_mutex_);
    const std::uint64_t generation = ++analysis_generations_[root_key];
    pending_analyses_.erase(
        std::remove_if(pending_analyses_.begin(), pending_analyses_.end(),
                       [&](const PendingAnalysis& pending) {
                         return pending.root_key == root_key;
                       }),
        pending_analyses_.end());
    pending_analyses_.push_back(PendingAnalysis{
        root_key,
        generation,
        std::move(options),
        overlays,
    });
  }
  analysis_cv_.notify_one();
}

void LspServer::ScheduleProjectAnalysisForPath(
    const std::filesystem::path& path) {
  const auto root = ManifestRootForPath(path);
  if (!root.has_value()) {
    Log("no Ultraviolet.toml for " + tooling::NormalizePath(path).generic_string());
    return;
  }
  ScheduleProjectAnalysis(*root);
}

void LspServer::AnalyzePathOrPublishNoManifest(
    const std::string& uri,
    const std::filesystem::path& path) {
  const auto root = ManifestRootForPath(path);
  if (!root.has_value()) {
    PublishNoManifestDiagnostic(uri, path);
    return;
  }
  ScheduleProjectAnalysis(*root);
}

void LspServer::AnalysisWorkerLoop() {
  while (true) {
    PendingAnalysis pending;
    {
      std::unique_lock<std::mutex> lock(analysis_mutex_);
      analysis_cv_.wait(lock, [this]() {
        return analysis_worker_stop_ || !pending_analyses_.empty();
      });
      if (analysis_worker_stop_ && pending_analyses_.empty()) {
        return;
      }
      pending = std::move(pending_analyses_.front());
      pending_analyses_.pop_front();
      const auto current = analysis_generations_.find(pending.root_key);
      if (current != analysis_generations_.end() &&
          pending.generation < current->second) {
        continue;
      }

      // Debounce: wait briefly for a newer revision of the same root so a burst
      // of edits coalesces into a single analysis. If a newer generation lands
      // during the window, drop this (now stale) revision and let the newer one
      // run.
      analysis_cv_.wait_for(
          lock, std::chrono::milliseconds(kAnalysisDebounceMilliseconds),
          [this, &pending]() {
            if (analysis_worker_stop_) {
              return true;
            }
            const auto latest = analysis_generations_.find(pending.root_key);
            return latest != analysis_generations_.end() &&
                   latest->second > pending.generation;
          });
      if (analysis_worker_stop_) {
        return;
      }
      const auto latest = analysis_generations_.find(pending.root_key);
      if (latest != analysis_generations_.end() &&
          pending.generation < latest->second) {
        continue;
      }
    }

    auto project = std::make_shared<ProjectSnapshot>();
    project->options = pending.options;
    project->snapshot =
        tooling::AnalyzeWorkspace(pending.options, pending.overlays);

    bool install = false;
    {
      std::lock_guard<std::mutex> lock(analysis_mutex_);
      const auto current = analysis_generations_.find(pending.root_key);
      install = current != analysis_generations_.end() &&
                pending.generation == current->second;
    }
    if (!install) {
      continue;
    }

    bool replaced_existing_snapshot = false;
    {
      std::lock_guard<std::mutex> lock(state_mutex_);
      replaced_existing_snapshot =
          projects_by_root_.find(pending.root_key) != projects_by_root_.end();
      projects_by_root_[pending.root_key] = project;
    }
    Log("analyzed " + pending.options.project_root.generic_string());
    PublishDiagnosticsForOverlays(pending.overlays, project->snapshot);
    if (replaced_existing_snapshot) {
      RequestClientRefreshes();
    }
  }
}

void LspServer::StopAnalysisWorker() {
  {
    std::lock_guard<std::mutex> lock(analysis_mutex_);
    analysis_worker_stop_ = true;
    pending_analyses_.clear();
  }
  analysis_cv_.notify_all();
  if (analysis_worker_.joinable()) {
    analysis_worker_.join();
  }
}

void LspServer::PublishDiagnosticsForOverlays(
    const std::vector<tooling::DocumentOverlay>& overlays,
    const tooling::AnalysisSnapshot& snapshot) {
  tooling::DocumentStore overlay_documents;
  for (const auto& overlay : overlays) {
    overlay_documents.Open(overlay.uri, overlay.path, overlay.version,
                           overlay.text_utf8);
  }
  for (const auto& overlay : overlays) {
    llvm::json::Object params;
    params["uri"] = overlay.uri;
    params["version"] = overlay.version;
    params["diagnostics"] =
        DiagnosticsForPath(snapshot, overlay_documents, overlay.path);
    SendNotification("textDocument/publishDiagnostics", std::move(params));
  }
}

void LspServer::PublishDiagnosticsForOpenDocuments() {
  for (const auto& overlay : documents_.Overlays()) {
    PublishDiagnosticsForUri(overlay.uri);
  }
}

void LspServer::PublishDiagnosticsForUri(const std::string& uri) {
  const auto path = tooling::FileUriToPath(uri);
  if (!path.has_value()) {
    return;
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr) {
    if (ManifestRootForPath(*path).has_value()) {
      llvm::json::Object params;
      params["uri"] = uri;
      AttachPublishDiagnosticVersion(params, uri);
      params["diagnostics"] = llvm::json::Array();
      SendNotification("textDocument/publishDiagnostics", std::move(params));
    } else {
      PublishNoManifestDiagnostic(uri, *path);
    }
    return;
  }
  llvm::json::Object params;
  params["uri"] = uri;
  AttachPublishDiagnosticVersion(params, uri);
  params["diagnostics"] =
      DiagnosticsForPath(project->snapshot, documents_, *path);
  SendNotification("textDocument/publishDiagnostics", std::move(params));
}

void LspServer::PublishNoManifestDiagnostic(
    const std::string& uri,
    const std::filesystem::path& path) {
  llvm::json::Object params;
  params["uri"] = uri;
  AttachPublishDiagnosticVersion(params, uri);
  llvm::json::Array diagnostics;
  diagnostics.emplace_back(DiagnosticAtStart(
      "No Ultraviolet.toml manifest found for " +
      tooling::NormalizePath(path).generic_string()));
  params["diagnostics"] = std::move(diagnostics);
  SendNotification("textDocument/publishDiagnostics", std::move(params));
}

void LspServer::AttachPublishDiagnosticVersion(
    llvm::json::Object& params,
    const std::string& uri) const {
  if (const auto overlay = documents_.FindByUri(uri)) {
    params["version"] = overlay->version;
  }
}

llvm::json::Object LspServer::DiagnosticReportForPath(
    const std::filesystem::path& path,
    std::optional<std::string> previous_result_id) const {
  return DiagnosticReportForPath(path, std::move(previous_result_id), nullptr);
}

llvm::json::Object LspServer::DiagnosticReportForPath(
    const std::filesystem::path& path,
    std::optional<std::string> previous_result_id,
    DiagnosticTextCache* text_cache) const {
  llvm::json::Array diagnostics;
  const auto project = SnapshotForPath(path);
  if (project != nullptr) {
    diagnostics = text_cache != nullptr
                      ? DiagnosticsForPath(project->snapshot, documents_, path,
                                           *text_cache)
                      : DiagnosticsForPath(project->snapshot, documents_, path);
  } else if (!ManifestRootForPath(path).has_value()) {
    diagnostics.emplace_back(DiagnosticAtStart(
        "No Ultraviolet.toml manifest found for " +
        tooling::NormalizePath(path).generic_string()));
  }
  const std::string result_id = DiagnosticResultIdForPath(path, diagnostics);
  if (previous_result_id.has_value() && *previous_result_id == result_id) {
    return UnchangedDiagnosticReport(result_id);
  }
  return FullDiagnosticReport(std::move(diagnostics), result_id);
}

llvm::json::Object LspServer::WorkspaceDiagnosticReportForPath(
    const std::filesystem::path& path,
    const std::unordered_map<std::string, std::string>& previous_result_ids)
    const {
  return WorkspaceDiagnosticReportForPath(path, previous_result_ids, nullptr);
}

llvm::json::Object LspServer::WorkspaceDiagnosticReportForPath(
    const std::filesystem::path& path,
    const std::unordered_map<std::string, std::string>& previous_result_ids,
    DiagnosticTextCache* text_cache) const {
  const std::string uri = tooling::PathToFileUri(path);
  const auto it = previous_result_ids.find(uri);
  llvm::json::Object report = DiagnosticReportForPath(
      path, it != previous_result_ids.end()
                ? std::optional<std::string>(it->second)
                : std::nullopt,
      text_cache);
  report["uri"] = uri;
  if (const auto overlay = documents_.FindByPath(path)) {
    report["version"] = overlay->version;
  }
  return report;
}

llvm::json::Array LspServer::ReferenceLocationsForSymbol(
    const analysis::LanguageSymbolInfo& symbol,
    bool include_declaration) const {
  llvm::json::Array locations;
  const auto project = SnapshotForPath(symbol.selection_range.file);
  if (project == nullptr) {
    return locations;
  }
  std::unordered_map<std::string, tooling::LineIndex> index_by_file;
  for (const auto* ref :
       project->snapshot.language_service.ReferencesForSymbol(
           symbol.id, include_declaration)) {
    const std::filesystem::path file(ref->range.file);
    const std::string key = tooling::PathKey(file);
    auto it = index_by_file.find(key);
    if (it == index_by_file.end()) {
      it = index_by_file.emplace(key, tooling::LineIndex(TextForPath(file)))
               .first;
    }
    llvm::json::Object location;
    location["uri"] = tooling::PathToFileUri(file);
    location["range"] = RangeJson(it->second.RangeFor(ref->range));
    locations.emplace_back(std::move(location));
  }
  return locations;
}

