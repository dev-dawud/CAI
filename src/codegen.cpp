#include "codegen.h"

#include <cstdio>
#include <limits>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace cai {

class FnIndex {
public:
    std::unordered_map<std::string, std::size_t> order;
};

namespace {

std::string indent_str(int level) {
    return std::string(static_cast<std::size_t>(level) * 4, ' ');
}

bool is_cpp_reserved(const std::string& name) {
    static const std::unordered_set<std::string> kReserved = {
        // C++20 keywords & alternative operator tokens
        "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor",
        "break", "case", "catch", "char", "char8_t", "char16_t", "char32_t", "class",
        "compl", "concept", "const", "consteval", "constexpr", "constinit", "const_cast",
        "continue", "co_await", "co_return", "co_yield", "decltype", "default", "delete",
        "do", "double", "dynamic_cast", "enum", "explicit", "export", "extern", "for",
        "friend", "goto", "inline", "long", "main", "mutable", "namespace", "new",
        "noexcept", "not", "not_eq", "nullptr", "operator", "or", "or_eq", "private",
        "protected", "public", "register", "reinterpret_cast", "requires", "return",
        "short", "signed", "sizeof", "static", "static_assert", "static_cast", "struct",
        "switch", "template", "this", "thread_local", "throw", "try", "typedef", "typeid",
        "typename", "union", "unsigned", "using", "virtual", "void", "volatile",
        "wchar_t", "while", "xor", "xor_eq",
        // Standard C/C++ namespace, typedefs, macros, and global CRT symbols exposed by generated headers
        "std", "size_t", "ptrdiff_t", "nullptr_t", "max_align_t", "exception",
        "int8_t", "int16_t", "int32_t", "int64_t",
        "uint8_t", "uint16_t", "uint32_t", "uint64_t",
        "stdin", "stdout", "stderr", "errno", "EOF", "NULL", "BUFSIZ", "FOPEN_MAX",
        "FILENAME_MAX", "EXIT_SUCCESS", "EXIT_FAILURE", "RAND_MAX", "MB_CUR_MAX",
        "INT8_MIN", "INT16_MIN", "INT32_MIN", "INT64_MIN",
        "INT8_MAX", "INT16_MAX", "INT32_MAX", "INT64_MAX",
        "UINT8_MAX", "UINT16_MAX", "UINT32_MAX", "UINT64_MAX",
        "SIZE_MAX", "PTRDIFF_MIN", "PTRDIFF_MAX",
        "INFINITY", "NAN", "HUGE_VAL", "ERANGE", "EDOM", "EILSEQ",
        "abs", "labs", "llabs", "fabs"
    };
    return kReserved.find(name) != kReserved.end();
}

bool is_impl_reserved_ident(const std::string& name) noexcept {
    if (name.find("__") != std::string::npos) {
        return true;
    }
    if (name.size() >= 2 && name[0] == '_' && name[1] >= 'A' && name[1] <= 'Z') {
        return true;
    }
    return false;
}

} // namespace

std::string CppCodeGenerator::sanitize_ident(const std::string& name) {
    if (is_cpp_reserved(name) || is_impl_reserved_ident(name) || name.rfind("cai_", 0) == 0) {
        return "cai_id_" + name;
    }
    return name;
}

std::string CppCodeGenerator::sanitize_field_ident(const std::string& struct_name,
                                                   const std::string& field_name) {
    const std::string s_struct = sanitize_ident(struct_name);
    const std::string s_field = sanitize_ident(field_name);
    // Any user field starting with "cai_" maps to "cai_id_*" via sanitize_ident, so "cai_f_*" is disjoint.
    if (s_field == s_struct) {
        return "cai_f_" + s_field;
    }
    return s_field;
}

std::string CppCodeGenerator::cpp_type(const Type& t) {
    switch (t.kind) {
        case TypeKind::Int:    return "std::int64_t";
        case TypeKind::Float:  return "double";
        case TypeKind::Bool:   return "bool";
        case TypeKind::Str:    return "std::string";
        case TypeKind::List:
            return "std::vector<" + (t.elem ? cpp_type(*t.elem) : std::string("std::int64_t")) + ">";
        case TypeKind::Struct:
            return sanitize_ident(t.name);
        case TypeKind::Tuple: {
            std::string res = "std::tuple<";
            if (t.tuple_elems) {
                for (std::size_t i = 0; i < t.tuple_elems->size(); ++i) {
                    if (i > 0) {
                        res += ", ";
                    }
                    res += cpp_type((*t.tuple_elems)[i]);
                }
            }
            res += ">";
            return res;
        }
        default:
            return "std::int64_t";
    }
}

std::string CppCodeGenerator::cpp_param_type(const Type& t) {
    if (t.kind == TypeKind::List || t.kind == TypeKind::Str ||
        t.kind == TypeKind::Struct || t.kind == TypeKind::Tuple) {
        return "const " + cpp_type(t) + "&";
    }
    return cpp_type(t);
}

std::string CppCodeGenerator::cpp_loop_elem_decl(const Type& elem_t, const std::string& var_name) {
    // Copy scalars (especially bool from std::vector<bool>!) by value; bind strings/lists/structs/tuples by const ref
    if (elem_t.kind == TypeKind::List || elem_t.kind == TypeKind::Str ||
        elem_t.kind == TypeKind::Struct || elem_t.kind == TypeKind::Tuple) {
        return "const " + cpp_type(elem_t) + "& " + var_name;
    }
    return "const " + cpp_type(elem_t) + " " + var_name;
}

std::string CppCodeGenerator::escape_cpp_string(const std::string& s) {
    std::string out = "\"";
    for (unsigned char ch : s) {
        switch (ch) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (ch < 0x20 || ch >= 0x7F) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\%03o", static_cast<unsigned int>(ch));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

std::string CppCodeGenerator::fresh_temp(const char* prefix) {
    return std::string(prefix) + "_" + std::to_string(temp_counter_++);
}

void CppCodeGenerator::push_local(const std::string& cai_name, const std::string& cpp_name) {
    local_vars_[cai_name].push_back(cpp_name);
}

void CppCodeGenerator::pop_local(const std::string& cai_name) {
    auto it = local_vars_.find(cai_name);
    if (it != local_vars_.end() && !it->second.empty()) {
        it->second.pop_back();
    }
}

std::string CppCodeGenerator::resolve_local(const std::string& cai_name) const {
    const auto it = local_vars_.find(cai_name);
    if (it != local_vars_.end() && !it->second.empty()) {
        return it->second.back();
    }
    return sanitize_ident(cai_name);
}

std::string CppCodeGenerator::bind_local_name(const std::string& cai_name) {
    const auto it = local_vars_.find(cai_name);
    const bool is_shadowing = (it != local_vars_.end() && !it->second.empty());
    const bool collides_with_global =
        (fn_names_.find(cai_name) != fn_names_.end()) ||
        (type_names_.find(cai_name) != type_names_.end());
    if (is_shadowing && cai_name == "acc") {
        return fresh_temp("cai_let_acc");
    }
    if (is_shadowing || collides_with_global) {
        return fresh_temp("cai_v");
    }
    return sanitize_ident(cai_name);
}

void CppCodeGenerator::scan_type_features(const Type& t, FeatureUsage& feat) const {
    if (t.kind == TypeKind::List) {
        feat.uses_vector = true;
        if (t.elem) {
            scan_type_features(*t.elem, feat);
        }
    } else if (t.kind == TypeKind::Str) {
        feat.uses_string = true;
    } else if (t.kind == TypeKind::Tuple) {
        feat.uses_tuple = true;
        if (t.tuple_elems) {
            for (const auto& el : *t.tuple_elems) {
                scan_type_features(el, feat);
            }
        }
    }
}

void CppCodeGenerator::scan_expr_features(const Expr& expr,
                                          bool is_pipe_source,
                                          const FnIndex& fn_idx,
                                          std::size_t current_fn_order,
                                          FeatureUsage& feat) const {
    const bool is_fused_range = is_pipe_source && (dynamic_cast<const RangeExpr*>(&expr) != nullptr);
    if (!is_fused_range) {
        scan_type_features(expr.resolved_type, feat);
    }

    if (const auto* str_lit = dynamic_cast<const StrLitExpr*>(&expr)) {
        feat.uses_string = true;
        if (str_lit->value.find('\0') != std::string::npos) {
            feat.uses_cstddef = true;
        }
    } else if (const auto* lst = dynamic_cast<const ListLitExpr*>(&expr)) {
        feat.uses_vector = true;
        for (const auto& el : lst->elements) {
            if (el) scan_expr_features(*el, false, fn_idx, current_fn_order, feat);
        }
    } else if (const auto* tup = dynamic_cast<const TupleLitExpr*>(&expr)) {
        feat.uses_tuple = true;
        for (const auto& el : tup->elements) {
            if (el) scan_expr_features(*el, false, fn_idx, current_fn_order, feat);
        }
    } else if (const auto* u = dynamic_cast<const UnaryExpr*>(&expr)) {
        if (u->operand) scan_expr_features(*u->operand, false, fn_idx, current_fn_order, feat);
    } else if (const auto* b = dynamic_cast<const BinaryExpr*>(&expr)) {
        if (b->lhs) scan_expr_features(*b->lhs, false, fn_idx, current_fn_order, feat);
        if (b->rhs) scan_expr_features(*b->rhs, false, fn_idx, current_fn_order, feat);
    } else if (const auto* rng = dynamic_cast<const RangeExpr*>(&expr)) {
        if (!is_pipe_source) {
            feat.uses_standalone_range = true;
            feat.uses_vector = true;
        }
        if (rng->start) scan_expr_features(*rng->start, false, fn_idx, current_fn_order, feat);
        if (rng->end) scan_expr_features(*rng->end, false, fn_idx, current_fn_order, feat);
    } else if (const auto* call = dynamic_cast<const CallExpr*>(&expr)) {
        if (!call->is_struct_ctor) {
            auto it = fn_idx.order.find(call->callee);
            if (it != fn_idx.order.end() && it->second > current_fn_order) {
                feat.needs_forward_decls = true;
            }
        }
        for (const auto& a : call->args) {
            if (a) scan_expr_features(*a, false, fn_idx, current_fn_order, feat);
        }
    } else if (const auto* fld = dynamic_cast<const FieldExpr*>(&expr)) {
        if (fld->target) scan_expr_features(*fld->target, false, fn_idx, current_fn_order, feat);
    } else if (const auto* tidx = dynamic_cast<const TupleIndexExpr*>(&expr)) {
        feat.uses_tuple = true;
        if (tidx->target) scan_expr_features(*tidx->target, false, fn_idx, current_fn_order, feat);
    } else if (const auto* idx = dynamic_cast<const IndexExpr*>(&expr)) {
        if (idx->target) {
            scan_expr_features(*idx->target, false, fn_idx, current_fn_order, feat);
            if (idx->target->resolved_type.kind == TypeKind::List) {
                feat.uses_list_at = true;
                feat.uses_stdexcept = true;
                feat.uses_vector = true;
            } else if (idx->target->resolved_type.kind == TypeKind::Str) {
                feat.uses_str_at = true;
                feat.uses_stdexcept = true;
                feat.uses_string = true;
            }
        }
        if (idx->index) scan_expr_features(*idx->index, false, fn_idx, current_fn_order, feat);
    } else if (const auto* let_e = dynamic_cast<const LetExpr*>(&expr)) {
        if (let_e->value) scan_expr_features(*let_e->value, false, fn_idx, current_fn_order, feat);
        if (let_e->body) scan_expr_features(*let_e->body, false, fn_idx, current_fn_order, feat);
    } else if (const auto* if_e = dynamic_cast<const IfExpr*>(&expr)) {
        if (if_e->cond) scan_expr_features(*if_e->cond, false, fn_idx, current_fn_order, feat);
        if (if_e->then_branch) scan_expr_features(*if_e->then_branch, false, fn_idx, current_fn_order, feat);
        if (if_e->else_branch) scan_expr_features(*if_e->else_branch, false, fn_idx, current_fn_order, feat);
    } else if (const auto* pipe = dynamic_cast<const PipeExpr*>(&expr)) {
        if (pipe->source) {
            scan_expr_features(*pipe->source, /*is_pipe_source=*/true, fn_idx, current_fn_order, feat);
        }
        for (const auto& st : pipe->stages) {
            scan_type_features(st.elem_in_type, feat);
            if (st.kind == StageKind::Map && st.stage_out_type.elem) {
                scan_type_features(*st.stage_out_type.elem, feat);
            }
            if (st.kind == StageKind::Fold) {
                scan_type_features(st.stage_out_type, feat);
                if (st.init_expr) {
                    scan_expr_features(*st.init_expr, false, fn_idx, current_fn_order, feat);
                }
            }
            if (st.kind == StageKind::Min || st.kind == StageKind::Max) {
                feat.uses_stdexcept = true;
            }
            if (st.arg) {
                scan_expr_features(*st.arg, false, fn_idx, current_fn_order, feat);
            }
        }
    }
}

CppCodeGenerator::FeatureUsage CppCodeGenerator::analyze_features(const Program& program,
                                                                  bool include_tests) const {
    FeatureUsage feat;
    for (const auto& td : program.types) {
        for (const auto& f : td.fields) {
            scan_type_features(f.type, feat);
        }
    }

    FnIndex fn_idx;
    for (std::size_t i = 0; i < program.functions.size(); ++i) {
        fn_idx.order[program.functions[i].name] = i;
    }

    for (std::size_t i = 0; i < program.functions.size(); ++i) {
        const auto& fn = program.functions[i];
        scan_type_features(fn.return_type, feat);
        for (const auto& p : fn.params) {
            scan_type_features(p.type, feat);
        }
        if (fn.req_expr) {
            feat.uses_stdexcept = true;
            scan_expr_features(*fn.req_expr, false, fn_idx, i, feat);
        }
        if (fn.ens_expr) {
            feat.uses_stdexcept = true;
            scan_expr_features(*fn.ens_expr, false, fn_idx, i, feat);
        }
        if (fn.body) {
            scan_expr_features(*fn.body, false, fn_idx, i, feat);
        }
    }

    if (include_tests) {
        const std::size_t after_all = program.functions.size();
        for (const auto& t : program.tests) {
            if (t.expr) {
                scan_expr_features(*t.expr, false, fn_idx, after_all, feat);
            }
        }
    }
    return feat;
}

std::string CppCodeGenerator::generate(const Program& program, CodegenOptions opts) {
    temp_counter_ = 0;
    placeholder_vars_.clear();
    type_names_.clear();
    fn_names_.clear();
    local_vars_.clear();
    for (const auto& td : program.types) {
        type_names_.insert(td.name);
    }
    for (const auto& fn : program.functions) {
        fn_names_.insert(fn.name);
    }

    const FeatureUsage feat = analyze_features(program, opts.emit_test_main);

    std::string out;
    out.reserve(2048);
    out += "// Generated by CAI v0.3 C++20 transpiler\n";
    if (feat.uses_cstddef || feat.uses_list_at || feat.uses_str_at || feat.uses_standalone_range) {
        out += "#include <cstddef>\n";
    }
    out += "#include <cstdint>\n";
    if (opts.emit_test_main) {
        out += "#include <exception>\n";
        out += "#include <iostream>\n";
    }
    if (feat.uses_stdexcept) {
        out += "#include <stdexcept>\n";
    }
    if (feat.uses_string) {
        out += "#include <string>\n";
    }
    if (feat.uses_tuple) {
        out += "#include <tuple>\n";
    }
    if (feat.uses_vector) {
        out += "#include <vector>\n";
    }
    out += "\n";

    if (!program.types.empty()) {
        if (!program.type_topo_order.empty()) {
            for (std::size_t idx : program.type_topo_order) {
                if (idx < program.types.size()) {
                    emit_struct_decl(out, program.types[idx]);
                    out += "\n";
                }
            }
        } else {
            for (const auto& td : program.types) {
                emit_struct_decl(out, td);
                out += "\n";
            }
        }
    }

    if (feat.uses_standalone_range) {
        out += "inline std::vector<std::int64_t> cai_range(std::int64_t start, std::int64_t end) {\n"
               "    std::vector<std::int64_t> res;\n"
               "    if (end > start) {\n"
               "        res.reserve(static_cast<std::size_t>(static_cast<std::uint64_t>(end) - static_cast<std::uint64_t>(start)));\n"
               "        for (std::int64_t i = start; i < end; ++i) {\n"
               "            res.push_back(i);\n"
               "        }\n"
               "    }\n"
               "    return res;\n"
               "}\n\n";
    }

    if (feat.uses_list_at) {
        out += "template <typename T>\n"
               "inline const T& cai_at(const std::vector<T>& v, std::int64_t i) {\n"
               "    if (i < 0 || static_cast<std::size_t>(i) >= v.size()) {\n"
               "        throw std::out_of_range(\"index out of bounds\");\n"
               "    }\n"
               "    return v[static_cast<std::size_t>(i)];\n"
               "}\n\n"
               "template <typename T>\n"
               "inline T cai_at(std::vector<T>&& v, std::int64_t i) {\n"
               "    if (i < 0 || static_cast<std::size_t>(i) >= v.size()) {\n"
               "        throw std::out_of_range(\"index out of bounds\");\n"
               "    }\n"
               "    return static_cast<T&&>(v[static_cast<std::size_t>(i)]);\n"
               "}\n\n"
               "inline bool cai_at(const std::vector<bool>& v, std::int64_t i) {\n"
               "    if (i < 0 || static_cast<std::size_t>(i) >= v.size()) {\n"
               "        throw std::out_of_range(\"index out of bounds\");\n"
               "    }\n"
               "    return v[static_cast<std::size_t>(i)];\n"
               "}\n\n"
               "inline bool cai_at(std::vector<bool>&& v, std::int64_t i) {\n"
               "    if (i < 0 || static_cast<std::size_t>(i) >= v.size()) {\n"
               "        throw std::out_of_range(\"index out of bounds\");\n"
               "    }\n"
               "    return v[static_cast<std::size_t>(i)];\n"
               "}\n\n";
    }

    if (feat.uses_str_at) {
        out += "inline std::string cai_str_at(const std::string& s, std::int64_t i) {\n"
               "    if (i < 0 || static_cast<std::size_t>(i) >= s.size()) {\n"
               "        throw std::out_of_range(\"index out of bounds\");\n"
               "    }\n"
               "    return std::string(1, s[static_cast<std::size_t>(i)]);\n"
               "}\n\n";
    }

    if (feat.needs_forward_decls) {
        for (const auto& fn : program.functions) {
            emit_function_signature(out, fn);
            out += ";\n";
        }
        out += "\n";
    }

    for (std::size_t i = 0; i < program.functions.size(); ++i) {
        if (i > 0) {
            out += "\n";
        }
        emit_function(out, program.functions[i]);
    }

    if (opts.emit_test_main) {
        if (!program.functions.empty()) {
            out += "\n";
        }
        out += "int main() {\n";
        out += "    int cai_failures = 0;\n";
        for (std::size_t i = 0; i < program.tests.size(); ++i) {
            const auto& t = program.tests[i];
            out += "    try {\n";
            out += "        if (!(" + emit_expr(*t.expr) + ")) {\n";
            out += "            std::cerr << \"[FAIL] test #" + std::to_string(i + 1) +
                   " at line " + std::to_string(t.line) + "\\n\";\n";
            out += "            ++cai_failures;\n";
            out += "        }\n";
            out += "    } catch (const std::exception& cai_ex) {\n";
            out += "        std::cerr << \"[FAIL] test #" + std::to_string(i + 1) +
                   " at line " + std::to_string(t.line) + " threw: \" << cai_ex.what() << \"\\n\";\n";
            out += "        ++cai_failures;\n";
            out += "    }\n";
        }
        out += "    if (cai_failures > 0) {\n";
        out += "        return 1;\n";
        out += "    }\n";
        out += "    return 0;\n";
        out += "}\n";
    }

    return out;
}

void CppCodeGenerator::emit_struct_decl(std::string& out, const TypeDecl& td) const {
    const std::string s_name = sanitize_ident(td.name);
    out += "struct " + s_name + " {\n";
    for (const auto& f : td.fields) {
        out += "    " + cpp_type(f.type) + " " + sanitize_field_ident(td.name, f.name) + ";\n";
    }
    out += "    bool operator==(const " + s_name + "&) const = default;\n";
    out += "};\n";
}

void CppCodeGenerator::emit_function_signature(std::string& out,
                                               const FnDecl& fn,
                                               const std::vector<std::string>* param_cpp_names) const {
    out += cpp_type(fn.return_type) + " " + sanitize_ident(fn.name) + "(";
    for (std::size_t i = 0; i < fn.params.size(); ++i) {
        if (i > 0) {
            out += ", ";
        }
        const std::string& p_name =
            (param_cpp_names && i < param_cpp_names->size())
                ? (*param_cpp_names)[i]
                : sanitize_ident(fn.params[i].name);
        out += cpp_param_type(fn.params[i].type) + " " + p_name;
    }
    out += ")";
}

void CppCodeGenerator::emit_function(std::string& out, const FnDecl& fn) {
    std::vector<std::string> param_cpp_names;
    param_cpp_names.reserve(fn.params.size());
    for (const auto& p : fn.params) {
        const std::string cpp_name = bind_local_name(p.name);
        param_cpp_names.push_back(cpp_name);
        push_local(p.name, cpp_name);
    }

    emit_function_signature(out, fn, &param_cpp_names);
    out += " {\n";
    if (fn.req_expr) {
        out += "    if (!(" + emit_expr(*fn.req_expr) + ")) {\n";
        out += "        throw std::invalid_argument(\"CAI req contract failed in " + fn.name + "\");\n";
        out += "    }\n";
    }
    if (fn.body) {
        if (fn.ens_expr) {
            const std::string res_var = "cai_res";
            out += "    const auto " + res_var + " = (" + emit_expr(*fn.body) + ");\n";
            placeholder_vars_.push_back(res_var);
            const std::string ens_code = emit_expr(*fn.ens_expr);
            placeholder_vars_.pop_back();
            out += "    if (!(" + ens_code + ")) {\n";
            out += "        throw std::logic_error(\"postcondition failed: " + fn.name + "\");\n";
            out += "    }\n";
            out += "    return " + res_var + ";\n";
        } else {
            emit_stmt_expr(out, *fn.body, 1);
        }
    }
    out += "}\n";

    for (auto it = fn.params.rbegin(); it != fn.params.rend(); ++it) {
        pop_local(it->name);
    }
}

void CppCodeGenerator::emit_stmt_expr(std::string& out, const Expr& expr, int indent) {
    if (const auto* let_e = dynamic_cast<const LetExpr*>(&expr)) {
        // Open a block for 'let' and evaluate value BEFORE binding the new local so
        // self-referential shadowing (e.g. 'let x = x + 1; x') reads the enclosing binding.
        out += indent_str(indent) + "{\n";
        const std::string val_code = emit_expr(*let_e->value);
        const std::string local_cpp_name = bind_local_name(let_e->name);
        out += indent_str(indent + 1) + "const " + cpp_type(let_e->value->resolved_type) + " " +
               local_cpp_name + " = " + val_code + ";\n";
        push_local(let_e->name, local_cpp_name);
        emit_stmt_expr(out, *let_e->body, indent + 1);
        pop_local(let_e->name);
        out += indent_str(indent) + "}\n";
        return;
    }

    if (const auto* if_e = dynamic_cast<const IfExpr*>(&expr)) {
        out += indent_str(indent) + "if (" + emit_expr(*if_e->cond) + ") {\n";
        emit_stmt_expr(out, *if_e->then_branch, indent + 1);
        out += indent_str(indent) + "} else {\n";
        emit_stmt_expr(out, *if_e->else_branch, indent + 1);
        out += indent_str(indent) + "}\n";
        return;
    }

    if (const auto* pipe = dynamic_cast<const PipeExpr*>(&expr)) {
        emit_fused_pipe(out, *pipe, indent);
        return;
    }

    out += indent_str(indent) + "return " + emit_expr(expr) + ";\n";
}

void CppCodeGenerator::emit_fused_pipe(std::string& out, const PipeExpr& pipe, int indent) {
    const PipeStage& last = pipe.stages.back();
    const bool has_terminal_stage =
        (last.kind == StageKind::Sum || last.kind == StageKind::Count ||
         last.kind == StageKind::Min || last.kind == StageKind::Max ||
         last.kind == StageKind::Any || last.kind == StageKind::All ||
         last.kind == StageKind::Fold);

    const std::size_t transform_end = has_terminal_stage ? (pipe.stages.size() - 1) : pipe.stages.size();

    std::string acc_var;
    std::string has_val_var;

    if (!has_terminal_stage) {
        acc_var = fresh_temp("cai_out");
        out += indent_str(indent) + cpp_type(pipe.resolved_type) + " " + acc_var + ";\n";
    } else if (last.kind == StageKind::Sum) {
        acc_var = fresh_temp("cai_acc");
        const std::string zero = (last.stage_out_type.kind == TypeKind::Float) ? "0.0" : "0LL";
        out += indent_str(indent) + cpp_type(last.stage_out_type) + " " + acc_var + " = " + zero + ";\n";
    } else if (last.kind == StageKind::Count) {
        acc_var = fresh_temp("cai_cnt");
        out += indent_str(indent) + "std::int64_t " + acc_var + " = 0LL;\n";
    } else if (last.kind == StageKind::Min || last.kind == StageKind::Max) {
        acc_var = fresh_temp("cai_best");
        has_val_var = fresh_temp("cai_has_val");
        out += indent_str(indent) + cpp_type(last.stage_out_type) + " " + acc_var + "{};\n";
        out += indent_str(indent) + "bool " + has_val_var + " = false;\n";
    } else if (last.kind == StageKind::Fold) {
        acc_var = fresh_temp("cai_acc");
        // Emit init_expr BEFORE pushing acc_var so nested folds can reference outer 'acc'
        const std::string init_code = emit_expr(*last.init_expr);
        out += indent_str(indent) + cpp_type(last.stage_out_type) + " " + acc_var + " = " + init_code + ";\n";
    }

    std::string cur_var = fresh_temp("cai_el");

    // Zero-allocation fusion for 'start..end' range and 'str' pipeline sources
    if (const auto* rng = dynamic_cast<const RangeExpr*>(pipe.source.get())) {
        const std::string start_v = fresh_temp("cai_start");
        const std::string end_v = fresh_temp("cai_end");
        out += indent_str(indent) + "const std::int64_t " + start_v + " = " + emit_expr(*rng->start) + ";\n";
        out += indent_str(indent) + "const std::int64_t " + end_v + " = " + emit_expr(*rng->end) + ";\n";
        out += indent_str(indent) + "for (std::int64_t " + cur_var + " = " + start_v + "; " +
               cur_var + " < " + end_v + "; ++" + cur_var + ") {\n";
    } else if (pipe.source->resolved_type.kind == TypeKind::Str) {
        std::string str_iterable;
        if (const auto* src_ident = dynamic_cast<const IdentExpr*>(pipe.source.get())) {
            str_iterable = resolve_local(src_ident->name);
        } else if (dynamic_cast<const PlaceholderExpr*>(pipe.source.get()) != nullptr &&
                   !placeholder_vars_.empty()) {
            str_iterable = placeholder_vars_.back();
        } else {
            str_iterable = fresh_temp("cai_src");
            out += indent_str(indent) + "const std::string " + str_iterable + " = " + emit_expr(*pipe.source) + ";\n";
        }
        const std::string ch_var = fresh_temp("cai_ch");
        out += indent_str(indent) + "for (const char " + ch_var + " : " + str_iterable + ") {\n";
        const bool needs_elem = !(transform_end == 0 && last.kind == StageKind::Count);
        if (needs_elem) {
            out += indent_str(indent + 1) + "const std::string " + cur_var + "(1, " + ch_var + ");\n";
        } else {
            out += indent_str(indent + 1) + "(void)" + ch_var + ";\n";
        }
    } else if (const auto* src_ident = dynamic_cast<const IdentExpr*>(pipe.source.get())) {
        const Type elem_t = *pipe.source->resolved_type.elem;
        const std::string iter_name = resolve_local(src_ident->name);
        out += indent_str(indent) + "for (" + cpp_loop_elem_decl(elem_t, cur_var) + " : " +
               iter_name + ") {\n";
    } else if (dynamic_cast<const PlaceholderExpr*>(pipe.source.get()) != nullptr &&
               !placeholder_vars_.empty()) {
        const Type elem_t = *pipe.source->resolved_type.elem;
        out += indent_str(indent) + "for (" + cpp_loop_elem_decl(elem_t, cur_var) + " : " +
               placeholder_vars_.back() + ") {\n";
    } else {
        // Non-lvalue pipeline sources (e.g. std::get<k>(make_tuple()) or rvalue struct field projections)
        // MUST be materialized by value before range-for iteration because temporary lifetime extension
        // in range-for initializers (P2718R0) was only added in C++23, not C++20.
        const std::string src_v = fresh_temp("cai_src");
        const Type elem_t = *pipe.source->resolved_type.elem;
        out += indent_str(indent) + "const " + cpp_type(pipe.source->resolved_type) + " " +
               src_v + " = " + emit_expr(*pipe.source) + ";\n";
        out += indent_str(indent) + "for (" + cpp_loop_elem_decl(elem_t, cur_var) + " : " +
               src_v + ") {\n";
    }

    int loop_indent = indent + 1;
    int open_filters = 0;

    for (std::size_t i = 0; i < transform_end; ++i) {
        const PipeStage& st = pipe.stages[i];
        if (st.kind == StageKind::Filter) {
            placeholder_vars_.push_back(cur_var);
            const std::string cond_code = emit_expr(*st.arg);
            placeholder_vars_.pop_back();

            out += indent_str(loop_indent) + "if (" + cond_code + ") {\n";
            ++loop_indent;
            ++open_filters;
        } else if (st.kind == StageKind::Map) {
            placeholder_vars_.push_back(cur_var);
            const std::string mapped_code = emit_expr(*st.arg);
            placeholder_vars_.pop_back();

            const Type& out_elem_t = *st.stage_out_type.elem;
            const std::string next_var = fresh_temp("cai_v");
            out += indent_str(loop_indent) + "const " + cpp_type(out_elem_t) + " " +
                   next_var + " = " + mapped_code + ";\n";
            cur_var = next_var;
        }
    }

    // Emit fused leaf action
    if (!has_terminal_stage) {
        out += indent_str(loop_indent) + acc_var + ".push_back(" + cur_var + ");\n";
    } else if (last.kind == StageKind::Sum) {
        out += indent_str(loop_indent) + acc_var + " += " + cur_var + ";\n";
    } else if (last.kind == StageKind::Count) {
        out += indent_str(loop_indent) + "++" + acc_var + ";\n";
    } else if (last.kind == StageKind::Min || last.kind == StageKind::Max) {
        const char* cmp = (last.kind == StageKind::Min) ? " < " : " > ";
        out += indent_str(loop_indent) + "if (!" + has_val_var + " || " + cur_var + cmp + acc_var + ") {\n";
        out += indent_str(loop_indent + 1) + acc_var + " = " + cur_var + ";\n";
        out += indent_str(loop_indent + 1) + has_val_var + " = true;\n";
        out += indent_str(loop_indent) + "}\n";
    } else if (last.kind == StageKind::Any) {
        placeholder_vars_.push_back(cur_var);
        const std::string pred = emit_expr(*last.arg);
        placeholder_vars_.pop_back();
        out += indent_str(loop_indent) + "if (" + pred + ") {\n";
        out += indent_str(loop_indent + 1) + "return true;\n";
        out += indent_str(loop_indent) + "}\n";
    } else if (last.kind == StageKind::All) {
        placeholder_vars_.push_back(cur_var);
        const std::string pred = emit_expr(*last.arg);
        placeholder_vars_.pop_back();
        out += indent_str(loop_indent) + "if (!(" + pred + ")) {\n";
        out += indent_str(loop_indent + 1) + "return false;\n";
        out += indent_str(loop_indent) + "}\n";
    } else if (last.kind == StageKind::Fold) {
        placeholder_vars_.push_back(cur_var);
        push_local("acc", acc_var);
        const std::string step = emit_expr(*last.arg);
        pop_local("acc");
        placeholder_vars_.pop_back();
        if (step.find(cur_var) == std::string::npos) {
            out += indent_str(loop_indent) + "(void)" + cur_var + ";\n";
        }
        out += indent_str(loop_indent) + acc_var + " = " + step + ";\n";
    }

    for (int f = 0; f < open_filters; ++f) {
        --loop_indent;
        out += indent_str(loop_indent) + "}\n";
    }
    out += indent_str(indent) + "}\n";

    // Post-loop return
    if (!has_terminal_stage || last.kind == StageKind::Sum ||
        last.kind == StageKind::Count || last.kind == StageKind::Fold) {
        out += indent_str(indent) + "return " + acc_var + ";\n";
    } else if (last.kind == StageKind::Min || last.kind == StageKind::Max) {
        const char* op_name = (last.kind == StageKind::Min) ? "min" : "max";
        out += indent_str(indent) + "if (!" + has_val_var + ") {\n";
        out += indent_str(indent + 1) + "throw std::runtime_error(\"CAI " + std::string(op_name) +
               " on empty sequence\");\n";
        out += indent_str(indent) + "}\n";
        out += indent_str(indent) + "return " + acc_var + ";\n";
    } else if (last.kind == StageKind::Any) {
        out += indent_str(indent) + "return false;\n";
    } else if (last.kind == StageKind::All) {
        out += indent_str(indent) + "return true;\n";
    }
}

std::string CppCodeGenerator::emit_expr(const Expr& expr) {
    if (const auto* i = dynamic_cast<const IntLitExpr*>(&expr)) {
        if (i->value == std::numeric_limits<std::int64_t>::min()) {
            return "(-9223372036854775807LL - 1LL)";
        }
        return std::to_string(i->value) + "LL";
    }

    if (const auto* f = dynamic_cast<const FloatLitExpr*>(&expr)) {
        return f->raw;
    }

    if (const auto* b = dynamic_cast<const BoolLitExpr*>(&expr)) {
        return b->value ? "true" : "false";
    }

    if (const auto* s = dynamic_cast<const StrLitExpr*>(&expr)) {
        if (s->value.find('\0') != std::string::npos) {
            return "std::string(" + escape_cpp_string(s->value) + ", static_cast<std::size_t>(" +
                   std::to_string(s->value.size()) + "ULL))";
        }
        return "std::string(" + escape_cpp_string(s->value) + ")";
    }

    if (const auto* id = dynamic_cast<const IdentExpr*>(&expr)) {
        return resolve_local(id->name);
    }

    if (dynamic_cast<const PlaceholderExpr*>(&expr) != nullptr) {
        return placeholder_vars_.empty() ? "/*_*/" : placeholder_vars_.back();
    }

    if (const auto* lst = dynamic_cast<const ListLitExpr*>(&expr)) {
        std::string res = cpp_type(lst->resolved_type) + "{";
        for (std::size_t idx = 0; idx < lst->elements.size(); ++idx) {
            if (idx > 0) {
                res += ", ";
            }
            res += emit_expr(*lst->elements[idx]);
        }
        res += "}";
        return res;
    }

    if (const auto* tup = dynamic_cast<const TupleLitExpr*>(&expr)) {
        std::string res = cpp_type(tup->resolved_type) + "{";
        for (std::size_t idx = 0; idx < tup->elements.size(); ++idx) {
            if (idx > 0) {
                res += ", ";
            }
            res += emit_expr(*tup->elements[idx]);
        }
        res += "}";
        return res;
    }

    if (const auto* u = dynamic_cast<const UnaryExpr*>(&expr)) {
        const char* op = (u->op == UnaryOp::Neg) ? "-" : "!";
        return std::string("(") + op + emit_expr(*u->operand) + ")";
    }

    if (const auto* bin = dynamic_cast<const BinaryExpr*>(&expr)) {
        return "(" + emit_expr(*bin->lhs) + " " + binary_op_symbol(bin->op) + " " + emit_expr(*bin->rhs) + ")";
    }

    if (const auto* rng = dynamic_cast<const RangeExpr*>(&expr)) {
        return "cai_range(" + emit_expr(*rng->start) + ", " + emit_expr(*rng->end) + ")";
    }

    if (const auto* call = dynamic_cast<const CallExpr*>(&expr)) {
        if (call->callee == "len") {
            return "static_cast<std::int64_t>((" + emit_expr(*call->args[0]) + ").size())";
        }
        const char open_delim = call->is_struct_ctor ? '{' : '(';
        const char close_delim = call->is_struct_ctor ? '}' : ')';
        std::string res = sanitize_ident(call->callee) + open_delim;
        for (std::size_t idx = 0; idx < call->args.size(); ++idx) {
            if (idx > 0) {
                res += ", ";
            }
            res += emit_expr(*call->args[idx]);
        }
        res += close_delim;
        return res;
    }

    if (const auto* fld = dynamic_cast<const FieldExpr*>(&expr)) {
        return "((" + emit_expr(*fld->target) + ")." +
               sanitize_field_ident(fld->target->resolved_type.name, fld->field) + ")";
    }

    if (const auto* tidx = dynamic_cast<const TupleIndexExpr*>(&expr)) {
        return "std::get<" + std::to_string(tidx->index) + ">(" + emit_expr(*tidx->target) + ")";
    }

    if (const auto* ix = dynamic_cast<const IndexExpr*>(&expr)) {
        if (ix->target->resolved_type.kind == TypeKind::Str) {
            return "cai_str_at(" + emit_expr(*ix->target) + ", " + emit_expr(*ix->index) + ")";
        }
        return "cai_at(" + emit_expr(*ix->target) + ", " + emit_expr(*ix->index) + ")";
    }

    if (const auto* if_e = dynamic_cast<const IfExpr*>(&expr)) {
        return "(" + emit_expr(*if_e->cond) + " ? " +
               emit_expr(*if_e->then_branch) + " : " +
               emit_expr(*if_e->else_branch) + ")";
    }

    if (const auto* let_e = dynamic_cast<const LetExpr*>(&expr)) {
        std::string iife = "[&]() -> " + cpp_type(let_e->resolved_type) + " {\n";
        emit_stmt_expr(iife, *let_e, 1);
        iife += "}()";
        return iife;
    }

    if (const auto* pipe = dynamic_cast<const PipeExpr*>(&expr)) {
        std::string iife = "[&]() -> " + cpp_type(pipe->resolved_type) + " {\n";
        emit_fused_pipe(iife, *pipe, 1);
        iife += "}()";
        return iife;
    }

    return "0LL";
}

} // namespace cai
