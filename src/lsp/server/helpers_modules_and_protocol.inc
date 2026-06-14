struct ModuleLookup {
  source::ModuleNames names;
  std::unordered_map<std::string, std::filesystem::path> dirs_by_name;
};

struct ModuleNavigationTarget {
  std::filesystem::path target;
  core::Span origin_span;
  std::string module_path;
};

struct ModuleCompletionContext {
  std::string directive;
  ast::ModulePath current_module;
  ast::ModulePath completed_path;
  std::string query;
  tooling::LineRange edit_range;
};

ModuleLookup BuildModuleLookup(const project::Project& project) {
  ModuleLookup lookup;
  for (const auto& module : project.modules) {
    lookup.names.insert(module.path);
    lookup.dirs_by_name.emplace(module.path, module.dir);
  }
  return lookup;
}

std::optional<ast::ModulePath> ModulePathForUsing(
    const ast::UsingDecl& decl) {
  return std::visit(
      [](const auto& clause) -> std::optional<ast::ModulePath> {
        return clause.module_path;
      },
      decl.clause);
}

std::optional<ast::ModulePath> ModulePathForLinkItem(
    const ast::ASTItem& item) {
  if (const auto* using_decl = std::get_if<ast::UsingDecl>(&item)) {
    return ModulePathForUsing(*using_decl);
  }
  if (const auto* import_decl = std::get_if<ast::ImportDecl>(&item)) {
    return import_decl->path;
  }
  return std::nullopt;
}

const core::Span* SpanForItem(const ast::ASTItem& item) {
  return std::visit(
      [](const auto& node) -> const core::Span* {
        if constexpr (requires { node.span; }) {
          return &node.span;
        }
        return nullptr;
      },
      item);
}

std::optional<std::filesystem::path> FirstSourceFileInModule(
    const std::filesystem::path& module_dir) {
  project::CompilationUnitResult unit = project::CompilationUnit(module_dir);
  if (unit.files.empty()) {
    return std::nullopt;
  }
  std::sort(unit.files.begin(), unit.files.end());
  return tooling::NormalizePath(unit.files.front());
}

std::optional<std::filesystem::path> DocumentLinkTargetForModule(
    const ModuleLookup& lookup,
    const ast::ModulePath& module_path) {
  const auto it = lookup.dirs_by_name.find(core::StringOfPath(module_path));
  if (it == lookup.dirs_by_name.end()) {
    return std::nullopt;
  }
  return FirstSourceFileInModule(it->second);
}

llvm::json::Object DocumentLinkForSpan(const core::Span& span,
                                       const tooling::LineIndex& index,
                                       const std::filesystem::path& target,
                                       const std::string& module_path) {
  llvm::json::Object data;
  data["originUri"] = tooling::PathToFileUri(span.file);
  data["targetUri"] = tooling::PathToFileUri(target);
  data["modulePath"] = module_path;

  llvm::json::Object link;
  link["range"] = RangeJson(index.RangeFor(span));
  link["target"] = tooling::PathToFileUri(target);
  link["data"] = std::move(data);
  return link;
}

std::string DocumentLinkTooltip(std::string_view module_path) {
  return std::string("Open Ultraviolet module ") + std::string(module_path);
}

llvm::json::Object ModuleTargetLocation(
    const std::filesystem::path& target,
    const std::string& target_text) {
  tooling::LineIndex index(target_text);
  llvm::json::Object location;
  location["uri"] = tooling::PathToFileUri(target);
  location["range"] = RangeJson(tooling::LineRange{
      tooling::LinePosition{0, 0},
      index.PositionAt(target_text.size()),
  });
  return location;
}

llvm::json::Object ModuleTargetLocationLink(
    const std::filesystem::path& target,
    const std::string& target_text,
    const std::string& origin_text,
    const core::Span& origin_span) {
  tooling::LineIndex target_index(target_text);
  tooling::LineIndex origin_index(origin_text);
  const tooling::LinePosition start{0, 0};
  llvm::json::Object link;
  link["targetUri"] = tooling::PathToFileUri(target);
  link["targetRange"] = RangeJson(tooling::LineRange{
      start,
      target_index.PositionAt(target_text.size()),
  });
  link["targetSelectionRange"] = RangeJson(tooling::LineRange{start, start});
  link["originSelectionRange"] =
      RangeJson(origin_index.RangeFor(origin_span));
  return link;
}

bool ContainsText(std::string_view haystack, std::string_view needle) {
  return haystack.find(needle) != std::string_view::npos;
}

bool PathIsWithinRoot(const std::filesystem::path& path,
                      const std::filesystem::path& root) {
  const std::string path_key = tooling::PathKey(path);
  std::string root_key = tooling::PathKey(root);
  if (path_key == root_key) {
    return true;
  }
  if (!root_key.empty() && root_key.back() != '/') {
    root_key.push_back('/');
  }
  return path_key.rfind(root_key, 0) == 0;
}

std::string LowerAscii(std::string_view text) {
  std::string out(text);
  for (char& ch : out) {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  return out;
}

bool NameMatchesQuery(std::string_view name, std::string_view query) {
  if (query.empty()) {
    return true;
  }
  return ContainsText(LowerAscii(name), LowerAscii(query));
}

std::string CompletionSortText(char bucket,
                               std::size_t ordinal,
                               std::string_view label) {
  std::string out;
  out.push_back(bucket);
  out.push_back(':');

  std::string index = std::to_string(ordinal);
  if (index.size() < 8) {
    out.append(8 - index.size(), '0');
  }
  out += index;
  out.push_back(':');
  out += LowerAscii(label);
  return out;
}

bool CodeActionKindIncludesQuickfix(std::string_view kind) {
  return kind.empty() || kind == "quickfix";
}

bool CodeActionContextAllowsQuickfix(const llvm::json::Object* context) {
  const auto* only = context != nullptr ? context->getArray("only") : nullptr;
  if (only == nullptr || only->empty()) {
    return true;
  }
  for (const auto& value : *only) {
    if (const auto kind = value.getAsString()) {
      if (CodeActionKindIncludesQuickfix(*kind)) {
        return true;
      }
    }
  }
  return false;
}

llvm::json::Object DiagnosticAtStart(std::string message) {
  llvm::json::Object diagnostic;
  diagnostic["range"] = RangeJson(tooling::LineRange{});
  diagnostic["severity"] = static_cast<std::int64_t>(1);
  diagnostic["source"] = "ultraviolet";
  diagnostic["message"] = std::move(message);
  return diagnostic;
}

std::string HexDigest(std::uint64_t value) {
  constexpr char kDigits[] = "0123456789abcdef";
  std::string out(16, '0');
  for (int index = 15; index >= 0; --index) {
    out[static_cast<std::size_t>(index)] = kDigits[value & 0xF];
    value >>= 4;
  }
  return out;
}

std::string ResultIdForPathAndJsonArray(std::string_view kind,
                                        const std::filesystem::path& path,
                                        const llvm::json::Array& values) {
  std::uint64_t hash = 1469598103934665603ull;
  const auto mix = [&](std::string_view text) {
    for (const unsigned char ch : text) {
      hash ^= ch;
      hash *= 1099511628211ull;
    }
  };
  mix(kind);
  mix("\n");
  mix(tooling::PathKey(path));
  mix("\n");
  // Hash each element individually into a reused buffer instead of deep-copying
  // and serializing the whole array. A record separator keeps element
  // boundaries unambiguous so e.g. [1, 23] and [12, 3] hash differently.
  std::string buffer;
  for (const auto& value : values) {
    buffer.clear();
    llvm::raw_string_ostream stream(buffer);
    stream << value;
    stream.flush();
    mix(buffer);
    mix("\x1e");
  }
  return HexDigest(hash);
}

std::string DiagnosticResultIdForPath(const std::filesystem::path& path,
                                      const llvm::json::Array& diagnostics) {
  return ResultIdForPathAndJsonArray("diagnostics", path, diagnostics);
}

std::string SemanticTokensResultIdForPath(const std::filesystem::path& path,
                                          const llvm::json::Array& data) {
  return ResultIdForPathAndJsonArray("semantic-tokens", path, data);
}

llvm::json::Object FullDiagnosticReport(llvm::json::Array diagnostics,
                                        std::string result_id) {
  llvm::json::Object report;
  report["kind"] = "full";
  report["resultId"] = std::move(result_id);
  report["items"] = std::move(diagnostics);
  return report;
}

llvm::json::Object FullDiagnosticReport(llvm::json::Array diagnostics) {
  llvm::json::Object report;
  report["kind"] = "full";
  report["items"] = std::move(diagnostics);
  return report;
}

llvm::json::Object UnchangedDiagnosticReport(std::string result_id) {
  llvm::json::Object report;
  report["kind"] = "unchanged";
  report["resultId"] = std::move(result_id);
  return report;
}

std::optional<std::string> PreviousDiagnosticResultId(
    const llvm::json::Object* params) {
  if (params == nullptr) {
    return std::nullopt;
  }
  return GetString(*params, "previousResultId");
}

std::unordered_map<std::string, std::string> PreviousWorkspaceResultIds(
    const llvm::json::Object* params) {
  std::unordered_map<std::string, std::string> ids;
  const auto* previous_result_ids =
      params != nullptr ? params->getArray("previousResultIds") : nullptr;
  if (previous_result_ids == nullptr) {
    return ids;
  }
  for (const auto& value : *previous_result_ids) {
    const auto* item = value.getAsObject();
    if (item == nullptr) {
      continue;
    }
    const auto uri = GetString(*item, "uri");
    const auto result_id = GetString(*item, "value");
    if (uri.has_value() && result_id.has_value()) {
      ids.emplace(*uri, *result_id);
    }
  }
  return ids;
}

std::vector<std::int64_t> SemanticTokenDataValues(const llvm::json::Array& data) {
  std::vector<std::int64_t> values;
  values.reserve(data.size());
  for (const auto& value : data) {
    values.push_back(value.getAsInteger().value_or(0));
  }
  return values;
}

// Produces a minimal SemanticTokensDelta edit list by trimming the common
// prefix and suffix between the previous and current token arrays, so an edit
// that only touches part of a file does not retransmit the whole token set.
llvm::json::Array SemanticTokenEdits(const std::vector<std::int64_t>& previous,
                                     const std::vector<std::int64_t>& current) {
  std::size_t prefix = 0;
  const std::size_t shared = std::min(previous.size(), current.size());
  while (prefix < shared && previous[prefix] == current[prefix]) {
    ++prefix;
  }
  std::size_t suffix = 0;
  const std::size_t remaining = shared - prefix;
  while (suffix < remaining &&
         previous[previous.size() - 1 - suffix] ==
             current[current.size() - 1 - suffix]) {
    ++suffix;
  }

  llvm::json::Array edits;
  const std::size_t delete_count = previous.size() - prefix - suffix;
  const std::size_t insert_end = current.size() - suffix;
  if (delete_count == 0 && prefix == insert_end) {
    return edits;
  }
  llvm::json::Array inserted;
  for (std::size_t i = prefix; i < insert_end; ++i) {
    inserted.emplace_back(static_cast<std::int64_t>(current[i]));
  }
  llvm::json::Object edit;
  edit["start"] = static_cast<std::int64_t>(prefix);
  edit["deleteCount"] = static_cast<std::int64_t>(delete_count);
  edit["data"] = std::move(inserted);
  edits.emplace_back(std::move(edit));
  return edits;
}

llvm::json::Object FileOperationFilter(std::string glob) {
  llvm::json::Object pattern;
  pattern["glob"] = std::move(glob);
  pattern["matches"] = "file";

  llvm::json::Object filter;
  filter["scheme"] = "file";
  filter["pattern"] = std::move(pattern);
  return filter;
}

llvm::json::Object FileOperationRegistrationOptions() {
  llvm::json::Array filters;
  filters.emplace_back(FileOperationFilter("**/*.uv"));
  filters.emplace_back(FileOperationFilter("**/Ultraviolet.toml"));

  llvm::json::Object options;
  options["filters"] = std::move(filters);
  return options;
}

llvm::json::Object FileSystemWatcher(std::string glob) {
  llvm::json::Object watcher;
  watcher["globPattern"] = std::move(glob);
  watcher["kind"] = static_cast<std::int64_t>(7);
  return watcher;
}

llvm::json::Object WatchedFileRegistrationOptions() {
  llvm::json::Array watchers;
  watchers.emplace_back(FileSystemWatcher("**/*.uv"));
  watchers.emplace_back(FileSystemWatcher("**/Ultraviolet.toml"));

  llvm::json::Object options;
  options["watchers"] = std::move(watchers);
  return options;
}

