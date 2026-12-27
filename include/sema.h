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
        bool is_sum = false;
        std::vector<FieldDecl> fields;
        std::vector<VariantDecl> variants;
        int line = 1;
        int col = 1;
        bool is_valid = true;
    };

    struct VariantInfo {
        std::string sum_type_name;
        std::size_t variant_index = 0;
        std::vector<Type> payload_types;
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
    [[nodiscard]] static std::string format_variant_sig(const VariantDecl& v);
    [[nodiscard]] static std::string format_sum_variants(const StructInfo& info);

    void register_signature(CallableDecl& fn);
    void check_callable(CallableDecl& fn, Expr* body);
    void check_test(TestDecl& test);

    Type check_expr(Expr& expr, const Type* expected = nullptr);
    Type check_list_lit(ListLitExpr& expr, const Type* expected);
    Type check_map_lit(MapLitExpr& expr, const Type* expected);
    Type check_tuple_lit(TupleLitExpr& expr, const Type* expected);
    Type check_unary(UnaryExpr& expr);
    Type check_binary(BinaryExpr& expr);
    Type check_range(RangeExpr& expr);
    Type check_call(CallExpr& expr, const Type* expected);
    Type check_arguments(CallExpr& expr, const FnSignature& sig);
    Type check_index(IndexExpr& expr);
    Type check_field(FieldExpr& expr);
    Type check_tuple_index(TupleIndexExpr& expr, const Type* expected);
    Type check_let(LetExpr& expr, const Type* expected);
    Type check_if(IfExpr& expr, const Type* expected);
    Type check_match(MatchExpr& expr, const Type* expected);
    Type check_try(TryExpr& expr, const Type* expected);
    Type check_pipe(PipeExpr& expr, const Type* expected);

    // Unifies potentially-empty list / map / Option / Result types and back-patches subtrees.
    static std::optional<Type> unify_types(const Type& a, const Type& b);
    static bool is_valid_map_key_type(const Type& t) noexcept;
    static bool is_valid_sort_key_type(const Type& t) noexcept;
    static bool type_contains_float(const Type& t) noexcept;
    static bool contains_unknown_option_or_result(const Type& t) noexcept;
    static Type default_concrete_type(const Type& t);
    void apply_concrete_type(Expr& expr, const Type& concrete) const;
    void concretize_tuple_siblings(Expr& expr, std::size_t keep_index) const;
    static bool contains_placeholder(const Expr& expr) noexcept;

    enum class PipeStageContext {
        None,
        Unary,
        Fold,
    };

    DiagBag& diags_;
    std::unordered_map<std::string, StructInfo> types_;
    std::unordered_map<std::string, VariantInfo> variants_;
    std::unordered_map<std::string, FnSignature> functions_;
    std::vector<std::unordered_map<std::string, Type>> scopes_;
    std::vector<Type> placeholder_stack_;
    const CallableDecl* current_body_fn_ = nullptr;
    bool in_req_ = false;
    bool in_ens_ = false;
    bool in_wildcard_match_arm_ = false;
    PipeStageContext pipe_stage_ctx_ = PipeStageContext::None;
};

} // namespace cai
