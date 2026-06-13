bool CaptureTargetProfileString(TargetProfileSetting& setting,
                                std::optional<std::string> value) {
  if (!value.has_value()) {
    return false;
  }

  setting.present = true;
  setting.raw_value = *value;
  if (value->empty()) {
    setting.valid = true;
    setting.value = std::nullopt;
    return true;
  }

  const auto parsed = project::ParseTargetProfile(*value);
  if (!parsed.has_value()) {
    setting.valid = false;
    setting.value = std::nullopt;
    return true;
  }

  setting.valid = true;
  setting.value = *parsed;
  return true;
}

TargetProfileSetting TargetProfileSettingFromSettings(
    const llvm::json::Object* settings) {
  TargetProfileSetting setting;
  if (settings == nullptr) {
    return setting;
  }

  if (CaptureTargetProfileString(
          setting,
          GetString(*settings, "ultraviolet.languageServer.targetProfile")) ||
      CaptureTargetProfileString(setting, GetString(*settings, "targetProfile"))) {
    return setting;
  }

  if (const auto* language_server = settings->getObject("languageServer")) {
    if (CaptureTargetProfileString(
            setting, GetString(*language_server, "targetProfile"))) {
      return setting;
    }
  }

  if (const auto* ultraviolet = settings->getObject("ultraviolet")) {
    if (CaptureTargetProfileString(
            setting, GetString(*ultraviolet, "targetProfile"))) {
      return setting;
    }
    if (const auto* language_server = ultraviolet->getObject("languageServer")) {
      if (CaptureTargetProfileString(
              setting, GetString(*language_server, "targetProfile"))) {
        return setting;
      }
    }
  }

  return setting;
}

TargetProfileSetting TargetProfileSettingFromConfiguration(
    const llvm::json::Object* params) {
  const auto* settings = params != nullptr ? params->getObject("settings")
                                           : nullptr;
  return TargetProfileSettingFromSettings(settings);
}

TargetProfileSetting TargetProfileSettingFromConfigurationResponse(
    const llvm::json::Object& message) {
  if (const auto* result_array = message.getArray("result")) {
    if (result_array->empty()) {
      return TargetProfileSetting();
    }
    return TargetProfileSettingFromSettings((*result_array)[0].getAsObject());
  }
  return TargetProfileSettingFromSettings(message.getObject("result"));
}

bool IsOpeningDelimiter(std::string_view lexeme) {
  return lexeme == "{" || lexeme == "[" || lexeme == "(";
}

bool IsClosingDelimiter(std::string_view lexeme) {
  return lexeme == "}" || lexeme == "]" || lexeme == ")";
}

bool DelimitersMatch(std::string_view opening, std::string_view closing) {
  return (opening == "{" && closing == "}") ||
         (opening == "[" && closing == "]") ||
         (opening == "(" && closing == ")");
}

bool ContainsOffset(ByteRange range, std::size_t offset) {
  return range.start <= offset && offset < range.end;
}

bool SameByteRange(ByteRange lhs, ByteRange rhs) {
  return lhs.start == rhs.start && lhs.end == rhs.end;
}

void AddDistinctRange(std::vector<ByteRange>& ranges, ByteRange range) {
  if (range.end <= range.start) {
    return;
  }
  for (const auto existing : ranges) {
    if (SameByteRange(existing, range)) {
      return;
    }
  }
  ranges.push_back(range);
}

std::vector<ByteRange> DelimitedByteRanges(
    const std::vector<lexer::Token>& tokens) {
  std::vector<const lexer::Token*> stack;
  std::vector<ByteRange> ranges;
  for (const auto& token : tokens) {
    if (token.kind != lexer::TokenKind::Punctuator) {
      continue;
    }
    if (IsOpeningDelimiter(token.lexeme)) {
      stack.push_back(&token);
      continue;
    }
    if (!IsClosingDelimiter(token.lexeme)) {
      continue;
    }
    for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
      if (!DelimitersMatch((*it)->lexeme, token.lexeme)) {
        continue;
      }
      const lexer::Token* opening = *it;
      ranges.push_back(ByteRange{
          opening->span.start_offset,
          token.span.end_offset,
      });
      stack.erase(std::next(it).base());
      break;
    }
  }
  return ranges;
}

llvm::json::Object LocationForSymbol(const analysis::LanguageSymbolInfo& symbol,
                                     const std::string& text) {
  tooling::LineIndex index(text);
  llvm::json::Object location;
  location["uri"] = tooling::PathToFileUri(symbol.selection_range.file);
  location["range"] = RangeJson(index.RangeFor(symbol.selection_range));
  return location;
}

llvm::json::Object LocationLinkForSymbol(
    const analysis::LanguageSymbolInfo& symbol,
    const std::string& target_text,
    const std::string& origin_text,
    const std::optional<core::Span>& origin_span) {
  tooling::LineIndex target_index(target_text);
  llvm::json::Object link;
  link["targetUri"] = tooling::PathToFileUri(symbol.range.file);
  link["targetRange"] = RangeJson(target_index.RangeFor(symbol.range));
  link["targetSelectionRange"] =
      RangeJson(target_index.RangeFor(symbol.selection_range));
  if (origin_span.has_value()) {
    tooling::LineIndex origin_index(origin_text);
    link["originSelectionRange"] =
        RangeJson(origin_index.RangeFor(*origin_span));
  }
  return link;
}

llvm::json::Value NavigationLocationForSymbol(
    const analysis::LanguageSymbolInfo& symbol,
    const std::string& target_text,
    const std::string& origin_text,
    const std::optional<core::Span>& origin_span,
    bool location_link_support) {
  if (!location_link_support) {
    return LocationForSymbol(symbol, target_text);
  }

  llvm::json::Array links;
  links.emplace_back(LocationLinkForSymbol(symbol, target_text, origin_text,
                                           origin_span));
  return links;
}

std::optional<core::Span> OriginSpanForPosition(
    const std::filesystem::path& path,
    std::string_view text,
    std::size_t offset,
    const analysis::LanguageReference* reference) {
  if (reference != nullptr) {
    return reference->range;
  }
  const auto word = WordAt(text, offset);
  if (!word.has_value()) {
    return std::nullopt;
  }

  core::Span span;
  span.file = path.string();
  span.start_offset = word->start;
  span.end_offset = word->end;
  return span;
}

bool ClientSupportsLocationLinks(const llvm::json::Object* params,
                                 llvm::StringRef feature_name) {
  const auto* capabilities =
      params != nullptr ? params->getObject("capabilities") : nullptr;
  const auto* text_document =
      capabilities != nullptr ? capabilities->getObject("textDocument")
                              : nullptr;
  const auto* feature = text_document != nullptr
                            ? text_document->getObject(feature_name)
                            : nullptr;
  if (feature == nullptr) {
    return false;
  }
  if (const auto value = feature->getBoolean("linkSupport")) {
    return *value;
  }
  return false;
}

bool ClientSupportsHierarchicalDocumentSymbols(
    const llvm::json::Object* params) {
  const auto* capabilities =
      params != nullptr ? params->getObject("capabilities") : nullptr;
  const auto* text_document =
      capabilities != nullptr ? capabilities->getObject("textDocument")
                              : nullptr;
  const auto* document_symbol =
      text_document != nullptr ? text_document->getObject("documentSymbol")
                               : nullptr;
  if (document_symbol == nullptr) {
    return false;
  }
  if (const auto value =
          document_symbol->getBoolean("hierarchicalDocumentSymbolSupport")) {
    return *value;
  }
  return false;
}

bool ClientSupportsCompletionSnippets(const llvm::json::Object* params) {
  const auto* capabilities =
      params != nullptr ? params->getObject("capabilities") : nullptr;
  const auto* text_document =
      capabilities != nullptr ? capabilities->getObject("textDocument")
                              : nullptr;
  const auto* completion =
      text_document != nullptr ? text_document->getObject("completion")
                               : nullptr;
  const auto* completion_item =
      completion != nullptr ? completion->getObject("completionItem")
                            : nullptr;
  if (completion_item == nullptr) {
    return false;
  }
  if (const auto value = completion_item->getBoolean("snippetSupport")) {
    return *value;
  }
  return false;
}

bool ClientSupportsWatchedFileDynamicRegistration(
    const llvm::json::Object* params) {
  const auto* capabilities =
      params != nullptr ? params->getObject("capabilities") : nullptr;
  const auto* workspace =
      capabilities != nullptr ? capabilities->getObject("workspace") : nullptr;
  const auto* watched_files =
      workspace != nullptr ? workspace->getObject("didChangeWatchedFiles")
                           : nullptr;
  if (watched_files == nullptr) {
    return false;
  }
  if (const auto value =
          watched_files->getBoolean("dynamicRegistration")) {
    return *value;
  }
  return false;
}

bool ClientSupportsWorkspaceConfiguration(const llvm::json::Object* params) {
  const auto* capabilities =
      params != nullptr ? params->getObject("capabilities") : nullptr;
  const auto* workspace =
      capabilities != nullptr ? capabilities->getObject("workspace") : nullptr;
  if (workspace == nullptr) {
    return false;
  }
  if (const auto value = workspace->getBoolean("configuration")) {
    return *value;
  }
  return false;
}

bool ClientSupportsWorkspaceRefresh(const llvm::json::Object* params,
                                    llvm::StringRef capability) {
  const auto* capabilities =
      params != nullptr ? params->getObject("capabilities") : nullptr;
  const auto* workspace =
      capabilities != nullptr ? capabilities->getObject("workspace") : nullptr;
  const auto* feature =
      workspace != nullptr ? workspace->getObject(capability) : nullptr;
  if (feature == nullptr) {
    return false;
  }
  if (const auto value = feature->getBoolean("refreshSupport")) {
    return *value;
  }
  return false;
}

bool ClientAllowsUtf16PositionEncoding(const llvm::json::Object* params) {
  const auto* capabilities =
      params != nullptr ? params->getObject("capabilities") : nullptr;
  const auto* general =
      capabilities != nullptr ? capabilities->getObject("general") : nullptr;
  const auto* encodings =
      general != nullptr ? general->getArray("positionEncodings") : nullptr;
  if (encodings == nullptr) {
    return true;
  }
  for (const auto& encoding_value : *encodings) {
    if (const auto encoding = encoding_value.getAsString()) {
      if (*encoding == "utf-16") {
        return true;
      }
    }
  }
  return false;
}

