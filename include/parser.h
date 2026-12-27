#pragma once

#include "ast.h"
#include "diag.h"
#include "token.h"

#include <optional>
#include <string_view>
#include <vector>

namespace cai {

class Parser {
public:
    Parser(const std::vector<Token>& tokens, DiagBag& diags) noexcept;

    [[nodiscard]] Program parse_program();

private:
    [[nodiscard]] const Token& peek() const noexcept;
    [[nodiscard]] const Token& peek_next() const noexcept;
    [[nodiscard]] const Token& previous() const noexcept;
    [[nodiscard]] bool is_at_end() const noexcept;
    [[nodiscard]] bool check(TokenKind kind) const noexcept;
    bool match(TokenKind kind) noexcept;
    const Token& advance() noexcept;
    const Token* expect(TokenKind kind, std::string_view want_desc, std::string_view hint = "");
    void report_syntax(int line, int col, std::string_view got, std::string_view want, std::string_view hint);

    void synchronize_top_level() noexcept;
    [[nodiscard]] bool at_decl_boundary() const noexcept;

    std::optional<ImportDecl> parse_import_decl();
    std::optional<TypeDecl> parse_type_decl();
    bool parse_sum_type_body(TypeDecl& decl);
    bool parse_signature(CallableDecl& decl);
    bool parse_contracts(CallableDecl& decl, bool is_extern);
    std::optional<ExternDecl> parse_extern_decl();
    std::optional<FnDecl> parse_fn_decl();
    bool parse_test_decls(std::vector<TestDecl>& out_tests);
    std::optional<Type> parse_type();
    std::optional<Type> parse_map_type(const Token& lb);
    std::optional<Type> parse_tuple_type();
    std::nullopt_t report_invalid_type();

    ExprPtr parse_expr(bool allow_pipe = true, bool allow_let = true);
    ExprPtr parse_let_expr(bool allow_pipe);
    ExprPtr parse_if_expr(bool allow_pipe, bool allow_let);
    std::optional<PipeStage> parse_pipe_stage();

    ExprPtr parse_or_expr();
    ExprPtr parse_and_expr();
    ExprPtr parse_eq_expr();
    ExprPtr parse_rel_expr();
    ExprPtr parse_range_expr();
    ExprPtr parse_add_expr();
    ExprPtr parse_mul_expr();
    ExprPtr parse_unary_expr();
    ExprPtr parse_postfix_expr();
    ExprPtr parse_call_postfix(ExprPtr expr, const Token& lp);
    ExprPtr parse_index_postfix(ExprPtr expr, const Token& lb, int& chain_len);
    ExprPtr parse_dot_postfix(ExprPtr expr, const Token& dot, int& chain_len);
    ExprPtr parse_primary_expr();
    ExprPtr parse_match_expr(const Token& match_tok);
    std::optional<MatchPattern> parse_match_pattern();
    ExprPtr parse_list_lit_expr(const Token& lb);
    ExprPtr parse_map_lit_expr(const Token& lb);
    ExprPtr parse_paren_or_tuple_expr(const Token& lp);
    ExprPtr report_unexpected_primary();

    static constexpr int kMaxParseDepth = 64;
    static constexpr int kMaxChainLen = 128;

    const std::vector<Token>& tokens_;
    DiagBag& diags_;
    std::size_t current_ = 0;
    int depth_ = 0;
    bool in_grouped_test_arg_ = false;
    bool in_if_cond_ = false;
    bool in_match_scrutinee_ = false;
};

} // namespace cai
