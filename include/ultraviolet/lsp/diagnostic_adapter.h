#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>

#include "llvm/Support/JSON.h"

#include "06_driver/tooling/document_store.h"
#include "06_driver/tooling/snapshot.h"

namespace ultraviolet::lsp {

namespace tooling = ultraviolet::driver::tooling;

using DiagnosticTextCache =
    std::unordered_map<std::string, std::optional<std::string>>;

llvm::json::Array DiagnosticsForPath(
    const tooling::AnalysisSnapshot& snapshot,
    const tooling::DocumentStore& documents,
    const std::filesystem::path& path);

llvm::json::Array DiagnosticsForPath(
    const tooling::AnalysisSnapshot& snapshot,
    const tooling::DocumentStore& documents,
    const std::filesystem::path& path,
    DiagnosticTextCache& text_cache);

}  // namespace ultraviolet::lsp
