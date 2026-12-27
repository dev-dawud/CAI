#include "lexer.h"

#include <cctype>
#include <cstdio>
#include <string>

namespace cai {

namespace {

std::size_t valid_utf8_seq_len(std::string_view text, std::size_t pos) noexcept {
    if (pos >= text.size()) {
        return 0;
    }
    const auto b0 = static_cast<unsigned char>(text[pos]);
    if (b0 < 0x80) {
        return 1;
    }
    auto is_cont = [&](std::size_t idx) noexcept -> bool {
        return idx < text.size() && (static_cast<unsigned char>(text[idx]) & 0xC0u) == 0x80u;
    };
    if (b0 >= 0xC2 && b0 <= 0xDF) {
        return is_cont(pos + 1) ? 2 : 0;
    }
    if (b0 == 0xE0) {
        if (pos + 2 < text.size()) {
            const auto b1 = static_cast<unsigned char>(text[pos + 1]);
            if (b1 >= 0xA0 && b1 <= 0xBF && is_cont(pos + 2)) {
                return 3;
            }
        }
        return 0;
    }
    if ((b0 >= 0xE1 && b0 <= 0xEC) || (b0 >= 0xEE && b0 <= 0xEF)) {
        return (is_cont(pos + 1) && is_cont(pos + 2)) ? 3 : 0;
    }
    if (b0 == 0xED) {
        if (pos + 2 < text.size()) {
            const auto b1 = static_cast<unsigned char>(text[pos + 1]);
            if (b1 >= 0x80 && b1 <= 0x9F && is_cont(pos + 2)) {
                return 3;
            }
        }
        return 0;
    }
    if (b0 == 0xF0) {
        if (pos + 3 < text.size()) {
            const auto b1 = static_cast<unsigned char>(text[pos + 1]);
            if (b1 >= 0x90 && b1 <= 0xBF && is_cont(pos + 2) && is_cont(pos + 3)) {
                return 4;
            }
        }
        return 0;
    }
    if (b0 >= 0xF1 && b0 <= 0xF3) {
        return (is_cont(pos + 1) && is_cont(pos + 2) && is_cont(pos + 3)) ? 4 : 0;
    }
    if (b0 == 0xF4) {
        if (pos + 3 < text.size()) {
            const auto b1 = static_cast<unsigned char>(text[pos + 1]);
            if (b1 >= 0x80 && b1 <= 0x8F && is_cont(pos + 2) && is_cont(pos + 3)) {
                return 4;
            }
        }
        return 0;
    }
    return 0;
}

bool is_ident_start(char c) noexcept {
    const auto uc = static_cast<unsigned char>(c);
    return std::isalpha(uc) != 0 || c == '_';
}

bool is_ident_continue(char c) noexcept {
    const auto uc = static_cast<unsigned char>(c);
    return std::isalnum(uc) != 0 || c == '_';
}

bool is_digit_char(char c) noexcept {
    return c >= '0' && c <= '9';
}

TokenKind classify_keyword(std::string_view text) noexcept {
    if (text == "_")      return TokenKind::Underscore;
    if (text == "import") return TokenKind::KwImport;
    if (text == "type")   return TokenKind::KwType;
    if (text == "extern") return TokenKind::KwExtern;
    if (text == "fn")     return TokenKind::KwFn;
    if (text == "let")    return TokenKind::KwLet;
    if (text == "if")     return TokenKind::KwIf;
    if (text == "then")   return TokenKind::KwThen;
    if (text == "else")   return TokenKind::KwElse;
    if (text == "match")  return TokenKind::KwMatch;
    if (text == "req")    return TokenKind::KwReq;
    if (text == "ens")    return TokenKind::KwEns;
    if (text == "test")   return TokenKind::KwTest;
    if (text == "true")   return TokenKind::KwTrue;
    if (text == "false")  return TokenKind::KwFalse;
    if (text == "int")    return TokenKind::KwInt;
    if (text == "float")  return TokenKind::KwFloat;
    if (text == "bool")   return TokenKind::KwBool;
    if (text == "str")    return TokenKind::KwStr;
    if (text == "filter")  return TokenKind::KwFilter;
    if (text == "map")     return TokenKind::KwMap;
    if (text == "sort_by") return TokenKind::KwSortBy;
    if (text == "any")     return TokenKind::KwAny;
    if (text == "all")     return TokenKind::KwAll;
    if (text == "find")    return TokenKind::KwFind;
    if (text == "sum")     return TokenKind::KwSum;
    if (text == "count")   return TokenKind::KwCount;
    if (text == "min")     return TokenKind::KwMin;
    if (text == "max")     return TokenKind::KwMax;
    if (text == "fold")    return TokenKind::KwFold;
    return TokenKind::Ident;
}

} // namespace

std::string_view token_kind_name(TokenKind kind) noexcept {
    switch (kind) {
        case TokenKind::KwImport:   return "import";
        case TokenKind::KwType:     return "type";
        case TokenKind::KwExtern:   return "extern";
        case TokenKind::KwFn:       return "fn";
        case TokenKind::KwLet:      return "let";
        case TokenKind::KwIf:       return "if";
        case TokenKind::KwThen:     return "then";
        case TokenKind::KwElse:     return "else";
        case TokenKind::KwMatch:    return "match";
        case TokenKind::KwReq:      return "req";
        case TokenKind::KwEns:      return "ens";
        case TokenKind::KwTest:     return "test";
        case TokenKind::KwTrue:     return "true";
        case TokenKind::KwFalse:    return "false";
        case TokenKind::KwInt:      return "int";
        case TokenKind::KwFloat:    return "float";
        case TokenKind::KwBool:     return "bool";
        case TokenKind::KwStr:      return "str";
        case TokenKind::KwFilter:   return "filter";
        case TokenKind::KwMap:      return "map";
        case TokenKind::KwSortBy:   return "sort_by";
        case TokenKind::KwAny:      return "any";
        case TokenKind::KwAll:      return "all";
        case TokenKind::KwFind:     return "find";
        case TokenKind::KwSum:      return "sum";
        case TokenKind::KwCount:    return "count";
        case TokenKind::KwMin:      return "min";
        case TokenKind::KwMax:      return "max";
        case TokenKind::KwFold:     return "fold";
        case TokenKind::Underscore: return "_";
        case TokenKind::Ident:      return "identifier";
        case TokenKind::IntLit:     return "int literal";
        case TokenKind::FloatLit:   return "float literal";
        case TokenKind::StrLit:     return "str literal";
        case TokenKind::LParen:     return "(";
        case TokenKind::RParen:     return ")";
        case TokenKind::LBracket:   return "[";
        case TokenKind::RBracket:   return "]";
        case TokenKind::LBrace:     return "{";
        case TokenKind::RBrace:     return "}";
        case TokenKind::Colon:      return ":";
        case TokenKind::Semi:       return ";";
        case TokenKind::Comma:      return ",";
        case TokenKind::Pipe:       return "|";
        case TokenKind::Dot:        return ".";
        case TokenKind::DotDot:     return "..";
        case TokenKind::FatArrow:   return "=>";
        case TokenKind::Assign:     return "=";
        case TokenKind::EqEq:       return "==";
        case TokenKind::Bang:       return "!";
        case TokenKind::BangEq:     return "!=";
        case TokenKind::Lt:         return "<";
        case TokenKind::LtEq:       return "<=";
        case TokenKind::Gt:         return ">";
        case TokenKind::GtEq:       return ">=";
        case TokenKind::Plus:       return "+";
        case TokenKind::Minus:      return "-";
        case TokenKind::Star:       return "*";
        case TokenKind::Slash:      return "/";
        case TokenKind::Percent:    return "%";
        case TokenKind::AmpAmp:     return "&&";
        case TokenKind::PipePipe:   return "||";
        case TokenKind::Question:   return "?";
        case TokenKind::Eof:        return "EOF";
        case TokenKind::Invalid:    return "invalid";
    }
    return "unknown";
}

Lexer::Lexer(std::string_view source, DiagBag& diags) noexcept
    : source_(source), diags_(diags) {}

char Lexer::peek() const noexcept {
    return is_at_end() ? '\0' : source_[pos_];
}

char Lexer::peek_next() const noexcept {
    return (pos_ + 1 >= source_.size()) ? '\0' : source_[pos_ + 1];
}

char Lexer::advance() noexcept {
    const char c = source_[pos_++];
    if (c == '\n') {
        ++line_;
        col_ = 1;
    } else {
        ++col_;
    }
    return c;
}

bool Lexer::match(char expected) noexcept {
    if (is_at_end() || source_[pos_] != expected) {
        return false;
    }
    advance();
    return true;
}

void Lexer::skip_whitespace_and_comments() noexcept {
    while (!is_at_end()) {
        const char c = peek();
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            advance();
        } else if (c == '/' && peek_next() == '/') {
            while (!is_at_end() && peek() != '\n') {
                advance();
            }
        } else {
            break;
        }
    }
}

std::vector<Token> Lexer::tokenize() {
    std::vector<Token> tokens;
    tokens.reserve(source_.size() / 3 + 8);

    // Silently skip an optional leading UTF-8 BOM without advancing col_
    if (pos_ == 0 && source_.size() >= 3 &&
        static_cast<unsigned char>(source_[0]) == 0xEF &&
        static_cast<unsigned char>(source_[1]) == 0xBB &&
        static_cast<unsigned char>(source_[2]) == 0xBF) {
        pos_ = 3;
    }

    while (true) {
        skip_whitespace_and_comments();
        if (is_at_end()) {
            tokens.push_back(Token{TokenKind::Eof, source_.substr(pos_, 0), {}, line_, col_});
            break;
        }
        Token tok = scan_token();
        if (tok.kind != TokenKind::Invalid) {
            prev_kind_ = tok.kind;
            tokens.push_back(std::move(tok));
        } else {
            prev_kind_ = TokenKind::Invalid;
        }
    }
    return tokens;
}

Token Lexer::scan_token() {
    const std::size_t start_pos = pos_;
    const int start_line = line_;
    const int start_col = col_;
    const char c = advance();

    if (is_ident_start(c)) {
        return scan_identifier_or_keyword(start_pos, start_line, start_col);
    }
    if (is_digit_char(c)) {
        return scan_number(start_pos, start_line, start_col);
    }
    if (c == '"') {
        return scan_string(start_pos, start_line, start_col);
    }

    auto make_tok = [&](TokenKind kind) {
        return Token{kind, source_.substr(start_pos, pos_ - start_pos), {}, start_line, start_col};
    };

    switch (c) {
        case '(': return make_tok(TokenKind::LParen);
        case ')': return make_tok(TokenKind::RParen);
        case '[': return make_tok(TokenKind::LBracket);
        case ']': return make_tok(TokenKind::RBracket);
        case '{': return make_tok(TokenKind::LBrace);
        case '}': return make_tok(TokenKind::RBrace);
        case ':': return make_tok(TokenKind::Colon);
        case ';': return make_tok(TokenKind::Semi);
        case ',': return make_tok(TokenKind::Comma);
        case '+': return make_tok(TokenKind::Plus);
        case '-': return make_tok(TokenKind::Minus);
        case '*': return make_tok(TokenKind::Star);
        case '/': return make_tok(TokenKind::Slash);
        case '%': return make_tok(TokenKind::Percent);
        case '|':
            return make_tok(match('|') ? TokenKind::PipePipe : TokenKind::Pipe);
        case '&':
            if (match('&')) {
                return make_tok(TokenKind::AmpAmp);
            }
            diags_.report("E_LEX", start_line, start_col, "&", "&&",
                          "CAI has no '&' operator; use '&&' for logical AND or 'bit_and(a, b)' for bitwise AND");
            return make_tok(TokenKind::Invalid);
        case '^':
            diags_.report("E_LEX", start_line, start_col, "^", "bit_xor(a, b)",
                          "CAI has no '^' operator; use 'bit_xor(a, b)' for bitwise XOR");
            return make_tok(TokenKind::Invalid);
        case '~':
            diags_.report("E_LEX", start_line, start_col, "~", "bit_not(a)",
                          "CAI has no '~' operator; use 'bit_not(a)' for bitwise NOT");
            return make_tok(TokenKind::Invalid);
        case '=':
            if (match('=')) return make_tok(TokenKind::EqEq);
            if (match('>')) return make_tok(TokenKind::FatArrow);
            return make_tok(TokenKind::Assign);
        case '.':
            return make_tok(match('.') ? TokenKind::DotDot : TokenKind::Dot);
        case '!':
            return make_tok(match('=') ? TokenKind::BangEq : TokenKind::Bang);
        case '<':
            return make_tok(match('=') ? TokenKind::LtEq : TokenKind::Lt);
        case '>':
            return make_tok(match('=') ? TokenKind::GtEq : TokenKind::Gt);
        case '?':
            return make_tok(TokenKind::Question);
        case '#':
            if (source_.substr(pos_).starts_with("include")) {
                diags_.report("E_LEX", start_line, start_col, "#", "import or extern",
                              "CAI has no '#include'; use 'import \"sub/mod.cai\"' for CAI modules or 'extern \"<header>\" fn ...' for C++ headers");
            } else {
                diags_.report("E_LEX", start_line, start_col, "#", "valid token",
                              "unexpected character in CAI source (comments use '//', not '#')");
            }
            return make_tok(TokenKind::Invalid);
        default: {
            const auto uc = static_cast<unsigned char>(c);
            if (uc >= 0x80) {
                const std::size_t seq_len = valid_utf8_seq_len(source_, start_pos);
                if (seq_len > 1) {
                    pos_ += (seq_len - 1);
                    diags_.report("E_LEX", start_line, start_col,
                                  std::string(source_.substr(start_pos, seq_len)), "valid token",
                                  "unexpected non-ASCII character in CAI source");
                } else {
                    char buf[16];
                    std::snprintf(buf, sizeof(buf), "<0x%02X>", static_cast<unsigned int>(uc));
                    diags_.report("E_LEX", start_line, start_col, buf, "valid token",
                                  "unexpected non-ASCII byte in CAI source");
                }
            } else {
                diags_.report("E_LEX", start_line, start_col, std::string(1, c), "valid token",
                              "unexpected character in CAI source");
            }
            return make_tok(TokenKind::Invalid);
        }
    }
}

Token Lexer::scan_identifier_or_keyword(std::size_t start_pos, int start_line, int start_col) {
    while (!is_at_end() && is_ident_continue(peek())) {
        advance();
    }
    const std::string_view lex = source_.substr(start_pos, pos_ - start_pos);
    return Token{classify_keyword(lex), lex, {}, start_line, start_col};
}

Token Lexer::scan_number(std::size_t start_pos, int start_line, int start_col) {
    while (!is_at_end() && is_digit_char(peek())) {
        advance();
    }
    // Immediately after '.', digits are always a tuple index (e.g. t.0, t.0.1, t.0.x, t.0..t.1).
    if (prev_kind_ == TokenKind::Dot) {
        return Token{TokenKind::IntLit, source_.substr(start_pos, pos_ - start_pos), {}, start_line, start_col};
    }
    TokenKind kind = TokenKind::IntLit;
    if (peek() == '.') {
        if (peek_next() == '.') {
            // Stop before '..' range operator (e.g. '1..5' -> IntLit("1"), DotDot, IntLit("5"))
            return Token{TokenKind::IntLit, source_.substr(start_pos, pos_ - start_pos), {}, start_line, start_col};
        }
        if (is_digit_char(peek_next())) {
            kind = TokenKind::FloatLit;
            advance(); // consume '.'
            while (!is_at_end() && is_digit_char(peek())) {
                advance();
            }
        } else {
            const int dot_col = col_;
            advance(); // consume stray '.'
            diags_.report("E_LEX", line_, dot_col, ".", "digit",
                          "float literal requires at least one digit after '.' (e.g. 3.0)");
            return Token{TokenKind::Invalid, source_.substr(start_pos, pos_ - start_pos), {}, start_line, start_col};
        }
    }
    return Token{kind, source_.substr(start_pos, pos_ - start_pos), {}, start_line, start_col};
}

Token Lexer::scan_string(std::size_t start_pos, int start_line, int start_col) {
    std::string decoded;
    while (!is_at_end() && peek() != '"') {
        if (peek() == '\n' || peek() == '\r') {
            diags_.report("E_LEX", start_line, start_col, "newline", "\"",
                          "unterminated string literal");
            return Token{TokenKind::Invalid, source_.substr(start_pos, pos_ - start_pos), {}, start_line, start_col};
        }
        const char ch = advance();
        if (ch == '\\') {
            if (is_at_end()) {
                break;
            }
            const int esc_line = line_;
            const int esc_col = col_ - 1;
            const char esc = advance();
            switch (esc) {
                case 'n':  decoded.push_back('\n'); break;
                case 't':  decoded.push_back('\t'); break;
                case 'r':  decoded.push_back('\r'); break;
                case '"':  decoded.push_back('"');  break;
                case '\\': decoded.push_back('\\'); break;
                case '0':  decoded.push_back('\0'); break;
                default:
                    diags_.report("E_LEX", esc_line, esc_col,
                                  std::string("\\") + esc, "valid escape",
                                  "supported string escapes are \\n, \\t, \\r, \\\", \\\\, \\0");
                    return Token{TokenKind::Invalid, source_.substr(start_pos, pos_ - start_pos), {}, start_line, start_col};
            }
        } else {
            decoded.push_back(ch);
        }
    }

    if (is_at_end()) {
        diags_.report("E_LEX", start_line, start_col, "EOF", "\"",
                      "unterminated string literal");
        return Token{TokenKind::Invalid, source_.substr(start_pos, pos_ - start_pos), {}, start_line, start_col};
    }

    advance(); // consume closing '"'
    return Token{
        TokenKind::StrLit,
        source_.substr(start_pos, pos_ - start_pos),
        std::move(decoded),
        start_line,
        start_col,
    };
}

} // namespace cai
