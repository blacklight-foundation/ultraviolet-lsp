llvm::json::Value LspServer::HandleMoniker(
    const llvm::json::Object* params) {
  const auto path = PathFromTextDocument(params);
  const auto position = PositionParam(params);
  if (!path.has_value() || !position.has_value()) {
    return llvm::json::Array();
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr) {
    return llvm::json::Array();
  }

  const std::string text = TextForPath(*path);
  tooling::LineIndex index(text);
  const auto offset = ValidatedByteOffsetAt(index, *position);
  if (!offset.has_value()) {
    return llvm::json::Array();
  }
  const auto* symbol =
      project->snapshot.language_service.ResolvedSymbolAt(*path, *offset);
  if (symbol == nullptr || (symbol->id.empty() && symbol->qualified_name.empty())) {
    return llvm::json::Array();
  }

  llvm::json::Array result;
  result.emplace_back(MonikerForSymbol(*symbol));
  return result;
}

llvm::json::Value LspServer::HandleDocumentLink(
    const llvm::json::Object* params) {
  const auto path = PathFromTextDocument(params);
  if (!path.has_value()) {
    return llvm::json::Array();
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr || !project->snapshot.project.has_value()) {
    return llvm::json::Array();
  }

  const std::string text = TextForPath(*path);
  tooling::LineIndex index(text);
  const auto tokenized = TokenizeText(*path, text);
  const ModuleLookup lookup = BuildModuleLookup(*project->snapshot.project);
  llvm::json::Array links;
  for (const auto& module : project->snapshot.modules) {
    for (const auto& item : module.items) {
      const auto item_path = ModulePathForLinkItem(item);
      if (!item_path.has_value()) {
        continue;
      }
      const core::Span* span = std::visit(
          [](const auto& node) -> const core::Span* {
            if constexpr (requires { node.span; }) {
              return &node.span;
            }
            return nullptr;
          },
          item);
      if (span == nullptr ||
          tooling::PathKey(span->file) != tooling::PathKey(*path)) {
        continue;
      }
      const auto resolved = source::ResolveImportModulePath(
          module.path, lookup.names, *item_path);
      if (!resolved.has_value()) {
        continue;
      }
      const auto target = DocumentLinkTargetForModule(lookup, *resolved);
      if (!target.has_value()) {
        continue;
      }
      const core::Span link_span =
          tokenized.has_value()
              ? ModulePathSpanForDocumentLink(
                    tokenized->tokens, *span, *item_path).value_or(*span)
              : *span;
      links.emplace_back(DocumentLinkForSpan(
          link_span, index, *target, core::StringOfPath(*resolved)));
    }
  }
  return links;
}

llvm::json::Value LspServer::HandleDocumentLinkResolve(
    const llvm::json::Object* params) {
  if (params == nullptr) {
    return nullptr;
  }

  llvm::json::Object link(*params);
  const auto* data = link.getObject("data");
  const auto origin_uri =
      data != nullptr ? GetString(*data, "originUri") : std::nullopt;
  const auto target_uri =
      data != nullptr ? GetString(*data, "targetUri") : std::nullopt;
  const auto module_path =
      data != nullptr ? GetString(*data, "modulePath") : std::nullopt;

  const auto origin_path =
      origin_uri.has_value() ? tooling::FileUriToPath(*origin_uri)
                             : std::nullopt;
  const auto target_path =
      target_uri.has_value() ? tooling::FileUriToPath(*target_uri)
                             : std::nullopt;
  const auto range = RangeFromJson(link.getObject("range"));
  if (!origin_path.has_value() || !target_path.has_value() ||
      !range.has_value() || !module_path.has_value()) {
    return llvm::json::Value(std::move(link));
  }

  const auto project = SnapshotForPath(*origin_path);
  if (project == nullptr || !project->snapshot.project.has_value()) {
    return llvm::json::Value(std::move(link));
  }
  const std::string origin_text = TextForPath(*origin_path);
  tooling::LineIndex origin_index(origin_text);
  if (!ValidatedByteOffsetsForRange(origin_index, *range).has_value()) {
    return llvm::json::Value(std::move(link));
  }

  const ast::ModulePath resolved_module = SplitModulePathString(*module_path);
  const auto expected_target = DocumentLinkTargetForModule(
      BuildModuleLookup(*project->snapshot.project), resolved_module);
  if (!expected_target.has_value() ||
      tooling::PathKey(*expected_target) != tooling::PathKey(*target_path)) {
    return llvm::json::Value(std::move(link));
  }

  if (link.get("target") == nullptr) {
    link["target"] = *target_uri;
  }
  if (link.get("tooltip") == nullptr) {
    link["tooltip"] = DocumentLinkTooltip(*module_path);
  }

  return llvm::json::Value(std::move(link));
}

llvm::json::Value LspServer::HandleWorkspaceSymbol(
    const llvm::json::Object* params) {
  const std::string query =
      params != nullptr ? GetString(*params, "query").value_or("") : "";
  llvm::json::Array results;
  for (const auto& project : ProjectSnapshots()) {
    for (const auto& symbol : project->snapshot.language_service.Symbols()) {
      if (!symbol.include_in_workspace) {
        continue;
      }
      if (!NameMatchesQuery(symbol.name, query) &&
          !NameMatchesQuery(symbol.qualified_name, query)) {
        continue;
      }
      results.emplace_back(
          WorkspaceSymbolForSymbol(symbol,
                                   TextForPath(symbol.selection_range.file)));
    }
  }
  return results;
}

llvm::json::Value LspServer::HandleWorkspaceSymbolResolve(
    const llvm::json::Object* params) {
  if (params == nullptr) {
    return nullptr;
  }
  const auto* data = params->getObject("data");
  const auto symbol_id =
      data != nullptr ? GetString(*data, "symbolId") : std::nullopt;
  if (!symbol_id.has_value()) {
    return llvm::json::Object(*params);
  }

  const auto path = WorkspaceSymbolPath(params);
  const auto project = path.has_value() ? SnapshotForPath(*path) : nullptr;
  if (project == nullptr) {
    return llvm::json::Object(*params);
  }

  const auto* symbol =
      project->snapshot.language_service.SymbolById(*symbol_id);
  if (symbol != nullptr && symbol->include_in_workspace &&
      tooling::PathKey(symbol->selection_range.file) == tooling::PathKey(*path)) {
    return WorkspaceSymbolForSymbol(
        *symbol, TextForPath(symbol->selection_range.file));
  }
  return llvm::json::Object(*params);
}

llvm::json::Value LspServer::HandleDocumentHighlight(
    const llvm::json::Object* params) {
  const auto path = PathFromTextDocument(params);
  const auto position = PositionParam(params);
  if (!path.has_value() || !position.has_value()) {
    return llvm::json::Array();
  }
  const std::string text = TextForPath(*path);
  tooling::LineIndex index(text);
  const auto offset = ValidatedByteOffsetAt(index, *position);
  if (!offset.has_value()) {
    return llvm::json::Array();
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr) {
    return llvm::json::Array();
  }
  const auto* reference =
      project->snapshot.language_service.ReferenceAt(*path, *offset);
  const auto* symbol =
      project->snapshot.language_service.ResolvedSymbolAt(*path, *offset);
  if (symbol == nullptr) {
    return llvm::json::Array();
  }
  // DocumentHighlightKind: Text=1, Read=2, Write=3. The declaration site is the
  // write; every other occurrence is a read.
  constexpr std::int64_t kHighlightRead = 2;
  constexpr std::int64_t kHighlightWrite = 3;
  llvm::json::Array highlights;
  for (const auto* ref :
       project->snapshot.language_service.ReferencesForSymbol(symbol->id, true)) {
    if (tooling::PathKey(ref->range.file) != tooling::PathKey(*path)) {
      continue;
    }
    llvm::json::Object highlight;
    highlight["range"] = RangeJson(index.RangeFor(ref->range));
    highlight["kind"] =
        ref->is_declaration ? kHighlightWrite : kHighlightRead;
    highlights.emplace_back(std::move(highlight));
  }
  if (highlights.empty() && reference != nullptr) {
    llvm::json::Object highlight;
    highlight["range"] = RangeJson(index.RangeFor(reference->range));
    highlight["kind"] =
        reference->is_declaration ? kHighlightWrite : kHighlightRead;
    highlights.emplace_back(std::move(highlight));
  }
  return highlights;
}

llvm::json::Value LspServer::HandleLinkedEditingRange(
    const llvm::json::Object* params) {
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
  if (symbol == nullptr || !symbol->is_local) {
    return nullptr;
  }

  llvm::json::Array ranges;
  for (const auto* ref :
       project->snapshot.language_service.ReferencesForSymbol(symbol->id, true)) {
    if (tooling::PathKey(ref->range.file) != tooling::PathKey(*path)) {
      continue;
    }
    const auto linked_span =
        RenameSpanForReference(*path, text, *symbol, *ref);
    if (!linked_span.has_value()) {
      continue;
    }
    ranges.emplace_back(RangeJson(index.RangeFor(*linked_span)));
  }
  if (ranges.size() < 2) {
    return nullptr;
  }

  llvm::json::Object result;
  result["ranges"] = std::move(ranges);
  return result;
}

llvm::json::Value LspServer::HandleReferences(
    const llvm::json::Object* params) {
  const auto path = PathFromTextDocument(params);
  const auto position = PositionParam(params);
  if (!path.has_value() || !position.has_value()) {
    return llvm::json::Array();
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr) {
    return llvm::json::Array();
  }
  const std::string text = TextForPath(*path);
  tooling::LineIndex local_index(text);
  const auto offset = ValidatedByteOffsetAt(local_index, *position);
  if (!offset.has_value()) {
    return llvm::json::Array();
  }
  const auto* symbol =
      project->snapshot.language_service.ResolvedSymbolAt(*path, *offset);
  if (symbol == nullptr) {
    return llvm::json::Array();
  }

  bool include_declaration = true;
  if (params != nullptr) {
    const auto* context = params->getObject("context");
    if (context != nullptr) {
      if (const auto value = context->getBoolean("includeDeclaration")) {
        include_declaration = *value;
      }
    }
  }

  return ReferenceLocationsForSymbol(*symbol, include_declaration);
}
