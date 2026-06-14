llvm::json::Value LspServer::HandleFoldingRange(
    const llvm::json::Object* params) {
  const auto path = PathFromTextDocument(params);
  if (!path.has_value()) {
    return llvm::json::Array();
  }
  const std::string text = TextForPath(*path);
  tooling::LineIndex index(text);
  const auto tokenized = TokenizeText(*path, text);
  if (!tokenized.has_value()) {
    return llvm::json::Array();
  }

  llvm::json::Array result;
  for (const auto range : DelimitedByteRanges(tokenized->tokens)) {
    const tooling::LinePosition start = index.PositionAt(range.start);
    const tooling::LinePosition end = index.PositionAt(range.end);
    if (start.line >= end.line) {
      continue;
    }
    llvm::json::Object item;
    item["startLine"] = static_cast<std::int64_t>(start.line);
    item["startCharacter"] = static_cast<std::int64_t>(start.character);
    item["endLine"] = static_cast<std::int64_t>(end.line);
    item["endCharacter"] = static_cast<std::int64_t>(end.character);
    item["kind"] = "region";
    result.emplace_back(std::move(item));
  }
  return result;
}

llvm::json::Value LspServer::HandleSelectionRange(
    const llvm::json::Object* params) {
  if (params == nullptr) {
    return llvm::json::Array();
  }
  const auto path = PathFromTextDocument(params);
  if (!path.has_value()) {
    return llvm::json::Array();
  }
  const auto* positions = params->getArray("positions");
  if (positions == nullptr) {
    return llvm::json::Array();
  }

  const std::string text = TextForPath(*path);
  tooling::LineIndex index(text);
  const auto tokenized = TokenizeText(*path, text);
  std::vector<ByteRange> delimited_ranges;
  if (tokenized.has_value()) {
    delimited_ranges = DelimitedByteRanges(tokenized->tokens);
  }

  llvm::json::Array result;
  for (const auto& position_value : *positions) {
    const auto position = PositionFromObject(position_value.getAsObject());
    if (!position.has_value()) {
      result.emplace_back(nullptr);
      continue;
    }
    const auto offset = ValidatedByteOffsetAt(index, *position);
    if (!offset.has_value()) {
      result.emplace_back(nullptr);
      continue;
    }
    std::vector<ByteRange> ranges;
    if (const auto word = WordAt(text, *offset)) {
      const ByteRange word_range{word->start, word->end};
      if (ContainsOffset(word_range, *offset)) {
        AddDistinctRange(ranges, word_range);
      }
    }
    if (tokenized.has_value()) {
      for (const auto& token : tokenized->tokens) {
        if (token.kind == lexer::TokenKind::Eof ||
            token.kind == lexer::TokenKind::Newline) {
          continue;
        }
        const ByteRange token_range{token.span.start_offset,
                                    token.span.end_offset};
        if (ContainsOffset(token_range, *offset)) {
          AddDistinctRange(ranges, token_range);
          break;
        }
      }
    }
    for (const auto range : delimited_ranges) {
      if (ContainsOffset(range, *offset)) {
        AddDistinctRange(ranges, range);
      }
    }
    const ByteRange document_range{0, text.size()};
    if (ContainsOffset(document_range, *offset)) {
      AddDistinctRange(ranges, document_range);
    }
    std::sort(ranges.begin(), ranges.end(), [](ByteRange lhs, ByteRange rhs) {
      const std::size_t lhs_size = lhs.end - lhs.start;
      const std::size_t rhs_size = rhs.end - rhs.start;
      if (lhs_size != rhs_size) {
        return lhs_size < rhs_size;
      }
      return lhs.start > rhs.start;
    });
    if (ranges.empty()) {
      result.emplace_back(nullptr);
    } else {
      result.emplace_back(SelectionRangeObject(index, ranges, 0));
    }
  }
  return result;
}

llvm::json::Value LspServer::HandleFormatting(
    const llvm::json::Object* params) {
  const auto path = PathFromTextDocument(params);
  if (!path.has_value()) {
    return llvm::json::Array();
  }

  const std::string text = TextForPath(*path);
  tooling::LineIndex index(text);
  const auto formatted =
      FormatUltravioletText(*path, text, FormatOptionsFromParams(params));
  if (!formatted.has_value() || *formatted == text) {
    return llvm::json::Array();
  }

  llvm::json::Array edits;
  edits.emplace_back(TextEdit(
      tooling::LineRange{
          tooling::LinePosition{0, 0},
          index.PositionAt(text.size()),
      },
      *formatted));
  return edits;
}

llvm::json::Value LspServer::HandleWillSaveWaitUntil(
    const llvm::json::Object* params) {
  return HandleFormatting(params);
}

llvm::json::Value LspServer::HandleRangeFormatting(
    const llvm::json::Object* params) {
  const auto path = PathFromTextDocument(params);
  const auto range = params != nullptr ? RangeFromJson(params->getObject("range"))
                                      : std::nullopt;
  if (!path.has_value() || !range.has_value()) {
    return llvm::json::Array();
  }

  const std::string text = TextForPath(*path);
  tooling::LineIndex index(text);
  if (!ValidatedByteOffsetsForRange(index, *range).has_value()) {
    return llvm::json::Array();
  }
  const auto formatted =
      FormatUltravioletText(*path, text, FormatOptionsFromParams(params));
  if (!formatted.has_value() || *formatted == text) {
    return llvm::json::Array();
  }

  const std::vector<TextLine> original_lines = SplitTextLines(text);
  const std::vector<TextLine> formatted_lines = SplitTextLines(*formatted);
  if (original_lines.size() != formatted_lines.size()) {
    return llvm::json::Array();
  }

  const auto selection = FormatLineSelection(original_lines.size(), *range);
  if (!selection.has_value()) {
    return llvm::json::Array();
  }

  const std::size_t start_line = selection->first;
  const std::size_t end_line = selection->second;
  const std::size_t start_offset = original_lines[start_line].start_offset;
  const std::size_t end_offset = original_lines[end_line].end_offset;
  const std::string replacement =
      LineSliceText(formatted_lines, start_line, end_line);
  if (std::string_view(text).substr(start_offset, end_offset - start_offset) ==
      replacement) {
    return llvm::json::Array();
  }

  llvm::json::Array edits;
  edits.emplace_back(TextEdit(
      tooling::LineRange{
          index.PositionAt(start_offset),
          index.PositionAt(end_offset),
      },
      replacement));
  return edits;
}

llvm::json::Value LspServer::HandleOnTypeFormatting(
    const llvm::json::Object* params) {
  const auto path = PathFromTextDocument(params);
  const auto position = PositionParam(params);
  const auto trigger = params != nullptr ? GetString(*params, "ch")
                                         : std::nullopt;
  if (!path.has_value() || !position.has_value()) {
    return llvm::json::Array();
  }
  if (!trigger.has_value() || (*trigger != "\n" && *trigger != "}")) {
    return llvm::json::Array();
  }

  const std::string text = TextForPath(*path);
  tooling::LineIndex index(text);
  if (!ValidatedByteOffsetAt(index, *position).has_value()) {
    return llvm::json::Array();
  }
  const std::vector<TextLine> original_lines = SplitTextLines(text);
  if (original_lines.empty()) {
    return llvm::json::Array();
  }

  const std::size_t line = position->line;
  const FormatOptions format_options = FormatOptionsFromParams(params);
  const auto formatted = FormatUltravioletText(*path, text, format_options);
  if (formatted.has_value() && *formatted != text) {
    const std::vector<TextLine> formatted_lines = SplitTextLines(*formatted);
    if (formatted_lines.size() == original_lines.size()) {
      const std::string replacement = LineSliceText(formatted_lines, line, line);
      const TextLine& original = original_lines[line];
      const std::string original_text =
          text.substr(original.start_offset,
                      original.end_offset - original.start_offset);
      if (replacement != original_text) {
        llvm::json::Array edits;
        edits.emplace_back(TextEdit(
            tooling::LineRange{
                index.PositionAt(original.start_offset),
                index.PositionAt(original.end_offset),
            },
            replacement));
        return edits;
      }
    }
  }

  const TextLine& original = original_lines[line];
  if (!TrimOuterWhitespace(original.content).empty()) {
    return llvm::json::Array();
  }

  const auto tokenized = TokenizeText(*path, text);
  if (!tokenized.has_value()) {
    return llvm::json::Array();
  }
  const std::vector<LineLayoutInfo> layout =
      BuildLineLayoutInfo(tokenized->tokens, index, original_lines.size());
  const std::string indent =
      ExpectedIndentForLine(layout, line, format_options.indent_unit);
  if (indent == original.content) {
    return llvm::json::Array();
  }

  const std::size_t content_end =
      original.end_offset - original.line_ending.size();
  llvm::json::Array edits;
  edits.emplace_back(TextEdit(
      tooling::LineRange{
          index.PositionAt(original.start_offset),
          index.PositionAt(content_end),
      },
      indent));
  return edits;
}

