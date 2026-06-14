llvm::json::Value LspServer::HandleCompletion(
    const llvm::json::Object* params) {
  const auto path = PathFromTextDocument(params);
  const auto project = path.has_value() ? SnapshotForPath(*path) : nullptr;
  const auto position = PositionParam(params);
  llvm::json::Array items;
  if (!path.has_value() || !position.has_value()) {
    llvm::json::Object result;
    result["isIncomplete"] = false;
    result["items"] = std::move(items);
    return result;
  }
  std::optional<std::string> completion_text;
  std::optional<tooling::LineIndex> completion_index;
  std::optional<tooling::LineRange> completion_edit_range;
  std::optional<std::string> completion_word;
  std::optional<std::size_t> completion_offset;
  bool invalid_position = false;
  if (path.has_value() && position.has_value()) {
    completion_text = TextForPath(*path);
    completion_index.emplace(*completion_text);
    completion_offset = ValidatedByteOffsetAt(*completion_index, *position);
    if (!completion_offset.has_value()) {
      invalid_position = true;
    } else {
      completion_edit_range =
          CompletionEditRange(*completion_text, *completion_index, *position);
      if (const auto word = WordAt(*completion_text, *completion_offset)) {
        completion_word = word->text;
      }
    }
  }
  if (invalid_position) {
    llvm::json::Object result;
    result["isIncomplete"] = false;
    result["items"] = std::move(items);
    return result;
  }
  if (project != nullptr && path.has_value() && completion_text.has_value() &&
      completion_index.has_value() && completion_offset.has_value()) {
    if (const auto tokenized = TokenizeText(*path, *completion_text)) {
      AppendModuleCompletionItems(items, project->snapshot, *path,
                                  *completion_text, *completion_index,
                                  tokenized->tokens, *completion_offset);
    }
  }

  static constexpr std::string_view kKeywords[] = {
      "public", "internal", "private", "procedure", "record", "class",
      "modal",  "enum",     "let",     "var",       "return", "move",
      "const",  "shared",   "unique",  "if",        "is",     "else",
      "loop",   "break",    "continue", "unsafe",   "extern", "using",
      "import",
  };
  for (std::size_t keyword_index = 0; keyword_index < std::size(kKeywords);
       ++keyword_index) {
    const auto keyword = kKeywords[keyword_index];
    llvm::json::Object item;
    item["label"] = std::string(keyword);
    item["kind"] = static_cast<std::int64_t>(14);
    item["filterText"] = std::string(keyword);
    item["sortText"] = CompletionSortText('9', keyword_index, keyword);
    if (completion_edit_range.has_value()) {
      item["textEdit"] = TextEdit(*completion_edit_range, std::string(keyword));
    }
    items.emplace_back(std::move(item));
  }

  bool items_incomplete = false;
  if (project != nullptr) {
    // Cap the number of symbol completions emitted so a context-free fallback
    // cannot dump the entire project symbol table in one response; when capped
    // the result is flagged incomplete so the client re-queries as it narrows.
    constexpr std::size_t kMaxCompletionSymbols = 500;
    std::vector<const analysis::LanguageSymbolInfo*> completion_symbols;
    if (completion_offset.has_value()) {
      completion_symbols = project->snapshot.language_service.CompletionSymbols(
          *path, *completion_offset);
    }
    if (completion_symbols.empty()) {
      // No context-specific candidates: fall back to the whole symbol table.
      // The list is returned in full (the client filters by what is typed), so
      // it is marked incomplete to keep that filtering correct under the cap.
      items_incomplete = true;
      for (const auto& symbol : project->snapshot.language_service.Symbols()) {
        completion_symbols.push_back(&symbol);
      }
    }
    std::unordered_set<std::string> seen;
    std::size_t symbol_ordinal = 0;
    std::size_t emitted = 0;
    for (const auto* symbol : completion_symbols) {
      if (symbol == nullptr || !seen.insert(symbol->name).second) {
        continue;
      }
      if (emitted >= kMaxCompletionSymbols) {
        items_incomplete = true;
        break;
      }
      ++emitted;
      llvm::json::Object item;
      item["label"] = symbol->name;
      item["kind"] =
          static_cast<std::int64_t>(CompletionKindForSymbol(symbol->kind));
      item["detail"] = CompletionDetailForSymbol(*symbol);
      item["data"] = CompletionDataForSymbol(*symbol);
      item["filterText"] = symbol->name;
      item["sortText"] = CompletionSortText(
          symbol->is_local ? '0' : '1',
          symbol_ordinal,
          symbol->name);
      if (completion_word.has_value() && *completion_word == symbol->name) {
        item["preselect"] = true;
      }
      ++symbol_ordinal;
      std::string new_text = symbol->name;
      if (completion_snippet_support_) {
        if (const auto snippet = CompletionSnippetForSymbol(*symbol)) {
          item["insertText"] = *snippet;
          item["insertTextFormat"] = static_cast<std::int64_t>(2);
          new_text = *snippet;
        }
      }
      if (completion_edit_range.has_value()) {
        item["textEdit"] = TextEdit(*completion_edit_range, std::move(new_text));
      }
      items.emplace_back(std::move(item));
    }
  }

  llvm::json::Object result;
  result["isIncomplete"] = items_incomplete;
  result["items"] = std::move(items);
  return result;
}
