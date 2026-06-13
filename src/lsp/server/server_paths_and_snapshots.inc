void LspServer::Log(std::string_view message) {
  std::lock_guard<std::mutex> lock(output_mutex_);
  if (log_.is_open()) {
    log_ << message << '\n';
    log_.flush();
  }
}

std::optional<std::filesystem::path> LspServer::PathFromTextDocument(
    const llvm::json::Object* params) const {
  const auto uri = TextDocumentUri(params);
  if (!uri.has_value()) {
    return std::nullopt;
  }
  return tooling::FileUriToPath(*uri);
}

std::string LspServer::TextForPath(const std::filesystem::path& path) const {
  if (const auto overlay = documents_.FindByPath(path)) {
    std::vector<std::uint8_t> bytes(overlay->text_utf8.begin(),
                                    overlay->text_utf8.end());
    core::SourceLoadResult loaded =
        core::LoadSource(path.generic_string(), bytes);
    if (loaded.source.has_value()) {
      return loaded.source->text;
    }
    return overlay->text_utf8;
  }

  std::ifstream file(path, std::ios::binary);
  if (!file.is_open()) {
    return {};
  }
  std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(file)),
                                  std::istreambuf_iterator<char>());
  core::SourceLoadResult loaded = core::LoadSource(path.generic_string(), bytes);
  if (!loaded.source.has_value()) {
    return {};
  }
  return loaded.source->text;
}

std::optional<std::filesystem::path> LspServer::ManifestRootForPath(
    const std::filesystem::path& path) const {
  const std::filesystem::path normalized_path = tooling::NormalizePath(path);
  std::filesystem::path current = normalized_path;
  std::error_code ec;
  if (!std::filesystem::is_directory(current, ec)) {
    current = current.parent_path();
  }

  while (!current.empty()) {
    if (std::filesystem::exists(current / "Ultraviolet.toml", ec) && !ec) {
      return tooling::NormalizePath(current);
    }
    if (current == current.root_path()) {
      break;
    }
    current = current.parent_path();
  }

  for (const auto& workspace_root : workspace_roots_) {
    if (!PathIsWithinRoot(normalized_path, workspace_root)) {
      continue;
    }
    if (std::filesystem::exists(workspace_root / "Ultraviolet.toml", ec) &&
        !ec) {
      return tooling::NormalizePath(workspace_root);
    }
  }
  return std::nullopt;
}

std::vector<tooling::DocumentOverlay> LspServer::OverlaysForRoot(
    const std::filesystem::path& root) const {
  std::vector<tooling::DocumentOverlay> overlays;
  const std::string root_key = tooling::PathKey(root);
  for (const auto& overlay : documents_.Overlays()) {
    const auto overlay_root = ManifestRootForPath(overlay.path);
    if (overlay_root.has_value() &&
        tooling::PathKey(*overlay_root) == root_key) {
      overlays.push_back(overlay);
    }
  }
  return overlays;
}

std::shared_ptr<const LspServer::ProjectSnapshot> LspServer::SnapshotForPath(
    const std::filesystem::path& path) const {
  const auto root = ManifestRootForPath(path);
  if (!root.has_value()) {
    return nullptr;
  }
  const std::string key = tooling::PathKey(*root);
  std::lock_guard<std::mutex> lock(state_mutex_);
  const auto it = projects_by_root_.find(key);
  return it == projects_by_root_.end() ? nullptr : it->second;
}

std::vector<std::shared_ptr<const LspServer::ProjectSnapshot>>
LspServer::ProjectSnapshots() const {
  std::vector<std::shared_ptr<const ProjectSnapshot>> snapshots;
  std::lock_guard<std::mutex> lock(state_mutex_);
  snapshots.reserve(projects_by_root_.size());
  for (const auto& [_, project] : projects_by_root_) {
    snapshots.push_back(project);
  }
  return snapshots;
}
