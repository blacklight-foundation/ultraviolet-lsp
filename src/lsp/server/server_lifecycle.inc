LspServer::LspServer(LspServerOptions options)
    : server_options_(std::move(options)) {
  if (server_options_.log_file.has_value()) {
    log_.open(*server_options_.log_file, std::ios::app);
  }
  analysis_worker_ = std::thread([this]() { AnalysisWorkerLoop(); });
}

LspServer::~LspServer() {
  StopAnalysisWorker();
}

int LspServer::Run() {
  Log("server start");
  while (running_) {
    JsonRpcReadResult read_result = rpc_.ReadMessage();
    if (read_result.status == JsonRpcReadStatus::EndOfStream) {
      break;
    }
    if (read_result.status == JsonRpcReadStatus::MessageTooLarge) {
      Log("JSON-RPC message too large: " + read_result.error_message);
      SendError(llvm::json::Value(nullptr), -32700, "Message too large");
      break;
    }
    if (read_result.status == JsonRpcReadStatus::ParseError) {
      Log("JSON parse error: " + read_result.error_message);
      SendError(llvm::json::Value(nullptr), -32700, "Parse error");
      continue;
    }
    const auto* object = read_result.message->getAsObject();
    if (object == nullptr) {
      SendError(llvm::json::Value(nullptr), -32600, "Invalid Request");
      continue;
    }
    HandleMessage(*object);
  }
  StopAnalysisWorker();
  Log("server stop");
  return shutdown_requested_ ? 0 : 1;
}

void LspServer::HandleMessage(const llvm::json::Object& message) {
  const auto method = message.getString("method");
  const auto* id = message.get("id");
  const bool has_response_payload =
      message.get("result") != nullptr || message.get("error") != nullptr;
  if (!HasJsonRpcVersion(message)) {
    if (id != nullptr && !has_response_payload) {
      SendError(IsJsonRpcRequestId(*id) ? *id : llvm::json::Value(nullptr),
                -32600, "Invalid Request");
    }
    return;
  }
  if (!method.has_value()) {
    if (id != nullptr) {
      if (has_response_payload) {
        if (!IsJsonRpcRequestId(*id)) {
          return;
        }
        HandleResponse(message, *id);
      } else {
        SendError(IsJsonRpcRequestId(*id) ? *id : llvm::json::Value(nullptr),
                  -32600, "Invalid Request");
      }
    }
    return;
  }

  if (id != nullptr) {
    if (!IsJsonRpcRequestId(*id)) {
      SendError(llvm::json::Value(nullptr), -32600, "Invalid Request");
      return;
    }
    HandleRequest(message, *id, *method);
  } else {
    HandleNotification(message, *method);
  }
}

void LspServer::HandleRequest(const llvm::json::Object& message,
                              const llvm::json::Value& id,
                              llvm::StringRef method) {
  const auto* params = message.getObject("params");
  if (!initialize_completed_ && method != "initialize") {
    SendError(id, -32002, "Server is not initialized");
    return;
  }
  if (shutdown_requested_) {
    SendError(id, -32600, "Server has shut down");
    return;
  }
  if (method == "initialize") {
    if (initialize_completed_) {
      SendError(id, -32600, "Server is already initialized");
      return;
    }
    if (!ClientAllowsUtf16PositionEncoding(params)) {
      SendError(id, -32602, "Client does not support utf-16 positions");
      return;
    }
    SendResponse(id, HandleInitialize(params));
    initialize_completed_ = true;
    return;
  }
  if (method == "shutdown") {
    shutdown_requested_ = true;
    SendResponse(id, nullptr);
    return;
  }
  if (method == "textDocument/documentSymbol") {
    SendResponse(id, HandleDocumentSymbol(params));
    return;
  }
  if (method == "textDocument/hover") {
    SendResponse(id, HandleHover(params));
    return;
  }
  if (method == "textDocument/declaration") {
    SendResponse(id, HandleDeclaration(params));
    return;
  }
  if (method == "textDocument/definition") {
    SendResponse(id, HandleDefinition(params));
    return;
  }
  if (method == "textDocument/implementation") {
    SendResponse(id, HandleImplementation(params));
    return;
  }
  if (method == "textDocument/semanticTokens/full") {
    SendResponse(id, HandleSemanticTokens(params));
    return;
  }
  if (method == "textDocument/semanticTokens/full/delta") {
    SendResponse(id, HandleSemanticTokensDelta(params));
    return;
  }
  if (method == "textDocument/semanticTokens/range") {
    SendResponse(id, HandleSemanticTokensRange(params));
    return;
  }
  if (method == "textDocument/typeDefinition") {
    SendResponse(id, HandleTypeDefinition(params));
    return;
  }
  if (method == "textDocument/prepareTypeHierarchy") {
    SendResponse(id, HandlePrepareTypeHierarchy(params));
    return;
  }
  if (method == "typeHierarchy/supertypes") {
    SendResponse(id, HandleTypeHierarchySupertypes(params));
    return;
  }
  if (method == "typeHierarchy/subtypes") {
    SendResponse(id, HandleTypeHierarchySubtypes(params));
    return;
  }
  if (method == "textDocument/moniker") {
    SendResponse(id, HandleMoniker(params));
    return;
  }
  if (method == "textDocument/documentLink") {
    SendResponse(id, HandleDocumentLink(params));
    return;
  }
  if (method == "documentLink/resolve") {
    SendResponse(id, HandleDocumentLinkResolve(params));
    return;
  }
  if (method == "workspace/symbol") {
    SendResponse(id, HandleWorkspaceSymbol(params));
    return;
  }
  if (method == "workspaceSymbol/resolve") {
    SendResponse(id, HandleWorkspaceSymbolResolve(params));
    return;
  }
  if (method == "textDocument/documentHighlight") {
    SendResponse(id, HandleDocumentHighlight(params));
    return;
  }
  if (method == "textDocument/linkedEditingRange") {
    SendResponse(id, HandleLinkedEditingRange(params));
    return;
  }
  if (method == "textDocument/references") {
    SendResponse(id, HandleReferences(params));
    return;
  }
  if (method == "textDocument/completion") {
    SendResponse(id, HandleCompletion(params));
    return;
  }
  if (method == "completionItem/resolve") {
    SendResponse(id, HandleCompletionItemResolve(params));
    return;
  }
  if (method == "textDocument/diagnostic") {
    SendResponse(id, HandleTextDocumentDiagnostic(params));
    return;
  }
  if (method == "workspace/diagnostic") {
    SendResponse(id, HandleWorkspaceDiagnostic(params));
    return;
  }
  if (method == "workspace/willCreateFiles") {
    SendResponse(id, HandleWillChangeFiles(params));
    return;
  }
  if (method == "workspace/willRenameFiles") {
    SendResponse(id, HandleWillChangeFiles(params));
    return;
  }
  if (method == "workspace/willDeleteFiles") {
    SendResponse(id, HandleWillChangeFiles(params));
    return;
  }
  if (method == "textDocument/codeAction") {
    SendResponse(id, HandleCodeAction(params));
    return;
  }
  if (method == "codeAction/resolve") {
    SendResponse(id, HandleCodeActionResolve(params));
    return;
  }
  if (method == "textDocument/codeLens") {
    SendResponse(id, HandleCodeLens(params));
    return;
  }
  if (method == "codeLens/resolve") {
    SendResponse(id, HandleCodeLensResolve(params));
    return;
  }
  if (method == "textDocument/prepareRename") {
    SendResponse(id, HandlePrepareRename(params));
    return;
  }
  if (method == "textDocument/rename") {
    SendResponse(id, HandleRename(params));
    return;
  }
  if (method == "textDocument/signatureHelp") {
    SendResponse(id, HandleSignatureHelp(params));
    return;
  }
  if (method == "textDocument/inlayHint") {
    SendResponse(id, HandleInlayHint(params));
    return;
  }
  if (method == "inlayHint/resolve") {
    SendResponse(id, HandleInlayHintResolve(params));
    return;
  }
  if (method == "textDocument/foldingRange") {
    SendResponse(id, HandleFoldingRange(params));
    return;
  }
  if (method == "textDocument/selectionRange") {
    SendResponse(id, HandleSelectionRange(params));
    return;
  }
  if (method == "textDocument/willSaveWaitUntil") {
    SendResponse(id, HandleWillSaveWaitUntil(params));
    return;
  }
  if (method == "textDocument/formatting") {
    SendResponse(id, HandleFormatting(params));
    return;
  }
  if (method == "textDocument/rangeFormatting") {
    SendResponse(id, HandleRangeFormatting(params));
    return;
  }
  if (method == "textDocument/onTypeFormatting") {
    SendResponse(id, HandleOnTypeFormatting(params));
    return;
  }
  if (method == "textDocument/prepareCallHierarchy") {
    SendResponse(id, HandlePrepareCallHierarchy(params));
    return;
  }
  if (method == "callHierarchy/incomingCalls") {
    SendResponse(id, HandleCallHierarchyIncomingCalls(params));
    return;
  }
  if (method == "callHierarchy/outgoingCalls") {
    SendResponse(id, HandleCallHierarchyOutgoingCalls(params));
    return;
  }

  SendError(id, -32601, "Method not found");
}

void LspServer::HandleResponse(const llvm::json::Object& message,
                               const llvm::json::Value& id) {
  const auto id_string = id.getAsString();
  if (!id_string.has_value() ||
      !pending_workspace_configuration_request_id_.has_value() ||
      id_string->str() != *pending_workspace_configuration_request_id_) {
    return;
  }

  pending_workspace_configuration_request_id_.reset();
  if (message.get("error") != nullptr) {
    Log("workspace/configuration request failed");
    return;
  }

  const TargetProfileSetting setting =
      TargetProfileSettingFromConfigurationResponse(message);
  if (ApplyTargetProfileSetting(setting)) {
    AnalyzeAndPublish();
  }
}

void LspServer::HandleNotification(const llvm::json::Object& message,
                                   llvm::StringRef method) {
  const auto* params = message.getObject("params");
  if (method == "exit") {
    running_ = false;
    return;
  }
  if (!initialize_completed_) {
    return;
  }
  if (shutdown_requested_) {
    return;
  }
  if (method == "initialized") {
    RegisterWatchedFileNotifications();
    RequestWorkspaceConfiguration();
    AnalyzeAndPublish();
    return;
  }
  if (method == "textDocument/didOpen") {
    DidOpen(params);
    return;
  }
  if (method == "textDocument/didChange") {
    DidChange(params);
    return;
  }
  if (method == "textDocument/didSave") {
    DidSave(params);
    return;
  }
  if (method == "textDocument/didClose") {
    DidClose(params);
    return;
  }
  if (method == "workspace/didChangeConfiguration") {
    DidChangeConfiguration(params);
    return;
  }
  if (method == "workspace/didChangeWatchedFiles") {
    DidChangeProjectFiles();
    return;
  }
  if (method == "workspace/didCreateFiles") {
    DidChangeProjectFiles();
    return;
  }
  if (method == "workspace/didRenameFiles") {
    DidChangeProjectFiles();
    return;
  }
  if (method == "workspace/didDeleteFiles") {
    DidChangeProjectFiles();
    return;
  }
  if (method == "workspace/didChangeWorkspaceFolders") {
    DidChangeWorkspaceFolders(params);
    return;
  }
  if (method == "$/cancelRequest") {
    DidCancelRequest(params);
    return;
  }
  if (method == "$/setTrace") {
    DidSetTrace(params);
    return;
  }
}
