#include "ultraviolet/lsp/json_rpc.h"

#include <charconv>
#include <cctype>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "llvm/Support/JSON.h"
#include "llvm/Support/raw_ostream.h"

namespace ultraviolet::lsp {

namespace {

constexpr std::size_t kMaxContentLength = 64 * 1024 * 1024;

void EnsureBinaryStdio() {
#ifdef _WIN32
  static bool done = false;
  if (!done) {
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    done = true;
  }
#endif
}

std::string_view TrimAsciiWhitespace(std::string_view value) {
  while (!value.empty() &&
         std::isspace(static_cast<unsigned char>(value.front())) != 0) {
    value.remove_prefix(1);
  }
  while (!value.empty() &&
         std::isspace(static_cast<unsigned char>(value.back())) != 0) {
    value.remove_suffix(1);
  }
  return value;
}

bool EqualsIgnoreAsciiCase(std::string_view left, std::string_view right) {
  if (left.size() != right.size()) {
    return false;
  }
  for (std::size_t index = 0; index < left.size(); ++index) {
    const auto left_char = static_cast<unsigned char>(left[index]);
    const auto right_char = static_cast<unsigned char>(right[index]);
    if (std::tolower(left_char) != std::tolower(right_char)) {
      return false;
    }
  }
  return true;
}

std::optional<std::size_t> ContentLengthFromHeader(std::string_view line) {
  const std::size_t colon = line.find(':');
  if (colon == std::string_view::npos) {
    return std::nullopt;
  }

  const std::string_view name = TrimAsciiWhitespace(line.substr(0, colon));
  if (!EqualsIgnoreAsciiCase(name, "Content-Length")) {
    return std::nullopt;
  }

  const std::string_view value = TrimAsciiWhitespace(line.substr(colon + 1));
  std::size_t content_length = 0;
  const auto* begin = value.data();
  const auto* end = begin + value.size();
  const auto result = std::from_chars(begin, end, content_length);
  if (result.ec != std::errc() || result.ptr != end) {
    return std::nullopt;
  }
  return content_length;
}

}  // namespace

std::string StdioJsonRpc::ReadHeaderLine() {
  std::string line;
  std::getline(std::cin, line);
  if (!line.empty() && line.back() == '\r') {
    line.pop_back();
  }
  return line;
}

JsonRpcReadResult StdioJsonRpc::ReadMessage() {
  EnsureBinaryStdio();

  std::optional<std::size_t> content_length;
  while (std::cin.good()) {
    std::string line = ReadHeaderLine();
    if (line.empty()) {
      break;
    }
    if (const auto parsed_length = ContentLengthFromHeader(line)) {
      content_length = *parsed_length;
    }
  }

  if (!std::cin.good() || !content_length.has_value() ||
      *content_length == 0) {
    return JsonRpcReadResult{};
  }
  if (*content_length > kMaxContentLength) {
    JsonRpcReadResult result;
    result.status = JsonRpcReadStatus::MessageTooLarge;
    result.error_message = "Content-Length exceeds supported message size";
    return result;
  }

  std::string body(*content_length, '\0');
  std::cin.read(body.data(), static_cast<std::streamsize>(body.size()));
  if (static_cast<std::size_t>(std::cin.gcount()) != body.size()) {
    return JsonRpcReadResult{};
  }

  auto parsed = llvm::json::parse(body);
  if (!parsed) {
    JsonRpcReadResult result;
    result.status = JsonRpcReadStatus::ParseError;
    result.error_message = llvm::toString(parsed.takeError());
    return result;
  }

  JsonRpcReadResult result;
  result.status = JsonRpcReadStatus::Message;
  result.message = std::move(*parsed);
  return result;
}

void StdioJsonRpc::WriteMessage(const llvm::json::Value& message) {
  EnsureBinaryStdio();
  std::string body;
  llvm::raw_string_ostream os(body);
  os << message;
  os.flush();

  std::cout << "Content-Length: " << body.size() << "\r\n\r\n";
  std::cout << body;
  std::cout.flush();
}

}  // namespace ultraviolet::lsp
