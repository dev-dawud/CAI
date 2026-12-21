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
        bool uses_cstddef = false;
        bool uses_vector = false;
        bool uses_string = false;
        bool uses_tuple = false;
        bool uses_stdexcept = false;
        bool uses_list_at = false;
        bool uses_str_at = false;
        bool uses_standalone_range = false;
        bool uses_sub = false;
        bool uses_split = false;
        bool uses_join = false;
        bool uses_contains = false;
        bool uses_int_to_str = false;
        bool uses_float_to_str = false;
        bool uses_bool_to_str = false;
        bool needs_forward_decls = false;
    };

    struct ExternTarget {
        std::string cpp_symbol;
        bool has_wrapper;
    };

    FeatureUsage analyze_features(const Program& program, bool include_tests) const;
    void scan_type_features(const Type& t, FeatureUsage& feat) const;
    void scan_expr_features(const Expr& expr,
                            bool is_pipe_source,
                            const class FnIndex& fn_idx,
                            std::size_t current_fn_order,
                            FeatureUsage& feat) const;

    [[nodiscard]] static std::string sanitize_ident(const std::string& name);
    [[nodiscard]] static std::string sanitize_field_ident(const std::string& struct_name,
                                                          const std::string& field_name);
    [[nodiscard]] static std::string cpp_type(const Type& t);
    [[nodiscard]] static std::string cpp_param_type(const Type& t);
    [[nodiscard]] static std::string cpp_loop_elem_decl(const Type& elem_t, const std::string& var_name);
    [[nodiscard]] static std::string escape_cpp_string(const std::string& s);

    std::string fresh_temp(const char* prefix);
    void push_local(const std::string& cai_name, const std::string& cpp_name);
    void pop_local(const std::string& cai_name);
    [[nodiscard]] std::string resolve_local(const std::string& cai_name) const;
    [[nodiscard]] std::string bind_local_name(const std::string& cai_name);
    [[nodiscard]] std::string call_target(const std::string& cai_name) const;

    void emit_struct_decl(std::string& out, const TypeDecl& td) const;
    static void emit_string_helpers(std::string& out, const FeatureUsage& feat);
    void emit_function_signature(std::string& out,
                                 const CallableDecl& fn,
                                 const std::vector<std::string>* param_cpp_names = nullptr) const;
    void emit_function(std::string& out, const CallableDecl& fn, const Expr* body);
    void emit_stmt_expr(std::string& out, const Expr& expr, int indent);
    void emit_fused_pipe(std::string& out, const PipeExpr& pipe, int indent);

    [[nodiscard]] std::string emit_expr(const Expr& expr);

    int temp_counter_ = 0;
    std::vector<std::string> placeholder_vars_;
    std::unordered_set<std::string> global_names_;
    std::unordered_map<std::string, ExternTarget> extern_targets_;
    std::unordered_map<std::string, std::vector<std::string>> local_vars_;
};

} // namespace cai
