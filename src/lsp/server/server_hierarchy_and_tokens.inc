llvm::json::Value LspServer::HandlePrepareCallHierarchy(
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
  if (symbol == nullptr || !IsCallableSymbolKind(symbol->kind)) {
    return llvm::json::Array();
  }

  llvm::json::Array result;
  result.emplace_back(
      HierarchyItemForSymbol(*symbol, TextForPath(symbol->range.file)));
  return result;
}

llvm::json::Value LspServer::HandleCallHierarchyIncomingCalls(
    const llvm::json::Object* params) {
  const auto symbol_id = HierarchyItemSymbolId(params);
  const auto path = HierarchyItemPath(params);
  if (!symbol_id.has_value() || !path.has_value()) {
    return llvm::json::Array();
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr) {
    return llvm::json::Array();
  }
  const auto* target =
      project->snapshot.language_service.SymbolById(*symbol_id);
  if (target == nullptr || !HierarchyItemPathMatchesSymbol(*target, *path) ||
      !IsCallableSymbolKind(target->kind)) {
    return llvm::json::Array();
  }

  std::map<std::string, CallHierarchyCallGroup> calls_by_caller;
  std::unordered_map<std::string, tooling::LineIndex> index_by_file;
  for (const auto* reference :
       project->snapshot.language_service.ReferencesForSymbol(target->id,
                                                              false)) {
    if (reference == nullptr) {
      continue;
    }
    const auto* caller =
        EnclosingCallableSymbol(project->snapshot, reference->range);
    if (caller == nullptr) {
      continue;
    }

    const std::filesystem::path file(reference->range.file);
    const std::string file_key = tooling::PathKey(file);
    auto index_it = index_by_file.find(file_key);
    if (index_it == index_by_file.end()) {
      index_it =
          index_by_file.emplace(file_key, tooling::LineIndex(TextForPath(file)))
              .first;
    }
    CallHierarchyCallGroup& group = calls_by_caller[caller->id];
    group.symbol = caller;
    group.ranges.emplace_back(RangeJson(index_it->second.RangeFor(reference->range)));
  }

  llvm::json::Array result;
  for (auto& entry : calls_by_caller) {
    CallHierarchyCallGroup& group = entry.second;
    if (group.symbol == nullptr) {
      continue;
    }
    llvm::json::Object call;
    call["from"] = HierarchyItemForSymbol(
        *group.symbol, TextForPath(group.symbol->range.file));
    call["fromRanges"] = std::move(group.ranges);
    result.emplace_back(std::move(call));
  }
  return result;
}

llvm::json::Value LspServer::HandleCallHierarchyOutgoingCalls(
    const llvm::json::Object* params) {
  const auto symbol_id = HierarchyItemSymbolId(params);
  const auto path = HierarchyItemPath(params);
  if (!symbol_id.has_value() || !path.has_value()) {
    return llvm::json::Array();
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr) {
    return llvm::json::Array();
  }
  const auto* caller =
      project->snapshot.language_service.SymbolById(*symbol_id);
  if (caller == nullptr || !HierarchyItemPathMatchesSymbol(*caller, *path) ||
      !IsCallableSymbolKind(caller->kind)) {
    return llvm::json::Array();
  }

  tooling::LineIndex caller_index(TextForPath(caller->range.file));
  std::map<std::string, CallHierarchyCallGroup> calls_by_target;
  for (const auto& reference : project->snapshot.language_service.References()) {
    if (reference.is_declaration || !SpanContains(caller->range, reference.range)) {
      continue;
    }
    const auto* target =
        project->snapshot.language_service.SymbolById(reference.symbol_id);
    if (target == nullptr || !IsCallableSymbolKind(target->kind)) {
      continue;
    }

    CallHierarchyCallGroup& group = calls_by_target[target->id];
    group.symbol = target;
    group.ranges.emplace_back(RangeJson(caller_index.RangeFor(reference.range)));
  }

  llvm::json::Array result;
  for (auto& entry : calls_by_target) {
    CallHierarchyCallGroup& group = entry.second;
    if (group.symbol == nullptr) {
      continue;
    }
    llvm::json::Object call;
    call["to"] = HierarchyItemForSymbol(
        *group.symbol, TextForPath(group.symbol->range.file));
    call["fromRanges"] = std::move(group.ranges);
    result.emplace_back(std::move(call));
  }
  return result;
}

llvm::json::Object LspServer::ComputeSemanticTokensResult(
    const std::filesystem::path& path) const {
  const auto project = SnapshotForPath(path);
  llvm::json::Object result =
      project == nullptr
          ? SemanticTokensFull(path, TextForPath(path),
                               static_cast<const tooling::AnalysisSnapshot*>(
                                   nullptr))
          : SemanticTokensFull(path, TextForPath(path), &project->snapshot);
  if (const auto* data = result.getArray("data")) {
    result["resultId"] = SemanticTokensResultIdForPath(path, *data);
  }
  return result;
}

void LspServer::StoreSemanticTokenResult(const std::string& result_id,
                                         const llvm::json::Array& data) {
  // Maintain an LRU ordering so that an actively-requested result id is not
  // evicted by unrelated files: on every touch the id moves to the back.
  const auto order_it = std::find(semantic_token_result_id_order_.begin(),
                                  semantic_token_result_id_order_.end(),
                                  result_id);
  if (order_it != semantic_token_result_id_order_.end()) {
    semantic_token_result_id_order_.erase(order_it);
  }
  semantic_token_result_id_order_.push_back(result_id);
  semantic_token_data_by_result_id_[result_id] = SemanticTokenDataValues(data);
  while (semantic_token_result_id_order_.size() >
         kSemanticTokenResultCacheLimit) {
    semantic_token_data_by_result_id_.erase(
        semantic_token_result_id_order_.front());
    semantic_token_result_id_order_.pop_front();
  }
}

llvm::json::Value LspServer::HandleSemanticTokens(
    const llvm::json::Object* params) {
  const auto path = PathFromTextDocument(params);
  if (!path.has_value()) {
    llvm::json::Object empty;
    empty["data"] = llvm::json::Array();
    return empty;
  }
  llvm::json::Object result = ComputeSemanticTokensResult(*path);
  if (const auto* data = result.getArray("data")) {
    if (const auto result_id = GetString(result, "resultId")) {
      StoreSemanticTokenResult(*result_id, *data);
    }
  }
  return result;
}

llvm::json::Value LspServer::HandleSemanticTokensDelta(
    const llvm::json::Object* params) {
  const auto path = PathFromTextDocument(params);
  if (!path.has_value()) {
    llvm::json::Object delta;
    delta["edits"] = llvm::json::Array();
    return delta;
  }
  const auto previous_result_id =
      params != nullptr ? GetString(*params, "previousResultId")
                        : std::nullopt;

  llvm::json::Object result = ComputeSemanticTokensResult(*path);
  const auto* data = result.getArray("data");
  const auto current_result_id = GetString(result, "resultId");
  if (data == nullptr || !current_result_id.has_value()) {
    return result;
  }

  // Capture the previous tokens before storing the new ones (storing may evict
  // the previous entry under the cache limit).
  std::optional<std::vector<std::int64_t>> previous;
  if (previous_result_id.has_value()) {
    const auto it =
        semantic_token_data_by_result_id_.find(*previous_result_id);
    if (it != semantic_token_data_by_result_id_.end()) {
      previous = it->second;
    }
  }
  const std::vector<std::int64_t> current = SemanticTokenDataValues(*data);
  StoreSemanticTokenResult(*current_result_id, *data);

  if (!previous.has_value()) {
    // No cached baseline to diff against: fall back to the full token set.
    return result;
  }

  llvm::json::Object delta;
  delta["resultId"] = *current_result_id;
  delta["edits"] = SemanticTokenEdits(*previous, current);
  return delta;
}

llvm::json::Value LspServer::HandleSemanticTokensRange(
    const llvm::json::Object* params) {
  const auto path = PathFromTextDocument(params);
  const auto range = params != nullptr ? RangeFromJson(params->getObject("range"))
                                       : std::nullopt;
  if (!path.has_value() || !range.has_value()) {
    llvm::json::Object empty;
    empty["data"] = llvm::json::Array();
    return empty;
  }
  const auto project = SnapshotForPath(*path);
  const std::string text = TextForPath(*path);
  tooling::LineIndex index(text);
  if (!ValidatedByteOffsetsForRange(index, *range).has_value()) {
    llvm::json::Object empty;
    empty["data"] = llvm::json::Array();
    return empty;
  }
  if (project == nullptr) {
    return SemanticTokensRange(*path, text, nullptr, *range);
  }
  return SemanticTokensRange(*path, text, &project->snapshot, *range);
}

llvm::json::Value LspServer::HandleTypeDefinition(
    const llvm::json::Object* params) {
  llvm::json::Value direct =
      HandleResolvedSymbolLocation(params, true,
                                   type_definition_link_support_);
  if (!direct.getAsNull().has_value()) {
    return direct;
  }

  const auto path = PathFromTextDocument(params);
  const auto position = PositionParam(params);
  if (!path.has_value() || !position.has_value()) {
    return nullptr;
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr) {
    return nullptr;
  }

  const std::string text = TextForPath(*path);
  tooling::LineIndex index(text);
  const auto offset = ValidatedByteOffsetAt(index, *position);
  if (!offset.has_value()) {
    return nullptr;
  }
  const analysis::TypeRef type = analysis::LanguageServiceTypeAt(
      project->snapshot.expr_types, *path, *offset);
  const auto* symbol =
      TypeDefinitionSymbolForType(project->snapshot, type);
  if (symbol == nullptr) {
    return nullptr;
  }
  const auto* reference =
      project->snapshot.language_service.ReferenceAt(*path, *offset);
  return NavigationLocationForSymbol(
      *symbol,
      TextForPath(symbol->range.file),
      text,
      OriginSpanForPosition(*path, text, *offset, reference),
      type_definition_link_support_);
}

llvm::json::Value LspServer::HandlePrepareTypeHierarchy(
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
  if (symbol == nullptr || !IsTypeHierarchySymbolKind(symbol->kind)) {
    return llvm::json::Array();
  }

  llvm::json::Array result;
  result.emplace_back(
      HierarchyItemForSymbol(*symbol, TextForPath(symbol->range.file)));
  return result;
}

llvm::json::Value LspServer::HandleTypeHierarchySupertypes(
    const llvm::json::Object* params) {
  const auto symbol_id = HierarchyItemSymbolId(params);
  const auto path = HierarchyItemPath(params);
  if (!symbol_id.has_value() || !path.has_value()) {
    return llvm::json::Array();
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr) {
    return llvm::json::Array();
  }
  const auto* symbol =
      project->snapshot.language_service.SymbolById(*symbol_id);
  if (symbol == nullptr || !HierarchyItemPathMatchesSymbol(*symbol, *path) ||
      !IsTypeHierarchySymbolKind(symbol->kind)) {
    return llvm::json::Array();
  }
  const auto* class_decl = ClassDeclBySymbolId(project->snapshot, symbol->id);
  if (class_decl == nullptr) {
    return llvm::json::Array();
  }

  llvm::json::Array result;
  std::unordered_set<std::string> seen;
  for (const auto& super_path : class_decl->supers) {
    const auto* super_symbol =
        ClassSymbolForPath(project->snapshot, super_path);
    if (super_symbol == nullptr || !seen.insert(super_symbol->id).second) {
      continue;
    }
    result.emplace_back(HierarchyItemForSymbol(
        *super_symbol, TextForPath(super_symbol->range.file)));
  }
  return result;
}

llvm::json::Value LspServer::HandleTypeHierarchySubtypes(
    const llvm::json::Object* params) {
  const auto symbol_id = HierarchyItemSymbolId(params);
  const auto path = HierarchyItemPath(params);
  if (!symbol_id.has_value() || !path.has_value()) {
    return llvm::json::Array();
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr) {
    return llvm::json::Array();
  }
  const auto* symbol =
      project->snapshot.language_service.SymbolById(*symbol_id);
  if (symbol == nullptr || !HierarchyItemPathMatchesSymbol(*symbol, *path) ||
      !IsTypeHierarchySymbolKind(symbol->kind)) {
    return llvm::json::Array();
  }

  llvm::json::Array result;
  std::unordered_set<std::string> seen;
  for (const auto& module : project->snapshot.modules) {
    for (const auto& item : module.items) {
      const analysis::LanguageSymbolInfo* subtype = nullptr;
      std::visit(
          [&](const auto& node) {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, ast::ClassDecl>) {
              for (const auto& super_path : node.supers) {
                const auto super_id = ClassSymbolIdForPath(super_path);
                if (super_id.has_value() && *super_id == symbol->id) {
                  const std::string subtype_id =
                      ClassSymbolIdForDecl(module.path, node.name);
                  subtype =
                      project->snapshot.language_service.SymbolById(subtype_id);
                  break;
                }
              }
            }
          },
          item);
      if (subtype == nullptr || !seen.insert(subtype->id).second) {
        continue;
      }
      result.emplace_back(HierarchyItemForSymbol(
          *subtype,
          TextForPath(subtype->range.file)));
    }
  }
  return result;
}

