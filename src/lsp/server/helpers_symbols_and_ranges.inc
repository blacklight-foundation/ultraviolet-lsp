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

  // Assign parents with a single stack walk in O(n log n) instead of the naive
  // O(n^2) all-pairs scan: visit symbols outermost-first (by start ascending,
  // then end descending) so the top of the stack is always the innermost open
  // enclosing symbol.
  std::vector<std::size_t> order(symbols.size());
  for (std::size_t i = 0; i < symbols.size(); ++i) {
    order[i] = i;
  }
  std::sort(order.begin(), order.end(),
            [&](std::size_t lhs, std::size_t rhs) {
              const core::Span& a = symbols[lhs]->range;
              const core::Span& b = symbols[rhs]->range;
              if (a.start_offset != b.start_offset) {
                return a.start_offset < b.start_offset;
              }
              return a.end_offset > b.end_offset;
            });

  std::vector<std::size_t> stack;
  for (const std::size_t symbol_index : order) {
    while (!stack.empty() &&
           !SpanStrictlyContains(symbols[stack.back()]->range,
                                 symbols[symbol_index]->range)) {
      stack.pop_back();
    }
    if (stack.empty()) {
      roots.push_back(symbol_index);
    } else {
      children[stack.back()].push_back(symbol_index);
    }
    stack.push_back(symbol_index);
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

