#include "ultraviolet/lsp/semantic_tokens.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "00_core/source_load.h"
#include "02_source/lexer.h"
#include "ultraviolet/lsp/protocol.h"
#include "06_driver/tooling/line_index.h"
#include "06_driver/tooling/uri.h"

namespace ultraviolet::lsp {

namespace {

struct SemanticToken {
  std::size_t line = 0;
  std::size_t start = 0;
  std::size_t length = 0;
  int token_type = 0;
  int modifiers = 0;
};

struct SemanticTokenClass {
  std::string_view type;
  int modifiers = 0;
};

bool IsBuiltinType(std::string_view lexeme) {
  static constexpr std::string_view kBuiltinTypes[] = {
      "bool",            "bytes",      "char",      "f32",
      "f64",             "i8",         "i16",       "i32",
      "i64",             "isize",      "string",    "u8",
      "u16",             "u32",        "u64",       "usize",
      "Context",         "System",     "IO", "Network",
      "HeapAllocator",   "ExecutionDomain", "Reactor", "Region",
      "RegionOptions",   "CancelToken", "File",      "DirIter",
      "DirEntry",        "FileKind",   "IoError",   "Async",
      "Future",          "Sequence",   "Stream",    "Pipe",
      "Exchange",        "Spawned",    "Tracked",   "Outcome",
  };
  for (const std::string_view builtin_type : kBuiltinTypes) {
    if (builtin_type == lexeme) {
      return true;
    }
  }
  return false;
}

bool IsAsciiUpper(char ch) {
  return ch >= 'A' && ch <= 'Z';
}

bool IsAsciiLower(char ch) {
  return ch >= 'a' && ch <= 'z';
}

bool IsReadonlyName(std::string_view lexeme) {
  bool has_letter = false;
  for (const char ch : lexeme) {
    if (IsAsciiLower(ch)) {
      return false;
    }
    if (IsAsciiUpper(ch)) {
      has_letter = true;
    }
  }
  return has_letter && lexeme.size() > 1;
}

SemanticTokenClass ClassifyIdentifierSyntaxOnly(std::string_view lexeme) {
  if (IsBuiltinType(lexeme)) {
    return SemanticTokenClass{"type", 0};
  }
  if (!lexeme.empty() && IsAsciiUpper(lexeme.front())) {
    if (IsReadonlyName(lexeme)) {
      return SemanticTokenClass{"variable",
                                SemanticTokenModifierMask("readonly")};
    }
    return SemanticTokenClass{"type", 0};
  }
  return SemanticTokenClass{"variable", 0};
}

std::string_view TypeForSymbolKind(analysis::LanguageSymbolKind kind) {
  switch (kind) {
    case analysis::LanguageSymbolKind::Module:
      return "namespace";
    case analysis::LanguageSymbolKind::Record:
      return "struct";
    case analysis::LanguageSymbolKind::Modal:
    case analysis::LanguageSymbolKind::TypeAlias:
      return "type";
    case analysis::LanguageSymbolKind::Class:
      return "class";
    case analysis::LanguageSymbolKind::Enum:
      return "enum";
    case analysis::LanguageSymbolKind::EnumMember:
      return "enumMember";
    case analysis::LanguageSymbolKind::Function:
      return "function";
    case analysis::LanguageSymbolKind::Method:
      return "method";
    case analysis::LanguageSymbolKind::Field:
    case analysis::LanguageSymbolKind::State:
      return "property";
    case analysis::LanguageSymbolKind::Parameter:
      return "parameter";
    case analysis::LanguageSymbolKind::Constant:
    case analysis::LanguageSymbolKind::Variable:
      return "variable";
  }
  return "variable";
}

const analysis::LanguageSymbolInfo* SymbolForIdentifier(
    const std::filesystem::path& path,
    const lexer::Token& token,
    const tooling::AnalysisSnapshot& snapshot,
    const analysis::LanguageReference** reference_out) {
  const auto* reference =
      snapshot.language_service.ReferenceAt(path, token.span.start_offset);
  if (reference_out != nullptr) {
    *reference_out = reference;
  }
  if (reference != nullptr) {
    if (const auto* symbol =
            snapshot.language_service.SymbolById(reference->symbol_id)) {
      return symbol;
    }
  }

  const auto* symbol =
      snapshot.language_service.SymbolAt(path, token.span.start_offset);
  if (symbol != nullptr && symbol->name == token.lexeme) {
    return symbol;
  }
  return nullptr;
}

SemanticTokenClass ClassifyIdentifier(
    const std::filesystem::path& path,
    const lexer::Token& token,
    const tooling::AnalysisSnapshot* snapshot) {
  if (IsBuiltinType(token.lexeme)) {
    return SemanticTokenClass{"type", 0};
  }
  if (snapshot == nullptr) {
    return ClassifyIdentifierSyntaxOnly(token.lexeme);
  }

  const analysis::LanguageReference* reference = nullptr;
  const auto* symbol =
      SymbolForIdentifier(path, token, *snapshot, &reference);
  if (symbol == nullptr) {
    return SemanticTokenClass{"variable", 0};
  }

  int modifiers = 0;
  if (reference != nullptr && reference->is_declaration &&
      symbol->name == token.lexeme) {
    modifiers |= SemanticTokenModifierMask("declaration");
  }
  if (symbol->kind == analysis::LanguageSymbolKind::Constant) {
    modifiers |= SemanticTokenModifierMask("readonly");
  }
  return SemanticTokenClass{TypeForSymbolKind(symbol->kind), modifiers};
}

SemanticTokenClass ClassifyToken(const std::filesystem::path& path,
                                 const lexer::Token& token,
                                 const tooling::AnalysisSnapshot* snapshot) {
  switch (token.kind) {
    case lexer::TokenKind::Keyword:
    case lexer::TokenKind::BoolLiteral:
    case lexer::TokenKind::NullLiteral:
      return SemanticTokenClass{"keyword", 0};
    case lexer::TokenKind::Identifier:
      return ClassifyIdentifier(path, token, snapshot);
    case lexer::TokenKind::IntLiteral:
    case lexer::TokenKind::FloatLiteral:
      return SemanticTokenClass{"number", 0};
    case lexer::TokenKind::StringLiteral:
    case lexer::TokenKind::CharLiteral:
      return SemanticTokenClass{"string", 0};
    case lexer::TokenKind::Operator:
    case lexer::TokenKind::Punctuator:
      return SemanticTokenClass{"operator", 0};
    default:
      return SemanticTokenClass{};
  }
}

void AddToken(std::vector<SemanticToken>& out,
              const tooling::LineIndex& index,
              const core::Span& span,
              int type_index,
              int modifiers) {
  // The LSP semantic-tokens encoding requires every token to live on a single
  // line, so a span covering several lines (multi-line string literals, block
  // doc comments) is split into one token per line rather than dropped.
  const std::string& text = index.text();
  const std::size_t start_offset = std::min(span.start_offset, text.size());
  const std::size_t end_offset = std::min(span.end_offset, text.size());
  std::size_t segment_start = start_offset;
  while (segment_start < end_offset) {
    const std::size_t newline = text.find('\n', segment_start);
    const bool ends_on_this_line =
        newline == std::string::npos || newline >= end_offset;
    std::size_t segment_end = ends_on_this_line ? end_offset : newline;
    if (segment_end > segment_start && text[segment_end - 1] == '\r') {
      --segment_end;
    }
    if (segment_end > segment_start) {
      const tooling::LinePosition start = index.PositionAt(segment_start);
      const tooling::LinePosition end = index.PositionAt(segment_end);
      if (start.line == end.line && end.character > start.character) {
        out.push_back(SemanticToken{
            start.line,
            start.character,
            end.character - start.character,
            type_index,
            modifiers,
        });
      }
    }
    if (ends_on_this_line) {
      break;
    }
    segment_start = newline + 1;
  }
}

bool PositionLess(tooling::LinePosition lhs, tooling::LinePosition rhs) {
  if (lhs.line != rhs.line) {
    return lhs.line < rhs.line;
  }
  return lhs.character < rhs.character;
}

tooling::LinePosition TokenStartPosition(const SemanticToken& token) {
  return tooling::LinePosition{token.line, token.start};
}

tooling::LinePosition TokenEndPosition(const SemanticToken& token) {
  return tooling::LinePosition{token.line, token.start + token.length};
}

bool IntersectsRange(const SemanticToken& token,
                     const std::optional<tooling::LineRange>& range) {
  if (!range.has_value()) {
    return true;
  }
  return PositionLess(range->start, TokenEndPosition(token)) &&
         PositionLess(TokenStartPosition(token), range->end);
}

}  // namespace

llvm::json::Object SemanticTokensForRange(
    const std::filesystem::path& path,
    const std::string& text_utf8,
    const tooling::AnalysisSnapshot* snapshot,
    std::optional<tooling::LineRange> requested_range) {
  llvm::json::Array data;
  std::vector<std::uint8_t> bytes(text_utf8.begin(), text_utf8.end());
  core::SourceLoadResult loaded = core::LoadSource(path.generic_string(), bytes);
  if (!loaded.source.has_value()) {
    llvm::json::Object empty;
    empty["data"] = std::move(data);
    return empty;
  }

  tooling::LineIndex index(loaded.source->text);
  lexer::TokenizeDiagnosticResult tokenized =
      lexer::TokenizeWithDiagnostics(*loaded.source);

  // For a range request, skip tokens wholly outside the requested span before
  // the (comparatively expensive) classification / language-service lookups,
  // so a viewport request does not pay full-document classification cost.
  std::optional<std::pair<std::size_t, std::size_t>> range_bytes;
  if (requested_range.has_value()) {
    range_bytes = std::pair<std::size_t, std::size_t>{
        index.ByteOffsetAt(requested_range->start),
        index.ByteOffsetAt(requested_range->end)};
  }
  const auto outside_range = [&](const core::Span& span) {
    return range_bytes.has_value() &&
           (span.end_offset <= range_bytes->first ||
            span.start_offset >= range_bytes->second);
  };

  std::vector<SemanticToken> tokens;
  if (tokenized.output.has_value()) {
    for (const auto& token : tokenized.output->tokens) {
      if (outside_range(token.span)) {
        continue;
      }
      const SemanticTokenClass token_class =
          ClassifyToken(path, token, snapshot);
      if (token_class.type.empty()) {
        continue;
      }
      AddToken(tokens, index, token.span,
               SemanticTokenTypeIndex(token_class.type),
               token_class.modifiers);
    }
    for (const auto& doc : tokenized.output->docs) {
      if (outside_range(doc.span)) {
        continue;
      }
      AddToken(tokens, index, doc.span, SemanticTokenTypeIndex("comment"),
               SemanticTokenModifierMask("documentation"));
    }
  }

  std::sort(tokens.begin(), tokens.end(), [](const SemanticToken& lhs,
                                             const SemanticToken& rhs) {
    if (lhs.line != rhs.line) {
      return lhs.line < rhs.line;
    }
    return lhs.start < rhs.start;
  });

  std::size_t prev_line = 0;
  std::size_t prev_start = 0;
  bool first = true;
  for (const auto& token : tokens) {
    if (!IntersectsRange(token, requested_range)) {
      continue;
    }
    const std::size_t delta_line = first ? token.line : token.line - prev_line;
    const std::size_t delta_start =
        (first || delta_line != 0) ? token.start : token.start - prev_start;
    data.emplace_back(static_cast<std::int64_t>(delta_line));
    data.emplace_back(static_cast<std::int64_t>(delta_start));
    data.emplace_back(static_cast<std::int64_t>(token.length));
    data.emplace_back(static_cast<std::int64_t>(token.token_type));
    data.emplace_back(static_cast<std::int64_t>(token.modifiers));
    prev_line = token.line;
    prev_start = token.start;
    first = false;
  }

  llvm::json::Object result;
  result["data"] = std::move(data);
  return result;
}

llvm::json::Object SemanticTokensFull(
    const std::filesystem::path& path,
    const std::string& text_utf8,
    const tooling::AnalysisSnapshot* snapshot) {
  return SemanticTokensForRange(path, text_utf8, snapshot, std::nullopt);
}

llvm::json::Object SemanticTokensFull(
    const std::filesystem::path& path,
    const std::string& text_utf8,
    const tooling::AnalysisSnapshot& snapshot) {
  return SemanticTokensFull(path, text_utf8, &snapshot);
}

llvm::json::Object SemanticTokensRange(
    const std::filesystem::path& path,
    const std::string& text_utf8,
    const tooling::AnalysisSnapshot* snapshot,
    tooling::LineRange range) {
  return SemanticTokensForRange(path, text_utf8, snapshot, range);
}

}  // namespace ultraviolet::lsp
