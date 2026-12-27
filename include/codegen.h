#pragma once

#include "ast.h"

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cai {

struct CodegenOptions {
    bool emit_test_main = false;
};

class CppCodeGenerator {
public:
    [[nodiscard]] std::string generate(const Program& program, CodegenOptions opts = {});

private:
    struct FeatureUsage {
        bool uses_algorithm = false;
        bool uses_cstddef = false;
        bool uses_vector = false;
        bool uses_map = false;
        bool uses_string = false;
        bool uses_tuple = false;
        bool uses_optional = false;
        bool uses_variant = false;
        bool uses_utility = false;
        bool uses_cmath = false;
        bool uses_result = false;
        bool uses_stdexcept = false;
        bool uses_list_at = false;
        bool uses_str_at = false;
        bool uses_standalone_range = false;
        bool uses_standalone_zip = false;
        bool uses_map_get = false;
        bool uses_map_has = false;
        bool uses_map_put = false;
        bool uses_map_del = false;
        bool uses_map_keys = false;
        bool uses_shl = false;
        bool uses_shr = false;
        bool uses_sort_less = false;
        bool uses_sort_less_float = false;
        bool uses_sort_less_tuple = false;
        bool uses_sub = false;
        bool uses_split = false;
        bool uses_join = false;
        bool uses_contains = false;
        bool uses_int_to_str = false;
        bool uses_float_to_str = false;
        bool uses_bool_to_str = false;
        bool uses_parse_int = false;
        bool uses_parse_float = false;
        bool needs_forward_decls = false;
    };

    struct InplaceMapTarget {
        std::string acc_var;
        Type key_type;
        Type val_type;
    };

    struct ExternTarget {
        std::string cpp_symbol;
        bool has_wrapper;
    };

    struct TcoContext {
        const CallableDecl* fn = nullptr;
        const std::vector<std::string>* loop_vars = nullptr;
        const std::vector<bool>* is_invariant = nullptr;
    };

    FeatureUsage analyze_features(const Program& program, bool include_tests) const;
    void scan_type_features(const Type& t, FeatureUsage& feat) const;
    void scan_expr_features(const Expr& expr,
                            bool is_pipe_source,
                            const class FnIndex& fn_idx,
                            std::size_t current_fn_order,
                            FeatureUsage& feat) const;

    [[nodiscard]] static bool is_scalar_type(const Type& t) noexcept;
    [[nodiscard]] static std::string sanitize_ident(const std::string& name);
    [[nodiscard]] static std::string sanitize_field_ident(const std::string& struct_name,
                                                          const std::string& field_name);
    [[nodiscard]] static std::string cpp_type(const Type& t);
    [[nodiscard]] static std::string cpp_param_type(const Type& t);
    [[nodiscard]] static std::string cpp_loop_elem_decl(const Type& elem_t, const std::string& var_name);
    [[nodiscard]] static std::string escape_cpp_string(const std::string& s);
    [[nodiscard]] static bool has_self_tail_call(const std::string& fn_name, const Expr& expr) noexcept;
    static void collect_tco_invariant_params(const CallableDecl& fn,
                                             const Expr& expr,
                                             std::unordered_set<std::string>& shadowed,
                                             std::vector<bool>& is_invariant);
    [[nodiscard]] static bool contains_try(const Expr& expr) noexcept;
    [[nodiscard]] static bool expr_mentions_ident(const Expr& expr, std::string_view name) noexcept;
    [[nodiscard]] static bool type_has_float(const Type& t) noexcept;
    [[nodiscard]] static bool type_has_tuple(const Type& t) noexcept;
    [[nodiscard]] static bool is_linear_acc_tail(const Expr& expr) noexcept;

    std::string fresh_temp(const char* prefix);
    void push_local(const std::string& cai_name, const std::string& cpp_name);
    void pop_local(const std::string& cai_name);
    [[nodiscard]] std::string resolve_local(const std::string& cai_name) const;
    [[nodiscard]] std::string bind_local_name(const std::string& cai_name);
    [[nodiscard]] std::string call_target(const std::string& cai_name) const;

    void emit_struct_decl(std::string& out, const TypeDecl& td) const;
    void emit_sum_type_decl(std::string& out, const TypeDecl& td) const;
    static void emit_result_helpers(std::string& out);
    static void emit_map_and_seq_helpers(std::string& out, const FeatureUsage& feat);
    static void emit_string_helpers(std::string& out, const FeatureUsage& feat);
    void emit_function_signature(std::string& out,
                                 const CallableDecl& fn,
                                 const std::vector<std::string>* param_cpp_names = nullptr) const;
    void emit_function(std::string& out, const CallableDecl& fn, const Expr* body);
    void emit_tco_body(std::string& out,
                       const CallableDecl& fn,
                       const Expr& body,
                       const std::vector<std::string>& entry_param_names,
                       int indent);
    void emit_tco_stmt(std::string& out, const Expr& expr, const TcoContext& tco, int indent);
    void emit_stmt_expr(std::string& out, const Expr& expr, int indent);
    void emit_match_stmt(std::string& out,
                         const MatchExpr& match_e,
                         int indent,
                         const TcoContext* tco = nullptr,
                         const std::string* result_opt_var = nullptr,
                         const InplaceMapTarget* inplace_map = nullptr);
    void emit_inplace_fold_map_step(std::string& out,
                                    const Expr& expr,
                                    const InplaceMapTarget& target,
                                    int indent);
    void emit_fused_pipe(std::string& out,
                         const PipeExpr& pipe,
                         int indent,
                         const std::string* value_result_var = nullptr);
    [[nodiscard]] std::string emit_value_with_try(std::string& out, const Expr& expr, int indent);

    [[nodiscard]] std::string emit_expr(const Expr& expr);

    int temp_counter_ = 0;
    const Type* current_fn_ret_type_ = nullptr;
    std::vector<std::string> placeholder_vars_;
    std::unordered_set<std::string> global_names_;
    std::unordered_map<std::string, ExternTarget> extern_targets_;
    std::unordered_map<std::string, const TypeDecl*> sum_types_;
    std::unordered_map<std::string, std::vector<std::string>> local_vars_;
};

} // namespace cai
