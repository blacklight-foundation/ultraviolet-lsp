int CompletionKindForSymbol(analysis::LanguageSymbolKind kind) {
  switch (kind) {
    case analysis::LanguageSymbolKind::Function:
      return 3;
    case analysis::LanguageSymbolKind::Method:
      return 2;
    case analysis::LanguageSymbolKind::Record:
    case analysis::LanguageSymbolKind::Class:
      return 7;
    case analysis::LanguageSymbolKind::Enum:
      return 13;
    case analysis::LanguageSymbolKind::Field:
      return 5;
    case analysis::LanguageSymbolKind::EnumMember:
      return 20;
    case analysis::LanguageSymbolKind::Variable:
    case analysis::LanguageSymbolKind::Parameter:
      return 6;
    case analysis::LanguageSymbolKind::Constant:
      return 21;
    case analysis::LanguageSymbolKind::Modal:
    case analysis::LanguageSymbolKind::TypeAlias:
    case analysis::LanguageSymbolKind::State:
      return 25;
    case analysis::LanguageSymbolKind::Module:
      return 9;
  }
  return 1;
}

std::string CompletionDetailForSymbol(
    const analysis::LanguageSymbolInfo& symbol) {
  if (!symbol.signature_label.empty()) {
    return symbol.signature_label;
  }
  if (!symbol.detail.empty()) {
    return symbol.detail;
  }
  return analysis::LanguageSymbolKindName(symbol.kind);
}

llvm::json::Object CompletionDocumentationForSymbol(
    const analysis::LanguageSymbolInfo& symbol) {
  std::string markdown;
  if (!symbol.signature_label.empty()) {
    markdown += "```ultraviolet\n";
    markdown += symbol.signature_label;
    markdown += "\n```";
  }
  if (!symbol.documentation.empty()) {
    if (!markdown.empty()) {
      markdown += "\n";
    }
    markdown += symbol.documentation;
  }

  llvm::json::Object documentation;
  documentation["kind"] = "markdown";
  documentation["value"] = std::move(markdown);
  return documentation;
}

llvm::json::Object CompletionDataForSymbol(
    const analysis::LanguageSymbolInfo& symbol) {
  llvm::json::Object data;
  data["symbolId"] = symbol.id;
  data["uri"] = tooling::PathToFileUri(symbol.selection_range.file);
  return data;
}

llvm::json::Object InlayHintDataForParameter(
    const std::filesystem::path& path,
    const analysis::LanguageSymbolInfo& symbol,
    std::size_t parameter_index) {
  llvm::json::Object data;
  data["uri"] = tooling::PathToFileUri(path);
  data["symbolUri"] = tooling::PathToFileUri(symbol.selection_range.file);
  data["symbolId"] = symbol.id;
  data["parameterIndex"] = static_cast<std::int64_t>(parameter_index);
  return data;
}

llvm::json::Object InlayHintTooltipForParameter(
    const analysis::LanguageSymbolInfo& symbol,
    const analysis::LanguageParameterInfo& parameter) {
  std::string markdown;
  if (!symbol.signature_label.empty()) {
    markdown += "```ultraviolet\n";
    markdown += symbol.signature_label;
    markdown += "\n```";
  } else {
    markdown += "`";
    markdown += symbol.qualified_name;
    markdown += "`";
  }
  const std::string parameter_label =
      parameter.label.empty() ? parameter.name : parameter.label;
  if (!parameter_label.empty()) {
    markdown += "\nParameter: `";
    markdown += parameter_label;
    markdown += "`";
  }

  llvm::json::Object tooltip;
  tooltip["kind"] = "markdown";
  tooltip["value"] = std::move(markdown);
  return tooltip;
}

std::vector<std::string> SplitModulePathString(std::string_view path) {
  std::vector<std::string> parts;
  std::size_t start = 0;
  while (start <= path.size()) {
    const std::size_t separator = path.find("::", start);
    if (separator == std::string_view::npos) {
      parts.emplace_back(path.substr(start));
      break;
    }
    parts.emplace_back(path.substr(start, separator - start));
    start = separator + 2;
  }
  return parts;
}

bool ModulePathStartsWith(const ast::ModulePath& path,
                          const ast::ModulePath& prefix) {
  if (prefix.size() > path.size()) {
    return false;
  }
  return std::equal(prefix.begin(), prefix.end(), path.begin());
}

std::optional<ast::ModulePath> CurrentModulePathForFile(
    const tooling::AnalysisSnapshot& snapshot,
    const std::filesystem::path& path) {
  for (const auto& module : snapshot.modules) {
    for (const auto& item : module.items) {
      const core::Span* span = SpanForItem(item);
      if (span != nullptr &&
          tooling::PathKey(span->file) == tooling::PathKey(path)) {
        return module.path;
      }
    }
  }
  return std::nullopt;
}

std::size_t LineStartOffset(std::string_view text, std::size_t offset) {
  offset = std::min(offset, text.size());
  if (offset == 0) {
    return 0;
  }
  const std::size_t newline = text.rfind('\n', offset - 1);
  return newline == std::string_view::npos ? 0 : newline + 1;
}

bool IsModuleImportDirective(const lexer::Token& token) {
  return token.lexeme == "using" || token.lexeme == "import";
}

std::optional<ModuleCompletionContext> ModuleCompletionContextAt(
    const tooling::AnalysisSnapshot& snapshot,
    const std::filesystem::path& path,
    const std::string& text,
    const tooling::LineIndex& index,
    const std::vector<lexer::Token>& tokens,
    std::size_t offset) {
  if (!snapshot.project.has_value()) {
    return std::nullopt;
  }
  const auto current_module = CurrentModulePathForFile(snapshot, path);
  if (!current_module.has_value()) {
    return std::nullopt;
  }

  const std::size_t line_start = LineStartOffset(text, offset);
  std::optional<std::size_t> directive_index;
  std::string directive;
  for (std::size_t token_index = 0; token_index < tokens.size(); ++token_index) {
    const lexer::Token& token = tokens[token_index];
    if (token.kind == lexer::TokenKind::Eof ||
        token.span.start_offset > offset) {
      break;
    }
    if (token.span.end_offset <= line_start) {
      continue;
    }
    if (token.kind == lexer::TokenKind::Newline) {
      break;
    }
    if (IsModuleImportDirective(token)) {
      directive_index = token_index;
      directive = token.lexeme;
    }
  }
  if (!directive_index.has_value() ||
      offset <= tokens[*directive_index].span.end_offset) {
    return std::nullopt;
  }

  ast::ModulePath completed_path;
  const lexer::Token* active_identifier = nullptr;
  bool in_using_list = false;
  for (std::size_t token_index = *directive_index + 1;
       token_index < tokens.size();
       ++token_index) {
    const lexer::Token& token = tokens[token_index];
    if (token.kind == lexer::TokenKind::Eof ||
        token.kind == lexer::TokenKind::Newline ||
        token.span.start_offset > offset) {
      break;
    }
    if (token.span.end_offset <= line_start) {
      continue;
    }
    if (token.lexeme == "as" || token.lexeme == "}" ||
        token.lexeme == "*") {
      return std::nullopt;
    }
    if (token.lexeme == "{") {
      if (directive != "using" || completed_path.empty()) {
        return std::nullopt;
      }
      in_using_list = true;
      continue;
    }
    if (token.lexeme == ",") {
      if (!in_using_list) {
        return std::nullopt;
      }
      continue;
    }
    if (token.kind != lexer::TokenKind::Identifier) {
      continue;
    }
    if (offset >= token.span.start_offset &&
        offset <= token.span.end_offset) {
      active_identifier = &token;
      break;
    }
    if (token.span.end_offset <= offset) {
      if (!in_using_list) {
        completed_path.push_back(token.lexeme);
      }
    }
  }

  if (active_identifier != nullptr) {
    return ModuleCompletionContext{
        std::move(directive),
        *current_module,
        std::move(completed_path),
        active_identifier->lexeme,
        index.RangeFor(active_identifier->span),
    };
  }

