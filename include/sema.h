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
    struct StructInfo {
        std::size_t decl_index = 0;
        std::vector<FieldDecl> fields;
        int line = 1;
        int col = 1;
        bool is_valid = true;
    };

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

    void register_types(Program& program);
    bool validate_declared_type(const Type& t, int line, int col);
    [[nodiscard]] Type sanitize_invalid_type(const Type& t) const;
    [[nodiscard]] static std::string format_struct_fields(const StructInfo& info, bool with_types);

    void register_signature(CallableDecl& fn);
    void check_callable(CallableDecl& fn, Expr* body);
    void check_test(TestDecl& test);

    Type check_expr(Expr& expr, const Type* expected = nullptr);
    Type check_list_lit(ListLitExpr& expr, const Type* expected);
    Type check_tuple_lit(TupleLitExpr& expr, const Type* expected);
    Type check_unary(UnaryExpr& expr);
    Type check_binary(BinaryExpr& expr);
    Type check_range(RangeExpr& expr);
    Type check_call(CallExpr& expr);
    Type check_arguments(CallExpr& expr, const FnSignature& sig);
    Type check_index(IndexExpr& expr);
    Type check_field(FieldExpr& expr);
    Type check_tuple_index(TupleIndexExpr& expr, const Type* expected);
    Type check_let(LetExpr& expr, const Type* expected);
    Type check_if(IfExpr& expr, const Type* expected);
    Type check_pipe(PipeExpr& expr, const Type* expected);

    // Unifies potentially-empty list types (e.g. [?] with [int], or (int, [?]) with (int, [int]))
    // and back-patches empty ListLitExpr nodes across subtrees.
    static std::optional<Type> unify_types(const Type& a, const Type& b);
    static Type default_concrete_type(const Type& t);
    static void apply_concrete_type(Expr& expr, const Type& concrete);
    static void concretize_tuple_siblings(Expr& expr, std::size_t keep_index);
    static bool contains_placeholder(const Expr& expr) noexcept;

    enum class PipeStageContext {
        None,
        Unary,
        Fold,
    };

    DiagBag& diags_;
    std::unordered_map<std::string, StructInfo> types_;
    std::unordered_map<std::string, FnSignature> functions_;
    std::vector<std::unordered_map<std::string, Type>> scopes_;
    std::vector<Type> placeholder_stack_;
    bool in_ens_ = false;
    PipeStageContext pipe_stage_ctx_ = PipeStageContext::None;
};

} // namespace cai
