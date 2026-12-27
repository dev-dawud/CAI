#include "parser.h"

#include <charconv>
#include <cstdlib>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace cai {

namespace {

std::optional<BinaryOp> section_binary_op(TokenKind kind) noexcept {
    switch (kind) {
        case TokenKind::EqEq:    return BinaryOp::Eq;
        case TokenKind::BangEq:  return BinaryOp::Ne;
        case TokenKind::Lt:      return BinaryOp::Lt;
        case TokenKind::LtEq:    return BinaryOp::Le;
        case TokenKind::Gt:      return BinaryOp::Gt;
        case TokenKind::GtEq:    return BinaryOp::Ge;
        case TokenKind::Plus:    return BinaryOp::Add;
        case TokenKind::Minus:   return BinaryOp::Sub;
        case TokenKind::Star:    return BinaryOp::Mul;
        case TokenKind::Slash:   return BinaryOp::Div;
        case TokenKind::Percent: return BinaryOp::Mod;
        default:                 return std::nullopt;
    }
}

bool is_binary_continuation_token(TokenKind kind) noexcept {
    switch (kind) {
        case TokenKind::Plus:
        case TokenKind::Minus:
        case TokenKind::Star:
        case TokenKind::Slash:
        case TokenKind::Percent:
        case TokenKind::EqEq:
        case TokenKind::BangEq:
        case TokenKind::Lt:
        case TokenKind::LtEq:
        case TokenKind::Gt:
        case TokenKind::GtEq:
        case TokenKind::AmpAmp:
        case TokenKind::PipePipe:
        case TokenKind::DotDot:
            return true;
        default:
            return false;
    }
}

bool is_non_unary_section_op(TokenKind kind) noexcept {
    switch (kind) {
        case TokenKind::EqEq:
        case TokenKind::BangEq:
        case TokenKind::Lt:
        case TokenKind::LtEq:
        case TokenKind::Gt:
        case TokenKind::GtEq:
        case TokenKind::Plus:
        case TokenKind::Star:
        case TokenKind::Slash:
        case TokenKind::Percent:
            return true;
        default:
            return false;
    }
}

struct BoolScopeGuard {
    bool& flag;
    bool prev;

    BoolScopeGuard(bool& target, bool value) noexcept : flag(target), prev(target) {
        flag = value;
    }
    ~BoolScopeGuard() noexcept {
        flag = prev;
    }

    BoolScopeGuard(const BoolScopeGuard&) = delete;
    BoolScopeGuard& operator=(const BoolScopeGuard&) = delete;
};

struct DepthGuard {
    int& depth;

    explicit DepthGuard(int& target) noexcept : depth(target) {
        ++depth;
    }
    ~DepthGuard() noexcept {
        --depth;
    }

    DepthGuard(const DepthGuard&) = delete;
    DepthGuard& operator=(const DepthGuard&) = delete;
};

bool is_nullary_stage_boundary(const Token& next_tok, const Token& after_next_tok) noexcept {
    switch (next_tok.kind) {
        case TokenKind::Pipe:
        case TokenKind::Eof:
        case TokenKind::KwImport:
        case TokenKind::KwType:
        case TokenKind::KwExtern:
        case TokenKind::KwTest:
        case TokenKind::Assign:
        case TokenKind::Colon:
        case TokenKind::Semi:
        case TokenKind::Comma:
        case TokenKind::RParen:
        case TokenKind::RBracket:
        case TokenKind::LBrace:
        case TokenKind::RBrace:
        case TokenKind::FatArrow:
        case TokenKind::KwThen:
        case TokenKind::KwElse:
        case TokenKind::KwEns:
            return true;
        case TokenKind::KwFn:
            return after_next_tok.kind == TokenKind::Ident;
        case TokenKind::Ident:
            return (next_tok.lexeme == "struct" || next_tok.lexeme == "class" ||
                    next_tok.lexeme == "enum") &&
                   after_next_tok.kind == TokenKind::Ident;
        default:
            return false;
    }
}

bool is_ident_or_underscore(TokenKind kind) noexcept {
    return kind == TokenKind::Ident || kind == TokenKind::Underscore;
}

bool is_pipe_stage_keyword(TokenKind kind) noexcept {
    switch (kind) {
        case TokenKind::KwFilter:
        case TokenKind::KwMap:
        case TokenKind::KwSortBy:
        case TokenKind::KwAny:
        case TokenKind::KwAll:
        case TokenKind::KwFind:
        case TokenKind::KwSum:
        case TokenKind::KwCount:
        case TokenKind::KwMin:
        case TokenKind::KwMax:
        case TokenKind::KwFold:
            return true;
        default:
            return false;
    }
}

bool is_ood_type_alias_ident(std::string_view lex) noexcept {
    return lex == "flt" || lex == "f64" || lex == "f32" || lex == "double" ||
           lex == "string" || lex == "String" ||
           lex == "i32" || lex == "i64" || lex == "int64_t" ||
           lex == "void";
}

bool is_paren_lambda_header(const std::vector<Token>& tokens,
                            std::size_t pos,
                            bool allow_fat_arrow) noexcept {
    if (pos >= tokens.size() || tokens[pos].kind != TokenKind::LParen) {
        return false;
    }
    std::size_t idx = pos + 1;
    if (idx >= tokens.size() || !is_ident_or_underscore(tokens[idx].kind)) {
        return false;
    }
    ++idx;
    auto skip_opt_param_type = [&]() noexcept {
        if (idx < tokens.size() && tokens[idx].kind == TokenKind::Colon) {
            ++idx;
            if (idx < tokens.size() &&
                (tokens[idx].kind == TokenKind::Ident || tokens[idx].kind == TokenKind::KwInt ||
                 tokens[idx].kind == TokenKind::KwFloat || tokens[idx].kind == TokenKind::KwBool ||
                 tokens[idx].kind == TokenKind::KwStr)) {
                ++idx;
            }
        }
    };
    skip_opt_param_type();
    while (idx < tokens.size() && tokens[idx].kind == TokenKind::Comma) {
        ++idx;
        if (idx >= tokens.size() || !is_ident_or_underscore(tokens[idx].kind)) {
            return false;
        }
        ++idx;
        skip_opt_param_type();
    }
    if (idx >= tokens.size() || tokens[idx].kind != TokenKind::RParen) {
        return false;
    }
    ++idx;
    if (allow_fat_arrow && idx < tokens.size() && tokens[idx].kind == TokenKind::FatArrow) {
        return true;
    }
    if (idx + 1 < tokens.size() && tokens[idx].kind == TokenKind::Minus &&
        tokens[idx + 1].kind == TokenKind::Gt) {
        return true;
    }
    return false;
}

} // namespace

Parser::Parser(const std::vector<Token>& tokens, DiagBag& diags) noexcept
    : tokens_(tokens), diags_(diags) {}

const Token& Parser::peek() const noexcept {
    return tokens_[current_];
}

const Token& Parser::peek_next() const noexcept {
    if (current_ + 1 < tokens_.size()) {
        return tokens_[current_ + 1];
    }
    return tokens_.back();
}

const Token& Parser::previous() const noexcept {
    return tokens_[current_ > 0 ? current_ - 1 : 0];
}

bool Parser::is_at_end() const noexcept {
    return peek().kind == TokenKind::Eof;
}

bool Parser::check(TokenKind kind) const noexcept {
    return peek().kind == kind;
}

bool Parser::match(TokenKind kind) noexcept {
    if (check(kind)) {
        advance();
        return true;
    }
    return false;
}

const Token& Parser::advance() noexcept {
    if (!is_at_end()) {
        ++current_;
    }
    return previous();
}

const Token* Parser::expect(TokenKind kind, std::string_view want_desc, std::string_view hint) {
    if (check(kind)) {
        return &advance();
    }
    const Token& tok = peek();
    const std::string got = tok.kind == TokenKind::Eof ? "EOF" : std::string(tok.lexeme);
    std::string effective_hint(hint);
    if (tok.lexeme == "or" || tok.lexeme == "and" || tok.lexeme == "not") {
        effective_hint = "use '||', '&&', '!' instead of 'or', 'and', 'not'";
    } else if (tok.kind == TokenKind::FatArrow && kind != TokenKind::FatArrow) {
        effective_hint =
            "'=>' is only valid in 'test f: args => expected' or 'match' arms; use 'if c then a else b' or '_' in pipelines";
    } else if (tok.lexeme == "in" && kind == TokenKind::Semi) {
        effective_hint = "separate 'let x = expr' from body with ';' (CAI does not use 'in')";
    } else if (tok.lexeme == "in") {
        effective_hint = "CAI has no 'in' operator; use explicit comparisons or a pipeline";
    }
    diags_.report("E_SYNTAX", tok.line, tok.col, got, std::string(want_desc), effective_hint);
    return nullptr;
}

void Parser::report_syntax(int line,
                           int col,
                           std::string_view got,
                           std::string_view want,
                           std::string_view hint) {
    diags_.report("E_SYNTAX", line, col, std::string(got), std::string(want), std::string(hint));
}

void Parser::synchronize_top_level() noexcept {
    while (!is_at_end()) {
        if (check(TokenKind::KwImport) || check(TokenKind::KwTest) ||
            check(TokenKind::KwType) || check(TokenKind::KwExtern)) {
            return;
        }
        if (check(TokenKind::KwFn) && peek_next().kind == TokenKind::Ident &&
            (current_ == 0 || previous().kind != TokenKind::Assign)) {
            return;
        }
        advance();
    }
}

bool Parser::at_decl_boundary() const noexcept {
    const Token& tok = peek();
    return is_at_end() || check(TokenKind::KwImport) || check(TokenKind::KwType) ||
           check(TokenKind::KwExtern) || check(TokenKind::KwFn) || check(TokenKind::KwTest) ||
           (tok.kind == TokenKind::Ident &&
            (tok.lexeme == "struct" || tok.lexeme == "class" || tok.lexeme == "enum") &&
            tok.line > previous().line);
}

Program Parser::parse_program() {
    Program prog;
    while (!is_at_end()) {
        if (match(TokenKind::KwImport)) {
            if (auto imp = parse_import_decl()) {
                prog.imports.push_back(std::move(*imp));
            } else {
                synchronize_top_level();
            }
        } else if (match(TokenKind::KwType)) {
            if (auto td = parse_type_decl()) {
                prog.types.push_back(std::move(*td));
            } else {
                synchronize_top_level();
            }
        } else if (match(TokenKind::KwExtern)) {
            if (auto ext = parse_extern_decl()) {
                prog.externs.push_back(std::move(*ext));
            } else {
                synchronize_top_level();
            }
        } else if (match(TokenKind::KwFn)) {
            if (auto fn = parse_fn_decl()) {
                prog.functions.push_back(std::move(*fn));
            } else {
                synchronize_top_level();
            }
        } else if (match(TokenKind::KwTest)) {
            if (!parse_test_decls(prog.tests)) {
                synchronize_top_level();
            }
        } else {
            const Token& tok = peek();
            std::string want = "'import', 'type', 'fn', 'extern', or 'test'";
            std::string hint = "top-level declarations must start with " + want;
            if (tok.kind == TokenKind::Ident &&
                (tok.lexeme == "from" || tok.lexeme == "use" || tok.lexeme == "mod")) {
                want = "import";
                hint = "CAI uses headerless flat file imports: write 'import \"path/to/mod.cai\"'";
            } else if (tok.kind == TokenKind::Ident && (tok.lexeme == "struct" || tok.lexeme == "class")) {
                const std::string ex_name =
                    (peek_next().kind == TokenKind::Ident) ? std::string(peek_next().lexeme) : "Foo";
                want = "type";
                hint = "use 'type " + ex_name + " = { x:int, y:int }' instead of '" +
                       std::string(tok.lexeme) + " " + ex_name + " { ... }'";
            } else if (tok.kind == TokenKind::Ident && tok.lexeme == "enum") {
                const std::string ex_name =
                    (peek_next().kind == TokenKind::Ident) ? std::string(peek_next().lexeme) : "Token";
                want = "type";
                hint = "use 'type " + ex_name + " = Variant(T) | Other' instead of 'enum " +
                       ex_name + " { ... }'";
            } else if (tok.kind == TokenKind::Semi) {
                want = "end of declaration";
                hint = "remove trailing ';' at end of function body (';' is only used after 'let x = expr;')";
            } else if (tok.lexeme == "def") {
                hint = "use 'fn' instead of Python 'def' to declare a function";
            } else if (tok.lexeme == "or" || tok.lexeme == "and" || tok.lexeme == "not") {
                want = "logical operator";
                hint = "use '||', '&&', '!' instead of 'or', 'and', 'not'";
            } else if (tok.kind == TokenKind::FatArrow) {
                want = "expression";
                hint = "'=>' is only valid in 'test f: args => expected'; use 'if c then a else b' or '_' in pipelines";
            } else if (tok.lexeme == "in") {
                want = "comparison or '|'";
                hint = "CAI has no 'in' operator; use explicit comparisons or a pipeline";
            }
            diags_.report("E_SYNTAX", tok.line, tok.col, std::string(tok.lexeme), want, hint);
            advance();
            synchronize_top_level();
        }
    }
    return prog;
}

std::optional<ImportDecl> Parser::parse_import_decl() {
    const Token& imp_tok = previous();
    if (check(TokenKind::LBrace)) {
        const Token& lb = peek();
        report_syntax(lb.line, lb.col, "{", "quoted .cai path",
                      "CAI imports share a flat namespace; write 'import \"path/to/mod.cai\"' without '{ ... }'");
        return std::nullopt;
    }
    if (check(TokenKind::Ident)) {
        const Token& id = peek();
        report_syntax(id.line, id.col, id.lexeme, "quoted .cai path",
                      "quote the relative .cai file path: 'import \"" + std::string(id.lexeme) + ".cai\"'");
        return std::nullopt;
    }
    const Token* path_tok = expect(
        TokenKind::StrLit,
        "quoted .cai path",
        "specify a relative .cai file path string after 'import' (e.g. 'import \"sub/util.cai\"')");
    if (!path_tok) {
        return std::nullopt;
    }
    if (check(TokenKind::Ident) && peek().lexeme == "as") {
        const Token& as_tok = peek();
        report_syntax(as_tok.line, as_tok.col, "as", "end of import declaration",
                      "CAI imports share a flat namespace; omit 'as ...' and write 'import \"" +
                          path_tok->str_value + "\"'");
        return std::nullopt;
    }
    if (check(TokenKind::Semi)) {
        const Token& semi = peek();
        report_syntax(semi.line, semi.col, ";", "end of import declaration",
                      "remove trailing ';' after import declaration");
        return std::nullopt;
    }
    if (!at_decl_boundary()) {
        const Token& tok = peek();
        report_syntax(tok.line, tok.col, tok.lexeme, "end of import declaration",
                      "unexpected token after import declaration");
        return std::nullopt;
    }
    return ImportDecl{path_tok->str_value, imp_tok.line, imp_tok.col};
}

std::optional<TypeDecl> Parser::parse_type_decl() {
    const Token& type_tok = previous();
    TypeDecl decl;
    decl.line = type_tok.line;
    decl.col = type_tok.col;

    if (peek().kind == TokenKind::KwInt || peek().kind == TokenKind::KwFloat ||
        peek().kind == TokenKind::KwBool || peek().kind == TokenKind::KwStr) {
        const Token& bad = peek();
        diags_.report("E_SYNTAX", bad.line, bad.col, std::string(bad.lexeme), "struct type name",
                      "cannot redefine built-in type '" + std::string(bad.lexeme) + "'");
        return std::nullopt;
    }

    const Token* name_tok = expect(TokenKind::Ident, "type name",
                                   "type declaration syntax is 'type Name = { field:type, ... }'");
    if (!name_tok) {
        return std::nullopt;
    }
    decl.name = std::string(name_tok->lexeme);

    if (is_ood_type_alias_ident(decl.name)) {
        diags_.report("E_SYNTAX", name_tok->line, name_tok->col, decl.name, "type name",
                      "'" + decl.name + "' is reserved as a primitive type spelling hint; choose a distinct type name");
        return std::nullopt;
    }
    if (is_reserved_type_or_variant(decl.name)) {
        diags_.report("E_SYNTAX", name_tok->line, name_tok->col, decl.name, "type name",
                      "cannot redefine built-in type or variant '" + decl.name + "'");
        return std::nullopt;
    }

    if (check(TokenKind::LBrace)) {
        const Token& lb = peek();
        diags_.report("E_SYNTAX", lb.line, lb.col, "{", "=",
                      "missing '=' in type declaration (write 'type " + decl.name + " = { x:int, y:int }')");
        return std::nullopt;
    }
    if (!expect(TokenKind::Assign, "=",
                "type declaration syntax is 'type " + decl.name + " = { field:type, ... }' or 'type " +
                    decl.name + " = Variant(T) | Other'")) {
        return std::nullopt;
    }

    if (check(TokenKind::Pipe)) {
        const Token& pipe_tok = peek();
        diags_.report("E_SYNTAX", pipe_tok.line, pipe_tok.col, "|", "variant name",
                      "omit leading '|' after '=' in sum type declaration (write 'type " + decl.name +
                          " = A | B')");
        return std::nullopt;
    }

    if (check(TokenKind::Ident)) {
        if (peek().lexeme == "enum") {
            const Token& bad = peek();
            diags_.report("E_SYNTAX", bad.line, bad.col, "enum", "variant name",
                          "write sum types directly as 'type " + decl.name +
                              " = Variant(T) | Other' without 'enum'");
            return std::nullopt;
        }
        if (peek_next().kind == TokenKind::LBracket || peek_next().kind == TokenKind::Lt) {
            const Token& bad = peek();
            diags_.report("E_SYNTAX", bad.line, bad.col, std::string(bad.lexeme), "{ or variant",
                          "CAI 'type' only declares value structs '{ field:type, ... }' or sum types 'A(T) | B' (type aliases are not supported)");
            return std::nullopt;
        }
        if (!parse_sum_type_body(decl)) {
            return std::nullopt;
        }
        return decl;
    }

    if (!check(TokenKind::LBrace)) {
        const Token& bad = peek();
        const std::string got = bad.kind == TokenKind::Eof ? "EOF" : std::string(bad.lexeme);
        diags_.report("E_SYNTAX", bad.line, bad.col, got, "{ or variant",
                      "CAI 'type' only declares value structs with '{ field:type, ... }' or sum types 'A(T) | B' (type aliases are not supported)");
        return std::nullopt;
    }
    advance(); // '{'

    if (check(TokenKind::RBrace)) {
        const Token& rb = peek();
        diags_.report("E_SYNTAX", rb.line, rb.col, "}", "field:type",
                      "value structs must have at least 1 field (e.g. 'type " + decl.name + " = { x:int }')");
        return std::nullopt;
    }

    int field_count = 0;
    while (true) {
        if (++field_count > kMaxChainLen) {
            const Token& tok = peek();
            diags_.report("E_SYNTAX", tok.line, tok.col, std::string(tok.lexeme), "}",
                          "struct field count exceeds maximum length (128)");
            return std::nullopt;
        }
        const Token* field_name = expect(TokenKind::Ident, "field name",
                                         "struct field format is 'name:type'");
        if (!field_name) {
            return std::nullopt;
        }
        if (check(TokenKind::Comma) || check(TokenKind::LParen) || check(TokenKind::RBrace)) {
            const Token& bad = peek();
            diags_.report("E_SYNTAX", bad.line, bad.col, std::string(bad.lexeme), ":",
                          "struct field format is 'name:type' (for a sum type omit braces and write 'type " +
                              decl.name + " = " + std::string(field_name->lexeme) + " | ...')");
            return std::nullopt;
        }
        if (!expect(TokenKind::Colon, ":", "struct field format is 'name:type'")) {
            return std::nullopt;
        }
        auto field_type = parse_type();
        if (!field_type) {
            return std::nullopt;
        }
        decl.fields.push_back(FieldDecl{
            std::string(field_name->lexeme),
            std::move(*field_type),
            field_name->line,
            field_name->col,
        });

        if (match(TokenKind::Comma)) {
            if (check(TokenKind::RBrace)) {
                const Token& comma = previous();
                diags_.report("E_SYNTAX", comma.line, comma.col, ",", "}",
                              "remove trailing ',' after last struct field");
                return std::nullopt;
            }
            continue;
        }
        if (check(TokenKind::Semi)) {
            const Token& semi = peek();
            diags_.report("E_SYNTAX", semi.line, semi.col, ";", ",",
                          "separate struct fields with ',' instead of ';' (e.g. 'type " + decl.name +
                              " = { x:int, y:int }')");
            return std::nullopt;
        }
        break;
    }

    if (!expect(TokenKind::RBrace, "}", "close struct declaration with '}'")) {
        return std::nullopt;
    }
    if (check(TokenKind::Semi)) {
        const Token& semi = peek();
        diags_.report("E_SYNTAX", semi.line, semi.col, ";", "end of type declaration",
                      "remove trailing ';' after type declaration");
        return std::nullopt;
    }
    return decl;
}

bool Parser::parse_sum_type_body(TypeDecl& decl) {
    decl.is_sum = true;
    int variant_count = 0;
    while (true) {
        if (++variant_count > kMaxChainLen) {
            const Token& tok = peek();
            report_syntax(tok.line, tok.col, tok.lexeme, "end of type declaration",
                          "sum type variant count exceeds maximum length (128)");
            return false;
        }
        if (check(TokenKind::Ident) && is_reserved_type_or_variant(peek().lexeme)) {
            const Token& bad = peek();
            report_syntax(bad.line, bad.col, bad.lexeme, "variant name",
                          "'" + std::string(bad.lexeme) +
                              "' is a reserved built-in type or variant name; choose a distinct variant name");
            return false;
        }
        const Token* var_tok = expect(TokenKind::Ident, "variant name",
                                      "sum type syntax is 'type " + decl.name + " = Variant(T) | Other'");
        if (!var_tok) {
            return false;
        }

        VariantDecl vdecl;
        vdecl.name = std::string(var_tok->lexeme);
        vdecl.line = var_tok->line;
        vdecl.col = var_tok->col;

        if (check(TokenKind::LBrace)) {
            const Token& lb = peek();
            report_syntax(lb.line, lb.col, "{", "( or |",
                          "sum type variants use positional payload types '" + vdecl.name +
                              "(int, str)', not '{ ... }'");
            return false;
        }

        if (match(TokenKind::LParen)) {
            if (check(TokenKind::RParen)) {
                const Token& rp = peek();
                report_syntax(rp.line, rp.col, ")", "payload type",
                              "omit empty '()' on zero-argument variant '" + vdecl.name +
                                  "' (write 'type " + decl.name + " = ... | " + vdecl.name + "')");
                return false;
            }
            int payload_count = 0;
            while (true) {
                if (++payload_count > kMaxChainLen) {
                    const Token& tok = peek();
                    report_syntax(tok.line, tok.col, tok.lexeme, ")",
                                  "variant payload arity exceeds maximum length (128)");
                    return false;
                }
                if (check(TokenKind::Ident) && peek_next().kind == TokenKind::Colon) {
                    const Token& colon = peek_next();
                    report_syntax(colon.line, colon.col, ":", "payload type",
                                  "sum type variants take positional types only, e.g. '" + vdecl.name +
                                      "(int)' without field names");
                    return false;
                }
                auto pt = parse_type();
                if (!pt) {
                    return false;
                }
                vdecl.payload_types.push_back(std::move(*pt));
                if (match(TokenKind::Comma)) {
                    if (check(TokenKind::RParen)) {
                        const Token& comma = previous();
                        report_syntax(comma.line, comma.col, ",", ")",
                                      "remove trailing ',' in variant payload list");
                        return false;
                    }
                    continue;
                }
                break;
            }
            if (!expect(TokenKind::RParen, ")", "close variant payload types with ')'")) {
                return false;
            }
        }

        decl.variants.push_back(std::move(vdecl));

        if (match(TokenKind::Pipe)) {
            if (at_decl_boundary() || check(TokenKind::Semi)) {
                const Token& tok = peek();
                const std::string_view got = tok.kind == TokenKind::Eof ? std::string_view("EOF") : tok.lexeme;
                report_syntax(tok.line, tok.col, got, "variant name",
                              "expected variant name after '|' in sum type '" + decl.name + "'");
                return false;
            }
            continue;
        }
        break;
    }

    if (check(TokenKind::Semi)) {
        const Token& semi = peek();
        report_syntax(semi.line, semi.col, ";", "end of type declaration",
                      "remove trailing ';' after type declaration");
        return false;
    }
    if (!at_decl_boundary()) {
        const Token& tok = peek();
        report_syntax(tok.line, tok.col, tok.lexeme, "end of type declaration",
                      "unexpected token after sum type declaration (separate variants with '|')");
        return false;
    }
    return true;
}

bool Parser::parse_signature(CallableDecl& decl) {
    const Token* name_tok = expect(TokenKind::Ident, "function name");
    if (!name_tok) {
        return false;
    }
    decl.name = std::string(name_tok->lexeme);
    if (is_reserved_type_or_variant(decl.name)) {
        diags_.report("E_NAME", name_tok->line, name_tok->col, decl.name, "unique function name",
                      "'" + decl.name + "' is a reserved built-in type or variant constructor");
        return false;
    }

    if (!expect(TokenKind::LParen, "(")) {
        return false;
    }

    if (!check(TokenKind::RParen)) {
        do {
            if (is_pipe_stage_keyword(peek().kind)) {
                const Token& bad = advance();
                diags_.report(
                    "E_SYNTAX",
                    bad.line,
                    bad.col,
                    std::string(bad.lexeme),
                    "parameter name",
                    "'" + std::string(bad.lexeme) +
                        "' is a reserved pipeline keyword; choose another variable name");
                return false;
            }
            if (check(TokenKind::KwMatch)) {
                const Token& bad = advance();
                diags_.report("E_SYNTAX", bad.line, bad.col, "match", "parameter name",
                              "'match' is a reserved keyword; choose another variable name");
                return false;
            }
            const Token* param_name = expect(TokenKind::Ident, "parameter name");
            if (!param_name) {
                return false;
            }
            if (is_reserved_type_or_variant(param_name->lexeme)) {
                diags_.report("E_NAME", param_name->line, param_name->col,
                              std::string(param_name->lexeme), "parameter name",
                              "'" + std::string(param_name->lexeme) +
                                  "' is a reserved built-in type or variant name; choose another parameter name");
                return false;
            }
            if (!expect(TokenKind::Colon, ":", "parameter format is 'name:type'")) {
                return false;
            }
            auto param_type = parse_type();
            if (!param_type) {
                return false;
            }
            decl.params.push_back(Param{
                std::string(param_name->lexeme),
                std::move(*param_type),
                param_name->line,
                param_name->col,
            });
        } while (match(TokenKind::Comma));
    }

    if (!expect(TokenKind::RParen, ")")) {
        return false;
    }

    if (check(TokenKind::Minus) && peek_next().kind == TokenKind::Gt) {
        const Token& arrow = peek();
        diags_.report("E_SYNTAX", arrow.line, arrow.col, "->", "return type",
                      "omit '->' before return type (write 'fn " + decl.name + "(...)int = ...')");
        return false;
    }

    auto ret_type = parse_type();
    if (!ret_type) {
        return false;
    }
    decl.return_type = std::move(*ret_type);
    return true;
}

bool Parser::parse_contracts(CallableDecl& decl, bool is_extern) {
    if (match(TokenKind::KwReq)) {
        decl.req_expr = parse_expr(/*allow_pipe=*/true);
        if (!decl.req_expr) {
            return false;
        }
    }

    if (match(TokenKind::KwEns)) {
        decl.ens_expr = parse_expr(/*allow_pipe=*/true);
        if (!decl.ens_expr) {
            return false;
        }
        if (check(TokenKind::KwReq)) {
            const Token& req_tok = peek();
            diags_.report(
                "E_SYNTAX",
                req_tok.line,
                req_tok.col,
                "req",
                is_extern ? "end of extern declaration" : "=",
                is_extern ? "write 'req' before 'ens' in extern declarations"
                          : "write 'req' before 'ens' (e.g. 'fn f(x:int)int req ... ens ... = expr')");
            return false;
        }
    }
    return true;
}

std::optional<ExternDecl> Parser::parse_extern_decl() {
    ExternDecl decl;
    decl.line = previous().line;
    decl.col = previous().col;
    const Token* header = expect(TokenKind::StrLit, "header string",
        "specify a C++20 header string after 'extern' (e.g. 'extern \"<cmath>\" fn sqrt(x:float)float = \"std::sqrt\"')");
    if (!header) {
        // Do not recover at the 'fn' belonging to this malformed declaration.
        if (peek().line == decl.line) match(TokenKind::KwFn);
        return std::nullopt;
    }
    decl.header = header->str_value;
    decl.header_line = header->line;
    decl.header_col = header->col;
    if (!expect(TokenKind::KwFn, "fn",
                "write 'fn' after header string: 'extern \"<header>\" fn name(p:T)Ret'")) {
        return std::nullopt;
    }

    decl.symbol_line = peek().line;
    decl.symbol_col = peek().col;
    if (!parse_signature(decl)) {
        return std::nullopt;
    }
    if (match(TokenKind::Assign)) {
        const Token* symbol = expect(TokenKind::StrLit, "quoted C++ symbol",
            "C++ symbol name after '=' must be a quoted string literal (e.g. '= \"std::sqrt\"')");
        if (!symbol) {
            return std::nullopt;
        }
        decl.cpp_symbol = symbol->str_value;
        decl.symbol_line = symbol->line;
        decl.symbol_col = symbol->col;
    } else {
        decl.cpp_symbol = decl.name;
    }
    if (!parse_contracts(decl, /*is_extern=*/true)) {
        return std::nullopt;
    }
    if (!at_decl_boundary()) {
        const Token& tok = peek();
        std::string_view hint = "unexpected token after extern declaration";
        if (tok.kind == TokenKind::Semi) {
            hint = "remove trailing ';' after extern declaration";
        } else if (tok.kind == TokenKind::Assign && decl.needs_wrapper()) {
            hint = "place '= \"cpp_symbol\"' immediately after the return type and before 'req'/'ens'";
        }
        report_syntax(tok.line, tok.col, tok.lexeme, "end of extern declaration", hint);
        return std::nullopt;
    }
    return decl;
}

std::optional<FnDecl> Parser::parse_fn_decl() {
    FnDecl decl;
    decl.line = previous().line;
    decl.col = previous().col;
    if (!parse_signature(decl)) {
        return std::nullopt;
    }

    if (!check(TokenKind::KwReq) && !check(TokenKind::KwEns) && !check(TokenKind::Assign)) {
        const Token& tok = peek();
        const std::string got = tok.kind == TokenKind::Eof ? "EOF" : std::string(tok.lexeme);
        std::string hint =
            "expected '=', 'req', or 'ens' after return type (e.g. 'fn f(x:int)int = expr')";
        if (tok.kind == TokenKind::LBrace) {
            hint = "function body starts with '= expr' (CAI omits '{' and '}' blocks)";
        }
        diags_.report("E_SYNTAX", tok.line, tok.col, got, "'=', 'req', or 'ens'", hint);
        return std::nullopt;
    }

    if (!parse_contracts(decl, /*is_extern=*/false)) {
        return std::nullopt;
    }

    if (!expect(TokenKind::Assign, "=", "function body starts with '= expr' (no '{' block)")) {
        return std::nullopt;
    }

    decl.body = parse_expr(/*allow_pipe=*/true);
    if (!decl.body) {
        return std::nullopt;
    }

    // Check for trailing syntax pitfalls immediately after a function body before returning to top-level
    if (!at_decl_boundary()) {
        const Token& tok = peek();
        if (tok.kind == TokenKind::Assign && (decl.req_expr != nullptr || decl.ens_expr != nullptr)) {
            diags_.report(
                "E_SYNTAX",
                tok.line,
                tok.col,
                "=",
                "end of function",
                "unexpected second '='; did you mean '==' inside 'req'/'ens'? Single '=' starts the function body");
        } else if (tok.kind == TokenKind::KwEns && decl.req_expr != nullptr) {
            diags_.report(
                "E_SYNTAX",
                tok.line,
                tok.col,
                "ens",
                "end of function",
                "place 'ens' before '= body' (if you wrote 'req ... = ...', use '==' inside 'req'; single '=' starts the function body)");
        } else if (tok.kind == TokenKind::KwEns) {
            diags_.report(
                "E_SYNTAX",
                tok.line,
                tok.col,
                "ens",
                "end of function",
                "place 'ens' before '= body' (e.g. 'fn f(x:int)int ens _ >= 0 = expr')");
        } else if (tok.kind == TokenKind::Assign) {
            diags_.report(
                "E_SYNTAX",
                tok.line,
                tok.col,
                "=",
                "==",
                "use '==' for equality comparison; single '=' starts a function body or 'let' binding");
        } else if (tok.kind == TokenKind::Semi) {
            diags_.report(
                "E_SYNTAX",
                tok.line,
                tok.col,
                ";",
                "end of function",
                "remove trailing ';' at end of function body (';' is only used after 'let x = expr;')");
        } else if (tok.lexeme == "or" || tok.lexeme == "and" || tok.lexeme == "not") {
            diags_.report("E_SYNTAX", tok.line, tok.col, std::string(tok.lexeme),
                          "logical operator",
                          "use '||', '&&', '!' instead of 'or', 'and', 'not'");
        } else if (tok.kind == TokenKind::FatArrow) {
            diags_.report(
                "E_SYNTAX",
                tok.line,
                tok.col,
                "=>",
                "expression",
                "'=>' is only valid in 'test f: args => expected'; use 'if c then a else b' or '_' in pipelines");
        } else if (tok.lexeme == "in") {
            diags_.report("E_SYNTAX", tok.line, tok.col, "in", "comparison or '|'",
                          "CAI has no 'in' operator; use explicit comparisons or a pipeline");
        } else if (tok.kind == TokenKind::Ident && tok.line == previous().line) {
            diags_.report("E_SYNTAX", tok.line, tok.col, std::string(tok.lexeme), "(",
                          "function calls require parentheses, e.g. 'len(s)'");
        } else {
            diags_.report("E_SYNTAX", tok.line, tok.col, std::string(tok.lexeme),
                          "end of function",
                          "unexpected token after function body");
        }
        return std::nullopt;
    }

    return decl;
}

bool Parser::parse_test_decls(std::vector<TestDecl>& out_tests) {
    const Token& test_tok = previous();

    // Grouped function test: 'test fn_name: args => expected; args2 => expected2'
    if (check(TokenKind::Ident) && peek_next().kind == TokenKind::Colon) {
        const Token& fn_tok = advance(); // IDENT
        advance();                       // ':'
        const std::string fn_name(fn_tok.lexeme);

        do {
            const int case_line = peek().line;
            const int case_col = peek().col;
            std::vector<ExprPtr> args;

            if (check(TokenKind::LParen) && peek_next().kind == TokenKind::RParen) {
                advance(); // '('
                advance(); // ')'
            } else {
                const BoolScopeGuard arg_guard(in_grouped_test_arg_, true);
                do {
                    ExprPtr arg = parse_expr(/*allow_pipe=*/true, /*allow_let=*/false);
                    if (!arg) {
                        return false;
                    }
                    args.push_back(std::move(arg));
                } while (match(TokenKind::Comma));
            }

            std::string arrow_hint =
                "grouped test cases use 'arg1, arg2 => expected' separated by ';'";
            if (!args.empty()) {
                if (const auto* bin = dynamic_cast<const BinaryExpr*>(args.back().get())) {
                    if (bin->op == BinaryOp::Eq && !check(TokenKind::FatArrow)) {
                        arrow_hint = "use '=>' instead of '==' in grouped test cases (e.g. 'test " +
                                     fn_name + ": a, b => expected; ...')";
                    }
                }
            }
            if (!expect(TokenKind::FatArrow, "=>", arrow_hint)) {
                return false;
            }

            ExprPtr expected = parse_expr(/*allow_pipe=*/true, /*allow_let=*/false);
            if (!expected) {
                return false;
            }

            auto call = std::make_unique<CallExpr>(case_line, case_col, fn_name, std::move(args));
            auto eq = std::make_unique<BinaryExpr>(case_line, case_col, BinaryOp::Eq,
                                                   std::move(call), std::move(expected));
            out_tests.push_back(TestDecl{std::move(eq), case_line, case_col});
        } while (match(TokenKind::Semi));

        return true;
    }

    // Standard single-expression test: 'test BoolExpr'
    ExprPtr expr = parse_expr(/*allow_pipe=*/true, /*allow_let=*/true);
    if (!expr) {
        return false;
    }
    out_tests.push_back(TestDecl{std::move(expr), test_tok.line, test_tok.col});
    return true;
}

std::optional<Type> Parser::parse_type() {
    const DepthGuard depth_guard(depth_);
    if (depth_ > kMaxParseDepth) {
        const Token& tok = peek();
        const std::string_view got = tok.kind == TokenKind::Eof ? std::string_view("EOF") : tok.lexeme;
        report_syntax(tok.line, tok.col, got, "type", "type nesting exceeds maximum depth (64)");
        return std::nullopt;
    }

    if (match(TokenKind::KwInt))   return Type::make_int();
    if (match(TokenKind::KwFloat)) return Type::make_float();
    if (match(TokenKind::KwBool))  return Type::make_bool();
    if (match(TokenKind::KwStr))   return Type::make_str();
    if (match(TokenKind::LBracket)) {
        auto inner = parse_type();
        if (!inner) {
            return std::nullopt;
        }
        if (!expect(TokenKind::RBracket, "]")) {
            return std::nullopt;
        }
        return Type::make_list(std::move(*inner));
    }
    if (match(TokenKind::LBrace)) {
        return parse_map_type(previous());
    }
    if (match(TokenKind::LParen)) {
        return parse_tuple_type();
    }

    const Token& tok = peek();
    if (tok.kind == TokenKind::Ident) {
        if (tok.lexeme == "Option") {
            advance();
            if (check(TokenKind::Lt)) {
                const Token& lt = peek();
                report_syntax(lt.line, lt.col, "<", "[",
                              "use square brackets 'Option[T]' instead of 'Option<T>' in CAI");
                return std::nullopt;
            }
            if (!match(TokenKind::LBracket)) {
                const Token& bad = peek();
                const std::string_view got = bad.kind == TokenKind::Eof ? std::string_view("EOF") : bad.lexeme;
                report_syntax(bad.line, bad.col, got, "[",
                              "Option requires a type parameter: 'Option[T]'");
                return std::nullopt;
            }
            auto inner = parse_type();
            if (!inner) {
                return std::nullopt;
            }
            if (check(TokenKind::Comma)) {
                const Token& comma = peek();
                report_syntax(comma.line, comma.col, ",", "]",
                              "Option takes 1 type parameter 'Option[T]'; for fallible values with an error type use 'Result[T, E]'");
                return std::nullopt;
            }
            if (!expect(TokenKind::RBracket, "]")) {
                return std::nullopt;
            }
            return Type::make_option(std::move(*inner));
        }
        if (tok.lexeme == "Result") {
            advance();
            if (check(TokenKind::Lt)) {
                const Token& lt = peek();
                report_syntax(lt.line, lt.col, "<", "[",
                              "use square brackets 'Result[T, E]' instead of 'Result<T, E>' in CAI");
                return std::nullopt;
            }
            if (!match(TokenKind::LBracket)) {
                const Token& bad = peek();
                const std::string_view got = bad.kind == TokenKind::Eof ? std::string_view("EOF") : bad.lexeme;
                report_syntax(bad.line, bad.col, got, "[",
                              "Result requires 2 type parameters: 'Result[T, E]'");
                return std::nullopt;
            }
            auto ok_t = parse_type();
            if (!ok_t) {
                return std::nullopt;
            }
            if (check(TokenKind::RBracket)) {
                const Token& rb = peek();
                report_syntax(rb.line, rb.col, "]", ",",
                              "Result requires 2 type parameters: 'Result[T, E]'");
                return std::nullopt;
            }
            if (!expect(TokenKind::Comma, ",", "Result requires 2 type parameters: 'Result[T, E]'")) {
                return std::nullopt;
            }
            auto err_t = parse_type();
            if (!err_t) {
                return std::nullopt;
            }
            if (!expect(TokenKind::RBracket, "]")) {
                return std::nullopt;
            }
            return Type::make_result(std::move(*ok_t), std::move(*err_t));
        }
        if (tok.lexeme == "Optional") {
            report_syntax(tok.line, tok.col, tok.lexeme, "Option[T]",
                          "use 'Option[T]' instead of 'Optional[T]' in CAI");
            return std::nullopt;
        }
        if ((tok.lexeme == "Vec" || tok.lexeme == "vector" || tok.lexeme == "List") &&
            (peek_next().kind == TokenKind::Lt || peek_next().kind == TokenKind::LBracket)) {
            report_syntax(tok.line, tok.col, tok.lexeme, "[T]",
                          "use '[T]' for list types in CAI (e.g. '[int]')");
            return std::nullopt;
        }
        if ((tok.lexeme == "Map" || tok.lexeme == "HashMap" || tok.lexeme == "BTreeMap" ||
             tok.lexeme == "dict" || tok.lexeme == "Dict") &&
            (peek_next().kind == TokenKind::Lt || peek_next().kind == TokenKind::LBracket)) {
            report_syntax(tok.line, tok.col, tok.lexeme, "{K:V}",
                          "use '{K:V}' for map types in CAI (e.g. '{str:int}')");
            return std::nullopt;
        }
        if (tok.lexeme == "Some" || tok.lexeme == "None" || tok.lexeme == "Ok" || tok.lexeme == "Err") {
            report_syntax(tok.line, tok.col, tok.lexeme, "type",
                          "'" + std::string(tok.lexeme) +
                              "' is a variant constructor, not a type (use 'Option[T]' or 'Result[T, E]')");
            return std::nullopt;
        }
        if (!is_ood_type_alias_ident(tok.lexeme)) {
            advance();
            return Type::make_struct(std::string(tok.lexeme));
        }
    }
    return report_invalid_type();
}

std::optional<Type> Parser::parse_map_type(const Token& lb) {
    (void)lb;
    if (check(TokenKind::RBrace) || check(TokenKind::Colon)) {
        const Token& bad = peek();
        report_syntax(bad.line, bad.col, bad.lexeme, "key type",
                      "map type requires explicit key and value types '{K:V}' (e.g. '{str:int}'; '{:}' is the empty map expression literal)");
        return std::nullopt;
    }
    auto key_t = parse_type();
    if (!key_t) {
        return std::nullopt;
    }
    if (!expect(TokenKind::Colon, ":", "map type syntax is '{KeyType:ValueType}' (e.g. '{str:int}')")) {
        return std::nullopt;
    }
    auto val_t = parse_type();
    if (!val_t) {
        return std::nullopt;
    }
    if (check(TokenKind::Comma)) {
        const Token& comma = peek();
        report_syntax(comma.line, comma.col, ",", "}",
                      "anonymous struct types are not supported; declare 'type Name = { x:int, y:int }' at top level (map types take one 'K:V' pair '{K:V}')");
        return std::nullopt;
    }
    if (!expect(TokenKind::RBrace, "}", "close map type '{K:V}' with '}'")) {
        return std::nullopt;
    }
    return Type::make_map(std::move(*key_t), std::move(*val_t));
}

std::optional<Type> Parser::parse_tuple_type() {
    if (check(TokenKind::RParen)) {
        const Token& rp = peek();
        report_syntax(rp.line, rp.col, ")", "type",
                      "empty unit type '()' is not supported in CAI; tuples require at least 2 element types '(T1, T2)'");
        return std::nullopt;
    }
    auto first = parse_type();
    if (!first) {
        return std::nullopt;
    }
    if (!match(TokenKind::Comma)) {
        const Token& bad = peek();
        const std::string got = bad.kind == TokenKind::Eof ? "EOF" : std::string(bad.lexeme);
        diags_.report("E_SYNTAX", bad.line, bad.col, got, ",",
                      "tuples require at least 2 element types '(T1, T2)'; write '" +
                          first->to_string() + "' without parentheses for a single type");
        return std::nullopt;
    }
    if (check(TokenKind::RParen)) {
        const Token& comma = previous();
        report_syntax(comma.line, comma.col, ",", "second tuple element type",
                      "1-element tuple types '(T,)' are not supported; tuples require at least 2 element types '(T1, T2)'");
        return std::nullopt;
    }
    std::vector<Type> elems;
    elems.push_back(std::move(*first));
    int elem_count = 1;
    while (true) {
        if (++elem_count > kMaxChainLen) {
            const Token& tok = peek();
            report_syntax(tok.line, tok.col, tok.lexeme, ")",
                          "tuple type arity exceeds maximum length (128)");
            return std::nullopt;
        }
        auto next_t = parse_type();
        if (!next_t) {
            return std::nullopt;
        }
        elems.push_back(std::move(*next_t));
        if (match(TokenKind::Comma)) {
            if (check(TokenKind::RParen)) {
                const Token& comma = previous();
                report_syntax(comma.line, comma.col, ",", ")", "remove trailing ',' in tuple type");
                return std::nullopt;
            }
            continue;
        }
        break;
    }
    if (!expect(TokenKind::RParen, ")")) {
        return std::nullopt;
    }
    return Type::make_tuple(std::move(elems));
}

std::nullopt_t Parser::report_invalid_type() {
    const Token& tok = peek();
    std::string hint = "valid types are int, float, bool, str, [T], (T1, T2, ...), or a declared struct name";
    if (tok.lexeme == "flt" || tok.lexeme == "f64" || tok.lexeme == "f32" || tok.lexeme == "double") {
        hint = "use 'float' for 64-bit floating-point type in CAI";
    } else if (tok.lexeme == "string" || tok.lexeme == "String") {
        hint = "use 'str' for string type in CAI";
    } else if (tok.lexeme == "i32" || tok.lexeme == "i64" || tok.lexeme == "int64_t") {
        hint = "use 'int' for 64-bit integer type in CAI";
    } else if (tok.lexeme == "void") {
        hint = "CAI has no 'void' type; every function must return a value";
    }
    const std::string got = tok.kind == TokenKind::Eof ? "EOF" : std::string(tok.lexeme);
    diags_.report("E_SYNTAX", tok.line, tok.col, got, "type", hint);
    return std::nullopt;
}

ExprPtr Parser::parse_expr(bool allow_pipe, bool allow_let) {
    const DepthGuard depth_guard(depth_);
    if (depth_ > kMaxParseDepth) {
        const Token& tok = peek();
        const std::string_view got = tok.kind == TokenKind::Eof ? std::string_view("EOF") : tok.lexeme;
        report_syntax(tok.line, tok.col, got, "expression", "expression nesting exceeds maximum depth (64)");
        return nullptr;
    }

    if (check(TokenKind::KwLet)) {
        if (!allow_let) {
            const Token& tok = peek();
            report_syntax(
                tok.line,
                tok.col,
                "let",
                "expression (or '(let ...)')",
                "wrap 'let' in parentheses '(let x = ...; ...)' inside grouped test cases because ';' separates test cases");
            return nullptr;
        }
        advance();
        return parse_let_expr(allow_pipe);
    }
    if (match(TokenKind::KwIf)) {
        return parse_if_expr(allow_pipe, allow_let);
    }

    ExprPtr lhs = parse_or_expr();
    if (!lhs || !allow_pipe) {
        return lhs;
    }

    if (!check(TokenKind::Pipe)) {
        return lhs;
    }

    const int line = lhs->line;
    const int col = lhs->col;
    std::vector<PipeStage> stages;
    while (match(TokenKind::Pipe)) {
        auto stage = parse_pipe_stage();
        if (!stage) {
            return nullptr;
        }
        stages.push_back(std::move(*stage));
    }
    return std::make_unique<PipeExpr>(line, col, std::move(lhs), std::move(stages));
}

ExprPtr Parser::parse_let_expr(bool allow_pipe) {
    const Token& let_tok = previous();
    if (check(TokenKind::LParen)) {
        const Token& lp = peek();
        diags_.report(
            "E_SYNTAX",
            lp.line,
            lp.col,
            "(",
            "variable name",
            "tuple destructuring 'let (a, b) = ...' is not supported; bind 'let t = ...;' and access 't.0', 't.1'");
        return nullptr;
    }
    if (check(TokenKind::LBrace)) {
        const Token& lb = peek();
        diags_.report(
            "E_SYNTAX",
            lb.line,
            lb.col,
            "{",
            "variable name",
            "struct destructuring 'let { ... } = ...' is not supported; bind 'let v = ...;' and access 'v.field'");
        return nullptr;
    }
    if (is_pipe_stage_keyword(peek().kind)) {
        const Token& bad = advance();
        diags_.report(
            "E_SYNTAX",
            bad.line,
            bad.col,
            std::string(bad.lexeme),
            "variable name",
            "'" + std::string(bad.lexeme) +
                "' is a reserved pipeline keyword; choose another variable name");
        return nullptr;
    }
    if (check(TokenKind::KwMatch)) {
        const Token& bad = advance();
        diags_.report("E_SYNTAX", bad.line, bad.col, "match", "variable name",
                      "'match' is a reserved keyword; choose another variable name");
        return nullptr;
    }
    const Token* name_tok = expect(TokenKind::Ident, "variable name");
    if (!name_tok) {
        return nullptr;
    }
    if (check(TokenKind::LParen)) {
        const Token& lp = peek();
        const std::string hint =
            "destructuring is not supported in 'let'; use 'match' for sum types or bind 'let v = ...;' and access fields with 'v.field'";
        diags_.report("E_SYNTAX", lp.line, lp.col, "(", "=", hint);
        return nullptr;
    }
    if (is_reserved_type_or_variant(name_tok->lexeme)) {
        diags_.report("E_NAME", name_tok->line, name_tok->col, std::string(name_tok->lexeme),
                      "variable name",
                      "'" + std::string(name_tok->lexeme) +
                          "' is a reserved built-in type or variant name; choose another variable name");
        return nullptr;
    }
    if (!expect(TokenKind::Assign, "=")) {
        return nullptr;
    }
    ExprPtr val = parse_expr(allow_pipe, /*allow_let=*/true);
    if (!val) {
        return nullptr;
    }
    if (!expect(TokenKind::Semi, ";", "separate 'let x = expr' from body with ';'")) {
        return nullptr;
    }
    ExprPtr body = parse_expr(allow_pipe, /*allow_let=*/true);
    if (!body) {
        return nullptr;
    }
    return std::make_unique<LetExpr>(let_tok.line, let_tok.col,
                                     std::string(name_tok->lexeme),
                                     std::move(val), std::move(body));
}

ExprPtr Parser::parse_if_expr(bool allow_pipe, bool allow_let) {
    const Token& if_tok = previous();
    if (check(TokenKind::KwLet) && peek_next().kind == TokenKind::Ident &&
        current_ + 2 < tokens_.size() && tokens_[current_ + 2].kind == TokenKind::LParen) {
        const Token& let_tok = peek();
        report_syntax(let_tok.line, let_tok.col, "let", "bool condition",
                      "CAI has no 'if let'; use 'match expr { Some(x) => ..., None => ... }'");
        return nullptr;
    }
    ExprPtr cond;
    {
        const BoolScopeGuard cond_guard(in_if_cond_, true);
        const BoolScopeGuard match_guard(in_match_scrutinee_, false);
        cond = parse_expr(allow_pipe, allow_let);
    }
    if (!cond) {
        return nullptr;
    }
    if (!expect(TokenKind::KwThen, "then", "conditional syntax is 'if cond then a else b'")) {
        return nullptr;
    }
    ExprPtr then_br = parse_expr(allow_pipe, allow_let);
    if (!then_br) {
        return nullptr;
    }
    if (!expect(TokenKind::KwElse, "else", "'if' expression requires an 'else' branch")) {
        return nullptr;
    }
    ExprPtr else_br = parse_expr(allow_pipe, allow_let);
    if (!else_br) {
        return nullptr;
    }
    return std::make_unique<IfExpr>(if_tok.line, if_tok.col,
                                    std::move(cond), std::move(then_br), std::move(else_br));
}

std::optional<PipeStage> Parser::parse_pipe_stage() {
    const Token& tok = peek();
    PipeStage stage;
    stage.line = tok.line;
    stage.col = tok.col;

    bool needs_arg = false;
    if (match(TokenKind::KwFilter))      { stage.kind = StageKind::Filter; needs_arg = true; }
    else if (match(TokenKind::KwMap))    { stage.kind = StageKind::Map;    needs_arg = true; }
    else if (match(TokenKind::KwSortBy)) { stage.kind = StageKind::SortBy; needs_arg = true; }
    else if (match(TokenKind::KwAny))    { stage.kind = StageKind::Any;    needs_arg = true; }
    else if (match(TokenKind::KwAll))    { stage.kind = StageKind::All;    needs_arg = true; }
    else if (match(TokenKind::KwFind))   { stage.kind = StageKind::Find;   needs_arg = true; }
    else if (match(TokenKind::KwSum))    { stage.kind = StageKind::Sum;    needs_arg = false; }
    else if (match(TokenKind::KwCount))  { stage.kind = StageKind::Count;  needs_arg = false; }
    else if (match(TokenKind::KwMin))    { stage.kind = StageKind::Min;    needs_arg = false; }
    else if (match(TokenKind::KwMax))    { stage.kind = StageKind::Max;    needs_arg = false; }
    else if (match(TokenKind::KwFold)) {
        stage.kind = StageKind::Fold;
        if (!match(TokenKind::LParen)) {
            const Token& bad = peek();
            const std::string got = bad.kind == TokenKind::Eof ? "EOF" : std::string(bad.lexeme);
            diags_.report(
                "E_SYNTAX",
                bad.line,
                bad.col,
                got,
                "(",
                "fold requires parentheses around the initial value: 'fold(init) expr' using 'acc' and '_'");
            return std::nullopt;
        }
        {
            const BoolScopeGuard fold_init_guard(in_grouped_test_arg_, false);
            const BoolScopeGuard fold_cond_guard(in_if_cond_, false);
            const BoolScopeGuard fold_match_guard(in_match_scrutinee_, false);
            stage.init_expr = parse_expr(/*allow_pipe=*/true);
            if (!stage.init_expr) {
                return std::nullopt;
            }
        }
        if (check(TokenKind::Comma)) {
            const Token& comma = peek();
            diags_.report(
                "E_SYNTAX",
                comma.line,
                comma.col,
                ",",
                ")",
                "write 'fold(init) expr' with the body after ')', not inside parentheses (use 'acc' and '_')");
            return std::nullopt;
        }
        if (!expect(TokenKind::RParen, ")", "close 'fold(init)' with ')' before the fold body expression")) {
            return std::nullopt;
        }

        // Detect OOD lambda hallucinations after fold(init):
        // 'fold(0) fn ...', 'fold(0) (acc, x) => ...', 'fold(0) acc, x => ...', 'fold(0) _ => ...'
        constexpr const char* kFoldLambdaHint =
            "CAI has no lambdas; write 'fold(init) expr' directly using 'acc' and '_'";
        if (check(TokenKind::KwFn)) {
            const Token& fn_tok = advance();
            diags_.report("E_SYNTAX", fn_tok.line, fn_tok.col, "fn", "fold body expression", kFoldLambdaHint);
            return std::nullopt;
        }
        if (is_paren_lambda_header(tokens_, current_, !in_grouped_test_arg_)) {
            const Token& lp = peek();
            diags_.report("E_SYNTAX", lp.line, lp.col, "(", "fold body expression", kFoldLambdaHint);
            return std::nullopt;
        }
        if (is_ident_or_underscore(peek().kind) && peek_next().kind == TokenKind::Comma &&
            current_ + 3 < tokens_.size() && is_ident_or_underscore(tokens_[current_ + 2].kind)) {
            const bool has_arrow =
                (!in_grouped_test_arg_ && tokens_[current_ + 3].kind == TokenKind::FatArrow) ||
                (tokens_[current_ + 3].kind == TokenKind::Minus && current_ + 4 < tokens_.size() &&
                 tokens_[current_ + 4].kind == TokenKind::Gt);
            if (has_arrow) {
                const Token& comma = peek_next();
                diags_.report("E_SYNTAX", comma.line, comma.col, ",", "fold body expression", kFoldLambdaHint);
                return std::nullopt;
            }
        }
        if (!in_grouped_test_arg_ && is_ident_or_underscore(peek().kind) &&
            peek_next().kind == TokenKind::FatArrow) {
            const Token& arr = peek_next();
            diags_.report("E_SYNTAX", arr.line, arr.col, "=>", "fold body expression", kFoldLambdaHint);
            return std::nullopt;
        }
        if (is_ident_or_underscore(peek().kind) && peek_next().kind == TokenKind::Minus &&
            current_ + 2 < tokens_.size() && tokens_[current_ + 2].kind == TokenKind::Gt) {
            const Token& arr = peek_next();
            diags_.report("E_SYNTAX", arr.line, arr.col, "->", "fold body expression", kFoldLambdaHint);
            return std::nullopt;
        }

        stage.arg = parse_expr(/*allow_pipe=*/false);
        if (!stage.arg) {
            return std::nullopt;
        }
        return stage;
    }
    else {
        std::string hint =
            "valid pipeline stages are filter, map, sort_by, any, all, find, sum, count, min, max, fold";
        if (tok.lexeme == "keep") {
            hint = "use 'filter' instead of 'keep' in CAI";
        } else if (tok.lexeme == "len") {
            hint = "use 'count' as a pipeline stage (or 'len(xs)' as a function call)";
        } else if (tok.lexeme == "sort" || tok.lexeme == "sorted" || tok.lexeme == "order_by") {
            hint = "use 'sort_by _' to sort elements directly, or 'sort_by <key_expr>' (e.g. 'xs | sort_by _.age')";
        } else if (tok.lexeme == "first") {
            hint = "use 'find <pred>' (returns Option[T]) or index 'xs[0]'";
        } else if (is_builtin_fn(tok.lexeme)) {
            hint = "'" + std::string(tok.lexeme) + "' is a built-in function, not a pipeline stage; call it with '(...)'";
        }
        const std::string got = tok.kind == TokenKind::Eof ? "EOF" : std::string(tok.lexeme);
        diags_.report("E_SYNTAX", tok.line, tok.col, got, "pipeline stage", hint);
        return std::nullopt;
    }

    if (!needs_arg) {
        if (!is_nullary_stage_boundary(peek(), peek_next())) {
            const Token& extra = peek();
            const std::string st_name = stage_kind_name(stage.kind);
            const std::string got =
                extra.kind == TokenKind::Eof ? "EOF" : std::string(extra.lexeme);
            std::string hint;
            if (stage.kind == StageKind::Min || stage.kind == StageKind::Max) {
                hint = "'" + st_name +
                       "' takes no arguments; bind filtered list first, e.g. 'let ys = ...; if len(ys) == 0 then fallback else ys | " +
                       st_name + "'";
            } else {
                hint = "'" + st_name + "' takes no arguments; write '... | " + st_name + "' directly";
            }
            diags_.report("E_SYNTAX", extra.line, extra.col, got, "'|' or end of expression", hint);
            return std::nullopt;
        }
        return stage;
    }

    // Detect explicit lambda hallucinations inside pipeline stages:
    // 'map fn x => ...', 'map (a, b) => ...', 'map _ => ...', 'map x => ...', 'map x -> ...'
    if (check(TokenKind::KwFn)) {
        const Token& fn_tok = advance();
        diags_.report(
            "E_SYNTAX",
            fn_tok.line,
            fn_tok.col,
            "fn",
            "stage expression",
            "CAI has no lambdas; write the stage expression directly using '_' (e.g. 'map if _ > 0 then ...')");
        return std::nullopt;
    }
    if (is_paren_lambda_header(tokens_, current_, !in_grouped_test_arg_)) {
        const Token& lp = peek();
        diags_.report(
            "E_SYNTAX",
            lp.line,
            lp.col,
            "(",
            "stage expression",
            "CAI has no lambdas; write the stage expression directly using '_' (e.g. 'map _.0 + _.1')");
        return std::nullopt;
    }
    if (!in_grouped_test_arg_ &&
        (check(TokenKind::Underscore) || check(TokenKind::Ident)) &&
        peek_next().kind == TokenKind::FatArrow) {
        const Token& param_tok = peek();
        const Token& arr = peek_next();
        diags_.report(
            "E_SYNTAX",
            arr.line,
            arr.col,
            "=>",
            "stage expression",
            "CAI has no lambdas; remove '" + std::string(param_tok.lexeme) +
                " =>' and write the stage expression directly using '_' (e.g. 'map if _ > 0 then ... else ...')");
        return std::nullopt;
    }
    if ((check(TokenKind::Underscore) || check(TokenKind::Ident)) &&
        peek_next().kind == TokenKind::Minus &&
        current_ + 2 < tokens_.size() && tokens_[current_ + 2].kind == TokenKind::Gt) {
        const Token& param_tok = peek();
        const Token& arr = peek_next();
        diags_.report(
            "E_SYNTAX",
            arr.line,
            arr.col,
            "->",
            "stage expression",
            "CAI has no lambdas; remove '" + std::string(param_tok.lexeme) +
                " ->' and write the stage expression directly using '_' (e.g. 'map if _ > 0 then ... else ...')");
        return std::nullopt;
    }

    // Detect legacy parenthesized operator shorthand such as filter(>0) or map(*2)
    if (check(TokenKind::LParen) && is_non_unary_section_op(peek_next().kind)) {
        const Token& lp = peek();
        const std::string st_name = stage_kind_name(stage.kind);
        diags_.report("E_SYNTAX", lp.line, lp.col, "(", "paren-free stage argument",
                      "CAI pipeline stages omit outer parentheses (write '" + st_name + " " +
                      std::string(peek_next().lexeme) + "...')");
        return std::nullopt;
    }

    if (auto sec_op = section_binary_op(peek().kind)) {
        const Token& op_tok = advance();
        ExprPtr rhs = parse_unary_expr();
        if (!rhs) {
            return std::nullopt;
        }
        if (is_binary_continuation_token(peek().kind)) {
            const Token& extra = peek();
            const std::string st_name = stage_kind_name(stage.kind);
            diags_.report(
                "E_SYNTAX",
                extra.line,
                extra.col,
                std::string(extra.lexeme),
                "|",
                "operator shorthand takes a single operand; use '_' for compound expressions (e.g. '" +
                    st_name + " _ " + std::string(op_tok.lexeme) + " ...')");
            return std::nullopt;
        }
        auto placeholder = std::make_unique<PlaceholderExpr>(op_tok.line, op_tok.col);
        stage.arg = std::make_unique<BinaryExpr>(op_tok.line, op_tok.col, *sec_op,
                                                 std::move(placeholder), std::move(rhs));
        stage.is_op_section = true;
        return stage;
    }

    // General StageExpr (including let and if/then/else), stopping at top-level '|'
    stage.arg = parse_expr(/*allow_pipe=*/false);
    if (!stage.arg) {
        return std::nullopt;
    }
    return stage;
}

ExprPtr Parser::parse_or_expr() {
    ExprPtr lhs = parse_and_expr();
    if (!lhs) {
        return nullptr;
    }
    int chain_len = 0;
    while (match(TokenKind::PipePipe)) {
        const Token& op = previous();
        if (++chain_len > kMaxChainLen) {
            report_syntax(op.line, op.col, "||", "expression boundary",
                          "expression chain exceeds maximum length (128)");
            return nullptr;
        }
        ExprPtr rhs = parse_and_expr();
        if (!rhs) {
            return nullptr;
        }
        lhs = std::make_unique<BinaryExpr>(op.line, op.col, BinaryOp::Or, std::move(lhs), std::move(rhs));
    }
    if (check(TokenKind::Ident) && (peek().lexeme == "or" || peek().lexeme == "and")) {
        const Token& bad = peek();
        report_syntax(bad.line, bad.col, bad.lexeme,
                      bad.lexeme == "or" ? "||" : "&&",
                      "use '||', '&&', '!' instead of 'or', 'and', 'not'");
        return nullptr;
    }
    return lhs;
}

ExprPtr Parser::parse_and_expr() {
    ExprPtr lhs = parse_eq_expr();
    if (!lhs) {
        return nullptr;
    }
    int chain_len = 0;
    while (match(TokenKind::AmpAmp)) {
        const Token& op = previous();
        if (++chain_len > kMaxChainLen) {
            report_syntax(op.line, op.col, "&&", "expression boundary",
                          "expression chain exceeds maximum length (128)");
            return nullptr;
        }
        ExprPtr rhs = parse_eq_expr();
        if (!rhs) {
            return nullptr;
        }
        lhs = std::make_unique<BinaryExpr>(op.line, op.col, BinaryOp::And, std::move(lhs), std::move(rhs));
    }
    if (check(TokenKind::Ident) && peek().lexeme == "and") {
        const Token& bad = peek();
        report_syntax(bad.line, bad.col, "and", "&&",
                      "use '||', '&&', '!' instead of 'or', 'and', 'not'");
        return nullptr;
    }
    return lhs;
}

ExprPtr Parser::parse_eq_expr() {
    ExprPtr lhs = parse_rel_expr();
    if (!lhs) {
        return nullptr;
    }
    int chain_len = 0;
    while (check(TokenKind::EqEq) || check(TokenKind::BangEq)) {
        const Token& op = advance();
        if (++chain_len > kMaxChainLen) {
            report_syntax(op.line, op.col, op.lexeme, "expression boundary",
                          "expression chain exceeds maximum length (128)");
            return nullptr;
        }
        const BinaryOp bop = (op.kind == TokenKind::EqEq) ? BinaryOp::Eq : BinaryOp::Ne;
        ExprPtr rhs = parse_rel_expr();
        if (!rhs) {
            return nullptr;
        }
        lhs = std::make_unique<BinaryExpr>(op.line, op.col, bop, std::move(lhs), std::move(rhs));
    }
    if (check(TokenKind::Ident) && peek().lexeme == "in") {
        const Token& bad = peek();
        report_syntax(bad.line, bad.col, "in", "comparison or '|'",
                      "CAI has no 'in' operator; use explicit comparisons or a pipeline");
        return nullptr;
    }
    return lhs;
}

ExprPtr Parser::parse_rel_expr() {
    ExprPtr lhs = parse_range_expr();
    if (!lhs) {
        return nullptr;
    }
    int chain_len = 0;
    while (check(TokenKind::Lt) || check(TokenKind::LtEq) ||
           check(TokenKind::Gt) || check(TokenKind::GtEq)) {
        if (check(TokenKind::Lt) && peek_next().kind == TokenKind::Lt) {
            const Token& sh = peek();
            report_syntax(sh.line, sh.col, "<<", "shl(a, n)",
                          "CAI has no '<<' operator; use 'shl(a, n)' for bitwise left shift");
            return nullptr;
        }
        if (check(TokenKind::Gt) && peek_next().kind == TokenKind::Gt) {
            const Token& sh = peek();
            report_syntax(sh.line, sh.col, ">>", "shr(a, n)",
                          "CAI has no '>>' operator; use 'shr(a, n)' for logical bitwise right shift");
            return nullptr;
        }
        const Token& op = advance();
        if (++chain_len > kMaxChainLen) {
            report_syntax(op.line, op.col, op.lexeme, "expression boundary",
                          "expression chain exceeds maximum length (128)");
            return nullptr;
        }
        BinaryOp bop = BinaryOp::Lt;
        switch (op.kind) {
            case TokenKind::Lt:   bop = BinaryOp::Lt; break;
            case TokenKind::LtEq: bop = BinaryOp::Le; break;
            case TokenKind::Gt:   bop = BinaryOp::Gt; break;
            case TokenKind::GtEq: bop = BinaryOp::Ge; break;
            default: break;
        }
        ExprPtr rhs = parse_range_expr();
        if (!rhs) {
            return nullptr;
        }
        lhs = std::make_unique<BinaryExpr>(op.line, op.col, bop, std::move(lhs), std::move(rhs));
    }
    if (check(TokenKind::Ident) && peek().lexeme == "in") {
        const Token& bad = peek();
        report_syntax(bad.line, bad.col, "in", "comparison or '|'",
                      "CAI has no 'in' operator; use explicit comparisons or a pipeline");
        return nullptr;
    }
    return lhs;
}

ExprPtr Parser::parse_range_expr() {
    ExprPtr lhs = parse_add_expr();
    if (!lhs) {
        return nullptr;
    }
    if (match(TokenKind::DotDot)) {
        const Token& op = previous();
        ExprPtr rhs = parse_add_expr();
        if (!rhs) {
            return nullptr;
        }
        if (check(TokenKind::DotDot)) {
            const Token& extra = peek();
            report_syntax(extra.line, extra.col, "..", "expression boundary",
                          "range operator '..' cannot be chained (write 'a..b')");
            return nullptr;
        }
        return std::make_unique<RangeExpr>(op.line, op.col, std::move(lhs), std::move(rhs));
    }
    return lhs;
}

ExprPtr Parser::parse_add_expr() {
    ExprPtr lhs = parse_mul_expr();
    if (!lhs) {
        return nullptr;
    }
    int chain_len = 0;
    while (check(TokenKind::Plus) || check(TokenKind::Minus)) {
        const Token& op = advance();
        if (++chain_len > kMaxChainLen) {
            report_syntax(op.line, op.col, op.lexeme, "expression boundary",
                          "expression chain exceeds maximum length (128)");
            return nullptr;
        }
        const BinaryOp bop = (op.kind == TokenKind::Plus) ? BinaryOp::Add : BinaryOp::Sub;
        ExprPtr rhs = parse_mul_expr();
        if (!rhs) {
            return nullptr;
        }
        lhs = std::make_unique<BinaryExpr>(op.line, op.col, bop, std::move(lhs), std::move(rhs));
    }
    if (check(TokenKind::Ident) && peek().lexeme == "in") {
        const Token& bad = peek();
        report_syntax(bad.line, bad.col, "in", "comparison or '|'",
                      "CAI has no 'in' operator; use explicit comparisons or a pipeline");
        return nullptr;
    }
    return lhs;
}

ExprPtr Parser::parse_mul_expr() {
    ExprPtr lhs = parse_unary_expr();
    if (!lhs) {
        return nullptr;
    }
    int chain_len = 0;
    while (check(TokenKind::Star) || check(TokenKind::Slash) || check(TokenKind::Percent)) {
        const Token& op = advance();
        if (++chain_len > kMaxChainLen) {
            report_syntax(op.line, op.col, op.lexeme, "expression boundary",
                          "expression chain exceeds maximum length (128)");
            return nullptr;
        }
        BinaryOp bop = BinaryOp::Mul;
        if (op.kind == TokenKind::Slash)        bop = BinaryOp::Div;
        else if (op.kind == TokenKind::Percent) bop = BinaryOp::Mod;
        ExprPtr rhs = parse_unary_expr();
        if (!rhs) {
            return nullptr;
        }
        lhs = std::make_unique<BinaryExpr>(op.line, op.col, bop, std::move(lhs), std::move(rhs));
    }
    if (check(TokenKind::Ident) && peek().lexeme == "in") {
        const Token& bad = peek();
        report_syntax(bad.line, bad.col, "in", "comparison or '|'",
                      "CAI has no 'in' operator; use explicit comparisons or a pipeline");
        return nullptr;
    }
    return lhs;
}

ExprPtr Parser::parse_unary_expr() {
    if (check(TokenKind::Ident) && peek().lexeme == "not") {
        const TokenKind nk = peek_next().kind;
        if (nk == TokenKind::Ident || nk == TokenKind::Underscore || nk == TokenKind::LParen ||
            nk == TokenKind::KwTrue || nk == TokenKind::KwFalse || nk == TokenKind::Bang ||
            nk == TokenKind::IntLit || nk == TokenKind::LBracket) {
            const Token& bad = peek();
            report_syntax(bad.line, bad.col, "not", "!",
                          "use '||', '&&', '!' instead of 'or', 'and', 'not'");
            return nullptr;
        }
    }
    if (check(TokenKind::Minus) || check(TokenKind::Bang)) {
        const DepthGuard depth_guard(depth_);
        if (depth_ > kMaxParseDepth) {
            const Token& tok = peek();
            report_syntax(tok.line, tok.col, tok.lexeme, "expression",
                          "expression nesting exceeds maximum depth (64)");
            return nullptr;
        }
        const Token& op = advance();
        if (op.kind == TokenKind::Minus && check(TokenKind::IntLit) &&
            peek().lexeme == "9223372036854775808") {
            advance();
            return std::make_unique<IntLitExpr>(op.line, op.col,
                                                std::numeric_limits<std::int64_t>::min());
        }
        const UnaryOp uop = (op.kind == TokenKind::Minus) ? UnaryOp::Neg : UnaryOp::Not;
        ExprPtr operand = parse_unary_expr();
        if (!operand) {
            return nullptr;
        }
        return std::make_unique<UnaryExpr>(op.line, op.col, uop, std::move(operand));
    }
    return parse_postfix_expr();
}

ExprPtr Parser::parse_postfix_expr() {
    ExprPtr expr = parse_primary_expr();
    if (!expr) {
        return nullptr;
    }

    int chain_len = 0;
    while (true) {
        if (match(TokenKind::LParen)) {
            expr = parse_call_postfix(std::move(expr), previous());
            if (!expr) {
                return nullptr;
            }
        } else if (match(TokenKind::LBracket)) {
            expr = parse_index_postfix(std::move(expr), previous(), chain_len);
            if (!expr) {
                return nullptr;
            }
        } else if (match(TokenKind::Dot)) {
            expr = parse_dot_postfix(std::move(expr), previous(), chain_len);
            if (!expr) {
                return nullptr;
            }
        } else if (match(TokenKind::Question)) {
            const Token& q = previous();
            if (++chain_len > kMaxChainLen) {
                report_syntax(q.line, q.col, "?", "expression boundary",
                              "expression chain exceeds maximum length (128)");
                return nullptr;
            }
            expr = std::make_unique<TryExpr>(q.line, q.col, std::move(expr));
        } else if (check(TokenKind::LBrace)) {
            if (const auto* ident = dynamic_cast<const IdentExpr*>(expr.get())) {
                const bool is_named_field_init =
                    (peek_next().kind == TokenKind::Ident && current_ + 2 < tokens_.size() &&
                     tokens_[current_ + 2].kind == TokenKind::Colon);
                const bool is_empty_brace_init = (peek_next().kind == TokenKind::RBrace);
                const bool allow_bare_brace =
                    in_match_scrutinee_ ||
                    (in_if_cond_ && !is_named_field_init && !is_empty_brace_init);
                if (!allow_bare_brace) {
                    const Token& lb = peek();
                    const std::string hint = "construct structs positionally with '" + ident->name +
                                             "(...)' instead of '" + ident->name + " { ... }'";
                    report_syntax(lb.line, lb.col, "{", "(", hint);
                    return nullptr;
                }
            }
            break;
        } else {
            break;
        }
    }

    // Detect ML/Haskell-style paren-free function calls such as 'len s' on the same line
    if (check(TokenKind::Ident)) {
        if (const auto* ident = dynamic_cast<const IdentExpr*>(expr.get())) {
            if (peek().line == ident->line && peek().lexeme != "or" &&
                peek().lexeme != "and" && peek().lexeme != "in" &&
                !(in_match_scrutinee_ && peek().lexeme == "with")) {
                const Token& arg_tok = peek();
                const std::string hint = "function calls require parentheses, e.g. '" + ident->name +
                                         "(" + std::string(arg_tok.lexeme) + ")'";
                report_syntax(arg_tok.line, arg_tok.col, arg_tok.lexeme, "(", hint);
                return nullptr;
            }
        }
    }

    return expr;
}

ExprPtr Parser::parse_call_postfix(ExprPtr expr, const Token& lp) {
    if (const auto* field_e = dynamic_cast<const FieldExpr*>(expr.get())) {
        std::string hint = "CAI has no methods; call a top-level function '" + field_e->field +
                           "(...)' or use '| ...' pipelines instead of '." + field_e->field + "(...)'";
        const auto& method = field_e->field;
        if (method == "len" || method == "length" || method == "size") {
            hint = "CAI has no methods; use built-in 'len(x)' instead of '." + method + "()'";
        } else if (method == "split") {
            hint = "CAI has no methods; use 'split(s, sep)'";
        } else if (method == "join") {
            hint = "CAI has no methods; use 'join(xs, sep)'";
        } else if (method == "contains" || method == "includes") {
            hint = "CAI has no methods; use 'contains(s, needle)'";
        } else if (method == "sub" || method == "substr" || method == "substring" || method == "slice") {
            hint = "CAI has no methods; use 'sub(s, start, end)'";
        } else if (method == "to_str" || method == "to_string" || method == "toString") {
            hint = "CAI has no methods; use 'to_str(x)'";
        } else if (method == "unwrap" || method == "expect") {
            hint = "CAI has no methods; propagate with 'expr?' or handle all cases with 'match expr { ... }'";
        } else if (method == "is_some") {
            hint = "CAI has no methods; compare 'x != None' or use 'match x { Some(v) => ..., None => ... }'";
        } else if (method == "is_none") {
            hint = "CAI has no methods; compare 'x == None' or use 'match x { Some(v) => ..., None => ... }'";
        } else if (method == "is_ok" || method == "is_err" || method == "unwrap_or" ||
                   method == "ok" || method == "err" || method == "and_then") {
            hint = "CAI has no methods; use 'match x { ... }' or 'x?' instead of '." + method + "(...)'";
        } else if (method == "get") {
            hint = "CAI has no methods; use 'get(m, key)' (returns Option[V])";
        } else if (method == "has" || method == "contains_key" || method == "has_key") {
            hint = "CAI has no methods; use 'has(m, key)'";
        } else if (method == "put" || method == "insert" || method == "set") {
            hint = "CAI has no methods; maps are immutable values — use 'put(m, key, val)'";
        } else if (method == "del" || method == "remove" || method == "erase" || method == "delete") {
            hint = "CAI has no methods; maps are immutable values — use 'del(m, key)'";
        } else if (method == "keys") {
            hint = "CAI has no methods; use 'keys(m)'";
        } else if (method == "find") {
            hint = "CAI has no methods; use pipeline 'xs | find <pred>'";
        } else if (method == "sort" || method == "sort_by") {
            hint = "CAI has no methods; use pipeline 'xs | sort_by _' or 'xs | sort_by <key_expr>'";
        } else if (method == "zip") {
            hint = "CAI has no methods; use built-in 'zip(xs, ys)'";
        }
        report_syntax(lp.line, lp.col, "(", "expression boundary", hint);
        return nullptr;
    }
    auto* ident = dynamic_cast<IdentExpr*>(expr.get());
    if (!ident) {
        report_syntax(lp.line, lp.col, "(", "function or struct identifier",
                      "only named functions and structs can be called with '(...)' in CAI");
        return nullptr;
    }
    std::string callee = std::move(ident->name);
    const int call_line = expr->line;
    const int call_col = expr->col;

    std::vector<ExprPtr> args;
    if (!check(TokenKind::RParen)) {
        const BoolScopeGuard call_guard(in_grouped_test_arg_, false);
        const BoolScopeGuard call_cond_guard(in_if_cond_, false);
        const BoolScopeGuard call_match_guard(in_match_scrutinee_, false);
        do {
            if (check(TokenKind::Ident) &&
                (peek_next().kind == TokenKind::Colon || peek_next().kind == TokenKind::Assign)) {
                const Token& sep = peek_next();
                const std::string hint =
                    "CAI uses positional arguments only; construct or call '" + callee +
                    "(v1, v2)' without field or parameter names";
                report_syntax(sep.line, sep.col, sep.lexeme, "positional argument", hint);
                return nullptr;
            }
            ExprPtr arg = parse_expr(/*allow_pipe=*/true);
            if (!arg) {
                return nullptr;
            }
            args.push_back(std::move(arg));
        } while (match(TokenKind::Comma));
    }
    if (!expect(TokenKind::RParen, ")")) {
        return nullptr;
    }
    return std::make_unique<CallExpr>(call_line, call_col, std::move(callee), std::move(args));
}

ExprPtr Parser::parse_index_postfix(ExprPtr expr, const Token& lb, int& chain_len) {
    if (++chain_len > kMaxChainLen) {
        report_syntax(lb.line, lb.col, "[", "expression boundary",
                      "expression chain exceeds maximum length (128)");
        return nullptr;
    }
    const BoolScopeGuard idx_guard(in_grouped_test_arg_, false);
    const BoolScopeGuard idx_cond_guard(in_if_cond_, false);
    const BoolScopeGuard idx_match_guard(in_match_scrutinee_, false);
    constexpr const char* kSliceHint =
        "indexing takes a single int index (slicing is not supported; iterate indices with "
        "'a..b | all/any/map/fold ...' or pass bounds; note 'a..b | map s[_]' yields [str], not str). "
        "For substrings use 'sub(s, start, end)'";
    if (check(TokenKind::Colon)) {
        const Token& colon = peek();
        report_syntax(colon.line, colon.col, ":", "int index", kSliceHint);
        return nullptr;
    }
    ExprPtr idx = parse_expr(/*allow_pipe=*/true);
    if (!idx) {
        return nullptr;
    }
    if (dynamic_cast<const RangeExpr*>(idx.get()) != nullptr) {
        report_syntax(idx->line, idx->col, "..", "int index", kSliceHint);
        return nullptr;
    }
    if (check(TokenKind::Colon)) {
        const Token& colon = peek();
        report_syntax(colon.line, colon.col, ":", "]", kSliceHint);
        return nullptr;
    }
    if (!expect(TokenKind::RBracket, "]")) {
        return nullptr;
    }
    return std::make_unique<IndexExpr>(lb.line, lb.col, std::move(expr), std::move(idx));
}

ExprPtr Parser::parse_dot_postfix(ExprPtr expr, const Token& dot, int& chain_len) {
    if (++chain_len > kMaxChainLen) {
        report_syntax(dot.line, dot.col, ".", "expression boundary",
                      "expression chain exceeds maximum length (128)");
        return nullptr;
    }
    if (match(TokenKind::Ident)) {
        const Token& field_tok = previous();
        return std::make_unique<FieldExpr>(dot.line, dot.col, std::move(expr),
                                           std::string(field_tok.lexeme));
    }
    if (match(TokenKind::IntLit)) {
        const Token& idx_tok = previous();
        if (idx_tok.lexeme.size() > 1 && idx_tok.lexeme[0] == '0') {
            const std::string got = "." + std::string(idx_tok.lexeme);
            report_syntax(idx_tok.line, idx_tok.col, got, "tuple index",
                          "tuple index cannot have leading zeros (for chained tuple access write '.0.1')");
            return nullptr;
        }
        std::size_t idx_val = 0;
        const auto [ptr, ec] = std::from_chars(
            idx_tok.lexeme.data(), idx_tok.lexeme.data() + idx_tok.lexeme.size(), idx_val);
        if (ec == std::errc::result_out_of_range || ec != std::errc{} ||
            ptr != idx_tok.lexeme.data() + idx_tok.lexeme.size()) {
            const std::string got = "." + std::string(idx_tok.lexeme);
            report_syntax(idx_tok.line, idx_tok.col, got, "tuple index",
                          "tuple index overflows supported range");
            return nullptr;
        }
        return std::make_unique<TupleIndexExpr>(dot.line, dot.col, std::move(expr), idx_val);
    }
    if (check(TokenKind::Minus) && peek_next().kind == TokenKind::IntLit) {
        const Token& minus_tok = peek();
        report_syntax(minus_tok.line, minus_tok.col, "-", "non-negative tuple index",
                      "tuple indices are 0-based non-negative integers (.0, .1, ...)");
        return nullptr;
    }
    const Token& bad = peek();
    if (is_pipe_stage_keyword(bad.kind)) {
        const std::string kw(bad.lexeme);
        report_syntax(bad.line, bad.col, bad.lexeme, "| " + kw,
                      "CAI has no methods; use pipeline 'xs | " + kw + " ...' instead of '." + kw + "(...)'");
        return nullptr;
    }
    const std::string_view got = bad.kind == TokenKind::Eof ? std::string_view("EOF") : bad.lexeme;
    report_syntax(bad.line, bad.col, got, "field name or tuple index",
                  "expected struct field name or tuple index (.0, .1, ...) after '.'");
    return nullptr;
}

ExprPtr Parser::parse_primary_expr() {
    if (match(TokenKind::IntLit)) {
        const Token& tok = previous();
        std::int64_t val = 0;
        const auto [ptr, ec] = std::from_chars(tok.lexeme.data(), tok.lexeme.data() + tok.lexeme.size(), val);
        if (ec != std::errc{} || ptr != tok.lexeme.data() + tok.lexeme.size()) {
            report_syntax(tok.line, tok.col, tok.lexeme, "64-bit int",
                          "integer literal overflows 64-bit signed range");
            return nullptr;
        }
        return std::make_unique<IntLitExpr>(tok.line, tok.col, val);
    }

    if (match(TokenKind::FloatLit)) {
        const Token& tok = previous();
        std::string raw(tok.lexeme);
        char* end_ptr = nullptr;
        const double val = std::strtod(raw.c_str(), &end_ptr);
        if (end_ptr != raw.c_str() + raw.size()) {
            report_syntax(tok.line, tok.col, raw, "float literal",
                          "malformed floating-point literal");
            return nullptr;
        }
        return std::make_unique<FloatLitExpr>(tok.line, tok.col, val, std::move(raw));
    }

    if (match(TokenKind::KwTrue)) {
        const Token& tok = previous();
        return std::make_unique<BoolLitExpr>(tok.line, tok.col, true);
    }

    if (match(TokenKind::KwFalse)) {
        const Token& tok = previous();
        return std::make_unique<BoolLitExpr>(tok.line, tok.col, false);
    }

    if (match(TokenKind::StrLit)) {
        const Token& tok = previous();
        return std::make_unique<StrLitExpr>(tok.line, tok.col, tok.str_value);
    }

    if (match(TokenKind::Underscore)) {
        const Token& tok = previous();
        return std::make_unique<PlaceholderExpr>(tok.line, tok.col);
    }

    if (match(TokenKind::Ident)) {
        const Token& tok = previous();
        return std::make_unique<IdentExpr>(tok.line, tok.col, std::string(tok.lexeme));
    }

    if (match(TokenKind::KwMatch)) {
        return parse_match_expr(previous());
    }

    if (match(TokenKind::LBracket)) {
        return parse_list_lit_expr(previous());
    }

    if (match(TokenKind::LBrace)) {
        return parse_map_lit_expr(previous());
    }

    if (match(TokenKind::LParen)) {
        return parse_paren_or_tuple_expr(previous());
    }

    return report_unexpected_primary();
}

ExprPtr Parser::parse_match_expr(const Token& match_tok) {
    const DepthGuard depth_guard(depth_);
    if (depth_ > kMaxParseDepth) {
        const Token& tok = peek();
        const std::string_view got = tok.kind == TokenKind::Eof ? std::string_view("EOF") : tok.lexeme;
        report_syntax(tok.line, tok.col, got, "expression", "expression nesting exceeds maximum depth (64)");
        return nullptr;
    }

    ExprPtr scrutinee;
    {
        const BoolScopeGuard scrut_guard(in_match_scrutinee_, true);
        const BoolScopeGuard cond_guard(in_if_cond_, false);
        scrutinee = parse_expr(/*allow_pipe=*/true, /*allow_let=*/true);
    }
    if (!scrutinee) {
        return nullptr;
    }

    if (check(TokenKind::Colon)) {
        const Token& col = peek();
        report_syntax(col.line, col.col, ":", "{",
                      "use '{ Pattern => expr, ... }' for match arms instead of ':'");
        return nullptr;
    }
    if (check(TokenKind::Ident) && peek().lexeme == "with") {
        const Token& w = peek();
        report_syntax(w.line, w.col, "with", "{",
                      "use '{ Pattern => expr, ... }' after 'match expr' (CAI omits 'with')");
        return nullptr;
    }
    if (!expect(TokenKind::LBrace, "{", "match syntax is 'match expr { Pattern => expr, ... }'")) {
        return nullptr;
    }

    const BoolScopeGuard grp_guard(in_grouped_test_arg_, false);
    const BoolScopeGuard cond_guard(in_if_cond_, false);
    const BoolScopeGuard match_guard(in_match_scrutinee_, false);

    if (check(TokenKind::RBrace)) {
        const Token& rb = peek();
        report_syntax(rb.line, rb.col, "}", "match arm",
                      "'match' requires at least one 'Pattern => expr' arm");
        return nullptr;
    }

    std::vector<MatchArm> arms;
    int arm_count = 0;
    while (true) {
        if (++arm_count > kMaxChainLen) {
            const Token& tok = peek();
            report_syntax(tok.line, tok.col, tok.lexeme, "}",
                          "match arm count exceeds maximum length (128)");
            return nullptr;
        }
        auto pat = parse_match_pattern();
        if (!pat) {
            return nullptr;
        }
        if (check(TokenKind::Pipe)) {
            const Token& pipe_tok = peek();
            report_syntax(pipe_tok.line, pipe_tok.col, "|", "=>",
                          "or-patterns 'A | B => ...' are not supported; write separate comma-separated match arms");
            return nullptr;
        }
        if (check(TokenKind::Minus) && peek_next().kind == TokenKind::Gt) {
            const Token& arrow = peek();
            report_syntax(arrow.line, arrow.col, "->", "=>",
                          "use '=>' between match pattern and arm expression (e.g. 'Some(v) => expr')");
            return nullptr;
        }
        if (check(TokenKind::Colon)) {
            const Token& col = peek();
            report_syntax(col.line, col.col, ":", "=>",
                          "use '=>' between match pattern and arm expression (e.g. 'Some(v) => expr')");
            return nullptr;
        }
        if (!expect(TokenKind::FatArrow, "=>",
                    "use '=>' between match pattern and arm expression (e.g. 'Some(v) => expr')")) {
            return nullptr;
        }

        ExprPtr arm_body = parse_expr(/*allow_pipe=*/true, /*allow_let=*/true);
        if (!arm_body) {
            return nullptr;
        }
        arms.push_back(MatchArm{std::move(*pat), std::move(arm_body), 0});

        if (match(TokenKind::Comma)) {
            if (check(TokenKind::RBrace)) {
                const Token& comma = previous();
                report_syntax(comma.line, comma.col, ",", "}",
                              "remove trailing ',' after last match arm");
                return nullptr;
            }
            continue;
        }
        if (check(TokenKind::Semi)) {
            const Token& semi = peek();
            report_syntax(semi.line, semi.col, ";", ",",
                          "separate match arms with ',' instead of ';'");
            return nullptr;
        }
        if (!check(TokenKind::RBrace)) {
            const Token& bad = peek();
            const std::string_view got = bad.kind == TokenKind::Eof ? std::string_view("EOF") : bad.lexeme;
            report_syntax(bad.line, bad.col, got, "',' or '}'",
                          "separate match arms with ',' and close 'match' with '}'");
            return nullptr;
        }
        break;
    }

    if (!expect(TokenKind::RBrace, "}", "close 'match' with '}'")) {
        return nullptr;
    }
    return std::make_unique<MatchExpr>(match_tok.line, match_tok.col, std::move(scrutinee), std::move(arms));
}

std::optional<MatchPattern> Parser::parse_match_pattern() {
    const Token& tok = peek();
    if (check(TokenKind::Pipe)) {
        report_syntax(tok.line, tok.col, "|", "match pattern",
                      "omit leading '|' before match arm; separate arms with ','");
        return std::nullopt;
    }
    if (check(TokenKind::Ident) && tok.lexeme == "case") {
        report_syntax(tok.line, tok.col, "case", "match pattern",
                      "omit 'case'; write match arms directly as 'Variant(x) => expr'");
        return std::nullopt;
    }
    if (check(TokenKind::IntLit) || check(TokenKind::FloatLit) || check(TokenKind::StrLit) ||
        check(TokenKind::KwTrue) || check(TokenKind::KwFalse) || check(TokenKind::Minus)) {
        diags_.report("E_MATCH", tok.line, tok.col, std::string(tok.lexeme), "variant pattern or '_'",
                      "'match' only matches sum-type variants (Some(v), None, Ok(v), Err(e), Variant(...)) or '_'; use 'if ... then ... else ...' for literals");
        return std::nullopt;
    }

    if (match(TokenKind::Underscore)) {
        MatchPattern pat;
        pat.is_wildcard = true;
        pat.line = previous().line;
        pat.col = previous().col;
        return pat;
    }

    const Token* var_tok = expect(TokenKind::Ident, "variant pattern or '_'",
                                  "match arm must start with a variant constructor (e.g. 'Some(v)', 'None') or '_'");
    if (!var_tok) {
        return std::nullopt;
    }

    MatchPattern pat;
    pat.variant_name = std::string(var_tok->lexeme);
    pat.line = var_tok->line;
    pat.col = var_tok->col;

    if (check(TokenKind::LBrace)) {
        const Token& lb = peek();
        report_syntax(lb.line, lb.col, "{", "( or =>",
                      "match patterns use positional bindings '" + pat.variant_name +
                          "(a, b)', not '{ ... }'");
        return std::nullopt;
    }

    if (match(TokenKind::LParen)) {
        pat.has_parens = true;
        if (check(TokenKind::RParen)) {
            const Token& rp = peek();
            report_syntax(rp.line, rp.col, ")", "binding name or '_'",
                          "omit '()' on zero-argument variant pattern '" + pat.variant_name + "'");
            return std::nullopt;
        }
        int bind_count = 0;
        while (true) {
            if (++bind_count > kMaxChainLen) {
                const Token& btok = peek();
                report_syntax(btok.line, btok.col, btok.lexeme, ")",
                              "match pattern binding count exceeds maximum length (128)");
                return std::nullopt;
            }
            if (match(TokenKind::Underscore)) {
                const Token& u = previous();
                pat.bindings.emplace_back("_");
                pat.binding_lines.push_back(u.line);
                pat.binding_cols.push_back(u.col);
            } else if (check(TokenKind::IntLit) || check(TokenKind::FloatLit) ||
                       check(TokenKind::StrLit) || check(TokenKind::KwTrue) ||
                       check(TokenKind::KwFalse) || check(TokenKind::Minus)) {
                const Token& bad = peek();
                diags_.report("E_MATCH", bad.line, bad.col, std::string(bad.lexeme),
                              "binding name or '_'",
                              "literal/nested patterns are not supported inside variant patterns; bind a variable and check with 'if' in the arm body");
                return std::nullopt;
            } else if (check(TokenKind::Ident) &&
                       (peek_next().kind == TokenKind::LParen ||
                        is_reserved_type_or_variant(peek().lexeme))) {
                const Token& bad = peek();
                diags_.report("E_MATCH", bad.line, bad.col, std::string(bad.lexeme),
                              "binding name or '_'",
                              "nested patterns are not supported; bind a variable and use nested 'match' or 'if' in the arm body");
                return std::nullopt;
            } else if (is_pipe_stage_keyword(peek().kind) || check(TokenKind::KwMatch)) {
                const Token& bad = peek();
                report_syntax(bad.line, bad.col, bad.lexeme, "binding name or '_'",
                              "'" + std::string(bad.lexeme) +
                                  "' is a reserved keyword; choose another binding name");
                return std::nullopt;
            } else {
                const Token* btok = expect(TokenKind::Ident, "binding name or '_'",
                                           "match pattern arguments must be variable names or '_'");
                if (!btok) {
                    return std::nullopt;
                }
                pat.bindings.emplace_back(btok->lexeme);
                pat.binding_lines.push_back(btok->line);
                pat.binding_cols.push_back(btok->col);
            }

            if (match(TokenKind::Comma)) {
                if (check(TokenKind::RParen)) {
                    const Token& comma = previous();
                    report_syntax(comma.line, comma.col, ",", ")",
                                  "remove trailing ',' in match pattern");
                    return std::nullopt;
                }
                continue;
            }
            break;
        }
        if (!expect(TokenKind::RParen, ")", "close match pattern bindings with ')'")) {
            return std::nullopt;
        }
    }

    return pat;
}

ExprPtr Parser::parse_list_lit_expr(const Token& lb) {
    const BoolScopeGuard list_guard(in_grouped_test_arg_, false);
    const BoolScopeGuard list_cond_guard(in_if_cond_, false);
    const BoolScopeGuard list_match_guard(in_match_scrutinee_, false);
    std::vector<ExprPtr> elems;
    if (!check(TokenKind::RBracket)) {
        do {
            ExprPtr el = parse_expr(/*allow_pipe=*/true);
            if (!el) {
                return nullptr;
            }
            elems.push_back(std::move(el));
        } while (match(TokenKind::Comma));
    }
    if (!expect(TokenKind::RBracket, "]")) {
        return nullptr;
    }
    return std::make_unique<ListLitExpr>(lb.line, lb.col, std::move(elems));
}

ExprPtr Parser::parse_map_lit_expr(const Token& lb) {
    const DepthGuard depth_guard(depth_);
    if (depth_ > kMaxParseDepth) {
        const Token& tok = peek();
        const std::string_view got = tok.kind == TokenKind::Eof ? std::string_view("EOF") : tok.lexeme;
        report_syntax(tok.line, tok.col, got, "map literal", "expression nesting exceeds maximum depth (64)");
        return nullptr;
    }

    const BoolScopeGuard map_grp_guard(in_grouped_test_arg_, false);
    const BoolScopeGuard map_cond_guard(in_if_cond_, false);
    const BoolScopeGuard map_match_guard(in_match_scrutinee_, false);

    if (check(TokenKind::RBrace)) {
        const Token& rb = peek();
        report_syntax(rb.line, rb.col, "{}", "{:}",
                      "use '{:}' for an empty map literal in CAI (CAI has no '{ }' statement blocks)");
        return nullptr;
    }

    if (match(TokenKind::Colon)) {
        if (!expect(TokenKind::RBrace, "}", "empty map literal syntax is '{:}'")) {
            return nullptr;
        }
        return std::make_unique<MapLitExpr>(lb.line, lb.col, std::vector<MapEntry>{});
    }

    std::vector<MapEntry> entries;
    while (true) {
        const int entry_line = peek().line;
        const int entry_col = peek().col;
        ExprPtr key = parse_expr(/*allow_pipe=*/true, /*allow_let=*/true);
        if (!key) {
            return nullptr;
        }
        if (!match(TokenKind::Colon)) {
            const Token& bad = peek();
            const std::string_view got = bad.kind == TokenKind::Eof ? std::string_view("EOF") : bad.lexeme;
            report_syntax(bad.line, bad.col, got, ":",
                          "expected ':' after map key expression (for an empty map write '{:}'; CAI omits '{ ... }' statement blocks)");
            return nullptr;
        }
        ExprPtr val = parse_expr(/*allow_pipe=*/true, /*allow_let=*/true);
        if (!val) {
            return nullptr;
        }
        entries.push_back(MapEntry{std::move(key), std::move(val), entry_line, entry_col});

        if (match(TokenKind::Comma)) {
            if (check(TokenKind::RBrace)) {
                const Token& comma = previous();
                report_syntax(comma.line, comma.col, ",", "}",
                              "remove trailing ',' after last map entry");
                return nullptr;
            }
            continue;
        }
        if (check(TokenKind::Semi)) {
            const Token& semi = peek();
            report_syntax(semi.line, semi.col, ";", ",",
                          "separate map entries with ',' instead of ';'");
            return nullptr;
        }
        break;
    }

    if (!expect(TokenKind::RBrace, "}", "close map literal with '}'")) {
        return nullptr;
    }
    return std::make_unique<MapLitExpr>(lb.line, lb.col, std::move(entries));
}

ExprPtr Parser::parse_paren_or_tuple_expr(const Token& lp) {
    const BoolScopeGuard paren_guard(in_grouped_test_arg_, false);
    const BoolScopeGuard paren_cond_guard(in_if_cond_, false);
    const BoolScopeGuard paren_match_guard(in_match_scrutinee_, false);
    if ((check(TokenKind::Underscore) || check(TokenKind::Ident)) &&
        peek_next().kind == TokenKind::FatArrow) {
        const Token& param_tok = peek();
        const Token& arr = peek_next();
        const std::string hint =
            "CAI has no lambdas; remove '" + std::string(param_tok.lexeme) +
            " =>' and write the stage expression directly using '_' (e.g. 'map if _ > 0 then ... else ...')";
        report_syntax(arr.line, arr.col, "=>", "expression", hint);
        return nullptr;
    }
    if ((check(TokenKind::Underscore) || check(TokenKind::Ident)) &&
        peek_next().kind == TokenKind::Minus &&
        current_ + 2 < tokens_.size() && tokens_[current_ + 2].kind == TokenKind::Gt) {
        const Token& param_tok = peek();
        const Token& arr = peek_next();
        const std::string hint =
            "CAI has no lambdas; remove '" + std::string(param_tok.lexeme) +
            " ->' and write the stage expression directly using '_' (e.g. 'map if _ > 0 then ... else ...')";
        report_syntax(arr.line, arr.col, "->", "expression", hint);
        return nullptr;
    }
    if (is_paren_lambda_header(tokens_, current_, /*allow_fat_arrow=*/true)) {
        const Token& inner_lp = peek();
        report_syntax(inner_lp.line, inner_lp.col, "(", "expression",
                      "CAI has no lambdas; write the stage expression directly using '_' (e.g. 'map _.0 + _.1')");
        return nullptr;
    }
    if (check(TokenKind::RParen)) {
        const Token& rp = peek();
        report_syntax(rp.line, rp.col, ")", "expression",
                      "empty '()' is not a valid expression (tuples require at least 2 elements)");
        return nullptr;
    }
    ExprPtr first = parse_expr(/*allow_pipe=*/true);
    if (!first) {
        return nullptr;
    }
    if (!match(TokenKind::Comma)) {
        if (!expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return first;
    }
    if (check(TokenKind::RParen)) {
        const Token& comma = previous();
        report_syntax(comma.line, comma.col, ",", "second tuple element",
                      "1-element tuples '(x,)' are not supported in CAI; tuples require at least 2 elements '(a, b)'");
        return nullptr;
    }
    std::vector<ExprPtr> elems;
    elems.push_back(std::move(first));
    int elem_count = 1;
    while (true) {
        if (++elem_count > kMaxChainLen) {
            const Token& tok = peek();
            report_syntax(tok.line, tok.col, tok.lexeme, ")",
                          "tuple literal arity exceeds maximum length (128)");
            return nullptr;
        }
        ExprPtr next_el = parse_expr(/*allow_pipe=*/true);
        if (!next_el) {
            return nullptr;
        }
        elems.push_back(std::move(next_el));
        if (match(TokenKind::Comma)) {
            if (check(TokenKind::RParen)) {
                const Token& comma = previous();
                report_syntax(comma.line, comma.col, ",", ")", "remove trailing ',' in tuple literal");
                return nullptr;
            }
            continue;
        }
        break;
    }
    if (!expect(TokenKind::RParen, ")")) {
        return nullptr;
    }
    return std::make_unique<TupleLitExpr>(lp.line, lp.col, std::move(elems));
}

ExprPtr Parser::report_unexpected_primary() {
    if (check(TokenKind::KwFn)) {
        const Token& fn_tok = advance();
        report_syntax(
            fn_tok.line,
            fn_tok.col,
            "fn",
            "expression",
            "CAI has no local closures; define a top-level 'fn helper(...)' or inline the expression (e.g. 'map if ...')");
        return nullptr;
    }

    const Token& tok = peek();
    std::string hint = "expected literal, identifier, '_', '[...]', '(...)', 'let', or 'if'";
    if (tok.kind == TokenKind::LBrace || tok.kind == TokenKind::RBrace) {
        hint = "CAI omits '{' and '}' blocks; use '= expr', 'let x = e1; e2', or 'if c then a else b'";
    } else if (tok.kind == TokenKind::Dot) {
        if (peek_next().kind == TokenKind::Ident) {
            hint = "write '_." + std::string(peek_next().lexeme) +
                   "' to access a struct field on the pipeline element '_'";
        } else if (peek_next().kind == TokenKind::IntLit) {
            hint = "unexpected leading '.'; write '_." + std::string(peek_next().lexeme) +
                   "' for pipeline tuple access or '0." + std::string(peek_next().lexeme) + "' for a float literal";
        } else {
            hint = "unexpected '.'; field and tuple access require a target expression (e.g. 'p.x', 't.0', '_.x')";
        }
    } else if (tok.kind == TokenKind::KwType || tok.lexeme == "struct" || tok.lexeme == "enum") {
        hint = "types must be declared at top level with 'type Name = { field:type, ... }' or 'type Name = A(T) | B'";
    } else if (tok.kind == TokenKind::KwExtern) {
        hint = "'extern' declarations must appear at top level (e.g. 'extern \"<cmath>\" fn sqrt(x:float)float = \"std::sqrt\"')";
    } else if (tok.lexeme == "return") {
        hint = "CAI omits 'return'; functions evaluate directly to their body expression";
    } else if (tok.kind == TokenKind::KwStr) {
        hint = "'str' is a type keyword, not a conversion function; use 'to_str(x)' to convert int/float/bool/str to str";
    } else if (tok.kind == TokenKind::KwInt) {
        hint = "'int' is a type keyword, not a conversion function; to parse a 'str' into 'Option[int]' use 'parse_int(s)'";
    } else if (tok.kind == TokenKind::KwFloat) {
        hint = "'float' is a type keyword, not a conversion function; to parse a 'str' into 'Option[float]' use 'parse_float(s)'";
    } else if (tok.kind == TokenKind::KwBool) {
        hint = "'bool' is a type keyword, not a conversion function";
    } else if (tok.kind == TokenKind::KwFold) {
        hint = "'fold' is a pipeline stage; use it after '|' (e.g. 'xs | fold(0) acc + _')";
    } else if (tok.kind == TokenKind::KwFilter || tok.kind == TokenKind::KwMap ||
               tok.kind == TokenKind::KwSortBy || tok.kind == TokenKind::KwAny ||
               tok.kind == TokenKind::KwAll || tok.kind == TokenKind::KwFind ||
               tok.kind == TokenKind::KwSum || tok.kind == TokenKind::KwCount ||
               tok.kind == TokenKind::KwMin || tok.kind == TokenKind::KwMax) {
        hint = "'" + std::string(tok.lexeme) + "' is a pipeline stage; use it after '|' (e.g. 'xs | " +
               std::string(tok.lexeme) + "')";
    }
    const std::string_view got = tok.kind == TokenKind::Eof ? std::string_view("EOF") : tok.lexeme;
    report_syntax(tok.line, tok.col, got, "expression", hint);
    return nullptr;
}

} // namespace cai
