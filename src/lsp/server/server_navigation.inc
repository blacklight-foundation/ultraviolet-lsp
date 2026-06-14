llvm::json::Value LspServer::HandleDocumentSymbol(
    const llvm::json::Object* params) {
  const auto path = PathFromTextDocument(params);
  if (!path.has_value()) {
    return llvm::json::Array();
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr) {
    return llvm::json::Array();
  }
  const std::string text = TextForPath(*path);
  tooling::LineIndex index(text);
  std::vector<const analysis::LanguageSymbolInfo*> outline_symbols;
  for (const auto* symbol :
       project->snapshot.language_service.SymbolsInFile(*path)) {
    if (!symbol->include_in_outline) {
      continue;
    }
    outline_symbols.push_back(symbol);
  }
  if (hierarchical_document_symbol_support_) {
    return HierarchicalDocumentSymbols(std::move(outline_symbols), index);
  }
  llvm::json::Array symbols;
  for (const auto* symbol : outline_symbols) {
    symbols.emplace_back(SymbolInformationForSymbol(*symbol, text));
  }
  return symbols;
}

llvm::json::Value LspServer::HandleHover(const llvm::json::Object* params) {
  const auto path = PathFromTextDocument(params);
  const auto position = PositionParam(params);
  if (!path.has_value() || !position.has_value()) {
    return nullptr;
  }
  const std::string text = TextForPath(*path);
  tooling::LineIndex index(text);
  const auto offset = ValidatedByteOffsetAt(index, *position);
  if (!offset.has_value()) {
    return nullptr;
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr) {
    return nullptr;
  }
  const auto* symbol =
      project->snapshot.language_service.ResolvedSymbolAt(*path, *offset);
  const analysis::TypeRef hover_type =
      symbol != nullptr && symbol->type
          ? symbol->type
          : analysis::LanguageServiceTypeAt(project->snapshot.expr_types, *path,
                                            *offset);
  if (symbol == nullptr && !hover_type) {
    if (auto module = HandleModulePathHover(params)) {
      return std::move(*module);
    }
    return nullptr;
  }
  const auto* reference =
      project->snapshot.language_service.ReferenceAt(*path, *offset);
  const auto word = WordAt(text, *offset);

  std::string markdown = "```ultraviolet\n";
  if (symbol != nullptr) {
    markdown += analysis::LanguageSymbolKindName(symbol->kind);
    markdown += " ";
    if (!symbol->signature_label.empty()) {
      markdown += symbol->signature_label;
    } else {
      markdown += symbol->qualified_name;
    }
  } else {
    markdown += "type";
  }
  if (hover_type) {
    markdown += ": ";
    markdown += analysis::TypeToString(hover_type);
  }
  markdown += "\n```";
  if (symbol != nullptr && !symbol->documentation.empty()) {
    markdown += "\n";
    markdown += symbol->documentation;
  }

  llvm::json::Object contents;
  contents["kind"] = "markdown";
  contents["value"] = markdown;

  llvm::json::Object result;
  result["contents"] = std::move(contents);
  if (reference != nullptr) {
    result["range"] = RangeJson(index.RangeFor(reference->range));
  } else if (word.has_value()) {
    result["range"] = RangeJson(tooling::LineRange{
        index.PositionAt(word->start),
        index.PositionAt(word->end),
    });
  }
  return result;
}

std::optional<llvm::json::Value> LspServer::HandleModulePathHover(
    const llvm::json::Object* params) {
  const auto path = PathFromTextDocument(params);
  const auto position = PositionParam(params);
  if (!path.has_value() || !position.has_value()) {
    return std::nullopt;
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr || !project->snapshot.project.has_value()) {
    return std::nullopt;
  }

  const std::string text = TextForPath(*path);
  tooling::LineIndex index(text);
  const auto offset = ValidatedByteOffsetAt(index, *position);
  if (!offset.has_value()) {
    return std::nullopt;
  }
  const auto tokenized = TokenizeText(*path, text);
  if (!tokenized.has_value()) {
    return std::nullopt;
  }
  const auto target = ModuleNavigationTargetAt(
      project->snapshot, *path, tokenized->tokens, *offset);
  if (!target.has_value()) {
    return std::nullopt;
  }

  std::string markdown = "```ultraviolet\nmodule ";
  markdown += target->module_path;
  markdown += "\n```\n";
  markdown += tooling::PathToFileUri(target->target);

  llvm::json::Object contents;
  contents["kind"] = "markdown";
  contents["value"] = markdown;

  llvm::json::Object result;
  result["contents"] = std::move(contents);
  result["range"] = RangeJson(index.RangeFor(target->origin_span));
  return llvm::json::Value(std::move(result));
}

llvm::json::Value LspServer::HandleDeclaration(
    const llvm::json::Object* params) {
  if (auto module = HandleModulePathLocation(params,
                                             declaration_link_support_)) {
    return std::move(*module);
  }
  return HandleResolvedSymbolLocation(params, false, declaration_link_support_);
}

llvm::json::Value LspServer::HandleDefinition(
    const llvm::json::Object* params) {
  if (auto module = HandleModulePathLocation(params,
                                             definition_link_support_)) {
    return std::move(*module);
  }
  return HandleResolvedSymbolLocation(params, false, definition_link_support_);
}

llvm::json::Value LspServer::HandleImplementation(
    const llvm::json::Object* params) {
  // Ultraviolet's language service exposes a single canonical declaration site
  // per symbol, so declaration, definition, and implementation deliberately all
  // resolve to that location. If the language service later distinguishes
  // abstract members from their concrete implementors, this handler should be
  // backed by a dedicated implementations query instead.
  return HandleResolvedSymbolLocation(params, false,
                                      implementation_link_support_);
}

std::optional<llvm::json::Value> LspServer::HandleModulePathLocation(
    const llvm::json::Object* params,
    bool location_link_support) {
  const auto path = PathFromTextDocument(params);
  const auto position = PositionParam(params);
  if (!path.has_value() || !position.has_value()) {
    return std::nullopt;
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr || !project->snapshot.project.has_value()) {
    return std::nullopt;
  }

  const std::string text = TextForPath(*path);
  tooling::LineIndex index(text);
  const auto offset = ValidatedByteOffsetAt(index, *position);
  if (!offset.has_value()) {
    return std::nullopt;
  }
  const auto tokenized = TokenizeText(*path, text);
  if (!tokenized.has_value()) {
    return std::nullopt;
  }
  const auto target = ModuleNavigationTargetAt(
      project->snapshot, *path, tokenized->tokens, *offset);
  if (!target.has_value()) {
    return std::nullopt;
  }

  const std::string target_text = TextForPath(target->target);
  if (!location_link_support) {
    return llvm::json::Value(
        ModuleTargetLocation(target->target, target_text));
  }

  llvm::json::Array links;
  links.emplace_back(ModuleTargetLocationLink(
      target->target, target_text, text, target->origin_span));
  return llvm::json::Value(std::move(links));
}

llvm::json::Value LspServer::HandleResolvedSymbolLocation(
    const llvm::json::Object* params,
    bool require_type_symbol,
    bool location_link_support) {
  const auto path = PathFromTextDocument(params);
  const auto position = PositionParam(params);
  if (!path.has_value() || !position.has_value()) {
    return nullptr;
  }
  const std::string text = TextForPath(*path);
  tooling::LineIndex index(text);
  const auto offset = ValidatedByteOffsetAt(index, *position);
  if (!offset.has_value()) {
    return nullptr;
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr) {
    return nullptr;
  }
  const auto* reference =
      project->snapshot.language_service.ReferenceAt(*path, *offset);
  const auto* symbol =
      project->snapshot.language_service.ResolvedSymbolAt(*path, *offset);
  if (symbol == nullptr ||
      (require_type_symbol && !IsTypeSymbolKind(symbol->kind))) {
    return nullptr;
  }
  return NavigationLocationForSymbol(
      *symbol,
      TextForPath(symbol->range.file),
      text,
      OriginSpanForPosition(*path, text, *offset, reference),
      location_link_support);
}

