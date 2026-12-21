#pragma once

#include "ast.h"
#include "diag.h"

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace cai {

class SemanticAnalyzer {
public:
    explicit SemanticAnalyzer(DiagBag& diags) noexcept;

    // Type-checks the entire program in-place, annotating Expr::resolved_type on all AST nodes.
    // Returns true iff no semantic errors were found.
    bool analyze(Program& program);

private:
    struct FnSignature {
        std::vector<Type> param_types;
        Type return_type;
        int line = 1;
        int col = 1;
    };

    void push_scope();
    void pop_scope();
    void define_local(const std::string& name, Type type);
    [[nodiscard]] std::optional<Type> lookup_local(std::string_view name) const;

    void register_functions(const Program& program);
    void check_function(FnDecl& fn);
    void check_test(TestDecl& test);

    Type check_expr(Expr& expr, const Type* expected = nullptr);
    Type check_list_lit(ListLitExpr& expr, const Type* expected);
    Type check_unary(UnaryExpr& expr);
    Type check_binary(BinaryExpr& expr);
    Type check_range(RangeExpr& expr);
    Type check_call(CallExpr& expr);
    Type check_index(IndexExpr& expr);
    Type check_let(LetExpr& expr, const Type* expected);
    Type check_if(IfExpr& expr, const Type* expected);
    Type check_pipe(PipeExpr& expr, const Type* expected);

    // Unifies potentially-empty list types (e.g. [?] with [int]) and back-patches empty ListLitExpr nodes.
    static std::optional<Type> unify_types(const Type& a, const Type& b);
    static Type default_concrete_type(const Type& t);
    static void apply_concrete_type(Expr& expr, const Type& concrete);
    static bool contains_placeholder(const Expr& expr) noexcept;

    DiagBag& diags_;
    std::unordered_map<std::string, FnSignature> functions_;
    std::vector<std::unordered_map<std::string, Type>> scopes_;
    std::vector<Type> placeholder_stack_;
};

} // namespace cai
