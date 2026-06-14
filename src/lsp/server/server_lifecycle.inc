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

  using RequestHandler =
      llvm::json::Value (LspServer::*)(const llvm::json::Object*);
  static const std::unordered_map<std::string_view, RequestHandler> kHandlers = {
      {"textDocument/documentSymbol", &LspServer::HandleDocumentSymbol},
      {"textDocument/hover", &LspServer::HandleHover},
      {"textDocument/declaration", &LspServer::HandleDeclaration},
      {"textDocument/definition", &LspServer::HandleDefinition},
      {"textDocument/implementation", &LspServer::HandleImplementation},
      {"textDocument/semanticTokens/full", &LspServer::HandleSemanticTokens},
      {"textDocument/semanticTokens/full/delta",
       &LspServer::HandleSemanticTokensDelta},
      {"textDocument/semanticTokens/range",
       &LspServer::HandleSemanticTokensRange},
      {"textDocument/typeDefinition", &LspServer::HandleTypeDefinition},
      {"textDocument/prepareTypeHierarchy",
       &LspServer::HandlePrepareTypeHierarchy},
      {"typeHierarchy/supertypes", &LspServer::HandleTypeHierarchySupertypes},
      {"typeHierarchy/subtypes", &LspServer::HandleTypeHierarchySubtypes},
      {"textDocument/moniker", &LspServer::HandleMoniker},
      {"textDocument/documentLink", &LspServer::HandleDocumentLink},
      {"documentLink/resolve", &LspServer::HandleDocumentLinkResolve},
      {"workspace/symbol", &LspServer::HandleWorkspaceSymbol},
      {"workspaceSymbol/resolve", &LspServer::HandleWorkspaceSymbolResolve},
      {"textDocument/documentHighlight", &LspServer::HandleDocumentHighlight},
      {"textDocument/linkedEditingRange", &LspServer::HandleLinkedEditingRange},
      {"textDocument/references", &LspServer::HandleReferences},
      {"textDocument/completion", &LspServer::HandleCompletion},
      {"completionItem/resolve", &LspServer::HandleCompletionItemResolve},
      {"textDocument/diagnostic", &LspServer::HandleTextDocumentDiagnostic},
      {"workspace/diagnostic", &LspServer::HandleWorkspaceDiagnostic},
      {"workspace/willCreateFiles", &LspServer::HandleWillChangeFiles},
      {"workspace/willRenameFiles", &LspServer::HandleWillChangeFiles},
      {"workspace/willDeleteFiles", &LspServer::HandleWillChangeFiles},
      {"textDocument/codeAction", &LspServer::HandleCodeAction},
      {"codeAction/resolve", &LspServer::HandleCodeActionResolve},
      {"textDocument/codeLens", &LspServer::HandleCodeLens},
      {"codeLens/resolve", &LspServer::HandleCodeLensResolve},
      {"textDocument/prepareRename", &LspServer::HandlePrepareRename},
      {"textDocument/rename", &LspServer::HandleRename},
      {"textDocument/signatureHelp", &LspServer::HandleSignatureHelp},
      {"textDocument/inlayHint", &LspServer::HandleInlayHint},
      {"inlayHint/resolve", &LspServer::HandleInlayHintResolve},
      {"textDocument/foldingRange", &LspServer::HandleFoldingRange},
      {"textDocument/selectionRange", &LspServer::HandleSelectionRange},
      {"textDocument/willSaveWaitUntil", &LspServer::HandleWillSaveWaitUntil},
      {"textDocument/formatting", &LspServer::HandleFormatting},
      {"textDocument/rangeFormatting", &LspServer::HandleRangeFormatting},
      {"textDocument/onTypeFormatting", &LspServer::HandleOnTypeFormatting},
      {"textDocument/prepareCallHierarchy",
       &LspServer::HandlePrepareCallHierarchy},
      {"callHierarchy/incomingCalls",
       &LspServer::HandleCallHierarchyIncomingCalls},
      {"callHierarchy/outgoingCalls",
       &LspServer::HandleCallHierarchyOutgoingCalls},
  };

  const auto handler =
      kHandlers.find(std::string_view(method.data(), method.size()));
  if (handler != kHandlers.end()) {
    SendResponse(id, (this->*(handler->second))(params));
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
