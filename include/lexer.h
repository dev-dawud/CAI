#pragma once

#include "diag.h"
#include "token.h"

#include <string_view>
#include <vector>

namespace cai {

class Lexer {
public:
    Lexer(std::string_view source, DiagBag& diags) noexcept;

    [[nodiscard]] std::vector<Token> tokenize();

private:
    [[nodiscard]] bool is_at_end() const noexcept { return pos_ >= source_.size(); }
    [[nodiscard]] char peek() const noexcept;
    [[nodiscard]] char peek_next() const noexcept;
    char advance() noexcept;
    bool match(char expected) noexcept;

    void skip_whitespace_and_comments() noexcept;
    Token scan_token();
    Token scan_identifier_or_keyword(std::size_t start_pos, int start_line, int start_col);
    Token scan_number(std::size_t start_pos, int start_line, int start_col);
    Token scan_string(std::size_t start_pos, int start_line, int start_col);

    std::string_view source_;
    DiagBag& diags_;
    std::size_t pos_ = 0;
    int line_ = 1;
    int col_ = 1;
    TokenKind prev_kind_ = TokenKind::Invalid;
};

} // namespace cai
