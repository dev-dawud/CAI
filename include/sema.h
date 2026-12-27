#pragma once

#include "ast.h"
#include "diag.h"
#include "module_loader.h"

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cai {

class SemanticAnalyzer {
public:
    explicit SemanticAnalyzer(DiagBag& diags) noexcept;

    // Type-checks a single-file program in-place, annotating Expr::resolved_type on all AST nodes.
    // Returns true iff no semantic errors were found.
    bool analyze(Program& program);

    // Type-checks a topologically ordered multi-module DAG (root module last), enforcing
    // transitive-import-closure visibility, global name uniqueness, per-module test validation,
    // and root-only 'fn main(args:[str])int'. Produces the merged single-TU Program (with root tests only).
    bool analyze_modules(std::vector<LoadedModule>& modules, Program& merged_out);

private:
    struct StructInfo {
        std::size_t decl_index = 0;
        bool is_sum = false;
        std::vector<FieldDecl> fields;
        std::vector<VariantDecl> variants;
        int line = 1;
        int col = 1;
        std::size_t module_id = 0;
        bool is_valid = true;
    };

    struct VariantInfo {
        std::string sum_type_name;
        std::size_t variant_index = 0;
        std::vector<Type> payload_types;
        int line = 1;
        int col = 1;
        std::size_t module_id = 0;
        bool is_valid = true;
    };

    struct FnSignature {
        std::vector<Type> param_types;
        Type return_type;
        int line = 1;
        int col = 1;
        std::size_t module_id = 0;
        bool is_extern = false;
        bool has_contracts = false;
        std::string extern_header;
        std::string extern_symbol;
        std::vector<std::size_t> extra_visible_modules;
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

    void register_signature(CallableDecl& fn, bool is_extern, Program& program,
                            const ExternDecl* ext_decl = nullptr, bool* deduplicated_extern = nullptr);
    [[nodiscard]] bool is_module_visible(std::size_t decl_module_id) const noexcept;
    [[nodiscard]] bool is_fn_visible(const FnSignature& sig) const noexcept;
    [[nodiscard]] std::string format_decl_location(std::size_t mod_id, int line) const;
    [[nodiscard]] std::string missing_import_hint(std::string_view kind_label,
                                                  std::string_view name,
                                                  std::size_t def_mod_id) const;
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
    std::vector<std::pair<std::string, Type>> local_bindings_;
    std::vector<std::size_t> scope_marks_;
    std::vector<Type> placeholder_stack_;
    const CallableDecl* current_body_fn_ = nullptr;
    bool in_req_ = false;
    bool in_ens_ = false;
    bool in_wildcard_match_arm_ = false;
    PipeStageContext pipe_stage_ctx_ = PipeStageContext::None;
    bool multi_module_mode_ = false;
    std::size_t root_module_id_ = 0;
    std::size_t current_module_id_ = 0;
    std::vector<std::unordered_set<std::size_t>> module_visible_ids_;
    std::vector<std::string> module_display_paths_;
};

} // namespace cai
