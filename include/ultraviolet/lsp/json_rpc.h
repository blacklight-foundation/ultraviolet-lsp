#pragma once

#include <optional>
#include <string>

#include "llvm/Support/JSON.h"

namespace ultraviolet::lsp {

enum class JsonRpcReadStatus {
  Message,
  EndOfStream,
  ParseError,
  MessageTooLarge,
};

struct JsonRpcReadResult {
  JsonRpcReadStatus status = JsonRpcReadStatus::EndOfStream;
  std::optional<llvm::json::Value> message;
  std::string error_message;
};

class StdioJsonRpc {
 public:
  JsonRpcReadResult ReadMessage();
  void WriteMessage(const llvm::json::Value& message);

 private:
  std::string ReadHeaderLine();
};

}  // namespace ultraviolet::lsp
