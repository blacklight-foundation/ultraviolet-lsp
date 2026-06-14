  const tooling::LinePosition position = index.PositionAt(offset);
  return ModuleCompletionContext{
      std::move(directive),
      *current_module,
      std::move(completed_path),
      "",
      tooling::LineRange{position, position},
  };
}

void AppendModuleCompletionItemsForBase(
    llvm::json::Array& items,
    const project::Project& project,
    const ModuleCompletionContext& context,
    const ast::ModulePath& base,
    std::unordered_set<std::string>& seen_labels,
    std::size_t& ordinal) {
  for (const auto& module : project.modules) {
    ast::ModulePath module_path = SplitModulePathString(module.path);
    if (module_path.size() <= base.size() ||
        !ModulePathStartsWith(module_path, base)) {
      continue;
    }
    const std::string& label = module_path[base.size()];
    if (!NameMatchesQuery(label, context.query) ||
        !seen_labels.insert(label).second) {
      continue;
    }

    llvm::json::Object item;
    item["label"] = label;
    item["kind"] = static_cast<std::int64_t>(9);
    item["detail"] = "module " + core::StringOfPath(module_path);
    item["filterText"] = label;
    item["sortText"] = CompletionSortText('0', ordinal, label);
    item["textEdit"] = TextEdit(context.edit_range, label);
    ++ordinal;
    items.emplace_back(std::move(item));
  }
}

void AppendUsingMemberCompletionItems(
    llvm::json::Array& items,
    const tooling::AnalysisSnapshot& snapshot,
    const ModuleCompletionContext& context) {
  if (context.directive != "using" || context.completed_path.empty() ||
      !snapshot.project.has_value()) {
    return;
  }

  const ModuleLookup lookup = BuildModuleLookup(*snapshot.project);
  const auto resolved = source::ResolveImportModulePath(
      context.current_module, lookup.names, context.completed_path);
  if (!resolved.has_value()) {
    return;
  }

  const std::string module_path = core::StringOfPath(*resolved);
  std::unordered_set<std::string> seen_labels;
  std::size_t ordinal = 0;
  for (const auto& symbol : snapshot.language_service.Symbols()) {
    if (symbol.module_path != module_path || symbol.is_local ||
        !NameMatchesQuery(symbol.name, context.query) ||
        !seen_labels.insert(symbol.name).second) {
      continue;
    }

    llvm::json::Object item;
    item["label"] = symbol.name;
    item["kind"] =
        static_cast<std::int64_t>(CompletionKindForSymbol(symbol.kind));
    item["detail"] = CompletionDetailForSymbol(symbol);
    item["data"] = CompletionDataForSymbol(symbol);
    item["filterText"] = symbol.name;
    item["sortText"] = CompletionSortText('0', ordinal, symbol.name);
    item["textEdit"] = TextEdit(context.edit_range, symbol.name);
    ++ordinal;
    items.emplace_back(std::move(item));
  }
}

void AppendModuleCompletionItems(
    llvm::json::Array& items,
    const tooling::AnalysisSnapshot& snapshot,
    const std::filesystem::path& path,
    const std::string& text,
    const tooling::LineIndex& index,
    const std::vector<lexer::Token>& tokens,
    std::size_t offset) {
  const auto context =
      ModuleCompletionContextAt(snapshot, path, text, index, tokens, offset);
  if (!context.has_value() || !snapshot.project.has_value()) {
    return;
  }

  std::unordered_set<std::string> seen_labels;
  std::size_t ordinal = 0;
  AppendUsingMemberCompletionItems(items, snapshot, *context);
  if (!context->current_module.empty()) {
    ast::ModulePath current_assembly_base{context->current_module.front()};
    current_assembly_base.insert(current_assembly_base.end(),
                                 context->completed_path.begin(),
                                 context->completed_path.end());
    AppendModuleCompletionItemsForBase(items, *snapshot.project, *context,
                                       current_assembly_base, seen_labels,
                                       ordinal);
  }
  AppendModuleCompletionItemsForBase(items, *snapshot.project, *context,
                                     context->completed_path, seen_labels,
                                     ordinal);
}

std::string EscapeCompletionSnippetText(std::string_view text) {
  std::string out;
  for (const char ch : text) {
    if (ch == '$' || ch == '}' || ch == '\\') {
      out.push_back('\\');
    }
    out.push_back(ch);
  }
  return out;
}

std::string CompletionPlaceholderText(
    const analysis::LanguageParameterInfo& parameter) {
  if (!parameter.name.empty()) {
    return parameter.name;
  }
  if (!parameter.label.empty()) {
    return parameter.label;
  }
  return "value";
}

llvm::json::Object MonikerForSymbol(
    const analysis::LanguageSymbolInfo& symbol) {
  llvm::json::Object moniker;
  moniker["scheme"] = "ultraviolet";
  moniker["identifier"] =
      symbol.id.empty() ? symbol.qualified_name : symbol.id;
  moniker["unique"] = symbol.is_local ? "document" : "project";
  moniker["kind"] = symbol.is_local ? "local" : "export";
  return moniker;
}

llvm::json::Object TextEdit(const tooling::LineRange& range,
                            std::string new_text) {
  llvm::json::Object edit;
  edit["range"] = RangeJson(range);
  edit["newText"] = std::move(new_text);
  return edit;
}

llvm::json::Object WorkspaceEditForFixIt(const std::string& uri,
                                         const tooling::LineRange& range,
                                         std::string new_text) {
  llvm::json::Object edit;
  edit["changes"] = llvm::json::Object{
      {uri, llvm::json::Array{TextEdit(range, std::move(new_text))}},
  };
  return edit;
}

std::optional<tooling::LineRange> CompletionEditRange(
    const std::string& text,
    const tooling::LineIndex& index,
    const tooling::LinePosition& position) {
  const std::size_t offset = index.ByteOffsetAt(position);
  if (const auto word = WordAt(text, offset)) {
    return tooling::LineRange{
        index.PositionAt(word->start),
        index.PositionAt(word->end),
    };
  }
  return tooling::LineRange{position, position};
}

std::optional<tooling::LinePosition> PositionFromObject(
    const llvm::json::Object* position) {
  if (position == nullptr) {
    return std::nullopt;
  }
  const auto line = GetInteger(*position, "line");
  const auto character = GetInteger(*position, "character");
  if (!line.has_value() || !character.has_value() || *line < 0 ||
      *character < 0) {
    return std::nullopt;
  }
  return tooling::LinePosition{static_cast<std::size_t>(*line),
                               static_cast<std::size_t>(*character)};
}

std::optional<tooling::LineRange> RangeFromJson(
    const llvm::json::Object* range) {
  if (range == nullptr) {
    return std::nullopt;
  }
  const auto* start = range->getObject("start");
  const auto* end = range->getObject("end");
  if (start == nullptr || end == nullptr) {
    return std::nullopt;
  }
  const auto start_line = GetInteger(*start, "line");
  const auto start_character = GetInteger(*start, "character");
  const auto end_line = GetInteger(*end, "line");
  const auto end_character = GetInteger(*end, "character");
  if (!start_line.has_value() || !start_character.has_value() ||
      !end_line.has_value() || !end_character.has_value() ||
      *start_line < 0 || *start_character < 0 || *end_line < 0 ||
      *end_character < 0) {
    return std::nullopt;
  }
  return tooling::LineRange{
      tooling::LinePosition{static_cast<std::size_t>(*start_line),
                            static_cast<std::size_t>(*start_character)},
      tooling::LinePosition{static_cast<std::size_t>(*end_line),
                            static_cast<std::size_t>(*end_character)},
  };
}

bool SamePosition(tooling::LinePosition lhs, tooling::LinePosition rhs) {
  return lhs.line == rhs.line && lhs.character == rhs.character;
}

bool PositionLessOrEqual(tooling::LinePosition lhs,
                         tooling::LinePosition rhs) {
  return lhs.line < rhs.line ||
         (lhs.line == rhs.line && lhs.character <= rhs.character);
}

std::optional<std::size_t> ValidatedByteOffsetAt(
    const tooling::LineIndex& index,
    tooling::LinePosition position) {
  const std::size_t offset = index.ByteOffsetAt(position);
  if (!SamePosition(index.PositionAt(offset), position)) {
    return std::nullopt;
  }
  return offset;
}

std::optional<std::pair<std::size_t, std::size_t>> ValidatedByteOffsetsForRange(
    const tooling::LineIndex& index,
    tooling::LineRange range) {
  if (!PositionLessOrEqual(range.start, range.end)) {
    return std::nullopt;
  }
  const auto start = ValidatedByteOffsetAt(index, range.start);
  const auto end = ValidatedByteOffsetAt(index, range.end);
  if (!start.has_value() || !end.has_value() || *start > *end) {
    return std::nullopt;
  }
  return std::pair<std::size_t, std::size_t>{*start, *end};
}

llvm::json::Object CodeActionDataForFixIt(const std::string& uri,
                                          const tooling::LineRange& range,
                                          const std::string& new_text) {
  llvm::json::Object data;
  data["uri"] = uri;
  data["range"] = RangeJson(range);
  data["newText"] = new_text;
  return data;
}

std::optional<std::string> ApplyContentChanges(
    std::string text,
    const llvm::json::Array& changes) {
  for (const auto& change_value : changes) {
    const auto* change = change_value.getAsObject();
    if (change == nullptr) {
      return std::nullopt;
    }
    const auto new_text = GetString(*change, "text");
    if (!new_text.has_value()) {
      return std::nullopt;
    }

    const auto* range_object = change->getObject("range");
    if (range_object == nullptr) {
      text = *new_text;
      continue;
    }
    const auto range = RangeFromJson(range_object);
    if (!range.has_value()) {
      return std::nullopt;
    }

    // Reject changes whose line is outside the document (a malformed client
    // request), but clamp an out-of-range *character* to the end of its line
    // rather than dropping the edit. Clients legitimately address one past the
    // end of a line (a common "to end of line" idiom), and silently dropping
    // such an edit would desync the server's copy of the document with no way
    // to recover. `ByteOffsetAt` performs the character clamping for us.
    const std::size_t line_count =
        static_cast<std::size_t>(
            std::count(text.begin(), text.end(), '\n')) +
        1;
    if (range->start.line >= line_count || range->end.line >= line_count) {
      return std::nullopt;
    }
    tooling::LineIndex index(text);
    std::size_t start = std::min(index.ByteOffsetAt(range->start), text.size());
    std::size_t end = std::min(index.ByteOffsetAt(range->end), text.size());
    if (end < start) {
      end = start;
    }
    text.replace(start, end - start, *new_text);
  }
  return text;
}

