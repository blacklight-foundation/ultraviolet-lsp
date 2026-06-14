#include "ultraviolet/lsp/server.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include "llvm/Support/raw_ostream.h"

#include "00_core/symbols.h"
#include "00_core/source_load.h"
#include "01_project/module_discovery.h"
#include "02_source/lexer.h"
#include "02_source/module_paths.h"
#include "06_driver/version.h"
#include "ultraviolet/lsp/diagnostic_adapter.h"
#include "ultraviolet/lsp/protocol.h"
#include "ultraviolet/lsp/semantic_tokens.h"
#include "06_driver/tooling/line_index.h"
#include "06_driver/tooling/uri.h"

namespace ultraviolet::lsp {

struct TargetProfileSetting {
  bool present = false;
  bool valid = true;
  std::optional<project::TargetProfile> value;
  std::string raw_value;
};

namespace {

#include "server/helpers_core.inc"
#include "server/helpers_config_and_capabilities.inc"
#include "server/helpers_modules_and_protocol.inc"
#include "server/helpers_completion_context.inc"
#include "server/helpers_completion_and_edits.inc"
#include "server/helpers_tokens_and_navigation.inc"
#include "server/helpers_call_context.inc"
#include "server/helpers_hierarchy_symbols.inc"
#include "server/helpers_symbols_and_ranges.inc"

}  // namespace

#include "server/server_lifecycle.inc"
#include "server/server_initialize.inc"
#include "server/server_navigation.inc"
#include "server/server_formatting.inc"
#include "server/server_hierarchy_and_tokens.inc"
#include "server/server_symbols_and_links.inc"
#include "server/server_completion.inc"
#include "server/server_actions_and_rename.inc"
#include "server/server_signature_and_inlay.inc"
#include "server/server_documents_and_config.inc"
#include "server/server_analysis_and_io.inc"
#include "server/server_io.inc"
#include "server/server_paths_and_snapshots.inc"

}  // namespace ultraviolet::lsp
