llvm::json::Value LspServer::HandleCompletionItemResolve(
    const llvm::json::Object* params) {
  if (params == nullptr) {
    return llvm::json::Object();
  }

  llvm::json::Object item = *params;
  const auto* data = params->getObject("data");
  if (data == nullptr) {
    return item;
  }
  const auto symbol_id = GetString(*data, "symbolId");
  const auto uri = GetString(*data, "uri");
  if (!symbol_id.has_value() || !uri.has_value()) {
    return item;
  }
  const auto path = tooling::FileUriToPath(*uri);
  if (!path.has_value()) {
    return item;
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr) {
    return item;
  }
  const auto* symbol =
      project->snapshot.language_service.SymbolById(*symbol_id);
  if (symbol == nullptr ||
      tooling::PathKey(symbol->selection_range.file) != tooling::PathKey(*path)) {
    return item;
  }

  item["detail"] = CompletionDetailForSymbol(*symbol);
  if (!symbol->signature_label.empty() || !symbol->documentation.empty()) {
    item["documentation"] = CompletionDocumentationForSymbol(*symbol);
  }
  return item;
}

llvm::json::Value LspServer::HandleTextDocumentDiagnostic(
    const llvm::json::Object* params) {
  const auto path = PathFromTextDocument(params);
  if (!path.has_value()) {
    return FullDiagnosticReport(llvm::json::Array());
  }
  return DiagnosticReportForPath(*path, PreviousDiagnosticResultId(params));
}

llvm::json::Value LspServer::HandleWorkspaceDiagnostic(
    const llvm::json::Object* params) {
  const auto previous_result_ids = PreviousWorkspaceResultIds(params);
  std::map<std::string, std::filesystem::path> paths_by_key;
  for (const auto& overlay : documents_.Overlays()) {
    paths_by_key.emplace(tooling::PathKey(overlay.path), overlay.path);
  }
  for (const auto& project : ProjectSnapshots()) {
    for (const auto& module : project->snapshot.modules) {
      for (const auto& item : module.items) {
        const auto* span = SpanForItem(item);
        if (span == nullptr) {
          continue;
        }
        const std::filesystem::path path(span->file);
        paths_by_key.emplace(tooling::PathKey(path), path);
      }
    }
    for (const auto& diagnostic : project->snapshot.diagnostics) {
      if (!diagnostic.span.has_value()) {
        continue;
      }
      const std::filesystem::path path(diagnostic.span->file);
      paths_by_key.emplace(tooling::PathKey(path), path);
    }
  }

  llvm::json::Array items;
  DiagnosticTextCache text_cache;
  for (const auto& [_, path] : paths_by_key) {
    items.emplace_back(WorkspaceDiagnosticReportForPath(path,
                                                        previous_result_ids,
                                                        &text_cache));
  }

  llvm::json::Object result;
  result["items"] = std::move(items);
  return result;
}

llvm::json::Value LspServer::HandleCodeAction(
    const llvm::json::Object* params) {
  if (params == nullptr) {
    return llvm::json::Array();
  }
  const auto uri = TextDocumentUri(params);
  if (!uri.has_value()) {
    return llvm::json::Array();
  }
  const auto* context = params->getObject("context");
  if (!CodeActionContextAllowsQuickfix(context)) {
    return llvm::json::Array();
  }
  const auto* diagnostics =
      context != nullptr ? context->getArray("diagnostics") : nullptr;
  if (diagnostics == nullptr) {
    return llvm::json::Array();
  }

  llvm::json::Array actions;
  for (const auto& diag_value : *diagnostics) {
    const auto* diag = diag_value.getAsObject();
    if (diag == nullptr) {
      continue;
    }
    const auto* data = diag->getObject("data");
    const auto* fixits = data != nullptr ? data->getArray("fixits") : nullptr;
    if (fixits == nullptr) {
      continue;
    }
    for (const auto& fixit_value : *fixits) {
      const auto* fixit = fixit_value.getAsObject();
      if (fixit == nullptr) {
        continue;
      }
      const auto title = GetString(*fixit, "title").value_or("Apply fix");
      const auto fix_uri = GetString(*fixit, "uri").value_or(*uri);
      const auto new_text = GetString(*fixit, "newText");
      const auto range = RangeFromJson(fixit->getObject("range"));
      const auto fix_path = tooling::FileUriToPath(fix_uri);
      if (!new_text.has_value() || !range.has_value() ||
          !fix_path.has_value()) {
        continue;
      }
      std::error_code ec;
      const bool has_text =
          documents_.FindByPath(*fix_path).has_value() ||
          std::filesystem::exists(*fix_path, ec);
      if (!has_text) {
        continue;
      }
      const std::string fix_text = TextForPath(*fix_path);
      tooling::LineIndex fix_index(fix_text);
      if (!ValidatedByteOffsetsForRange(fix_index, *range).has_value()) {
        continue;
      }

      llvm::json::Object action;
      action["title"] = title;
      action["kind"] = "quickfix";
      llvm::json::Array action_diagnostics;
      action_diagnostics.emplace_back(diag_value);
      action["diagnostics"] = std::move(action_diagnostics);
      action["edit"] = WorkspaceEditForFixIt(fix_uri, *range, *new_text);
      action["data"] = CodeActionDataForFixIt(fix_uri, *range, *new_text);
      actions.emplace_back(std::move(action));
    }
  }
  return actions;
}

llvm::json::Value LspServer::HandleCodeActionResolve(
    const llvm::json::Object* params) {
  if (params == nullptr) {
    return nullptr;
  }

  llvm::json::Object action(*params);
  if (action.getObject("edit") != nullptr) {
    return llvm::json::Value(std::move(action));
  }
  const auto* data = action.getObject("data");
  const auto uri = data != nullptr ? GetString(*data, "uri") : std::nullopt;
  const auto new_text =
      data != nullptr ? GetString(*data, "newText") : std::nullopt;
  const auto range =
      data != nullptr ? RangeFromJson(data->getObject("range")) : std::nullopt;
  const auto path = uri.has_value() ? tooling::FileUriToPath(*uri)
                                    : std::nullopt;
  if (uri.has_value() && new_text.has_value() && range.has_value() &&
      path.has_value()) {
    std::error_code ec;
    const bool has_text =
        documents_.FindByPath(*path).has_value() ||
        std::filesystem::exists(*path, ec);
    const std::string text = has_text ? TextForPath(*path) : "";
    tooling::LineIndex index(text);
    if (has_text && ValidatedByteOffsetsForRange(index, *range).has_value()) {
      action["edit"] = WorkspaceEditForFixIt(*uri, *range, *new_text);
    }
  }
  return llvm::json::Value(std::move(action));
}

llvm::json::Value LspServer::HandleCodeLens(const llvm::json::Object* params) {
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
  llvm::json::Array lenses;
  for (const auto* symbol :
       project->snapshot.language_service.SymbolsInFile(*path)) {
    if (!SupportsReferenceCodeLens(*symbol)) {
      continue;
    }
    lenses.emplace_back(CodeLensForSymbol(*symbol, index));
  }
  return lenses;
}

llvm::json::Value LspServer::HandleCodeLensResolve(
    const llvm::json::Object* params) {
  if (params == nullptr) {
    return nullptr;
  }
  llvm::json::Object lens(*params);
  const auto* data = params->getObject("data");
  const auto symbol_id =
      data != nullptr ? GetString(*data, "symbolId") : std::nullopt;
  const auto uri = data != nullptr ? GetString(*data, "uri") : std::nullopt;
  if (!symbol_id.has_value() || !uri.has_value()) {
    return lens;
  }
  const auto path = tooling::FileUriToPath(*uri);
  const auto project = path.has_value() ? SnapshotForPath(*path) : nullptr;
  if (project == nullptr) {
    return lens;
  }
  const auto* symbol =
      project->snapshot.language_service.SymbolById(*symbol_id);
  if (symbol == nullptr ||
      tooling::PathKey(symbol->selection_range.file) != tooling::PathKey(*path) ||
      !SupportsReferenceCodeLens(*symbol)) {
    return lens;
  }

  llvm::json::Array locations =
      ReferenceLocationsForSymbol(*symbol, false);
  const std::size_t reference_count = locations.size();
  const std::string text = TextForPath(symbol->selection_range.file);
  tooling::LineIndex index(text);
  const tooling::LineRange selection =
      index.RangeFor(symbol->selection_range);

  llvm::json::Array args;
  args.emplace_back(*uri);
  args.emplace_back(PositionJson(selection.start));
  args.emplace_back(std::move(locations));

  llvm::json::Object command;
  command["title"] = ReferenceCountTitle(reference_count);
  command["command"] = std::string(SHOW_REFERENCES_COMMAND);
  command["arguments"] = std::move(args);
  lens["command"] = std::move(command);
  return lens;
}

llvm::json::Value LspServer::HandleWillChangeFiles(
    const llvm::json::Object* params) {
  (void)params;
  llvm::json::Object edit;
  edit["changes"] = llvm::json::Object();
  return edit;
}

llvm::json::Value LspServer::HandlePrepareRename(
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
  const auto* reference =
      project->snapshot.language_service.ReferenceAt(*path, *offset);
  if (reference == nullptr) {
    return nullptr;
  }
  const auto* symbol =
      project->snapshot.language_service.SymbolById(reference->symbol_id);
  if (symbol == nullptr || symbol->name.empty()) {
    return nullptr;
  }
  const auto rename_span =
      RenameSpanForReference(*path, text, *symbol, *reference);
  if (!rename_span.has_value() ||
      !PositionInRange(*offset, rename_span->start_offset,
                       rename_span->end_offset)) {
    return nullptr;
  }

  llvm::json::Object result;
  result["range"] = RangeJson(index.RangeFor(*rename_span));
  result["placeholder"] = symbol->name;
  return result;
}

llvm::json::Value LspServer::HandleRename(const llvm::json::Object* params) {
  if (params == nullptr) {
    return llvm::json::Object{{"changes", llvm::json::Object()}};
  }
  const auto path = PathFromTextDocument(params);
  const auto position = PositionParam(params);
  if (!path.has_value() || !position.has_value()) {
    return llvm::json::Object{{"changes", llvm::json::Object()}};
  }
  const auto new_name = GetString(*params, "newName");
  if (!new_name.has_value() || !IsValidRenameName(*new_name)) {
    return llvm::json::Object{{"changes", llvm::json::Object()}};
  }
  const auto project = SnapshotForPath(*path);
  if (project == nullptr) {
    return llvm::json::Object{{"changes", llvm::json::Object()}};
  }

  const std::string text = TextForPath(*path);
  tooling::LineIndex index(text);
  const auto offset = ValidatedByteOffsetAt(index, *position);
  if (!offset.has_value()) {
    return llvm::json::Object{{"changes", llvm::json::Object()}};
  }
  const auto* reference =
      project->snapshot.language_service.ReferenceAt(*path, *offset);
  if (reference == nullptr) {
    return llvm::json::Object{{"changes", llvm::json::Object()}};
  }
  const auto* symbol =
      project->snapshot.language_service.SymbolById(reference->symbol_id);
  if (symbol == nullptr || symbol->name.empty()) {
    return llvm::json::Object{{"changes", llvm::json::Object()}};
  }
  const auto initial_span =
      RenameSpanForReference(*path, text, *symbol, *reference);
  if (!initial_span.has_value() ||
      !PositionInRange(*offset, initial_span->start_offset,
                       initial_span->end_offset)) {
    return llvm::json::Object{{"changes", llvm::json::Object()}};
  }

  std::map<std::string, llvm::json::Array> changes_by_uri;
  // Cache file text/index per file: a symbol commonly has many references in
  // the same file, and re-reading + re-indexing per reference is O(refs*size).
  std::unordered_map<std::string, tooling::LineIndex> index_by_file;
  for (const auto* ref :
       project->snapshot.language_service.ReferencesForSymbol(symbol->id,
                                                              true)) {
    if (ref == nullptr) {
      continue;
    }
    const std::filesystem::path file(ref->range.file);
    const std::string file_key = tooling::PathKey(file);
    auto index_it = index_by_file.find(file_key);
    if (index_it == index_by_file.end()) {
      index_it =
          index_by_file.emplace(file_key, tooling::LineIndex(TextForPath(file)))
              .first;
    }
    const tooling::LineIndex& file_index = index_it->second;
    const auto rename_span =
        RenameSpanForReference(file, file_index.text(), *symbol, *ref);
    if (!rename_span.has_value()) {
      // Refuse to emit a partial rename: renaming only some occurrences would
      // silently produce broken code. Signal "nothing changed" instead.
      return llvm::json::Object{{"changes", llvm::json::Object()}};
    }
    const std::string uri = tooling::PathToFileUri(file);
    changes_by_uri[uri].emplace_back(
        TextEdit(file_index.RangeFor(*rename_span), *new_name));
  }

  // Prefer the versioned `documentChanges` shape when the client supports it so
  // stale renames can be detected; otherwise fall back to the legacy `changes`
  // map.
  if (workspace_edit_document_changes_support_) {
    llvm::json::Array document_changes;
    for (auto& [uri, edits] : changes_by_uri) {
      llvm::json::Object text_document;
      text_document["uri"] = uri;
      if (const auto file = tooling::FileUriToPath(uri)) {
        if (const auto overlay = documents_.FindByPath(*file)) {
          text_document["version"] = overlay->version;
        } else {
          text_document["version"] = nullptr;
        }
      } else {
        text_document["version"] = nullptr;
      }
      llvm::json::Object entry;
      entry["textDocument"] = std::move(text_document);
      entry["edits"] = std::move(edits);
      document_changes.emplace_back(std::move(entry));
    }
    llvm::json::Object result;
    result["documentChanges"] = std::move(document_changes);
    return result;
  }

  llvm::json::Object changes;
  for (auto& [uri, edits] : changes_by_uri) {
    changes[uri] = std::move(edits);
  }
  llvm::json::Object result;
  result["changes"] = std::move(changes);
  return result;
}

