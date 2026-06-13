#pragma once

#include <filesystem>
#include <string>

#include "llvm/Support/JSON.h"

#include "06_driver/tooling/snapshot.h"
#include "06_driver/tooling/line_index.h"

namespace ultraviolet::lsp {

namespace tooling = ultraviolet::driver::tooling;

llvm::json::Object SemanticTokensFull(
    const std::filesystem::path& path,
    const std::string& text_utf8,
    const tooling::AnalysisSnapshot& snapshot);

llvm::json::Object SemanticTokensFull(
    const std::filesystem::path& path,
    const std::string& text_utf8,
    const tooling::AnalysisSnapshot* snapshot);

llvm::json::Object SemanticTokensRange(
    const std::filesystem::path& path,
    const std::string& text_utf8,
    const tooling::AnalysisSnapshot* snapshot,
    tooling::LineRange range);

}  // namespace ultraviolet::lsp
