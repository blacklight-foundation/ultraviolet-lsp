bool SpanStrictlyContains(const core::Span& outer, const core::Span& inner) {
  return SpanContains(outer, inner) &&
         (outer.start_offset < inner.start_offset ||
          inner.end_offset < outer.end_offset);
}

llvm::json::Object WorkspaceSymbolForSymbol(
    const analysis::LanguageSymbolInfo& symbol,
    const std::string& text) {
  const std::string uri = tooling::PathToFileUri(symbol.selection_range.file);

  llvm::json::Object data;
  data["symbolId"] = symbol.id;
  data["uri"] = uri;

  llvm::json::Object item;
  item["name"] = symbol.name;
  item["kind"] = static_cast<std::int64_t>(SymbolKindToLsp(symbol.kind));
  if (!symbol.module_path.empty()) {
    item["containerName"] = symbol.module_path;
  }
  item["location"] = LocationForSymbol(symbol, text);
  item["data"] = std::move(data);
  return item;
}

llvm::json::Object DocumentSymbolForSymbol(
    const analysis::LanguageSymbolInfo& symbol,
    const tooling::LineIndex& index) {
  llvm::json::Object item;
  item["name"] = symbol.name;
  if (!symbol.detail.empty()) {
    item["detail"] = symbol.detail;
  }
  item["kind"] = static_cast<std::int64_t>(SymbolKindToLsp(symbol.kind));
  item["range"] = RangeJson(index.RangeFor(symbol.range));
  item["selectionRange"] = RangeJson(index.RangeFor(symbol.selection_range));
  return item;
}

llvm::json::Object DocumentSymbolForTree(
    const std::vector<const analysis::LanguageSymbolInfo*>& symbols,
    const std::vector<std::vector<std::size_t>>& children,
    std::size_t symbol_index,
    const tooling::LineIndex& line_index) {
  llvm::json::Object item =
      DocumentSymbolForSymbol(*symbols[symbol_index], line_index);
  if (!children[symbol_index].empty()) {
    llvm::json::Array child_items;
    for (const std::size_t child_index : children[symbol_index]) {
      child_items.emplace_back(
          DocumentSymbolForTree(symbols, children, child_index, line_index));
    }
    item["children"] = std::move(child_items);
  }
  return item;
}

llvm::json::Array HierarchicalDocumentSymbols(
    std::vector<const analysis::LanguageSymbolInfo*> symbols,
    const tooling::LineIndex& line_index) {
  std::vector<std::vector<std::size_t>> children(symbols.size());
  std::vector<std::size_t> roots;

  for (std::size_t symbol_index = 0; symbol_index < symbols.size();
       ++symbol_index) {
    std::optional<std::size_t> parent_index;
    for (std::size_t candidate_index = 0; candidate_index < symbols.size();
         ++candidate_index) {
      if (candidate_index == symbol_index ||
          !SpanStrictlyContains(symbols[candidate_index]->range,
                                symbols[symbol_index]->range)) {
        continue;
      }
      if (!parent_index.has_value() ||
          SpanStrictlyContains(symbols[*parent_index]->range,
                               symbols[candidate_index]->range)) {
        parent_index = candidate_index;
      }
    }
    if (parent_index.has_value()) {
      children[*parent_index].push_back(symbol_index);
    } else {
      roots.push_back(symbol_index);
    }
  }

  llvm::json::Array items;
  for (const std::size_t root_index : roots) {
    items.emplace_back(
        DocumentSymbolForTree(symbols, children, root_index, line_index));
  }
  return items;
}

llvm::json::Object SymbolInformationForSymbol(
    const analysis::LanguageSymbolInfo& symbol,
    const std::string& text) {
  llvm::json::Object item;
  item["name"] = symbol.name;
  item["kind"] = static_cast<std::int64_t>(SymbolKindToLsp(symbol.kind));
  if (!symbol.module_path.empty()) {
    item["containerName"] = symbol.module_path;
  }
  item["location"] = LocationForSymbol(symbol, text);
  return item;
}

std::optional<std::filesystem::path> WorkspaceSymbolPath(
    const llvm::json::Object* params) {
  if (params == nullptr) {
    return std::nullopt;
  }

  std::optional<std::string> uri;
  if (const auto* data = params->getObject("data")) {
    uri = GetString(*data, "uri");
  }
  if (!uri.has_value()) {
    const auto* location = params->getObject("location");
    if (location != nullptr) {
      uri = GetString(*location, "uri");
    }
  }
  if (!uri.has_value()) {
    return std::nullopt;
  }
  return tooling::FileUriToPath(*uri);
}

std::optional<core::Span> NarrowIdentifierSpan(
    const std::filesystem::path& path,
    const std::string& text,
    const core::Span& search_span,
    std::string_view name) {
  const auto tokenized = TokenizeText(path, text);
  if (!tokenized.has_value()) {
    return std::nullopt;
  }
  for (const auto& token : tokenized->tokens) {
    if (token.kind != lexer::TokenKind::Identifier || token.lexeme != name) {
      continue;
    }
    if (SpanContains(search_span, token.span)) {
      return token.span;
    }
  }
  return std::nullopt;
}

std::optional<core::Span> RenameSpanForReference(
    const std::filesystem::path& path,
    const std::string& text,
    const analysis::LanguageSymbolInfo& symbol,
    const analysis::LanguageReference& reference) {
  if (!reference.is_declaration) {
    return reference.range;
  }
  return NarrowIdentifierSpan(path, text, reference.range, symbol.name);
}

llvm::json::Value SelectionRangeObject(
    const tooling::LineIndex& index,
    const std::vector<ByteRange>& ranges,
    std::size_t range_index) {
  llvm::json::Object object;
  object["range"] = RangeJson(tooling::LineRange{
      index.PositionAt(ranges[range_index].start),
      index.PositionAt(ranges[range_index].end),
  });
  if (range_index + 1 < ranges.size()) {
    object["parent"] = SelectionRangeObject(index, ranges, range_index + 1);
  }
  return object;
}

