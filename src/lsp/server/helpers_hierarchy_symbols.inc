struct CallHierarchyCallGroup {
  const analysis::LanguageSymbolInfo* symbol = nullptr;
  llvm::json::Array ranges;
};

llvm::json::Object CallHierarchyItemForSymbol(
    const analysis::LanguageSymbolInfo& symbol,
    const std::string& text) {
  tooling::LineIndex index(text);
  const std::string uri = tooling::PathToFileUri(symbol.selection_range.file);

  llvm::json::Object data;
  data["symbolId"] = symbol.id;
  data["uri"] = uri;

  llvm::json::Object item;
  item["name"] = symbol.name;
  item["kind"] = static_cast<std::int64_t>(SymbolKindToLsp(symbol.kind));
  if (!symbol.detail.empty()) {
    item["detail"] = symbol.detail;
  } else if (!symbol.qualified_name.empty()) {
    item["detail"] = symbol.qualified_name;
  }
  item["uri"] = uri;
  item["range"] = RangeJson(index.RangeFor(symbol.range));
  item["selectionRange"] = RangeJson(index.RangeFor(symbol.selection_range));
  item["data"] = std::move(data);
  return item;
}

llvm::json::Object TypeHierarchyItemForSymbol(
    const analysis::LanguageSymbolInfo& symbol,
    const std::string& text) {
  tooling::LineIndex index(text);
  const std::string uri = tooling::PathToFileUri(symbol.selection_range.file);

  llvm::json::Object data;
  data["symbolId"] = symbol.id;
  data["uri"] = uri;

  llvm::json::Object item;
  item["name"] = symbol.name;
  item["kind"] = static_cast<std::int64_t>(SymbolKindToLsp(symbol.kind));
  if (!symbol.detail.empty()) {
    item["detail"] = symbol.detail;
  } else if (!symbol.qualified_name.empty()) {
    item["detail"] = symbol.qualified_name;
  }
  item["uri"] = uri;
  item["range"] = RangeJson(index.RangeFor(symbol.range));
  item["selectionRange"] = RangeJson(index.RangeFor(symbol.selection_range));
  item["data"] = std::move(data);
  return item;
}

std::optional<std::string> CallHierarchySymbolId(
    const llvm::json::Object* params) {
  const auto* item = params != nullptr ? params->getObject("item") : nullptr;
  const auto* data = item != nullptr ? item->getObject("data") : nullptr;
  if (data == nullptr) {
    return std::nullopt;
  }
  return GetString(*data, "symbolId");
}

std::optional<std::filesystem::path> CallHierarchyPath(
    const llvm::json::Object* params) {
  const auto* item = params != nullptr ? params->getObject("item") : nullptr;
  if (item == nullptr) {
    return std::nullopt;
  }

  std::optional<std::string> uri;
  if (const auto* data = item->getObject("data")) {
    uri = GetString(*data, "uri");
  }
  if (!uri.has_value()) {
    uri = GetString(*item, "uri");
  }
  if (!uri.has_value()) {
    return std::nullopt;
  }
  return tooling::FileUriToPath(*uri);
}

std::optional<std::string> TypeHierarchySymbolId(
    const llvm::json::Object* params) {
  const auto* item = params != nullptr ? params->getObject("item") : nullptr;
  const auto* data = item != nullptr ? item->getObject("data") : nullptr;
  if (data == nullptr) {
    return std::nullopt;
  }
  return GetString(*data, "symbolId");
}

std::optional<std::filesystem::path> TypeHierarchyPath(
    const llvm::json::Object* params) {
  const auto* item = params != nullptr ? params->getObject("item") : nullptr;
  if (item == nullptr) {
    return std::nullopt;
  }

  std::optional<std::string> uri;
  if (const auto* data = item->getObject("data")) {
    uri = GetString(*data, "uri");
  }
  if (!uri.has_value()) {
    uri = GetString(*item, "uri");
  }
  if (!uri.has_value()) {
    return std::nullopt;
  }
  return tooling::FileUriToPath(*uri);
}

bool HierarchyItemPathMatchesSymbol(
    const analysis::LanguageSymbolInfo& symbol,
    const std::filesystem::path& path) {
  return tooling::PathKey(symbol.selection_range.file) == tooling::PathKey(path);
}

std::optional<std::string> ClassSymbolIdForPath(
    const ast::ClassPath& class_path) {
  if (class_path.empty()) {
    return std::nullopt;
  }
  return "class:" + core::StringOfPath(class_path);
}

std::string ClassSymbolIdForDecl(const ast::ModulePath& module_path,
                                 std::string_view name) {
  ast::ClassPath class_path(module_path.begin(), module_path.end());
  class_path.emplace_back(name);
  return *ClassSymbolIdForPath(class_path);
}

const ast::ClassDecl* ClassDeclBySymbolId(
    const tooling::AnalysisSnapshot& snapshot,
    std::string_view symbol_id) {
  for (const auto& module : snapshot.modules) {
    for (const auto& item : module.items) {
      const ast::ClassDecl* found = nullptr;
      std::visit(
          [&](const auto& node) {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, ast::ClassDecl>) {
              if (ClassSymbolIdForDecl(module.path, node.name) == symbol_id) {
                found = &node;
              }
            }
          },
          item);
      if (found != nullptr) {
        return found;
      }
    }
  }
  return nullptr;
}

const analysis::LanguageSymbolInfo* ClassSymbolForPath(
    const tooling::AnalysisSnapshot& snapshot,
    const ast::ClassPath& class_path) {
  const auto symbol_id = ClassSymbolIdForPath(class_path);
  if (!symbol_id.has_value()) {
    return nullptr;
  }
  const auto* symbol = snapshot.language_service.SymbolById(*symbol_id);
  if (symbol == nullptr || !IsTypeHierarchySymbolKind(symbol->kind)) {
    return nullptr;
  }
  return symbol;
}

std::optional<std::string> TypeSymbolIdForPath(
    const analysis::TypePath& path) {
  if (path.empty()) {
    return std::nullopt;
  }
  return "type:" + core::StringOfPath(path);
}

std::vector<std::string> TypeSymbolIdsForType(
    const analysis::TypeRef& type) {
  if (!type) {
    return {};
  }
  if (const auto* perm = std::get_if<analysis::TypePerm>(&type->node)) {
    return TypeSymbolIdsForType(perm->base);
  }
  if (const auto* refine = std::get_if<analysis::TypeRefine>(&type->node)) {
    return TypeSymbolIdsForType(refine->base);
  }
  if (const auto* opaque = std::get_if<analysis::TypeOpaque>(&type->node)) {
    if (const auto symbol_id = ClassSymbolIdForPath(opaque->class_path)) {
      return {*symbol_id};
    }
    return {};
  }
  if (const auto* modal = std::get_if<analysis::TypeModalState>(&type->node)) {
    std::vector<std::string> ids;
    if (!modal->path.empty() && !modal->state.empty()) {
      ids.push_back(
          "member:" + core::StringOfPath(modal->path) + "::" + modal->state);
    }
    if (const auto symbol_id = TypeSymbolIdForPath(modal->path)) {
      ids.push_back(*symbol_id);
    }
    return ids;
  }
  if (const auto* path = analysis::AppliedTypePath(*type)) {
    if (const auto symbol_id = TypeSymbolIdForPath(*path)) {
      return {*symbol_id};
    }
  }
  return {};
}

const analysis::LanguageSymbolInfo* TypeDefinitionSymbolForType(
    const tooling::AnalysisSnapshot& snapshot,
    const analysis::TypeRef& type) {
  for (const auto& symbol_id : TypeSymbolIdsForType(type)) {
    const auto* symbol = snapshot.language_service.SymbolById(symbol_id);
    if (symbol != nullptr && IsTypeSymbolKind(symbol->kind)) {
      return symbol;
    }
  }
  return nullptr;
}

const analysis::LanguageSymbolInfo* EnclosingCallableSymbol(
    const tooling::AnalysisSnapshot& snapshot,
    const core::Span& span) {
  const analysis::LanguageSymbolInfo* best = nullptr;
  std::size_t best_width = 0;
  for (const auto* symbol : snapshot.language_service.SymbolsInFile(span.file)) {
    if (symbol == nullptr || !IsCallableSymbolKind(symbol->kind) ||
        !SpanContains(symbol->range, span)) {
      continue;
    }
    const std::size_t width =
        symbol->range.end_offset - symbol->range.start_offset;
    if (best == nullptr || width < best_width) {
      best = symbol;
      best_width = width;
    }
  }
  return best;
}
