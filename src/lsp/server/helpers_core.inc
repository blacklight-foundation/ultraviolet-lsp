llvm::json::Object JsonRpcBase() {
  llvm::json::Object out;
  out["jsonrpc"] = "2.0";
  return out;
}

constexpr std::size_t kSemanticTokenResultCacheLimit = 128;

// Coalescing window for project analyses: a burst of edits within this window
// collapses into a single re-analysis instead of one per keystroke.
constexpr int kAnalysisDebounceMilliseconds = 100;

bool HasJsonRpcVersion(const llvm::json::Object& message) {
  const auto version = message.getString("jsonrpc");
  return version.has_value() && *version == "2.0";
}

bool IsJsonRpcRequestId(const llvm::json::Value& id) {
  // JSON-RPC 2.0 ids are a string or a number. `null` is reserved for error
  // responses to unparseable requests and is not a valid request id.
  return id.getAsString().has_value() || id.getAsInteger().has_value();
}

std::optional<std::string> TextDocumentUri(const llvm::json::Object* params) {
  if (params == nullptr) {
    return std::nullopt;
  }
  const auto* text_document = params->getObject("textDocument");
  if (text_document == nullptr) {
    return std::nullopt;
  }
  return GetString(*text_document, "uri");
}

std::optional<tooling::LinePosition> PositionParam(
    const llvm::json::Object* params) {
  if (params == nullptr) {
    return std::nullopt;
  }
  const auto* position = params->getObject("position");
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

bool IsIdentByte(unsigned char ch) {
  return std::isalnum(ch) != 0 || ch == '_' || ch >= 0x80;
}

struct WordRange {
  std::size_t start = 0;
  std::size_t end = 0;
  std::string text;
};

struct ByteRange {
  std::size_t start = 0;
  std::size_t end = 0;
};

struct TextLine {
  std::string content;
  std::string line_ending;
  std::size_t start_offset = 0;
  std::size_t end_offset = 0;
};

struct LineLayoutInfo {
  int brace_delta = 0;
  bool starts_with_closing_brace = false;
  bool has_significant_token = false;
};

std::optional<lexer::LexerOutput> TokenizeText(
    const std::filesystem::path& path,
    const std::string& text);

llvm::json::Object TextEdit(const tooling::LineRange& range,
                            std::string new_text);

bool IsUtf8Continuation(unsigned char ch) {
  return (ch & 0xC0) == 0x80;
}

std::optional<WordRange> WordAt(std::string_view text, std::size_t offset) {
  if (text.empty()) {
    return std::nullopt;
  }
  std::size_t pos = std::min(offset, text.size() - 1);
  // Snap to a UTF-8 lead byte so a cursor that lands inside a multi-byte
  // character never starts the scan mid-codepoint.
  while (pos > 0 && IsUtf8Continuation(static_cast<unsigned char>(text[pos]))) {
    --pos;
  }
  if (!IsIdentByte(static_cast<unsigned char>(text[pos])) && pos > 0 &&
      IsIdentByte(static_cast<unsigned char>(text[pos - 1]))) {
    --pos;
  }
  if (!IsIdentByte(static_cast<unsigned char>(text[pos]))) {
    return std::nullopt;
  }
  std::size_t start = pos;
  while (start > 0 &&
         IsIdentByte(static_cast<unsigned char>(text[start - 1]))) {
    --start;
  }
  std::size_t end = pos + 1;
  while (end < text.size() &&
         IsIdentByte(static_cast<unsigned char>(text[end]))) {
    ++end;
  }
  return WordRange{start, end, std::string(text.substr(start, end - start))};
}

std::vector<TextLine> SplitTextLines(std::string_view text) {
  std::vector<TextLine> lines;
  std::size_t line_start = 0;
  std::size_t offset = 0;
  while (offset < text.size()) {
    if (text[offset] == '\r' && offset + 1 < text.size() &&
        text[offset + 1] == '\n') {
      lines.push_back(TextLine{
          std::string(text.substr(line_start, offset - line_start)),
          "\r\n",
          line_start,
          offset + 2,
      });
      offset += 2;
      line_start = offset;
      continue;
    }
    if (text[offset] == '\n') {
      lines.push_back(TextLine{
          std::string(text.substr(line_start, offset - line_start)),
          "\n",
          line_start,
          offset + 1,
      });
      ++offset;
      line_start = offset;
      continue;
    }
    ++offset;
  }

  if (line_start < text.size() || text.empty()) {
    lines.push_back(TextLine{
        std::string(text.substr(line_start)),
        "",
        line_start,
        text.size(),
    });
  }
  return lines;
}

std::string_view TrimLeadingWhitespace(std::string_view line) {
  std::size_t start = 0;
  while (start < line.size() && (line[start] == ' ' || line[start] == '\t')) {
    ++start;
  }
  return line.substr(start);
}

std::string_view TrimTrailingWhitespace(std::string_view line) {
  std::size_t end = line.size();
  while (end > 0 && (line[end - 1] == ' ' || line[end - 1] == '\t')) {
    --end;
  }
  return line.substr(0, end);
}

std::string_view TrimOuterWhitespace(std::string_view line) {
  return TrimTrailingWhitespace(TrimLeadingWhitespace(line));
}

std::vector<LineLayoutInfo> BuildLineLayoutInfo(
    const std::vector<lexer::Token>& tokens,
    const tooling::LineIndex& index,
    std::size_t line_count) {
  std::vector<LineLayoutInfo> lines(line_count);
  for (const auto& token : tokens) {
    if (token.kind == lexer::TokenKind::Newline ||
        token.kind == lexer::TokenKind::Eof) {
      continue;
    }

    const std::size_t line = index.PositionAt(token.span.start_offset).line;
    if (line >= lines.size()) {
      continue;
    }

    LineLayoutInfo& info = lines[line];
    const bool first = !info.has_significant_token;
    info.has_significant_token = true;
    if (token.kind != lexer::TokenKind::Punctuator) {
      continue;
    }
    if (token.lexeme == "{") {
      ++info.brace_delta;
    } else if (token.lexeme == "}") {
      --info.brace_delta;
      if (first) {
        info.starts_with_closing_brace = true;
      }
    }
  }
  return lines;
}

std::string JoinTextLines(const std::vector<TextLine>& lines) {
  std::string out;
  for (const auto& line : lines) {
    out += line.content;
    out += line.line_ending;
  }
  return out;
}

struct FormatOptions {
  std::string indent_unit = "    ";  // four spaces, matching the default editor
};

std::string RepeatIndent(const std::string& unit, int depth) {
  std::string out;
  for (int i = 0; i < depth; ++i) {
    out += unit;
  }
  return out;
}

FormatOptions FormatOptionsFromParams(const llvm::json::Object* params) {
  FormatOptions options;
  const auto* json = params != nullptr ? params->getObject("options") : nullptr;
  if (json == nullptr) {
    return options;
  }
  const bool insert_spaces = json->getBoolean("insertSpaces").value_or(true);
  std::int64_t tab_size = GetInteger(*json, "tabSize").value_or(4);
  if (tab_size <= 0) {
    tab_size = 4;
  }
  options.indent_unit =
      insert_spaces ? std::string(static_cast<std::size_t>(tab_size), ' ')
                    : std::string("\t");
  return options;
}

std::optional<std::string> FormatUltravioletText(
    const std::filesystem::path& path,
    const std::string& text,
    const FormatOptions& options = FormatOptions{}) {
  const auto tokenized = TokenizeText(path, text);
  if (!tokenized.has_value()) {
    return std::nullopt;
  }

  std::vector<TextLine> lines = SplitTextLines(text);
  if (lines.empty()) {
    return text;
  }

  tooling::LineIndex index(text);
  const std::vector<LineLayoutInfo> layout =
      BuildLineLayoutInfo(tokenized->tokens, index, lines.size());
  int brace_depth = 0;
  for (std::size_t line_index = 0; line_index < lines.size(); ++line_index) {
    TextLine& line = lines[line_index];
    const std::string trimmed(TrimOuterWhitespace(line.content));
    if (trimmed.empty()) {
      line.content.clear();
    } else {
      int indent_depth = brace_depth;
      if (layout[line_index].starts_with_closing_brace && indent_depth > 0) {
        --indent_depth;
      }
      line.content.assign(RepeatIndent(options.indent_unit, indent_depth));
      line.content.append(trimmed);
    }
    brace_depth = std::max(0, brace_depth + layout[line_index].brace_delta);
  }
  return JoinTextLines(lines);
}

std::optional<std::pair<std::size_t, std::size_t>> FormatLineSelection(
    std::size_t line_count,
    const tooling::LineRange& range) {
  if (line_count == 0) {
    return std::nullopt;
  }

  const std::size_t start_line = std::min(range.start.line, line_count - 1);
  std::size_t end_line = range.end.line;
  if (range.end.character == 0 && end_line > 0) {
    --end_line;
  }
  end_line = std::min(end_line, line_count - 1);
  if (end_line < start_line) {
    end_line = start_line;
  }
  return std::pair<std::size_t, std::size_t>{start_line, end_line};
}

std::string LineSliceText(const std::vector<TextLine>& lines,
                          std::size_t start_line,
                          std::size_t end_line) {
  std::string out;
  for (std::size_t line = start_line; line <= end_line; ++line) {
    out += lines[line].content;
    out += lines[line].line_ending;
  }
  return out;
}

std::string ExpectedIndentForLine(const std::vector<LineLayoutInfo>& layout,
                                  std::size_t line,
                                  const std::string& indent_unit = "    ") {
  int brace_depth = 0;
  for (std::size_t index = 0; index < line && index < layout.size(); ++index) {
    brace_depth = std::max(0, brace_depth + layout[index].brace_delta);
  }
  if (line < layout.size() && layout[line].starts_with_closing_brace &&
      brace_depth > 0) {
    --brace_depth;
  }
  return RepeatIndent(indent_unit, brace_depth);
}

