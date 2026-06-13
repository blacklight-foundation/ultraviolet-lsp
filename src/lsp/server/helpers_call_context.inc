std::optional<std::size_t> PreviousSignificantToken(
    const std::vector<lexer::Token>& tokens,
    std::size_t index) {
  while (index > 0) {
    --index;
    if (tokens[index].kind != lexer::TokenKind::Newline &&
        tokens[index].kind != lexer::TokenKind::Eof) {
      return index;
    }
  }
  return std::nullopt;
}

std::optional<std::size_t> CalleeTokenIndex(
    const std::vector<lexer::Token>& tokens,
    std::size_t lparen_index) {
  const auto previous = PreviousSignificantToken(tokens, lparen_index);
  if (!previous.has_value()) {
    return std::nullopt;
  }
  const lexer::Token& token = tokens[*previous];
  if (token.kind != lexer::TokenKind::Identifier) {
    return std::nullopt;
  }
  return previous;
}

struct CallContext {
  std::size_t lparen_index = 0;
  std::size_t callee_index = 0;
  std::size_t active_parameter = 0;
};

std::size_t ActiveParameterIndex(const std::vector<lexer::Token>& tokens,
                                 std::size_t lparen_index,
                                 std::size_t cursor_offset) {
  std::size_t active = 0;
  int paren_depth = 0;
  int bracket_depth = 0;
  int brace_depth = 0;
  for (std::size_t i = lparen_index + 1; i < tokens.size(); ++i) {
    const lexer::Token& token = tokens[i];
    if (token.span.start_offset >= cursor_offset) {
      break;
    }
    if (token.kind == lexer::TokenKind::Punctuator) {
      if (token.lexeme == "(") {
        ++paren_depth;
      } else if (token.lexeme == ")") {
        if (paren_depth == 0) {
          break;
        }
        --paren_depth;
      } else if (token.lexeme == "[") {
        ++bracket_depth;
      } else if (token.lexeme == "]") {
        if (bracket_depth > 0) {
          --bracket_depth;
        }
      } else if (token.lexeme == "{") {
        ++brace_depth;
      } else if (token.lexeme == "}") {
        if (brace_depth > 0) {
          --brace_depth;
        }
      } else if (token.lexeme == "," && paren_depth == 0 &&
                 bracket_depth == 0 && brace_depth == 0) {
        ++active;
      }
    }
  }
  return active;
}

std::optional<CallContext> CallContextAt(
    const std::vector<lexer::Token>& tokens,
    std::size_t cursor_offset) {
  std::vector<std::size_t> lparen_stack;
  std::optional<CallContext> best;
  for (std::size_t i = 0; i < tokens.size(); ++i) {
    const lexer::Token& token = tokens[i];
    if (token.span.start_offset > cursor_offset) {
      break;
    }
    if (token.kind != lexer::TokenKind::Punctuator) {
      continue;
    }
    if (token.lexeme == "(") {
      lparen_stack.push_back(i);
      continue;
    }
    if (token.lexeme == ")") {
      if (!lparen_stack.empty()) {
        const std::size_t lparen = lparen_stack.back();
        lparen_stack.pop_back();
        if (token.span.start_offset >= cursor_offset) {
          if (const auto callee = CalleeTokenIndex(tokens, lparen)) {
            best = CallContext{
                lparen,
                *callee,
                ActiveParameterIndex(tokens, lparen, cursor_offset),
            };
          }
          break;
        }
      }
    }
  }
  for (auto it = lparen_stack.rbegin(); it != lparen_stack.rend(); ++it) {
    if (const auto callee = CalleeTokenIndex(tokens, *it)) {
      best = CallContext{
          *it,
          *callee,
          ActiveParameterIndex(tokens, *it, cursor_offset),
      };
      break;
    }
  }
  return best;
}

std::optional<std::size_t> MatchingRightParen(
    const std::vector<lexer::Token>& tokens,
    std::size_t lparen_index) {
  int depth = 0;
  for (std::size_t i = lparen_index; i < tokens.size(); ++i) {
    const lexer::Token& token = tokens[i];
    if (token.kind != lexer::TokenKind::Punctuator) {
      continue;
    }
    if (token.lexeme == "(") {
      ++depth;
    } else if (token.lexeme == ")") {
      --depth;
      if (depth == 0) {
        return i;
      }
    }
  }
  return std::nullopt;
}

std::vector<std::size_t> ArgumentStartTokenIndices(
    const std::vector<lexer::Token>& tokens,
    std::size_t lparen_index,
    std::size_t rparen_index) {
  std::vector<std::size_t> out;
  int paren_depth = 0;
  int bracket_depth = 0;
  int brace_depth = 0;
  bool expect_argument = true;
  for (std::size_t i = lparen_index + 1; i < rparen_index; ++i) {
    const lexer::Token& token = tokens[i];
    if (token.kind == lexer::TokenKind::Newline ||
        token.kind == lexer::TokenKind::Eof) {
      continue;
    }
    if (token.kind == lexer::TokenKind::Punctuator) {
      if (token.lexeme == "," && paren_depth == 0 && bracket_depth == 0 &&
          brace_depth == 0) {
        expect_argument = true;
        continue;
      }
      if (expect_argument) {
        out.push_back(i);
        expect_argument = false;
      }
      if (token.lexeme == "(") {
        ++paren_depth;
      } else if (token.lexeme == ")") {
        if (paren_depth > 0) {
          --paren_depth;
        }
      } else if (token.lexeme == "[") {
        ++bracket_depth;
      } else if (token.lexeme == "]") {
        if (bracket_depth > 0) {
          --bracket_depth;
        }
      } else if (token.lexeme == "{") {
        ++brace_depth;
      } else if (token.lexeme == "}") {
        if (brace_depth > 0) {
          --brace_depth;
        }
      }
      continue;
    }
    if (expect_argument) {
      out.push_back(i);
      expect_argument = false;
    }
  }
  return out;
}
