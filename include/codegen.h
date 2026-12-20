#pragma once

#include "ast.h"

#include <string>

namespace cai {

struct CodegenOptions {
    bool emit_test_main = false;
};

class CppCodeGenerator {
public:
    [[nodiscard]] std::string generate(const Program& program, CodegenOptions opts = {});

private:
    struct FeatureUsage {
        bool uses_vector = false;
        bool uses_string = false;
        bool uses_stdexcept = false;
        bool uses_list_at = false;
        bool uses_str_at = false;
        bool uses_standalone_range = false;
        bool needs_forward_decls = false;
    };

    FeatureUsage analyze_features(const Program& program, bool include_tests) const;
    void scan_type_features(const Type& t, FeatureUsage& feat) const;
    void scan_expr_features(const Expr& expr,
                            bool is_pipe_source,
                            const class FnIndex& fn_idx,
                            std::size_t current_fn_order,
                            FeatureUsage& feat) const;

    [[nodiscard]] static std::string sanitize_ident(const std::string& name);
    [[nodiscard]] static std::string cpp_type(const Type& t);
    [[nodiscard]] static std::string cpp_param_type(const Type& t);
    [[nodiscard]] static std::string cpp_loop_elem_decl(const Type& elem_t, const std::string& var_name);
    [[nodiscard]] static std::string escape_cpp_string(const std::string& s);

    std::string fresh_temp(const char* prefix);

    void emit_function_signature(std::string& out, const FnDecl& fn) const;
    void emit_function(std::string& out, const FnDecl& fn);
    void emit_stmt_expr(std::string& out, const Expr& expr, int indent);
    void emit_fused_pipe(std::string& out, const PipeExpr& pipe, int indent);

    [[nodiscard]] std::string emit_expr(const Expr& expr);

    int temp_counter_ = 0;
    std::vector<std::string> placeholder_vars_;
    std::vector<std::string> acc_vars_;
};

} // namespace cai
