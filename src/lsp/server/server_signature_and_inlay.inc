llvm::json::Value LspServer::HandleSignatureHelp(
    const llvm::json::Object* params) {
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
  const auto tokenized = TokenizeText(*path, text);
  if (!tokenized.has_value()) {
    return nullptr;
  }
  const auto context = CallContextAt(tokenized->tokens, *offset);
  if (!context.has_value()) {
    return nullptr;
  }

  const lexer::Token& callee = tokenized->tokens[context->callee_index];
  const auto* symbol = project->snapshot.language_service.ResolvedSymbolAt(
      *path, callee.span.start_offset);
  if (symbol == nullptr || !IsCallableSymbolKind(symbol->kind) ||
      symbol->signature_label.empty()) {
    return nullptr;
  }

  // Gather overloads: callable symbols that share the resolved symbol's
  // qualified name. The resolved symbol is always listed first so it remains
  // the default signature.
  std::vector<const analysis::LanguageSymbolInfo*> overloads{symbol};
  if (!symbol->qualified_name.empty()) {
    std::unordered_set<std::string> seen_labels{symbol->signature_label};
    for (const auto& candidate : project->snapshot.language_service.Symbols()) {
      if (&candidate == symbol || !IsCallableSymbolKind(candidate.kind) ||
          candidate.signature_label.empty() ||
          candidate.qualified_name != symbol->qualified_name ||
          !seen_labels.insert(candidate.signature_label).second) {
        continue;
      }
      overloads.push_back(&candidate);
    }
  }

  llvm::json::Array signatures;
  for (const auto* overload : overloads) {
    llvm::json::Array parameters;
    for (const auto& parameter : overload->parameters) {
      parameters.emplace_back(llvm::json::Object{{"label", parameter.label}});
    }
    llvm::json::Object signature;
    signature["label"] = overload->signature_label;
    signature["parameters"] = std::move(parameters);
    if (!overload->documentation.empty()) {
      signature["documentation"] = llvm::json::Object{
          {"kind", "markdown"},
          {"value", overload->documentation},
      };
    }
    signatures.emplace_back(std::move(signature));
  }

  // Pick the first overload that can hold the active argument, defaulting to the
  // resolved symbol; preserve the client's selection across a retrigger.
  std::size_t active_signature = 0;
  for (std::size_t i = 0; i < overloads.size(); ++i) {
    if (overloads[i]->parameters.size() > context->active_parameter) {
      active_signature = i;
      break;
    }
  }
  if (const auto* signature_context =
          params != nullptr ? params->getObject("context") : nullptr) {
    if (signature_context->getBoolean("isRetrigger").value_or(false)) {
      if (const auto* active_help =
              signature_context->getObject("activeSignatureHelp")) {
        if (const auto previous = GetInteger(*active_help, "activeSignature")) {
          if (*previous >= 0 &&
              static_cast<std::size_t>(*previous) < overloads.size()) {
            active_signature = static_cast<std::size_t>(*previous);
          }
        }
      }
    }
  }

  const analysis::LanguageSymbolInfo& active_symbol =
      *overloads[active_signature];
  const std::size_t active =
      active_symbol.parameters.empty()
          ? 0
          : std::min(context->active_parameter,
                     active_symbol.parameters.size() - 1);
  llvm::json::Object result;
  result["signatures"] = std::move(signatures);
  result["activeSignature"] = static_cast<std::int64_t>(active_signature);
  result["activeParameter"] = static_cast<std::int64_t>(active);
  return result;
}

llvm::json::Value LspServer::HandleInlayHint(
    const llvm::json::Object* params) {
  const auto path = PathFromTextDocument(params);
  if (!path.has_value()) {
    return llvm::json::Array();
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr) {
    return llvm::json::Array();
  }
  const std::string text = TextForPath(*path);
  tooling::LineIndex index(text);
  const auto tokenized = TokenizeText(*path, text);
  if (!tokenized.has_value()) {
    return llvm::json::Array();
  }

  std::size_t range_start = 0;
  std::size_t range_end = text.size();
  if (params != nullptr) {
    if (const auto range = RangeFromJson(params->getObject("range"))) {
      const auto offsets = ValidatedByteOffsetsForRange(index, *range);
      if (!offsets.has_value()) {
        return llvm::json::Array();
      }
      range_start = offsets->first;
      range_end = offsets->second;
    }
  }

  llvm::json::Array hints;
  const auto& tokens = tokenized->tokens;
  for (std::size_t i = 0; i < tokens.size(); ++i) {
    const lexer::Token& token = tokens[i];
    if (token.kind != lexer::TokenKind::Punctuator || token.lexeme != "(") {
      continue;
    }
    const auto callee_index = CalleeTokenIndex(tokens, i);
    if (!callee_index.has_value()) {
      continue;
    }
    const auto rparen = MatchingRightParen(tokens, i);
    if (!rparen.has_value()) {
      continue;
    }
    const auto* symbol = project->snapshot.language_service.ResolvedSymbolAt(
        *path, tokens[*callee_index].span.start_offset);
    if (symbol == nullptr || !IsCallableSymbolKind(symbol->kind) ||
        symbol->parameters.empty()) {
      continue;
    }
    const std::vector<std::size_t> arg_starts =
        ArgumentStartTokenIndices(tokens, i, *rparen);
    const std::size_t hint_count =
        std::min(arg_starts.size(), symbol->parameters.size());
    for (std::size_t arg_index = 0; arg_index < hint_count; ++arg_index) {
      const auto& parameter = symbol->parameters[arg_index];
      if (parameter.name.empty() || parameter.name == "_") {
        continue;
      }
      const lexer::Token& arg_token = tokens[arg_starts[arg_index]];
      if (arg_token.span.start_offset < range_start ||
          arg_token.span.start_offset >= range_end) {
        continue;
      }
      llvm::json::Object hint;
      hint["position"] =
          PositionJson(index.PositionAt(arg_token.span.start_offset));
      hint["label"] = parameter.name + ":";
      hint["kind"] = static_cast<std::int64_t>(2);
      hint["paddingRight"] = true;
      hint["data"] = InlayHintDataForParameter(*path, *symbol, arg_index);
      hints.emplace_back(std::move(hint));
    }
  }
  return hints;
}

llvm::json::Value LspServer::HandleInlayHintResolve(
    const llvm::json::Object* params) {
  if (params == nullptr) {
    return nullptr;
  }

  llvm::json::Object hint(*params);
  if (hint.get("tooltip") != nullptr) {
    return llvm::json::Value(std::move(hint));
  }

  const auto* data = hint.getObject("data");
  const auto uri = data != nullptr ? GetString(*data, "uri") : std::nullopt;
  const auto symbol_uri =
      data != nullptr ? GetString(*data, "symbolUri") : std::nullopt;
  const auto symbol_id =
      data != nullptr ? GetString(*data, "symbolId") : std::nullopt;
  const auto parameter_index =
      data != nullptr ? GetInteger(*data, "parameterIndex") : std::nullopt;
  const auto hint_position = PositionFromObject(hint.getObject("position"));
  if (!uri.has_value() || !symbol_uri.has_value() || !symbol_id.has_value() ||
      !parameter_index.has_value() || *parameter_index < 0) {
    return llvm::json::Value(std::move(hint));
  }

  const auto path = tooling::FileUriToPath(*uri);
  const auto symbol_path = tooling::FileUriToPath(*symbol_uri);
  if (!path.has_value() || !symbol_path.has_value() ||
      !hint_position.has_value()) {
    return llvm::json::Value(std::move(hint));
  }

  std::error_code exists_error;
  if (!documents_.FindByPath(*path).has_value() &&
      !std::filesystem::exists(*path, exists_error)) {
    return llvm::json::Value(std::move(hint));
  }

  const std::string origin_text = TextForPath(*path);
  tooling::LineIndex origin_index(origin_text);
  if (!ValidatedByteOffsetAt(origin_index, *hint_position).has_value()) {
    return llvm::json::Value(std::move(hint));
  }

  const auto project = SnapshotForPath(*path);
  if (project == nullptr) {
    return llvm::json::Value(std::move(hint));
  }
  const auto* symbol =
      project->snapshot.language_service.SymbolById(*symbol_id);
  const std::size_t index = static_cast<std::size_t>(*parameter_index);
  if (symbol == nullptr ||
      tooling::PathKey(symbol->selection_range.file) !=
          tooling::PathKey(*symbol_path) ||
      index >= symbol->parameters.size()) {
    return llvm::json::Value(std::move(hint));
  }

  hint["tooltip"] =
      InlayHintTooltipForParameter(*symbol, symbol->parameters[index]);
  return llvm::json::Value(std::move(hint));
}
