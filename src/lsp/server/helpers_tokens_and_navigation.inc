std::optional<lexer::LexerOutput> TokenizeText(
    const std::filesystem::path& path,
    const std::string& text) {
  std::vector<std::uint8_t> bytes(text.begin(), text.end());
  core::SourceLoadResult loaded =
      core::LoadSource(path.generic_string(), bytes);
  if (!loaded.source.has_value()) {
    return std::nullopt;
  }
  lexer::TokenizeDiagnosticResult tokenized =
      lexer::TokenizeWithDiagnostics(*loaded.source);
  return tokenized.output;
}

bool IsCallableSymbolKind(analysis::LanguageSymbolKind kind) {
  return kind == analysis::LanguageSymbolKind::Function ||
         kind == analysis::LanguageSymbolKind::Method;
}

bool SupportsCodeLensSymbolKind(analysis::LanguageSymbolKind kind) {
  return kind == analysis::LanguageSymbolKind::Function ||
         kind == analysis::LanguageSymbolKind::Method ||
         kind == analysis::LanguageSymbolKind::Record ||
         kind == analysis::LanguageSymbolKind::Enum ||
         kind == analysis::LanguageSymbolKind::Modal ||
         kind == analysis::LanguageSymbolKind::Class ||
         kind == analysis::LanguageSymbolKind::TypeAlias;
}

bool SupportsReferenceCodeLens(const analysis::LanguageSymbolInfo& symbol) {
  return symbol.include_in_outline && !symbol.is_local &&
         SupportsCodeLensSymbolKind(symbol.kind);
}

constexpr std::string_view SHOW_REFERENCES_COMMAND = "uv-lsp.showReferences";

std::string ReferenceCountTitle(std::size_t count) {
  if (count == 1) {
    return "1 reference";
  }
  return std::to_string(count) + " references";
}

llvm::json::Object CodeLensDataForSymbol(
    const analysis::LanguageSymbolInfo& symbol) {
  llvm::json::Object data;
  data["symbolId"] = symbol.id;
  data["uri"] = tooling::PathToFileUri(symbol.selection_range.file);
  return data;
}

llvm::json::Object CodeLensForSymbol(
    const analysis::LanguageSymbolInfo& symbol,
    const tooling::LineIndex& index) {
  llvm::json::Object lens;
  lens["range"] = RangeJson(index.RangeFor(symbol.selection_range));
  lens["data"] = CodeLensDataForSymbol(symbol);
  return lens;
}

std::optional<std::string> CompletionSnippetForSymbol(
    const analysis::LanguageSymbolInfo& symbol) {
  if (!IsCallableSymbolKind(symbol.kind) || symbol.signature_label.empty()) {
    return std::nullopt;
  }

  std::string snippet = symbol.name;
  snippet.push_back('(');
  for (std::size_t i = 0; i < symbol.parameters.size(); ++i) {
    if (i > 0) {
      snippet += ", ";
    }
    snippet += "${";
    snippet += std::to_string(i + 1);
    snippet += ':';
    snippet += EscapeCompletionSnippetText(
        CompletionPlaceholderText(symbol.parameters[i]));
    snippet += '}';
  }
  snippet += ")$0";
  return snippet;
}

bool IsTypeSymbolKind(analysis::LanguageSymbolKind kind) {
  return kind == analysis::LanguageSymbolKind::Record ||
         kind == analysis::LanguageSymbolKind::Class ||
         kind == analysis::LanguageSymbolKind::Enum ||
         kind == analysis::LanguageSymbolKind::Modal ||
         kind == analysis::LanguageSymbolKind::State ||
         kind == analysis::LanguageSymbolKind::TypeAlias;
}

bool IsTypeHierarchySymbolKind(analysis::LanguageSymbolKind kind) {
  return kind == analysis::LanguageSymbolKind::Class;
}

bool IsValidRenameName(std::string_view name) {
  if (name.empty()) {
    return false;
  }
  std::vector<std::uint8_t> bytes(name.begin(), name.end());
  core::SourceLoadResult loaded = core::LoadSource("<rename>", bytes);
  if (!loaded.source.has_value()) {
    return false;
  }
  lexer::IdentScanResult ident = lexer::ScanIdentToken(*loaded.source, 0);
  return ident.ok && ident.next == loaded.source->scalars.size() &&
         ident.kind == lexer::TokenKind::Identifier && ident.lexeme == name;
}

bool PositionInRange(std::size_t offset,
                     std::size_t start_offset,
                     std::size_t end_offset) {
  return offset >= start_offset && offset < end_offset;
}

bool SpanContains(const core::Span& outer, const core::Span& inner) {
  return tooling::PathKey(outer.file) == tooling::PathKey(inner.file) &&
         outer.start_offset <= inner.start_offset &&
         inner.end_offset <= outer.end_offset;
}

bool IsModulePathSeparator(const lexer::Token& token) {
  if (token.kind != lexer::TokenKind::Operator &&
      token.kind != lexer::TokenKind::Punctuator) {
    return false;
  }
  return token.lexeme == "::" || token.lexeme == "." || token.lexeme == ":";
}

std::optional<core::Span> ModulePathSpanForDocumentLink(
    const std::vector<lexer::Token>& tokens,
    const core::Span& item_span,
    const ast::ModulePath& module_path) {
  if (module_path.empty()) {
    return std::nullopt;
  }

  for (std::size_t token_index = 0; token_index < tokens.size();
       ++token_index) {
    const lexer::Token& first = tokens[token_index];
    if (first.kind != lexer::TokenKind::Identifier ||
        first.lexeme != module_path.front() || !SpanContains(item_span, first.span)) {
      continue;
    }

    std::size_t matched_index = token_index;
    std::size_t end_offset = first.span.end_offset;
    bool matched = true;
    for (std::size_t component_index = 1; component_index < module_path.size();
         ++component_index) {
      bool found_component = false;
      for (++matched_index; matched_index < tokens.size(); ++matched_index) {
        const lexer::Token& token = tokens[matched_index];
        if (!SpanContains(item_span, token.span)) {
          // Reached the end of the item without finding the next component:
          // the written path does not match this AST path.
          matched = false;
          break;
        }
        // Only path separators (`::`, `.`, `:`) may appear between components;
        // any other token means the next identifier is not a contiguous
        // continuation of this module path.
        if (IsModulePathSeparator(token)) {
          continue;
        }
        if (token.kind != lexer::TokenKind::Identifier ||
            token.lexeme != module_path[component_index]) {
          matched = false;
        } else {
          end_offset = token.span.end_offset;
        }
        found_component = true;
        break;
      }
      if (!found_component || !matched) {
        matched = false;
        break;
      }
    }
    if (!matched) {
      continue;
    }

    core::Span result = item_span;
    result.start_offset = first.span.start_offset;
    result.end_offset = end_offset;
    return result;
  }

  return std::nullopt;
}

std::optional<ModuleNavigationTarget> ModuleNavigationTargetAt(
    const tooling::AnalysisSnapshot& snapshot,
    const std::filesystem::path& path,
    const std::vector<lexer::Token>& tokens,
    std::size_t offset) {
  if (!snapshot.project.has_value()) {
    return std::nullopt;
  }

  const ModuleLookup lookup = BuildModuleLookup(*snapshot.project);
  for (const auto& module : snapshot.modules) {
    for (const auto& item : module.items) {
      const auto item_path = ModulePathForLinkItem(item);
      if (!item_path.has_value()) {
        continue;
      }
      const core::Span* item_span = std::visit(
          [](const auto& node) -> const core::Span* {
            if constexpr (requires { node.span; }) {
              return &node.span;
            }
            return nullptr;
          },
          item);
      if (item_span == nullptr ||
          tooling::PathKey(item_span->file) != tooling::PathKey(path)) {
        continue;
      }
      const auto origin_span =
          ModulePathSpanForDocumentLink(tokens, *item_span, *item_path);
      if (!origin_span.has_value() ||
          !PositionInRange(offset, origin_span->start_offset,
                           origin_span->end_offset)) {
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
      return ModuleNavigationTarget{*target, *origin_span,
                                    core::StringOfPath(*resolved)};
    }
  }
  return std::nullopt;
}

