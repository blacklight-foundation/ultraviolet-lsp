void LspServer::SendResponse(const llvm::json::Value& id,
                             llvm::json::Value result) {
  llvm::json::Object response = JsonRpcBase();
  response["id"] = id;
  response["result"] = std::move(result);
  std::lock_guard<std::mutex> lock(output_mutex_);
  rpc_.WriteMessage(llvm::json::Value(std::move(response)));
}

void LspServer::SendError(const llvm::json::Value& id,
                          int code,
                          std::string message) {
  llvm::json::Object error;
  error["code"] = static_cast<std::int64_t>(code);
  error["message"] = std::move(message);

  llvm::json::Object response = JsonRpcBase();
  response["id"] = id;
  response["error"] = std::move(error);
  std::lock_guard<std::mutex> lock(output_mutex_);
  rpc_.WriteMessage(llvm::json::Value(std::move(response)));
}

std::string LspServer::SendRequest(std::string method,
                                   llvm::json::Value params) {
  std::lock_guard<std::mutex> lock(output_mutex_);
  llvm::json::Object request = JsonRpcBase();
  const std::string request_id =
      "uv-lsp-" + std::to_string(next_server_request_id_++);
  request["id"] = request_id;
  request["method"] = std::move(method);
  request["params"] = std::move(params);
  rpc_.WriteMessage(llvm::json::Value(std::move(request)));
  return request_id;
}

void LspServer::SendNotification(std::string method, llvm::json::Value params) {
  llvm::json::Object notification = JsonRpcBase();
  notification["method"] = std::move(method);
  notification["params"] = std::move(params);
  std::lock_guard<std::mutex> lock(output_mutex_);
  rpc_.WriteMessage(llvm::json::Value(std::move(notification)));
}

void LspServer::SendTraceLog(std::string message, std::string verbose) {
  if (trace_mode_ == TraceMode::Off) {
    return;
  }

  llvm::json::Object params;
  params["message"] = std::move(message);
  if (trace_mode_ == TraceMode::Verbose && !verbose.empty()) {
    params["verbose"] = std::move(verbose);
  }
  SendNotification("$/logTrace", std::move(params));
}

void LspServer::RegisterWatchedFileNotifications() {
  if (!watched_files_dynamic_registration_) {
    return;
  }

  llvm::json::Array registrations;
  llvm::json::Object registration;
  registration["id"] = "ultraviolet-source-watchers";
  registration["method"] = "workspace/didChangeWatchedFiles";
  registration["registerOptions"] = WatchedFileRegistrationOptions();
  registrations.emplace_back(std::move(registration));

  llvm::json::Object params;
  params["registrations"] = std::move(registrations);
  SendRequest("client/registerCapability", std::move(params));
}

void LspServer::RequestWorkspaceConfiguration() {
  if (!workspace_configuration_supported_) {
    return;
  }

  llvm::json::Object item;
  item["section"] = "ultraviolet.languageServer";

  llvm::json::Array items;
  items.emplace_back(std::move(item));

  llvm::json::Object params;
  params["items"] = std::move(items);
  pending_workspace_configuration_request_id_ =
      SendRequest("workspace/configuration", std::move(params));
}

void LspServer::RequestClientRefreshes() {
  if (semantic_token_refresh_supported_) {
    SendRequest("workspace/semanticTokens/refresh", nullptr);
  }
  if (inlay_hint_refresh_supported_) {
    SendRequest("workspace/inlayHint/refresh", nullptr);
  }
  if (code_lens_refresh_supported_) {
    SendRequest("workspace/codeLens/refresh", nullptr);
  }
  if (diagnostic_refresh_supported_) {
    SendRequest("workspace/diagnostic/refresh", nullptr);
  }
}
