#include "codegen.h"
#include "cpp_keywords.h"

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
        "main",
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
    return is_cpp_keyword(name) || kReserved.contains(name);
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

bool CppCodeGenerator::is_scalar_type(const Type& t) noexcept {
    return t.kind == TypeKind::Int || t.kind == TypeKind::Float || t.kind == TypeKind::Bool;
}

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
        case TypeKind::Map:
            return "std::map<" + (t.key_elem ? cpp_type(*t.key_elem) : std::string("std::int64_t")) + ", " +
                   (t.elem ? cpp_type(*t.elem) : std::string("std::int64_t")) + ">";
        case TypeKind::Option:
            return "std::optional<" + (t.elem ? cpp_type(*t.elem) : std::string("std::int64_t")) + ">";
        case TypeKind::Result:
            return "cai_result<" + (t.elem ? cpp_type(*t.elem) : std::string("std::int64_t")) + ", " +
                   (t.err_elem ? cpp_type(*t.err_elem) : std::string("std::string")) + ">";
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
    if (!is_scalar_type(t)) {
        return "const " + cpp_type(t) + "&";
    }
    return cpp_type(t);
}

std::string CppCodeGenerator::cpp_loop_elem_decl(const Type& elem_t, const std::string& var_name) {
    // Copy scalars (especially bool from std::vector<bool>!) by value; bind aggregates by const ref
    if (!is_scalar_type(elem_t)) {
        return "const " + cpp_type(elem_t) + "& " + var_name;
    }
    return "const " + cpp_type(elem_t) + " " + var_name;
}

bool CppCodeGenerator::has_self_tail_call(const std::string& fn_name, const Expr& expr) noexcept {
    if (const auto* let_e = dynamic_cast<const LetExpr*>(&expr)) {
        return let_e->body && has_self_tail_call(fn_name, *let_e->body);
    }
    if (const auto* if_e = dynamic_cast<const IfExpr*>(&expr)) {
        return (if_e->then_branch && has_self_tail_call(fn_name, *if_e->then_branch)) ||
               (if_e->else_branch && has_self_tail_call(fn_name, *if_e->else_branch));
    }
    if (const auto* m = dynamic_cast<const MatchExpr*>(&expr)) {
        for (const auto& arm : m->arms) {
            if (arm.body && has_self_tail_call(fn_name, *arm.body)) {
                return true;
            }
        }
        return false;
    }
    if (const auto* call = dynamic_cast<const CallExpr*>(&expr)) {
        return !call->is_struct_ctor && !call->is_variant_ctor && call->callee == fn_name;
    }
    return false;
}

void CppCodeGenerator::collect_tco_invariant_params(const CallableDecl& fn,
                                                    const Expr& expr,
                                                    std::unordered_set<std::string>& shadowed,
                                                    std::vector<bool>& is_invariant) {
    if (const auto* let_e = dynamic_cast<const LetExpr*>(&expr)) {
        if (let_e->body) {
            const bool inserted = shadowed.insert(let_e->name).second;
            collect_tco_invariant_params(fn, *let_e->body, shadowed, is_invariant);
            if (inserted) {
                shadowed.erase(let_e->name);
            }
        }
        return;
    }
    if (const auto* if_e = dynamic_cast<const IfExpr*>(&expr)) {
        if (if_e->then_branch) {
            collect_tco_invariant_params(fn, *if_e->then_branch, shadowed, is_invariant);
        }
        if (if_e->else_branch) {
            collect_tco_invariant_params(fn, *if_e->else_branch, shadowed, is_invariant);
        }
        return;
    }
    if (const auto* m = dynamic_cast<const MatchExpr*>(&expr)) {
        for (const auto& arm : m->arms) {
            if (!arm.body) continue;
            std::vector<std::string> added;
            for (const auto& b : arm.pattern.bindings) {
                if (b != "_" && shadowed.insert(b).second) {
                    added.push_back(b);
                }
            }
            collect_tco_invariant_params(fn, *arm.body, shadowed, is_invariant);
            for (const auto& b : added) {
                shadowed.erase(b);
            }
        }
        return;
    }
    if (const auto* call = dynamic_cast<const CallExpr*>(&expr)) {
        if (!call->is_struct_ctor && !call->is_variant_ctor && call->callee == fn.name) {
            for (std::size_t k = 0; k < fn.params.size() && k < call->args.size(); ++k) {
                if (!is_invariant[k]) continue;
                const auto* id = dynamic_cast<const IdentExpr*>(call->args[k].get());
                const bool unchanged = (id != nullptr && !id->is_nullary_variant &&
                                        id->name == fn.params[k].name && !shadowed.contains(id->name));
                if (!unchanged) {
                    is_invariant[k] = false;
                }
            }
        }
    }
}

bool CppCodeGenerator::contains_try(const Expr& expr) noexcept {
    if (dynamic_cast<const TryExpr*>(&expr) != nullptr) {
        return true;
    }
    if (const auto* lst = dynamic_cast<const ListLitExpr*>(&expr)) {
        for (const auto& el : lst->elements) {
            if (el && contains_try(*el)) return true;
        }
        return false;
    }
    if (const auto* mp = dynamic_cast<const MapLitExpr*>(&expr)) {
        for (const auto& entry : mp->entries) {
            if ((entry.key && contains_try(*entry.key)) ||
                (entry.value && contains_try(*entry.value))) {
                return true;
            }
        }
        return false;
    }
    if (const auto* tup = dynamic_cast<const TupleLitExpr*>(&expr)) {
        for (const auto& el : tup->elements) {
            if (el && contains_try(*el)) return true;
        }
        return false;
    }
    if (const auto* u = dynamic_cast<const UnaryExpr*>(&expr)) {
        return u->operand && contains_try(*u->operand);
    }
    if (const auto* b = dynamic_cast<const BinaryExpr*>(&expr)) {
        return (b->lhs && contains_try(*b->lhs)) || (b->rhs && contains_try(*b->rhs));
    }
    if (const auto* r = dynamic_cast<const RangeExpr*>(&expr)) {
        return (r->start && contains_try(*r->start)) || (r->end && contains_try(*r->end));
    }
    if (const auto* c = dynamic_cast<const CallExpr*>(&expr)) {
        for (const auto& a : c->args) {
            if (a && contains_try(*a)) return true;
        }
        return false;
    }
    if (const auto* ix = dynamic_cast<const IndexExpr*>(&expr)) {
        return (ix->target && contains_try(*ix->target)) || (ix->index && contains_try(*ix->index));
    }
    if (const auto* fld = dynamic_cast<const FieldExpr*>(&expr)) {
        return fld->target && contains_try(*fld->target);
    }
    if (const auto* tidx = dynamic_cast<const TupleIndexExpr*>(&expr)) {
        return tidx->target && contains_try(*tidx->target);
    }
    if (const auto* let_e = dynamic_cast<const LetExpr*>(&expr)) {
        return (let_e->value && contains_try(*let_e->value)) ||
               (let_e->body && contains_try(*let_e->body));
    }
    if (const auto* if_e = dynamic_cast<const IfExpr*>(&expr)) {
        return (if_e->cond && contains_try(*if_e->cond)) ||
               (if_e->then_branch && contains_try(*if_e->then_branch)) ||
               (if_e->else_branch && contains_try(*if_e->else_branch));
    }
    if (const auto* m = dynamic_cast<const MatchExpr*>(&expr)) {
        if (m->scrutinee && contains_try(*m->scrutinee)) return true;
        for (const auto& arm : m->arms) {
            if (arm.body && contains_try(*arm.body)) return true;
        }
        return false;
    }
    if (const auto* p = dynamic_cast<const PipeExpr*>(&expr)) {
        if (p->source && contains_try(*p->source)) return true;
        for (const auto& st : p->stages) {
            if (st.init_expr && contains_try(*st.init_expr)) return true;
            if (st.arg && contains_try(*st.arg)) return true;
        }
        return false;
    }
    return false;
}

bool CppCodeGenerator::expr_mentions_ident(const Expr& expr, std::string_view name) noexcept {
    if (const auto* id = dynamic_cast<const IdentExpr*>(&expr)) {
        return !id->is_nullary_variant && id->name == name;
    }
    if (const auto* lst = dynamic_cast<const ListLitExpr*>(&expr)) {
        for (const auto& el : lst->elements) {
            if (el && expr_mentions_ident(*el, name)) return true;
        }
        return false;
    }
    if (const auto* mp = dynamic_cast<const MapLitExpr*>(&expr)) {
        for (const auto& entry : mp->entries) {
            if ((entry.key && expr_mentions_ident(*entry.key, name)) ||
                (entry.value && expr_mentions_ident(*entry.value, name))) {
                return true;
            }
        }
        return false;
    }
    if (const auto* tup = dynamic_cast<const TupleLitExpr*>(&expr)) {
        for (const auto& el : tup->elements) {
            if (el && expr_mentions_ident(*el, name)) return true;
        }
        return false;
    }
    if (const auto* u = dynamic_cast<const UnaryExpr*>(&expr)) {
        return u->operand && expr_mentions_ident(*u->operand, name);
    }
    if (const auto* b = dynamic_cast<const BinaryExpr*>(&expr)) {
        return (b->lhs && expr_mentions_ident(*b->lhs, name)) ||
               (b->rhs && expr_mentions_ident(*b->rhs, name));
    }
    if (const auto* r = dynamic_cast<const RangeExpr*>(&expr)) {
        return (r->start && expr_mentions_ident(*r->start, name)) ||
               (r->end && expr_mentions_ident(*r->end, name));
    }
    if (const auto* c = dynamic_cast<const CallExpr*>(&expr)) {
        for (const auto& a : c->args) {
            if (a && expr_mentions_ident(*a, name)) return true;
        }
        return false;
    }
    if (const auto* ix = dynamic_cast<const IndexExpr*>(&expr)) {
        return (ix->target && expr_mentions_ident(*ix->target, name)) ||
               (ix->index && expr_mentions_ident(*ix->index, name));
    }
    if (const auto* fld = dynamic_cast<const FieldExpr*>(&expr)) {
        return fld->target && expr_mentions_ident(*fld->target, name);
    }
    if (const auto* tidx = dynamic_cast<const TupleIndexExpr*>(&expr)) {
        return tidx->target && expr_mentions_ident(*tidx->target, name);
    }
    if (const auto* let_e = dynamic_cast<const LetExpr*>(&expr)) {
        if (let_e->value && expr_mentions_ident(*let_e->value, name)) {
            return true;
        }
        if (let_e->name == name) {
            return false;
        }
        return let_e->body && expr_mentions_ident(*let_e->body, name);
    }
    if (const auto* if_e = dynamic_cast<const IfExpr*>(&expr)) {
        return (if_e->cond && expr_mentions_ident(*if_e->cond, name)) ||
               (if_e->then_branch && expr_mentions_ident(*if_e->then_branch, name)) ||
               (if_e->else_branch && expr_mentions_ident(*if_e->else_branch, name));
    }
    if (const auto* m = dynamic_cast<const MatchExpr*>(&expr)) {
        if (m->scrutinee && expr_mentions_ident(*m->scrutinee, name)) {
            return true;
        }
        for (const auto& arm : m->arms) {
            bool shadowed_in_arm = false;
            for (const auto& b : arm.pattern.bindings) {
                if (b == name) {
                    shadowed_in_arm = true;
                    break;
                }
            }
            if (!shadowed_in_arm && arm.body && expr_mentions_ident(*arm.body, name)) {
                return true;
            }
        }
        return false;
    }
    if (const auto* tr = dynamic_cast<const TryExpr*>(&expr)) {
        return tr->operand && expr_mentions_ident(*tr->operand, name);
    }
    if (const auto* p = dynamic_cast<const PipeExpr*>(&expr)) {
        if (p->source && expr_mentions_ident(*p->source, name)) {
            return true;
        }
        for (const auto& st : p->stages) {
            if (st.init_expr && expr_mentions_ident(*st.init_expr, name)) {
                return true;
            }
            if (st.kind == StageKind::Fold && name == "acc") {
                continue;
            }
            if (st.arg && expr_mentions_ident(*st.arg, name)) {
                return true;
            }
        }
        return false;
    }
    return false;
}

bool CppCodeGenerator::type_has_float(const Type& t) noexcept {
    if (t.kind == TypeKind::Float) {
        return true;
    }
    if (t.kind == TypeKind::Tuple && t.tuple_elems) {
        for (const auto& el : *t.tuple_elems) {
            if (type_has_float(el)) {
                return true;
            }
        }
    }
    return false;
}

bool CppCodeGenerator::type_has_tuple(const Type& t) noexcept {
    return t.kind == TypeKind::Tuple;
}

bool CppCodeGenerator::is_linear_acc_tail(const Expr& expr) noexcept {
    if (const auto* id = dynamic_cast<const IdentExpr*>(&expr)) {
        return !id->is_nullary_variant && id->name == "acc";
    }
    if (const auto* call = dynamic_cast<const CallExpr*>(&expr)) {
        if (call->is_struct_ctor || call->is_variant_ctor) {
            return false;
        }
        if ((call->callee == "put" && call->args.size() == 3) ||
            (call->callee == "del" && call->args.size() == 2)) {
            const auto* first = dynamic_cast<const IdentExpr*>(call->args[0].get());
            return first != nullptr && !first->is_nullary_variant && first->name == "acc";
        }
        return false;
    }
    if (const auto* if_e = dynamic_cast<const IfExpr*>(&expr)) {
        return if_e->cond != nullptr && if_e->then_branch != nullptr && if_e->else_branch != nullptr &&
               is_linear_acc_tail(*if_e->then_branch) && is_linear_acc_tail(*if_e->else_branch);
    }
    if (const auto* let_e = dynamic_cast<const LetExpr*>(&expr)) {
        return let_e->name != "acc" && let_e->value != nullptr && let_e->body != nullptr &&
               is_linear_acc_tail(*let_e->body);
    }
    if (const auto* m = dynamic_cast<const MatchExpr*>(&expr)) {
        if (!m->scrutinee || m->arms.empty()) {
            return false;
        }
        for (const auto& arm : m->arms) {
            for (const auto& b : arm.pattern.bindings) {
                if (b == "acc") {
                    return false;
                }
            }
            if (!arm.body || !is_linear_acc_tail(*arm.body)) {
                return false;
            }
        }
        return true;
    }
    return false;
}

std::string CppCodeGenerator::escape_cpp_string(const std::string& s) {
    std::string out = "\"";
    for (std::size_t i = 0; i < s.size(); ++i) {
        const auto ch = static_cast<unsigned char>(s[i]);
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
                    if (i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '9') {
                        out += "\"\"";
                    }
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
    const bool collides_with_global = global_names_.contains(cai_name) || extern_targets_.contains(cai_name);
    if (is_shadowing && cai_name == "acc") {
        return fresh_temp("cai_let_acc");
    }
    if (is_shadowing || collides_with_global) {
        return fresh_temp("cai_v");
    }
    return sanitize_ident(cai_name);
}

std::string CppCodeGenerator::call_target(const std::string& cai_name) const {
    const auto it = extern_targets_.find(cai_name);
    if (it != extern_targets_.end()) {
        return it->second.has_wrapper ? "cai_ext_" + cai_name : it->second.cpp_symbol;
    }
    return sanitize_ident(cai_name);
}

void CppCodeGenerator::scan_type_features(const Type& t, FeatureUsage& feat) const {
    if (t.kind == TypeKind::List) {
        feat.uses_vector = true;
        if (t.elem) {
            scan_type_features(*t.elem, feat);
        }
    } else if (t.kind == TypeKind::Map) {
        feat.uses_map = true;
        if (t.key_elem) {
            scan_type_features(*t.key_elem, feat);
        }
        if (t.elem) {
            scan_type_features(*t.elem, feat);
        }
    } else if (t.kind == TypeKind::Option) {
        feat.uses_optional = true;
        feat.uses_utility = true;
        if (t.elem) {
            scan_type_features(*t.elem, feat);
        }
    } else if (t.kind == TypeKind::Result) {
        feat.uses_variant = true;
        feat.uses_result = true;
        if (t.elem) {
            scan_type_features(*t.elem, feat);
        }
        if (t.err_elem) {
            scan_type_features(*t.err_elem, feat);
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
    const auto* src_call = dynamic_cast<const CallExpr*>(&expr);
    const bool is_fused_zip = is_pipe_source && src_call != nullptr &&
                              !src_call->is_struct_ctor && !src_call->is_variant_ctor &&
                              src_call->callee == "zip";
    if (!is_fused_range && !is_fused_zip) {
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
    } else if (const auto* mp = dynamic_cast<const MapLitExpr*>(&expr)) {
        feat.uses_map = true;
        if (mp->entries.size() >= 2 || contains_try(*mp)) {
            feat.uses_utility = true;
        }
        for (const auto& entry : mp->entries) {
            if (entry.key) scan_expr_features(*entry.key, false, fn_idx, current_fn_order, feat);
            if (entry.value) scan_expr_features(*entry.value, false, fn_idx, current_fn_order, feat);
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
        if (call->callee == "sub") {
            feat.uses_sub = true;
            feat.uses_cstddef = true;
            feat.uses_stdexcept = true;
        } else if (call->callee == "split") {
            feat.uses_split = true;
            feat.uses_cstddef = true;
            feat.uses_stdexcept = true;
        } else if (call->callee == "join") {
            feat.uses_join = true;
            feat.uses_cstddef = true;
        } else if (call->callee == "contains") {
            feat.uses_contains = true;
        } else if (call->callee == "parse_int") {
            feat.uses_parse_int = true;
            feat.uses_optional = true;
            feat.uses_string = true;
        } else if (call->callee == "parse_float") {
            feat.uses_parse_float = true;
            feat.uses_optional = true;
            feat.uses_cmath = true;
            feat.uses_string = true;
        } else if (call->callee == "get") {
            feat.uses_map_get = true;
            feat.uses_map = true;
            feat.uses_optional = true;
            feat.uses_utility = true;
        } else if (call->callee == "has") {
            feat.uses_map_has = true;
            feat.uses_map = true;
        } else if (call->callee == "put") {
            feat.uses_map_put = true;
            feat.uses_map = true;
            feat.uses_utility = true;
        } else if (call->callee == "del") {
            feat.uses_map_del = true;
            feat.uses_map = true;
            feat.uses_utility = true;
        } else if (call->callee == "keys") {
            feat.uses_map_keys = true;
            feat.uses_map = true;
            feat.uses_vector = true;
        } else if (call->callee == "zip") {
            feat.uses_tuple = true;
            feat.uses_cstddef = true;
            if (!is_pipe_source) {
                feat.uses_standalone_zip = true;
                feat.uses_vector = true;
            }
        } else if (call->callee == "shl") {
            feat.uses_shl = true;
            feat.uses_stdexcept = true;
        } else if (call->callee == "shr") {
            feat.uses_shr = true;
            feat.uses_stdexcept = true;
        } else if (call->callee == "to_str") {
            switch (call->args[0]->resolved_type.kind) {
                case TypeKind::Int:   feat.uses_int_to_str = true; break;
                case TypeKind::Float: feat.uses_float_to_str = true; break;
                case TypeKind::Bool:  feat.uses_bool_to_str = true; break;
                default: break; // str is already the desired type.
            }
        } else if (!call->is_struct_ctor && !call->is_variant_ctor &&
                   call->callee != "Some" && call->callee != "Ok" && call->callee != "Err") {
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
        if (contains_try(*let_e)) {
            feat.uses_optional = true;
            feat.uses_utility = true;
        }
        if (let_e->value) scan_expr_features(*let_e->value, false, fn_idx, current_fn_order, feat);
        if (let_e->body) scan_expr_features(*let_e->body, false, fn_idx, current_fn_order, feat);
    } else if (const auto* if_e = dynamic_cast<const IfExpr*>(&expr)) {
        if (contains_try(*if_e)) {
            feat.uses_optional = true;
            feat.uses_utility = true;
        }
        if (if_e->cond) scan_expr_features(*if_e->cond, false, fn_idx, current_fn_order, feat);
        if (if_e->then_branch) scan_expr_features(*if_e->then_branch, false, fn_idx, current_fn_order, feat);
        if (if_e->else_branch) scan_expr_features(*if_e->else_branch, false, fn_idx, current_fn_order, feat);
    } else if (const auto* m = dynamic_cast<const MatchExpr*>(&expr)) {
        if (contains_try(*m)) {
            feat.uses_optional = true;
            feat.uses_utility = true;
        }
        if (m->scrutinee) scan_expr_features(*m->scrutinee, false, fn_idx, current_fn_order, feat);
        for (const auto& arm : m->arms) {
            if (arm.body) scan_expr_features(*arm.body, false, fn_idx, current_fn_order, feat);
        }
    } else if (const auto* tr = dynamic_cast<const TryExpr*>(&expr)) {
        feat.uses_utility = true;
        if (tr->operand) scan_expr_features(*tr->operand, false, fn_idx, current_fn_order, feat);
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
                if (st.stage_out_type.kind == TypeKind::Map) {
                    feat.uses_utility = true;
                }
                if (st.init_expr) {
                    scan_expr_features(*st.init_expr, false, fn_idx, current_fn_order, feat);
                }
            }
            if (st.kind == StageKind::Find) {
                feat.uses_optional = true;
                feat.uses_utility = true;
            }
            if (st.kind == StageKind::SortBy) {
                feat.uses_algorithm = true;
                feat.uses_utility = true;
                feat.uses_vector = true;
                feat.uses_sort_less = true;
                if (st.arg) {
                    scan_type_features(st.arg->resolved_type, feat);
                    if (type_has_float(st.arg->resolved_type)) {
                        feat.uses_sort_less_float = true;
                        feat.uses_cmath = true;
                    }
                    if (type_has_tuple(st.arg->resolved_type)) {
                        feat.uses_sort_less_tuple = true;
                        feat.uses_tuple = true;
                        feat.uses_cstddef = true;
                    }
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
        if (!td.is_sum) {
            for (const auto& f : td.fields) {
                scan_type_features(f.type, feat);
            }
        } else {
            feat.uses_variant = true;
            for (const auto& v : td.variants) {
                for (const auto& pt : v.payload_types) {
                    scan_type_features(pt, feat);
                }
            }
        }
    }

    FnIndex fn_idx;
    // Wrappers precede all CAI bodies. Scan their contracts at order zero so
    // any reference to another wrapper or CAI function requests declarations.
    for (const auto& ext : program.externs) {
        if (ext.needs_wrapper()) {
            fn_idx.order[ext.name] = 1;
        }
    }
    for (std::size_t i = 0; i < program.functions.size(); ++i) {
        fn_idx.order[program.functions[i].name] = i + 1;
    }

    const auto scan_declaration = [&](const CallableDecl& fn, std::size_t order) {
        scan_type_features(fn.return_type, feat);
        for (const auto& p : fn.params) {
            scan_type_features(p.type, feat);
        }
        if (fn.req_expr) {
            feat.uses_stdexcept = true;
            scan_expr_features(*fn.req_expr, false, fn_idx, order, feat);
        }
        if (fn.ens_expr) {
            feat.uses_stdexcept = true;
            scan_expr_features(*fn.ens_expr, false, fn_idx, order, feat);
        }
    };
    for (const auto& ext : program.externs) {
        scan_declaration(ext, 0);
    }
    for (std::size_t i = 0; i < program.functions.size(); ++i) {
        const auto& fn = program.functions[i];
        scan_declaration(fn, i + 1);
        if (fn.body) {
            if (has_self_tail_call(fn.name, *fn.body)) {
                feat.uses_utility = true;
            }
            scan_expr_features(*fn.body, false, fn_idx, i + 1, feat);
        }
    }

    if (include_tests) {
        const std::size_t after_all = program.functions.size() + 1;
        for (const auto& t : program.tests) {
            if (t.expr) {
                scan_expr_features(*t.expr, false, fn_idx, after_all, feat);
            }
        }
    } else if (program.has_cli_main) {
        feat.uses_cstddef = true;
        feat.uses_vector = true;
        feat.uses_string = true;
    }
    return feat;
}

std::string CppCodeGenerator::generate(const Program& program, CodegenOptions opts) {
    temp_counter_ = 0;
    current_fn_ret_type_ = nullptr;
    placeholder_vars_.clear();
    global_names_.clear();
    extern_targets_.clear();
    sum_types_.clear();
    local_vars_.clear();
    for (const auto& td : program.types) {
        global_names_.insert(td.name);
        if (td.is_sum) {
            sum_types_.emplace(td.name, &td);
        }
    }
    for (const auto& fn : program.functions) {
        global_names_.insert(fn.name);
    }
    for (const auto& ext : program.externs) {
        extern_targets_.emplace(ext.name, ExternTarget{ext.cpp_symbol, ext.needs_wrapper()});
        // A local can also hide an aliased C++ function or its namespace.
        if (!ext.cpp_symbol.starts_with("::")) {
            global_names_.insert(ext.cpp_symbol.substr(0, ext.cpp_symbol.find("::")));
        }
    }

    const FeatureUsage feat = analyze_features(program, opts.emit_test_main);

    std::string out;
    out.reserve(2048);
    out += "// Generated by CAI v0.5.0 C++20 transpiler\n";
    std::unordered_set<std::string> included;
    const auto emit_include = [&](const std::string& header) {
        if (included.insert(header).second) {
            out += "#include " + header + "\n";
        }
    };
    const bool uses_to_str_charconv = feat.uses_int_to_str || feat.uses_float_to_str;
    const bool uses_charconv = uses_to_str_charconv || feat.uses_parse_int || feat.uses_parse_float;
    if (feat.uses_algorithm) emit_include("<algorithm>");
    if (uses_charconv) emit_include("<charconv>");
    if (feat.uses_cmath) emit_include("<cmath>");
    if (feat.uses_cstddef || feat.uses_list_at || feat.uses_str_at || feat.uses_standalone_range) {
        emit_include("<cstddef>");
    }
    emit_include("<cstdint>");
    if (opts.emit_test_main) {
        emit_include("<exception>");
        emit_include("<iostream>");
    }
    if (feat.uses_map) emit_include("<map>");
    if (feat.uses_optional) emit_include("<optional>");
    if (feat.uses_stdexcept || uses_to_str_charconv) emit_include("<stdexcept>");
    if (feat.uses_string) emit_include("<string>");
    if (uses_charconv) emit_include("<system_error>");
    if (feat.uses_tuple) emit_include("<tuple>");
    if (feat.uses_utility) emit_include("<utility>");
    if (feat.uses_variant) emit_include("<variant>");
    if (feat.uses_vector) emit_include("<vector>");
    for (const auto& ext : program.externs) {
        if (ext.header.starts_with('<')) emit_include(ext.header);
    }
    out += "\n";

    if (feat.uses_result) {
        emit_result_helpers(out);
    }

    if (!program.types.empty()) {
        auto emit_td = [&](const TypeDecl& td) {
            if (td.is_sum) {
                emit_sum_type_decl(out, td);
            } else {
                emit_struct_decl(out, td);
            }
            out += "\n";
        };
        if (!program.type_topo_order.empty()) {
            for (std::size_t idx : program.type_topo_order) {
                if (idx < program.types.size()) {
                    emit_td(program.types[idx]);
                }
            }
        } else {
            for (const auto& td : program.types) {
                emit_td(td);
            }
        }
    }

    // Local headers may take or return the complete CAI aggregates by value.
    const auto before_locals = included.size();
    for (const auto& ext : program.externs) {
        if (!ext.header.starts_with('<')) emit_include("\"" + ext.header + "\"");
    }
    if (included.size() != before_locals) out += "\n";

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

    emit_map_and_seq_helpers(out, feat);
    emit_string_helpers(out, feat);

    if (feat.needs_forward_decls) {
        for (const auto& fn : program.functions) {
            emit_function_signature(out, fn);
            out += ";\n";
        }
        for (const auto& ext : program.externs) {
            if (ext.needs_wrapper()) {
                emit_function_signature(out, ext);
                out += ";\n";
            }
        }
        out += "\n";
    }

    for (const auto& ext : program.externs) {
        if (ext.needs_wrapper()) {
            emit_function(out, ext, nullptr);
            out += "\n";
        }
    }

    for (std::size_t i = 0; i < program.functions.size(); ++i) {
        if (i > 0) {
            out += "\n";
        }
        const auto& fn = program.functions[i];
        emit_function(out, fn, fn.body.get());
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
            out += "    } catch (...) {\n";
            out += "        std::cerr << \"[FAIL] test #" + std::to_string(i + 1) +
                   " at line " + std::to_string(t.line) + " threw: unknown exception\\n\";\n";
            out += "        ++cai_failures;\n";
            out += "    }\n";
        }
        out += "    if (cai_failures > 0) {\n";
        out += "        return 1;\n";
        out += "    }\n";
        out += "    return 0;\n";
        out += "}\n";
    } else if (program.has_cli_main) {
        if (!program.functions.empty()) {
            out += "\n";
        }
        out += "int main(int argc, char* argv[]) {\n";
        out += "    std::vector<std::string> cai_args;\n";
        out += "    if (argc > 1) {\n";
        out += "        cai_args.reserve(static_cast<std::size_t>(argc - 1));\n";
        out += "        for (int i = 1; i < argc; ++i) {\n";
        out += "            cai_args.emplace_back(argv[i]);\n";
        out += "        }\n";
        out += "    }\n";
        out += "    return static_cast<int>(cai_id_main(cai_args));\n";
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

void CppCodeGenerator::emit_sum_type_decl(std::string& out, const TypeDecl& td) const {
    const std::string s_name = sanitize_ident(td.name);
    out += "struct " + s_name + " {\n";
    for (const auto& v : td.variants) {
        const std::string vtag = "cai_v_" + v.name;
        out += "    struct " + vtag + " {\n";
        for (std::size_t i = 0; i < v.payload_types.size(); ++i) {
            out += "        " + cpp_type(v.payload_types[i]) + " f" + std::to_string(i) + ";\n";
        }
        out += "        bool operator==(const " + vtag + "&) const = default;\n";
        out += "    };\n";
    }
    out += "    std::variant<";
    for (std::size_t i = 0; i < td.variants.size(); ++i) {
        if (i > 0) out += ", ";
        out += "cai_v_" + td.variants[i].name;
    }
    out += "> data;\n";
    out += "    bool operator==(const " + s_name + "&) const = default;\n";
    out += "};\n";
}

void CppCodeGenerator::emit_result_helpers(std::string& out) {
    out += "template <typename T>\n"
           "struct cai_ok {\n"
           "    T value;\n"
           "    bool operator==(const cai_ok&) const = default;\n"
           "};\n\n"
           "template <typename E>\n"
           "struct cai_err {\n"
           "    E value;\n"
           "    bool operator==(const cai_err&) const = default;\n"
           "};\n\n"
           "template <typename T, typename E>\n"
           "using cai_result = std::variant<cai_ok<T>, cai_err<E>>;\n\n";
}

void CppCodeGenerator::emit_map_and_seq_helpers(std::string& out, const FeatureUsage& feat) {
    if (feat.uses_map_get) {
        out += "template <typename K, typename V>\n"
               "inline std::optional<V> cai_get(const std::map<K, V>& m, const K& k) {\n"
               "    const auto it = m.find(k);\n"
               "    if (it == m.end()) return std::nullopt;\n"
               "    return std::optional<V>(std::in_place, it->second);\n"
               "}\n\n";
    }
    if (feat.uses_map_has) {
        out += "template <typename K, typename V>\n"
               "inline bool cai_has(const std::map<K, V>& m, const K& k) {\n"
               "    return m.contains(k);\n"
               "}\n\n";
    }
    if (feat.uses_map_put) {
        out += "template <typename K, typename V>\n"
               "inline std::map<K, V> cai_put(const std::map<K, V>& m, K k, V v) {\n"
               "    std::map<K, V> out = m;\n"
               "    out.insert_or_assign(std::move(k), std::move(v));\n"
               "    return out;\n"
               "}\n\n"
               "template <typename K, typename V>\n"
               "inline std::map<K, V> cai_put(std::map<K, V>&& m, K k, V v) {\n"
               "    std::map<K, V> out(std::move(m));\n"
               "    out.insert_or_assign(std::move(k), std::move(v));\n"
               "    return out;\n"
               "}\n\n";
    }
    if (feat.uses_map_del) {
        out += "template <typename K, typename V>\n"
               "inline std::map<K, V> cai_del(const std::map<K, V>& m, const K& k) {\n"
               "    std::map<K, V> out = m;\n"
               "    out.erase(k);\n"
               "    return out;\n"
               "}\n\n"
               "template <typename K, typename V>\n"
               "inline std::map<K, V> cai_del(std::map<K, V>&& m, const K& k) {\n"
               "    std::map<K, V> out(std::move(m));\n"
               "    out.erase(k);\n"
               "    return out;\n"
               "}\n\n";
    }
    if (feat.uses_map_keys) {
        out += "template <typename K, typename V>\n"
               "inline std::vector<K> cai_keys(const std::map<K, V>& m) {\n"
               "    std::vector<K> res;\n"
               "    res.reserve(m.size());\n"
               "    for (const auto& kv : m) {\n"
               "        res.push_back(kv.first);\n"
               "    }\n"
               "    return res;\n"
               "}\n\n";
    }
    if (feat.uses_standalone_zip) {
        out += "template <typename A, typename B>\n"
               "inline std::vector<std::tuple<A, B>> cai_zip(const std::vector<A>& xs, const std::vector<B>& ys) {\n"
               "    const std::size_t n = xs.size() < ys.size() ? xs.size() : ys.size();\n"
               "    std::vector<std::tuple<A, B>> res;\n"
               "    res.reserve(n);\n"
               "    for (std::size_t i = 0; i < n; ++i) {\n"
               "        res.push_back(std::tuple<A, B>{xs[i], ys[i]});\n"
               "    }\n"
               "    return res;\n"
               "}\n\n";
    }
    if (feat.uses_shl) {
        out += "inline std::int64_t cai_shl(std::int64_t a, std::int64_t n) {\n"
               "    if (n < 0 || n >= 64) {\n"
               "        throw std::invalid_argument(\"CAI shl shift count out of range [0, 64)\");\n"
               "    }\n"
               "    return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) << static_cast<unsigned int>(n));\n"
               "}\n\n";
    }
    if (feat.uses_shr) {
        out += "inline std::int64_t cai_shr(std::int64_t a, std::int64_t n) {\n"
               "    if (n < 0 || n >= 64) {\n"
               "        throw std::invalid_argument(\"CAI shr shift count out of range [0, 64)\");\n"
               "    }\n"
               "    return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) >> static_cast<unsigned int>(n));\n"
               "}\n\n";
    }
    if (feat.uses_sort_less) {
        out += "struct cai_sort_less {\n"
               "    template <typename K>\n"
               "    bool operator()(const K& a, const K& b) const {\n"
               "        return a < b;\n"
               "    }\n";
        if (feat.uses_sort_less_float) {
            out += "    bool operator()(double a, double b) const {\n"
                   "        const bool a_nan = std::isnan(a);\n"
                   "        const bool b_nan = std::isnan(b);\n"
                   "        if (a_nan || b_nan) return !a_nan && b_nan;\n"
                   "        return a < b;\n"
                   "    }\n";
        }
        if (feat.uses_sort_less_tuple) {
            out += "    template <typename... Ts>\n"
                   "    bool operator()(const std::tuple<Ts...>& a, const std::tuple<Ts...>& b) const {\n"
                   "        return cmp_tuple<0>(a, b);\n"
                   "    }\n"
                   "    template <std::size_t I, typename... Ts>\n"
                   "    bool cmp_tuple(const std::tuple<Ts...>& a, const std::tuple<Ts...>& b) const {\n"
                   "        if constexpr (I < sizeof...(Ts)) {\n"
                   "            if ((*this)(std::get<I>(a), std::get<I>(b))) return true;\n"
                   "            if ((*this)(std::get<I>(b), std::get<I>(a))) return false;\n"
                   "            return cmp_tuple<I + 1>(a, b);\n"
                   "        } else {\n"
                   "            (void)a;\n"
                   "            (void)b;\n"
                   "            return false;\n"
                   "        }\n"
                   "    }\n";
        }
        out += "};\n\n";
    }
}

void CppCodeGenerator::emit_string_helpers(std::string& out, const FeatureUsage& feat) {
    if (feat.uses_sub) {
        out += "inline std::string cai_sub(const std::string& s, std::int64_t start, std::int64_t end) {\n"
               "    if (start < 0 || end < start || static_cast<std::size_t>(end) > s.size()) {\n"
               "        throw std::out_of_range(\"substring out of bounds\");\n"
               "    }\n"
               "    return s.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start));\n"
               "}\n\n";
    }
    if (feat.uses_split) {
        out += "inline std::vector<std::string> cai_split(const std::string& s, const std::string& sep) {\n"
               "    if (sep.empty()) {\n"
               "        throw std::invalid_argument(\"split separator must not be empty\");\n"
               "    }\n"
               "    std::vector<std::string> parts;\n"
               "    std::size_t start = 0;\n"
               "    for (;;) {\n"
               "        const auto pos = s.find(sep, start);\n"
               "        if (pos == std::string::npos) {\n"
               "            parts.emplace_back(s, start);\n"
               "            return parts;\n"
               "        }\n"
               "        parts.emplace_back(s, start, pos - start);\n"
               "        start = pos + sep.size();\n"
               "    }\n"
               "}\n\n";
    }
    if (feat.uses_join) {
        out += "inline std::string cai_join(const std::vector<std::string>& xs, const std::string& sep) {\n"
               "    if (xs.empty()) return {};\n"
               "    std::size_t total = (xs.size() - 1) * sep.size();\n"
               "    for (const auto& x : xs) total += x.size();\n"
               "    std::string result;\n"
               "    result.reserve(total);\n"
               "    for (std::size_t i = 0; i < xs.size(); ++i) {\n"
               "        if (i != 0) result += sep;\n"
               "        result += xs[i];\n"
               "    }\n"
               "    return result;\n"
               "}\n\n";
    }
    if (feat.uses_contains) {
        out += "inline bool cai_contains(const std::string& s, const std::string& needle) {\n"
               "    return s.find(needle) != std::string::npos;\n"
               "}\n\n";
    }
    if (feat.uses_bool_to_str) {
        out += "inline std::string cai_bool_to_str(bool v) {\n"
               "    return v ? \"true\" : \"false\";\n"
               "}\n\n";
    }

    const auto emit_numeric_conversion = [&](bool is_float) {
        if (is_float) {
            out += "inline std::string cai_float_to_str(double v) {\n"
                   "    if (v == 0.0) v = 0.0;\n";
        } else {
            out += "inline std::string cai_int_to_str(std::int64_t v) {\n";
        }
        out += "    char buf[64];\n"
               "    const auto result = std::to_chars(buf, buf + sizeof(buf), v);\n"
               "    if (result.ec != std::errc{}) throw std::runtime_error(\"to_str conversion failed\");\n"
               "    return std::string(buf, result.ptr);\n"
               "}\n\n";
    };
    if (feat.uses_int_to_str) emit_numeric_conversion(false);
    if (feat.uses_float_to_str) emit_numeric_conversion(true);

    if (feat.uses_parse_int) {
        out += "inline std::optional<std::int64_t> cai_parse_int(const std::string& s) {\n"
               "    if (s.empty()) return std::nullopt;\n"
               "    std::int64_t val = 0;\n"
               "    const char* const first = s.data();\n"
               "    const char* const last = first + s.size();\n"
               "    const auto res = std::from_chars(first, last, val, 10);\n"
               "    if (res.ec != std::errc{} || res.ptr != last) return std::nullopt;\n"
               "    return val;\n"
               "}\n\n";
    }
    if (feat.uses_parse_float) {
        out += "inline std::optional<double> cai_parse_float(const std::string& s) {\n"
               "    if (s.empty()) return std::nullopt;\n"
               "    double val = 0.0;\n"
               "    const char* const first = s.data();\n"
               "    const char* const last = first + s.size();\n"
               "    const auto res = std::from_chars(first, last, val, std::chars_format::general);\n"
               "    if (res.ec != std::errc{} || res.ptr != last || !std::isfinite(val)) return std::nullopt;\n"
               "    if (val == 0.0) val = 0.0;\n"
               "    return val;\n"
               "}\n\n";
    }
}

void CppCodeGenerator::emit_function_signature(std::string& out,
                                               const CallableDecl& fn,
                                               const std::vector<std::string>* param_cpp_names) const {
    if (extern_targets_.contains(fn.name)) out += "inline ";
    out += cpp_type(fn.return_type) + " " + call_target(fn.name) + "(";
    for (std::size_t i = 0; i < fn.params.size(); ++i) {
        if (i > 0) {
            out += ", ";
        }
        out += cpp_param_type(fn.params[i].type);
        if (param_cpp_names) {
            out += " " + (*param_cpp_names)[i];
        }
    }
    out += ")";
}

void CppCodeGenerator::emit_function(std::string& out, const CallableDecl& fn, const Expr* body) {
    std::vector<std::string> param_cpp_names;
    param_cpp_names.reserve(fn.params.size());
    for (const auto& p : fn.params) {
        const std::string cpp_name = bind_local_name(p.name);
        param_cpp_names.push_back(cpp_name);
        push_local(p.name, cpp_name);
    }

    const Type* prev_ret_type = current_fn_ret_type_;
    current_fn_ret_type_ = &fn.return_type;

    const bool is_tco = (body != nullptr && has_self_tail_call(fn.name, *body));
    const bool body_has_try = (body != nullptr && contains_try(*body));

    emit_function_signature(out, fn, &param_cpp_names);
    out += " {\n";

    if (body) {
        for (std::size_t i = 0; i < fn.params.size(); ++i) {
            const std::string& pname = fn.params[i].name;
            const bool used = (fn.req_expr && expr_mentions_ident(*fn.req_expr, pname)) ||
                              (fn.ens_expr && expr_mentions_ident(*fn.ens_expr, pname)) ||
                              expr_mentions_ident(*body, pname);
            if (!used) {
                out += "    (void)" + param_cpp_names[i] + ";\n";
            }
        }
    }

    // For TCO functions, 'req' runs inside the top of while(true) so every recursive iteration is checked.
    if (fn.req_expr && !is_tco) {
        out += "    if (!(" + emit_expr(*fn.req_expr) + ")) {\n";
        out += "        throw std::invalid_argument(\"CAI req contract failed in " + fn.name + "\");\n";
        out += "    }\n";
    }

    if (body && !fn.ens_expr) {
        if (is_tco) {
            emit_tco_body(out, fn, *body, param_cpp_names, 1);
        } else {
            emit_stmt_expr(out, *body, 1);
        }
    } else if (body && fn.ens_expr && (is_tco || body_has_try)) {
        out += "    const " + cpp_type(fn.return_type) + " cai_res = [&]() -> " +
               cpp_type(fn.return_type) + " {\n";
        if (is_tco) {
            emit_tco_body(out, fn, *body, param_cpp_names, 2);
        } else {
            emit_stmt_expr(out, *body, 2);
        }
        out += "    }();\n";
        placeholder_vars_.push_back("cai_res");
        const std::string ens_code = emit_expr(*fn.ens_expr);
        placeholder_vars_.pop_back();
        out += "    if (!(" + ens_code + ")) {\n";
        out += "        throw std::logic_error(\"postcondition failed: " + fn.name + "\");\n";
        out += "    }\n";
        out += "    return cai_res;\n";
    } else {
        std::string value;
        if (body) {
            value = "(" + emit_expr(*body) + ")";
        } else {
            // An extern wrapper calls the native symbol once, using the bound names.
            value = extern_targets_.at(fn.name).cpp_symbol + "(";
            for (std::size_t i = 0; i < param_cpp_names.size(); ++i) {
                if (i > 0) value += ", ";
                value += param_cpp_names[i];
            }
            value += ")";
        }
        if (fn.ens_expr) {
            const std::string result_type = body ? "auto" : cpp_type(fn.return_type);
            out += "    const " + result_type + " cai_res = " + value + ";\n";
            placeholder_vars_.push_back("cai_res");
            const std::string ens_code = emit_expr(*fn.ens_expr);
            placeholder_vars_.pop_back();
            out += "    if (!(" + ens_code + ")) {\n";
            out += "        throw std::logic_error(\"postcondition failed: " + fn.name + "\");\n";
            out += "    }\n";
            value = "cai_res";
        }
        out += "    return " + value + ";\n";
    }
    out += "}\n";

    current_fn_ret_type_ = prev_ret_type;

    for (auto it = fn.params.rbegin(); it != fn.params.rend(); ++it) {
        pop_local(it->name);
    }
}

void CppCodeGenerator::emit_tco_body(std::string& out,
                                     const CallableDecl& fn,
                                     const Expr& body,
                                     const std::vector<std::string>& entry_param_names,
                                     int indent) {
    std::vector<bool> is_invariant(fn.params.size(), true);
    std::unordered_set<std::string> shadowed;
    collect_tco_invariant_params(fn, body, shadowed, is_invariant);

    std::vector<std::string> loop_vars(fn.params.size());
    std::vector<std::size_t> pushed_indices;
    for (std::size_t k = 0; k < fn.params.size(); ++k) {
        if (is_invariant[k]) {
            loop_vars[k] = entry_param_names[k];
        } else {
            loop_vars[k] = fresh_temp("cai_p");
            out += indent_str(indent) + cpp_type(fn.params[k].type) + " " + loop_vars[k] +
                   " = " + entry_param_names[k] + ";\n";
            push_local(fn.params[k].name, loop_vars[k]);
            pushed_indices.push_back(k);
        }
    }

    out += indent_str(indent) + "while (true) {\n";
    if (fn.req_expr) {
        out += indent_str(indent + 1) + "if (!(" + emit_expr(*fn.req_expr) + ")) {\n";
        out += indent_str(indent + 2) + "throw std::invalid_argument(\"CAI req contract failed in " +
               fn.name + "\");\n";
        out += indent_str(indent + 1) + "}\n";
    }
    const TcoContext tco{&fn, &loop_vars, &is_invariant};
    emit_tco_stmt(out, body, tco, indent + 1);
    out += indent_str(indent) + "}\n";

    for (auto it = pushed_indices.rbegin(); it != pushed_indices.rend(); ++it) {
        pop_local(fn.params[*it].name);
    }
}

void CppCodeGenerator::emit_tco_stmt(std::string& out, const Expr& expr, const TcoContext& tco, int indent) {
    if (const auto* let_e = dynamic_cast<const LetExpr*>(&expr)) {
        out += indent_str(indent) + "{\n";
        const std::string val_code = contains_try(*let_e->value)
                                         ? emit_value_with_try(out, *let_e->value, indent + 1)
                                         : emit_expr(*let_e->value);
        const std::string local_cpp_name = bind_local_name(let_e->name);
        out += indent_str(indent + 1) + "[[maybe_unused]] const " + cpp_type(let_e->value->resolved_type) +
               " " + local_cpp_name + " = " + val_code + ";\n";
        push_local(let_e->name, local_cpp_name);
        emit_tco_stmt(out, *let_e->body, tco, indent + 1);
        pop_local(let_e->name);
        out += indent_str(indent) + "}\n";
        return;
    }

    if (const auto* if_e = dynamic_cast<const IfExpr*>(&expr)) {
        const std::string cond_code = contains_try(*if_e->cond)
                                          ? emit_value_with_try(out, *if_e->cond, indent)
                                          : emit_expr(*if_e->cond);
        out += indent_str(indent) + "if (" + cond_code + ") {\n";
        emit_tco_stmt(out, *if_e->then_branch, tco, indent + 1);
        out += indent_str(indent) + "} else {\n";
        emit_tco_stmt(out, *if_e->else_branch, tco, indent + 1);
        out += indent_str(indent) + "}\n";
        return;
    }

    if (const auto* m = dynamic_cast<const MatchExpr*>(&expr)) {
        emit_match_stmt(out, *m, indent, &tco, nullptr);
        return;
    }

    if (const auto* call = dynamic_cast<const CallExpr*>(&expr)) {
        if (!call->is_struct_ctor && !call->is_variant_ctor && call->callee == tco.fn->name) {
            std::vector<std::pair<std::size_t, std::string>> updates;
            updates.reserve(call->args.size());
            for (std::size_t k = 0; k < tco.fn->params.size() && k < call->args.size(); ++k) {
                if ((*tco.is_invariant)[k]) {
                    continue;
                }
                if (const auto* id = dynamic_cast<const IdentExpr*>(call->args[k].get())) {
                    if (!id->is_nullary_variant && id->name != "None" &&
                        resolve_local(id->name) == (*tco.loop_vars)[k]) {
                        continue;
                    }
                }
                const std::string arg_val = contains_try(*call->args[k])
                                                ? emit_value_with_try(out, *call->args[k], indent)
                                                : emit_expr(*call->args[k]);
                const std::string next_var = fresh_temp("cai_next");
                out += indent_str(indent) + cpp_type(tco.fn->params[k].type) + " " + next_var +
                       " = " + arg_val + ";\n";
                updates.emplace_back(k, next_var);
            }
            for (const auto& [k, next_var] : updates) {
                if (is_scalar_type(tco.fn->params[k].type)) {
                    out += indent_str(indent) + (*tco.loop_vars)[k] + " = " + next_var + ";\n";
                } else {
                    out += indent_str(indent) + (*tco.loop_vars)[k] + " = std::move(" + next_var + ");\n";
                }
            }
            out += indent_str(indent) + "continue;\n";
            return;
        }
    }

    emit_stmt_expr(out, expr, indent);
}

void CppCodeGenerator::emit_stmt_expr(std::string& out, const Expr& expr, int indent) {
    if (const auto* let_e = dynamic_cast<const LetExpr*>(&expr)) {
        // Open a block for 'let' and evaluate value BEFORE binding the new local so
        // self-referential shadowing (e.g. 'let x = x + 1; x') reads the enclosing binding.
        out += indent_str(indent) + "{\n";
        const bool val_has_try = contains_try(*let_e->value);
        const std::string val_code =
            val_has_try ? emit_value_with_try(out, *let_e->value, indent + 1) : emit_expr(*let_e->value);
        const std::string local_cpp_name = bind_local_name(let_e->name);
        const bool maybe_unused = val_has_try || !expr_mentions_ident(*let_e->body, let_e->name);
        out += indent_str(indent + 1) + (maybe_unused ? "[[maybe_unused]] const " : "const ") +
               cpp_type(let_e->value->resolved_type) + " " + local_cpp_name + " = " + val_code + ";\n";
        push_local(let_e->name, local_cpp_name);
        emit_stmt_expr(out, *let_e->body, indent + 1);
        pop_local(let_e->name);
        out += indent_str(indent) + "}\n";
        return;
    }

    if (const auto* if_e = dynamic_cast<const IfExpr*>(&expr)) {
        const std::string cond_code = contains_try(*if_e->cond)
                                          ? emit_value_with_try(out, *if_e->cond, indent)
                                          : emit_expr(*if_e->cond);
        out += indent_str(indent) + "if (" + cond_code + ") {\n";
        emit_stmt_expr(out, *if_e->then_branch, indent + 1);
        out += indent_str(indent) + "} else {\n";
        emit_stmt_expr(out, *if_e->else_branch, indent + 1);
        out += indent_str(indent) + "}\n";
        return;
    }

    if (const auto* m = dynamic_cast<const MatchExpr*>(&expr)) {
        emit_match_stmt(out, *m, indent, nullptr, nullptr);
        return;
    }

    if (const auto* pipe = dynamic_cast<const PipeExpr*>(&expr)) {
        emit_fused_pipe(out, *pipe, indent, nullptr);
        return;
    }

    const std::string val = contains_try(expr) ? emit_value_with_try(out, expr, indent) : emit_expr(expr);
    out += indent_str(indent) + "return " + val + ";\n";
}

void CppCodeGenerator::emit_match_stmt(std::string& out,
                                       const MatchExpr& match_e,
                                       int indent,
                                       const TcoContext* tco,
                                       const std::string* result_opt_var,
                                       const InplaceMapTarget* inplace_map) {
    out += indent_str(indent) + "{\n";
    const int inner_indent = indent + 1;

    const Type& scrut_t = match_e.scrutinee->resolved_type;
    const auto* scrut_id = dynamic_cast<const IdentExpr*>(match_e.scrutinee.get());
    const bool is_bare_local =
        (scrut_id != nullptr && !scrut_id->is_nullary_variant && scrut_id->name != "None");

    std::string scrut_var;
    if (is_bare_local) {
        scrut_var = resolve_local(scrut_id->name);
    } else {
        const std::string scrut_val = contains_try(*match_e.scrutinee)
                                          ? emit_value_with_try(out, *match_e.scrutinee, inner_indent)
                                          : emit_expr(*match_e.scrutinee);
        scrut_var = fresh_temp("cai_scrut");
        out += indent_str(inner_indent) + "[[maybe_unused]] const " + cpp_type(scrut_t) + " " +
               scrut_var + " = " + scrut_val + ";\n";
    }

    const TypeDecl* sum_td = nullptr;
    if (scrut_t.kind == TypeKind::Struct) {
        if (auto it = sum_types_.find(scrut_t.name); it != sum_types_.end()) {
            sum_td = it->second;
        }
    }

    auto arm_cond = [&](const MatchArm& arm) -> std::string {
        if (scrut_t.kind == TypeKind::Option) {
            return (arm.resolved_variant_index == 0) ? (scrut_var + ".has_value()")
                                                     : ("!" + scrut_var + ".has_value()");
        }
        if (scrut_t.kind == TypeKind::Result) {
            return scrut_var + ".index() == " + std::to_string(arm.resolved_variant_index);
        }
        return scrut_var + ".data.index() == " + std::to_string(arm.resolved_variant_index);
    };

    auto emit_arm_body = [&](const MatchArm& arm, int arm_indent) {
        std::vector<std::string> bound_names;
        if (!arm.pattern.is_wildcard) {
            if (scrut_t.kind == TypeKind::Option && arm.resolved_variant_index == 0 &&
                arm.pattern.bindings.size() == 1 && arm.pattern.bindings[0] != "_") {
                const std::string& b = arm.pattern.bindings[0];
                const std::string cpp_b = bind_local_name(b);
                out += indent_str(arm_indent) + "[[maybe_unused]] " +
                       cpp_loop_elem_decl(*scrut_t.elem, cpp_b) + " = *" + scrut_var + ";\n";
                push_local(b, cpp_b);
                bound_names.push_back(b);
            } else if (scrut_t.kind == TypeKind::Result && arm.pattern.bindings.size() == 1 &&
                       arm.pattern.bindings[0] != "_") {
                const std::string& b = arm.pattern.bindings[0];
                const std::string cpp_b = bind_local_name(b);
                const Type& elem_t = (arm.resolved_variant_index == 0) ? *scrut_t.elem : *scrut_t.err_elem;
                out += indent_str(arm_indent) + "[[maybe_unused]] " +
                       cpp_loop_elem_decl(elem_t, cpp_b) + " = std::get<" +
                       std::to_string(arm.resolved_variant_index) + ">(" + scrut_var + ").value;\n";
                push_local(b, cpp_b);
                bound_names.push_back(b);
            } else if (sum_td != nullptr && arm.resolved_variant_index < sum_td->variants.size()) {
                const auto& vdecl = sum_td->variants[arm.resolved_variant_index];
                for (std::size_t bi = 0;
                     bi < arm.pattern.bindings.size() && bi < vdecl.payload_types.size(); ++bi) {
                    const std::string& b = arm.pattern.bindings[bi];
                    if (b == "_") continue;
                    const std::string cpp_b = bind_local_name(b);
                    out += indent_str(arm_indent) + "[[maybe_unused]] " +
                           cpp_loop_elem_decl(vdecl.payload_types[bi], cpp_b) + " = std::get<" +
                           std::to_string(arm.resolved_variant_index) + ">(" + scrut_var +
                           ".data).f" + std::to_string(bi) + ";\n";
                    push_local(b, cpp_b);
                    bound_names.push_back(b);
                }
            }
        }

        if (result_opt_var != nullptr) {
            const std::string val = emit_value_with_try(out, *arm.body, arm_indent);
            out += indent_str(arm_indent) + *result_opt_var + ".emplace(" + val + ");\n";
        } else if (inplace_map != nullptr) {
            emit_inplace_fold_map_step(out, *arm.body, *inplace_map, arm_indent);
        } else if (tco != nullptr) {
            emit_tco_stmt(out, *arm.body, *tco, arm_indent);
        } else {
            emit_stmt_expr(out, *arm.body, arm_indent);
        }

        for (auto it = bound_names.rbegin(); it != bound_names.rend(); ++it) {
            pop_local(*it);
        }
    };

    if (match_e.arms.size() == 1) {
        if (is_bare_local && match_e.arms[0].pattern.is_wildcard) {
            out += indent_str(inner_indent) + "(void)" + scrut_var + ";\n";
        }
        out += indent_str(inner_indent) + "{\n";
        emit_arm_body(match_e.arms[0], inner_indent + 1);
        out += indent_str(inner_indent) + "}\n";
    } else {
        for (std::size_t i = 0; i < match_e.arms.size(); ++i) {
            const bool is_last = (i + 1 == match_e.arms.size());
            if (i == 0) {
                out += indent_str(inner_indent) + "if (" + arm_cond(match_e.arms[i]) + ") {\n";
            } else if (is_last) {
                out += indent_str(inner_indent) + "} else {\n";
            } else {
                out += indent_str(inner_indent) + "} else if (" + arm_cond(match_e.arms[i]) + ") {\n";
            }
            emit_arm_body(match_e.arms[i], inner_indent + 1);
        }
        out += indent_str(inner_indent) + "}\n";
    }

    out += indent_str(indent) + "}\n";
}

void CppCodeGenerator::emit_inplace_fold_map_step(std::string& out,
                                                  const Expr& expr,
                                                  const InplaceMapTarget& target,
                                                  int indent) {
    if (dynamic_cast<const IdentExpr*>(&expr) != nullptr) {
        return;
    }
    if (const auto* call = dynamic_cast<const CallExpr*>(&expr)) {
        if (call->callee == "put" && call->args.size() == 3) {
            const std::string k_code = contains_try(*call->args[1])
                                           ? emit_value_with_try(out, *call->args[1], indent)
                                           : emit_expr(*call->args[1]);
            const std::string k_tmp = fresh_temp("cai_mk");
            out += indent_str(indent) + cpp_type(target.key_type) + " " + k_tmp + " = " + k_code + ";\n";
            const std::string v_code = contains_try(*call->args[2])
                                           ? emit_value_with_try(out, *call->args[2], indent)
                                           : emit_expr(*call->args[2]);
            const std::string v_tmp = fresh_temp("cai_mv");
            out += indent_str(indent) + cpp_type(target.val_type) + " " + v_tmp + " = " + v_code + ";\n";
            out += indent_str(indent) + target.acc_var + ".insert_or_assign(std::move(" + k_tmp +
                   "), std::move(" + v_tmp + "));\n";
            return;
        }
        if (call->callee == "del" && call->args.size() == 2) {
            const std::string k_code = contains_try(*call->args[1])
                                           ? emit_value_with_try(out, *call->args[1], indent)
                                           : emit_expr(*call->args[1]);
            const std::string k_tmp = fresh_temp("cai_mk");
            out += indent_str(indent) + "const " + cpp_type(target.key_type) + " " + k_tmp +
                   " = " + k_code + ";\n";
            out += indent_str(indent) + target.acc_var + ".erase(" + k_tmp + ");\n";
            return;
        }
    }
    if (const auto* if_e = dynamic_cast<const IfExpr*>(&expr)) {
        const std::string cond_code = contains_try(*if_e->cond)
                                          ? emit_value_with_try(out, *if_e->cond, indent)
                                          : emit_expr(*if_e->cond);
        out += indent_str(indent) + "if (" + cond_code + ") {\n";
        emit_inplace_fold_map_step(out, *if_e->then_branch, target, indent + 1);
        out += indent_str(indent) + "} else {\n";
        emit_inplace_fold_map_step(out, *if_e->else_branch, target, indent + 1);
        out += indent_str(indent) + "}\n";
        return;
    }
    if (const auto* let_e = dynamic_cast<const LetExpr*>(&expr)) {
        out += indent_str(indent) + "{\n";
        const std::string val_code = contains_try(*let_e->value)
                                         ? emit_value_with_try(out, *let_e->value, indent + 1)
                                         : emit_expr(*let_e->value);
        const std::string local_cpp_name = bind_local_name(let_e->name);
        out += indent_str(indent + 1) + "[[maybe_unused]] const " +
               cpp_type(let_e->value->resolved_type) + " " + local_cpp_name + " = " + val_code + ";\n";
        push_local(let_e->name, local_cpp_name);
        emit_inplace_fold_map_step(out, *let_e->body, target, indent + 1);
        pop_local(let_e->name);
        out += indent_str(indent) + "}\n";
        return;
    }
    if (const auto* m = dynamic_cast<const MatchExpr*>(&expr)) {
        emit_match_stmt(out, *m, indent, nullptr, nullptr, &target);
    }
}

void CppCodeGenerator::emit_fused_pipe(std::string& out,
                                       const PipeExpr& pipe,
                                       int indent,
                                       const std::string* value_result_var) {
    std::vector<std::size_t> sort_indices;
    for (std::size_t i = 0; i < pipe.stages.size(); ++i) {
        if (pipe.stages[i].kind == StageKind::SortBy) {
            sort_indices.push_back(i);
        }
    }

    auto make_source_loop = [&](const std::string& elem_var,
                                bool count_only,
                                std::string& loop_header,
                                std::string& elem_setup) {
        elem_setup.clear();
        if (const auto* rng = dynamic_cast<const RangeExpr*>(pipe.source.get())) {
            const std::string start_v = fresh_temp("cai_start");
            const std::string end_v = fresh_temp("cai_end");
            const std::string start_code = contains_try(*rng->start)
                                               ? emit_value_with_try(out, *rng->start, indent)
                                               : emit_expr(*rng->start);
            out += indent_str(indent) + "const std::int64_t " + start_v + " = " + start_code + ";\n";
            const std::string end_code = contains_try(*rng->end)
                                             ? emit_value_with_try(out, *rng->end, indent)
                                             : emit_expr(*rng->end);
            out += indent_str(indent) + "const std::int64_t " + end_v + " = " + end_code + ";\n";
            loop_header = "for (std::int64_t " + elem_var + " = " + start_v + "; " +
                          elem_var + " < " + end_v + "; ++" + elem_var + ") {\n";
            if (count_only) {
                elem_setup = indent_str(indent + 1) + "(void)" + elem_var + ";\n";
            }
            return;
        }
        if (const auto* zcall = dynamic_cast<const CallExpr*>(pipe.source.get());
            zcall != nullptr && !zcall->is_struct_ctor && !zcall->is_variant_ctor &&
            zcall->callee == "zip" && zcall->args.size() == 2) {
            auto mat_zip_arg = [&](const Expr& arg, bool later_try) -> std::string {
                if (!later_try) {
                    if (const auto* id = dynamic_cast<const IdentExpr*>(&arg);
                        id != nullptr && !id->is_nullary_variant && id->name != "None") {
                        return resolve_local(id->name);
                    }
                    if (dynamic_cast<const PlaceholderExpr*>(&arg) != nullptr &&
                        !placeholder_vars_.empty()) {
                        return placeholder_vars_.back();
                    }
                }
                const std::string code =
                    contains_try(arg) ? emit_value_with_try(out, arg, indent) : emit_expr(arg);
                const std::string tmp = fresh_temp("cai_zsrc");
                out += indent_str(indent) + "const " + cpp_type(arg.resolved_type) + " " + tmp +
                       " = " + code + ";\n";
                return tmp;
            };
            const bool rhs_try = contains_try(*zcall->args[1]);
            const std::string za = mat_zip_arg(*zcall->args[0], rhs_try);
            const std::string zb = mat_zip_arg(*zcall->args[1], false);
            const std::string zn = fresh_temp("cai_zn");
            const std::string zi = fresh_temp("cai_zi");
            out += indent_str(indent) + "const std::size_t " + zn + " = " + za + ".size() < " +
                   zb + ".size() ? " + za + ".size() : " + zb + ".size();\n";
            loop_header = "for (std::size_t " + zi + " = 0; " + zi + " < " + zn + "; ++" + zi + ") {\n";
            if (count_only) {
                elem_setup = indent_str(indent + 1) + "(void)" + zi + ";\n";
            } else {
                const Type& tup_t = *pipe.source->resolved_type.elem;
                elem_setup = indent_str(indent + 1) + "const " + cpp_type(tup_t) + " " + elem_var +
                             "{" + za + "[" + zi + "], " + zb + "[" + zi + "]};\n";
            }
            return;
        }
        if (pipe.source->resolved_type.kind == TypeKind::Str) {
            std::string str_iterable;
            if (const auto* src_ident = dynamic_cast<const IdentExpr*>(pipe.source.get())) {
                str_iterable = resolve_local(src_ident->name);
            } else if (dynamic_cast<const PlaceholderExpr*>(pipe.source.get()) != nullptr &&
                       !placeholder_vars_.empty()) {
                str_iterable = placeholder_vars_.back();
            } else {
                const std::string src_code = contains_try(*pipe.source)
                                                 ? emit_value_with_try(out, *pipe.source, indent)
                                                 : emit_expr(*pipe.source);
                str_iterable = fresh_temp("cai_src");
                out += indent_str(indent) + "const std::string " + str_iterable + " = " + src_code + ";\n";
            }
            const std::string ch_var = fresh_temp("cai_ch");
            loop_header = "for (const char " + ch_var + " : " + str_iterable + ") {\n";
            if (!count_only) {
                elem_setup = indent_str(indent + 1) + "const std::string " + elem_var + "(1, " + ch_var + ");\n";
            } else {
                elem_setup = indent_str(indent + 1) + "(void)" + ch_var + ";\n";
            }
            return;
        }
        if (const auto* src_ident = dynamic_cast<const IdentExpr*>(pipe.source.get());
            src_ident != nullptr && !src_ident->is_nullary_variant && src_ident->name != "None") {
            const Type elem_t = *pipe.source->resolved_type.elem;
            const std::string iter_name = resolve_local(src_ident->name);
            loop_header = "for (" + cpp_loop_elem_decl(elem_t, elem_var) + " : " + iter_name + ") {\n";
            if (count_only) {
                elem_setup = indent_str(indent + 1) + "(void)" + elem_var + ";\n";
            }
            return;
        }
        if (dynamic_cast<const PlaceholderExpr*>(pipe.source.get()) != nullptr &&
            !placeholder_vars_.empty()) {
            const Type elem_t = *pipe.source->resolved_type.elem;
            loop_header = "for (" + cpp_loop_elem_decl(elem_t, elem_var) + " : " +
                          placeholder_vars_.back() + ") {\n";
            if (count_only) {
                elem_setup = indent_str(indent + 1) + "(void)" + elem_var + ";\n";
            }
            return;
        }
        // Non-lvalue pipeline sources MUST be materialized by value before range-for iteration
        // because temporary lifetime extension in range-for initializers (P2718R0) is C++23, not C++20.
        const std::string src_code = contains_try(*pipe.source)
                                         ? emit_value_with_try(out, *pipe.source, indent)
                                         : emit_expr(*pipe.source);
        const std::string src_v = fresh_temp("cai_src");
        const Type elem_t = *pipe.source->resolved_type.elem;
        out += indent_str(indent) + "const " + cpp_type(pipe.source->resolved_type) + " " +
               src_v + " = " + src_code + ";\n";
        loop_header = "for (" + cpp_loop_elem_decl(elem_t, elem_var) + " : " + src_v + ") {\n";
        if (count_only) {
            elem_setup = indent_str(indent + 1) + "(void)" + elem_var + ";\n";
        }
    };

    auto emit_transforms = [&](std::size_t begin_idx,
                               std::size_t end_idx,
                               std::string& cur_var,
                               int& loop_indent,
                               int& open_filters) {
        for (std::size_t i = begin_idx; i < end_idx; ++i) {
            const PipeStage& st = pipe.stages[i];
            if (st.kind == StageKind::Filter) {
                placeholder_vars_.push_back(cur_var);
                const std::string cond_code = contains_try(*st.arg)
                                                  ? emit_value_with_try(out, *st.arg, loop_indent)
                                                  : emit_expr(*st.arg);
                placeholder_vars_.pop_back();

                out += indent_str(loop_indent) + "if (" + cond_code + ") {\n";
                ++loop_indent;
                ++open_filters;
            } else if (st.kind == StageKind::Map) {
                placeholder_vars_.push_back(cur_var);
                const std::string mapped_code = contains_try(*st.arg)
                                                    ? emit_value_with_try(out, *st.arg, loop_indent)
                                                    : emit_expr(*st.arg);
                placeholder_vars_.pop_back();

                const Type& out_elem_t = *st.stage_out_type.elem;
                const std::string next_var = fresh_temp("cai_v");
                out += indent_str(loop_indent) + "const " + cpp_type(out_elem_t) + " " +
                       next_var + " = " + mapped_code + ";\n";
                cur_var = next_var;
            }
        }
    };

    // Execute all Schwartzian 'sort_by' barrier segments first (if any)
    std::string sorted_pairs_var;
    Type sorted_elem_type;
    std::size_t seg_start = 0;

    for (std::size_t b = 0; b < sort_indices.size(); ++b) {
        const std::size_t s_idx = sort_indices[b];
        const PipeStage& sort_st = pipe.stages[s_idx];
        const std::string next_pairs_var = fresh_temp("cai_sort_buf");
        const std::string pair_cpp_t =
            "std::pair<" + cpp_type(sort_st.arg->resolved_type) + ", " + cpp_type(sort_st.elem_in_type) + ">";

        std::string cur_var = fresh_temp("cai_el");
        std::string loop_header;
        std::string elem_setup;
        if (b == 0) {
            make_source_loop(cur_var, /*count_only=*/false, loop_header, elem_setup);
        } else {
            const std::string sp_var = fresh_temp("cai_sp");
            loop_header = "for (const auto& " + sp_var + " : " + sorted_pairs_var + ") {\n";
            elem_setup = indent_str(indent + 1) + cpp_loop_elem_decl(sorted_elem_type, cur_var) +
                         " = " + sp_var + ".second;\n";
        }

        out += indent_str(indent) + "std::vector<" + pair_cpp_t + "> " + next_pairs_var + ";\n";
        out += indent_str(indent) + loop_header;
        out += elem_setup;

        int loop_indent = indent + 1;
        int open_filters = 0;
        emit_transforms(seg_start, s_idx, cur_var, loop_indent, open_filters);

        placeholder_vars_.push_back(cur_var);
        const std::string key_code = contains_try(*sort_st.arg)
                                         ? emit_value_with_try(out, *sort_st.arg, loop_indent)
                                         : emit_expr(*sort_st.arg);
        placeholder_vars_.pop_back();
        out += indent_str(loop_indent) + next_pairs_var + ".emplace_back(" + key_code + ", " + cur_var + ");\n";

        for (int f = 0; f < open_filters; ++f) {
            --loop_indent;
            out += indent_str(loop_indent) + "}\n";
        }
        out += indent_str(indent) + "}\n";

        out += indent_str(indent) + "std::stable_sort(" + next_pairs_var + ".begin(), " +
               next_pairs_var + ".end(), [](const auto& cai_a, const auto& cai_b) { "
               "return cai_sort_less{}(cai_a.first, cai_b.first); });\n";

        sorted_pairs_var = next_pairs_var;
        sorted_elem_type = sort_st.elem_in_type;
        seg_start = s_idx + 1;
    }

    // Fast move-undecoration when 'sort_by' is the final stage of the pipeline
    if (!sort_indices.empty() && seg_start == pipe.stages.size()) {
        const std::string acc_var = value_result_var ? *value_result_var : fresh_temp("cai_out");
        out += indent_str(indent) + cpp_type(pipe.resolved_type) + " " + acc_var + ";\n";
        out += indent_str(indent) + acc_var + ".reserve(" + sorted_pairs_var + ".size());\n";
        const std::string sp_var = fresh_temp("cai_sp");
        out += indent_str(indent) + "for (auto& " + sp_var + " : " + sorted_pairs_var + ") {\n";
        if (is_scalar_type(sorted_elem_type)) {
            out += indent_str(indent + 1) + acc_var + ".push_back(" + sp_var + ".second);\n";
        } else {
            out += indent_str(indent + 1) + acc_var + ".push_back(std::move(" + sp_var + ".second));\n";
        }
        out += indent_str(indent) + "}\n";
        if (value_result_var == nullptr) {
            out += indent_str(indent) + "return " + acc_var + ";\n";
        }
        return;
    }

    const PipeStage& last = pipe.stages.back();
    const bool has_terminal_stage =
        (last.kind == StageKind::Sum || last.kind == StageKind::Count ||
         last.kind == StageKind::Min || last.kind == StageKind::Max ||
         last.kind == StageKind::Any || last.kind == StageKind::All ||
         last.kind == StageKind::Find || last.kind == StageKind::Fold);

    const std::size_t transform_end = has_terminal_stage ? (pipe.stages.size() - 1) : pipe.stages.size();
    const bool count_only = (transform_end == seg_start && last.kind == StageKind::Count);

    std::string acc_var;
    std::string has_val_var;
    std::string cur_var = fresh_temp("cai_el");

    std::string loop_header;
    std::string elem_setup;
    if (sort_indices.empty()) {
        // Materialize pipeline source BEFORE fold(init) so 'src? | fold(init()?) ...' evaluates left-to-right.
        make_source_loop(cur_var, count_only, loop_header, elem_setup);
    } else {
        // Stream sorted elements by const ref / scalar copy (NEVER std::move into stage expressions!)
        const std::string sp_var = fresh_temp("cai_sp");
        loop_header = "for (const auto& " + sp_var + " : " + sorted_pairs_var + ") {\n";
        if (!count_only) {
            elem_setup = indent_str(indent + 1) + cpp_loop_elem_decl(sorted_elem_type, cur_var) +
                         " = " + sp_var + ".second;\n";
        } else {
            elem_setup = indent_str(indent + 1) + "(void)" + sp_var + ";\n";
        }
    }

    if (!has_terminal_stage) {
        acc_var = value_result_var ? *value_result_var : fresh_temp("cai_out");
        out += indent_str(indent) + cpp_type(pipe.resolved_type) + " " + acc_var + ";\n";
    } else if (last.kind == StageKind::Sum) {
        acc_var = value_result_var ? *value_result_var : fresh_temp("cai_acc");
        const std::string zero = (last.stage_out_type.kind == TypeKind::Float) ? "0.0" : "0LL";
        out += indent_str(indent) + cpp_type(last.stage_out_type) + " " + acc_var + " = " + zero + ";\n";
    } else if (last.kind == StageKind::Count) {
        acc_var = value_result_var ? *value_result_var : fresh_temp("cai_cnt");
        out += indent_str(indent) + "std::int64_t " + acc_var + " = 0LL;\n";
    } else if (last.kind == StageKind::Min || last.kind == StageKind::Max) {
        acc_var = value_result_var ? *value_result_var : fresh_temp("cai_best");
        has_val_var = fresh_temp("cai_has_val");
        out += indent_str(indent) + cpp_type(last.stage_out_type) + " " + acc_var + "{};\n";
        out += indent_str(indent) + "bool " + has_val_var + " = false;\n";
    } else if (last.kind == StageKind::Any && value_result_var != nullptr) {
        acc_var = *value_result_var;
        out += indent_str(indent) + "bool " + acc_var + " = false;\n";
    } else if (last.kind == StageKind::All && value_result_var != nullptr) {
        acc_var = *value_result_var;
        out += indent_str(indent) + "bool " + acc_var + " = true;\n";
    } else if (last.kind == StageKind::Find && value_result_var != nullptr) {
        acc_var = *value_result_var;
        out += indent_str(indent) + cpp_type(last.stage_out_type) + " " + acc_var + "(std::nullopt);\n";
    } else if (last.kind == StageKind::Fold) {
        acc_var = value_result_var ? *value_result_var : fresh_temp("cai_acc");
        // Emit init_expr BEFORE pushing acc_var so nested folds can reference outer 'acc'
        const std::string init_code = contains_try(*last.init_expr)
                                          ? emit_value_with_try(out, *last.init_expr, indent)
                                          : emit_expr(*last.init_expr);
        out += indent_str(indent) + cpp_type(last.stage_out_type) + " " + acc_var + " = " + init_code + ";\n";
    }

    out += indent_str(indent) + loop_header;
    out += elem_setup;

    int loop_indent = indent + 1;
    int open_filters = 0;
    emit_transforms(seg_start, transform_end, cur_var, loop_indent, open_filters);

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
        const std::string pred = contains_try(*last.arg)
                                     ? emit_value_with_try(out, *last.arg, loop_indent)
                                     : emit_expr(*last.arg);
        placeholder_vars_.pop_back();
        out += indent_str(loop_indent) + "if (" + pred + ") {\n";
        if (value_result_var != nullptr) {
            out += indent_str(loop_indent + 1) + acc_var + " = true;\n";
            out += indent_str(loop_indent + 1) + "break;\n";
        } else {
            out += indent_str(loop_indent + 1) + "return true;\n";
        }
        out += indent_str(loop_indent) + "}\n";
    } else if (last.kind == StageKind::All) {
        placeholder_vars_.push_back(cur_var);
        const std::string pred = contains_try(*last.arg)
                                     ? emit_value_with_try(out, *last.arg, loop_indent)
                                     : emit_expr(*last.arg);
        placeholder_vars_.pop_back();
        out += indent_str(loop_indent) + "if (!(" + pred + ")) {\n";
        if (value_result_var != nullptr) {
            out += indent_str(loop_indent + 1) + acc_var + " = false;\n";
            out += indent_str(loop_indent + 1) + "break;\n";
        } else {
            out += indent_str(loop_indent + 1) + "return false;\n";
        }
        out += indent_str(loop_indent) + "}\n";
    } else if (last.kind == StageKind::Find) {
        placeholder_vars_.push_back(cur_var);
        const std::string pred = contains_try(*last.arg)
                                     ? emit_value_with_try(out, *last.arg, loop_indent)
                                     : emit_expr(*last.arg);
        placeholder_vars_.pop_back();
        out += indent_str(loop_indent) + "if (" + pred + ") {\n";
        if (value_result_var != nullptr) {
            out += indent_str(loop_indent + 1) + acc_var + ".emplace(" + cur_var + ");\n";
            out += indent_str(loop_indent + 1) + "break;\n";
        } else {
            out += indent_str(loop_indent + 1) + "return " + cpp_type(last.stage_out_type) +
                   "(std::in_place, " + cur_var + ");\n";
        }
        out += indent_str(loop_indent) + "}\n";
    } else if (last.kind == StageKind::Fold) {
        const bool use_inplace_map =
            last.stage_out_type.kind == TypeKind::Map &&
            last.stage_out_type.key_elem != nullptr &&
            last.stage_out_type.elem != nullptr &&
            is_linear_acc_tail(*last.arg);
        if (use_inplace_map) {
            const std::size_t before_pos = out.size();
            placeholder_vars_.push_back(cur_var);
            push_local("acc", acc_var);
            const InplaceMapTarget target{acc_var, *last.stage_out_type.key_elem, *last.stage_out_type.elem};
            emit_inplace_fold_map_step(out, *last.arg, target, loop_indent);
            pop_local("acc");
            placeholder_vars_.pop_back();
            if (std::string_view(out).substr(before_pos).find(cur_var) == std::string_view::npos) {
                out += indent_str(loop_indent) + "(void)" + cur_var + ";\n";
            }
        } else {
            placeholder_vars_.push_back(cur_var);
            push_local("acc", acc_var);
            const std::string step = contains_try(*last.arg)
                                         ? emit_value_with_try(out, *last.arg, loop_indent)
                                         : emit_expr(*last.arg);
            pop_local("acc");
            placeholder_vars_.pop_back();
            if (step.find(cur_var) == std::string::npos) {
                out += indent_str(loop_indent) + "(void)" + cur_var + ";\n";
            }
            out += indent_str(loop_indent) + acc_var + " = " + step + ";\n";
        }
    }

    for (int f = 0; f < open_filters; ++f) {
        --loop_indent;
        out += indent_str(loop_indent) + "}\n";
    }
    out += indent_str(indent) + "}\n";

    // Post-loop return (or empty-guard only when writing to value_result_var)
    if (last.kind == StageKind::Min || last.kind == StageKind::Max) {
        const char* op_name = (last.kind == StageKind::Min) ? "min" : "max";
        out += indent_str(indent) + "if (!" + has_val_var + ") {\n";
        out += indent_str(indent + 1) + "throw std::runtime_error(\"CAI " + std::string(op_name) +
               " on empty sequence\");\n";
        out += indent_str(indent) + "}\n";
    }
    if (value_result_var == nullptr) {
        if (!has_terminal_stage || last.kind == StageKind::Sum ||
            last.kind == StageKind::Count || last.kind == StageKind::Fold ||
            last.kind == StageKind::Min || last.kind == StageKind::Max) {
            out += indent_str(indent) + "return " + acc_var + ";\n";
        } else if (last.kind == StageKind::Any) {
            out += indent_str(indent) + "return false;\n";
        } else if (last.kind == StageKind::All) {
            out += indent_str(indent) + "return true;\n";
        } else if (last.kind == StageKind::Find) {
            out += indent_str(indent) + "return " + cpp_type(last.stage_out_type) + "(std::nullopt);\n";
        }
    }
}

std::string CppCodeGenerator::emit_value_with_try(std::string& out, const Expr& expr, int indent) {
    if (!contains_try(expr)) {
        return emit_expr(expr);
    }

    if (const auto* tr = dynamic_cast<const TryExpr*>(&expr)) {
        const std::string op_val = emit_value_with_try(out, *tr->operand, indent);
        const std::string try_v = fresh_temp("cai_try");
        out += indent_str(indent) + "auto " + try_v + " = " + op_val + ";\n";
        if (tr->operand->resolved_type.kind == TypeKind::Option) {
            out += indent_str(indent) + "if (!" + try_v + ".has_value()) {\n";
            out += indent_str(indent + 1) + "return " + cpp_type(*current_fn_ret_type_) + "(std::nullopt);\n";
            out += indent_str(indent) + "}\n";
            const std::string unw = fresh_temp("cai_unw");
            out += indent_str(indent) + "const " + cpp_type(tr->resolved_type) + " " + unw +
                   " = std::move(*" + try_v + ");\n";
            return unw;
        }
        out += indent_str(indent) + "if (" + try_v + ".index() == 1) {\n";
        out += indent_str(indent + 1) + "return " + cpp_type(*current_fn_ret_type_) +
               "{std::move(std::get<1>(" + try_v + "))};\n";
        out += indent_str(indent) + "}\n";
        const std::string unw = fresh_temp("cai_unw");
        out += indent_str(indent) + "const " + cpp_type(tr->resolved_type) + " " + unw +
               " = std::move(std::get<0>(" + try_v + ").value);\n";
        return unw;
    }

    if (const auto* u = dynamic_cast<const UnaryExpr*>(&expr)) {
        const char* op = (u->op == UnaryOp::Neg) ? "-" : "!";
        const std::string v = emit_value_with_try(out, *u->operand, indent);
        return std::string("(") + op + v + ")";
    }

    if (const auto* bin = dynamic_cast<const BinaryExpr*>(&expr)) {
        if (bin->op == BinaryOp::And) {
            const std::string lhs_v = emit_value_with_try(out, *bin->lhs, indent);
            const std::string lhs_tmp = fresh_temp("cai_lhs");
            const std::string res_tmp = fresh_temp("cai_and");
            out += indent_str(indent) + "const bool " + lhs_tmp + " = " + lhs_v + ";\n";
            out += indent_str(indent) + "bool " + res_tmp + " = false;\n";
            out += indent_str(indent) + "if (" + lhs_tmp + ") {\n";
            const std::string rhs_v = emit_value_with_try(out, *bin->rhs, indent + 1);
            out += indent_str(indent + 1) + res_tmp + " = " + rhs_v + ";\n";
            out += indent_str(indent) + "}\n";
            return res_tmp;
        }
        if (bin->op == BinaryOp::Or) {
            const std::string lhs_v = emit_value_with_try(out, *bin->lhs, indent);
            const std::string lhs_tmp = fresh_temp("cai_lhs");
            const std::string res_tmp = fresh_temp("cai_or");
            out += indent_str(indent) + "const bool " + lhs_tmp + " = " + lhs_v + ";\n";
            out += indent_str(indent) + "bool " + res_tmp + " = true;\n";
            out += indent_str(indent) + "if (!" + lhs_tmp + ") {\n";
            const std::string rhs_v = emit_value_with_try(out, *bin->rhs, indent + 1);
            out += indent_str(indent + 1) + res_tmp + " = " + rhs_v + ";\n";
            out += indent_str(indent) + "}\n";
            return res_tmp;
        }
        std::string lhs_v = emit_value_with_try(out, *bin->lhs, indent);
        if (contains_try(*bin->rhs)) {
            const std::string lhs_tmp = fresh_temp("cai_lhs");
            out += indent_str(indent) + "const " + cpp_type(bin->lhs->resolved_type) + " " +
                   lhs_tmp + " = " + lhs_v + ";\n";
            lhs_v = lhs_tmp;
        }
        const std::string rhs_v = emit_value_with_try(out, *bin->rhs, indent);
        return "(" + lhs_v + " " + binary_op_symbol(bin->op) + " " + rhs_v + ")";
    }

    if (const auto* rng = dynamic_cast<const RangeExpr*>(&expr)) {
        std::string s_v = emit_value_with_try(out, *rng->start, indent);
        if (contains_try(*rng->end)) {
            const std::string tmp = fresh_temp("cai_rng");
            out += indent_str(indent) + "const std::int64_t " + tmp + " = " + s_v + ";\n";
            s_v = tmp;
        }
        const std::string e_v = emit_value_with_try(out, *rng->end, indent);
        return "cai_range(" + s_v + ", " + e_v + ")";
    }

    auto eval_seq_children = [&](const std::vector<ExprPtr>& children) -> std::vector<std::string> {
        std::vector<bool> later_has_try(children.size(), false);
        bool seen_try = false;
        for (std::size_t i = children.size(); i > 0; --i) {
            later_has_try[i - 1] = seen_try;
            if (children[i - 1] && contains_try(*children[i - 1])) {
                seen_try = true;
            }
        }
        std::vector<std::string> vals;
        vals.reserve(children.size());
        for (std::size_t i = 0; i < children.size(); ++i) {
            std::string v = emit_value_with_try(out, *children[i], indent);
            if (later_has_try[i]) {
                const std::string tmp = fresh_temp("cai_arg");
                out += indent_str(indent) + "const " + cpp_type(children[i]->resolved_type) + " " +
                       tmp + " = " + v + ";\n";
                v = tmp;
            }
            vals.push_back(std::move(v));
        }
        return vals;
    };

    if (const auto* lst = dynamic_cast<const ListLitExpr*>(&expr)) {
        const auto vals = eval_seq_children(lst->elements);
        std::string res = cpp_type(lst->resolved_type) + "{";
        for (std::size_t i = 0; i < vals.size(); ++i) {
            if (i > 0) res += ", ";
            res += vals[i];
        }
        res += "}";
        return res;
    }

    if (const auto* mp = dynamic_cast<const MapLitExpr*>(&expr)) {
        const std::string m_var = fresh_temp("cai_map");
        out += indent_str(indent) + cpp_type(mp->resolved_type) + " " + m_var + ";\n";
        for (const auto& entry : mp->entries) {
            const std::string k_code = emit_value_with_try(out, *entry.key, indent);
            const std::string k_tmp = fresh_temp("cai_mk");
            out += indent_str(indent) + cpp_type(*mp->resolved_type.key_elem) + " " +
                   k_tmp + " = " + k_code + ";\n";
            const std::string v_code = emit_value_with_try(out, *entry.value, indent);
            const std::string v_tmp = fresh_temp("cai_mv");
            out += indent_str(indent) + cpp_type(*mp->resolved_type.elem) + " " +
                   v_tmp + " = " + v_code + ";\n";
            out += indent_str(indent) + m_var + ".insert_or_assign(std::move(" + k_tmp +
                   "), std::move(" + v_tmp + "));\n";
        }
        return m_var;
    }

    if (const auto* tup = dynamic_cast<const TupleLitExpr*>(&expr)) {
        const auto vals = eval_seq_children(tup->elements);
        std::string res = cpp_type(tup->resolved_type) + "{";
        for (std::size_t i = 0; i < vals.size(); ++i) {
            if (i > 0) res += ", ";
            res += vals[i];
        }
        res += "}";
        return res;
    }

    if (const auto* call = dynamic_cast<const CallExpr*>(&expr)) {
        const auto vals = eval_seq_children(call->args);
        if (call->callee == "len") {
            return "static_cast<std::int64_t>((" + vals[0] + ").size())";
        }
        if (call->callee == "bit_and") {
            return "static_cast<std::int64_t>(static_cast<std::uint64_t>(" + vals[0] +
                   ") & static_cast<std::uint64_t>(" + vals[1] + "))";
        }
        if (call->callee == "bit_or") {
            return "static_cast<std::int64_t>(static_cast<std::uint64_t>(" + vals[0] +
                   ") | static_cast<std::uint64_t>(" + vals[1] + "))";
        }
        if (call->callee == "bit_xor") {
            return "static_cast<std::int64_t>(static_cast<std::uint64_t>(" + vals[0] +
                   ") ^ static_cast<std::uint64_t>(" + vals[1] + "))";
        }
        if (call->callee == "bit_not") {
            return "static_cast<std::int64_t>(~static_cast<std::uint64_t>(" + vals[0] + "))";
        }
        if (call->callee == "Some") {
            return cpp_type(call->resolved_type) + "(std::in_place, " + vals[0] + ")";
        }
        if (call->callee == "Ok") {
            return cpp_type(call->resolved_type) + "{cai_ok<" + cpp_type(*call->resolved_type.elem) +
                   ">{" + vals[0] + "}}";
        }
        if (call->callee == "Err") {
            return cpp_type(call->resolved_type) + "{cai_err<" + cpp_type(*call->resolved_type.err_elem) +
                   ">{" + vals[0] + "}}";
        }
        if (call->is_variant_ctor) {
            const std::string s_name = sanitize_ident(call->sum_type_name);
            std::string res = s_name + "{" + s_name + "::cai_v_" + call->callee + "{";
            for (std::size_t i = 0; i < vals.size(); ++i) {
                if (i > 0) res += ", ";
                res += vals[i];
            }
            res += "}}";
            return res;
        }
        const char open_delim = call->is_struct_ctor ? '{' : '(';
        const char close_delim = call->is_struct_ctor ? '}' : ')';
        std::string res;
        if (call->callee == "to_str") {
            if (call->args[0]->resolved_type.kind == TypeKind::Str) return vals[0];
            res = "cai_" + call->args[0]->resolved_type.to_string() + "_to_str";
        } else if (is_builtin_fn(call->callee)) {
            res = "cai_" + call->callee;
        } else {
            res = call_target(call->callee);
        }
        res += open_delim;
        for (std::size_t i = 0; i < vals.size(); ++i) {
            if (i > 0) res += ", ";
            res += vals[i];
        }
        res += close_delim;
        return res;
    }

    if (const auto* fld = dynamic_cast<const FieldExpr*>(&expr)) {
        const std::string t = emit_value_with_try(out, *fld->target, indent);
        return "((" + t + ")." + sanitize_field_ident(fld->target->resolved_type.name, fld->field) + ")";
    }

    if (const auto* tidx = dynamic_cast<const TupleIndexExpr*>(&expr)) {
        const std::string t = emit_value_with_try(out, *tidx->target, indent);
        return "std::get<" + std::to_string(tidx->index) + ">(" + t + ")";
    }

    if (const auto* ix = dynamic_cast<const IndexExpr*>(&expr)) {
        std::string t = emit_value_with_try(out, *ix->target, indent);
        if (contains_try(*ix->index)) {
            const std::string tmp = fresh_temp("cai_tgt");
            out += indent_str(indent) + "const " + cpp_type(ix->target->resolved_type) + " " +
                   tmp + " = " + t + ";\n";
            t = tmp;
        }
        const std::string idx_v = emit_value_with_try(out, *ix->index, indent);
        if (ix->target->resolved_type.kind == TypeKind::Str) {
            return "cai_str_at(" + t + ", " + idx_v + ")";
        }
        return "cai_at(" + t + ", " + idx_v + ")";
    }

    if (const auto* if_e = dynamic_cast<const IfExpr*>(&expr)) {
        const std::string cond_v = emit_value_with_try(out, *if_e->cond, indent);
        const std::string slot = fresh_temp("cai_if");
        out += indent_str(indent) + "std::optional<" + cpp_type(if_e->resolved_type) + "> " + slot + ";\n";
        out += indent_str(indent) + "if (" + cond_v + ") {\n";
        const std::string then_v = emit_value_with_try(out, *if_e->then_branch, indent + 1);
        out += indent_str(indent + 1) + slot + ".emplace(" + then_v + ");\n";
        out += indent_str(indent) + "} else {\n";
        const std::string else_v = emit_value_with_try(out, *if_e->else_branch, indent + 1);
        out += indent_str(indent + 1) + slot + ".emplace(" + else_v + ");\n";
        out += indent_str(indent) + "}\n";
        const std::string res = fresh_temp("cai_ifv");
        out += indent_str(indent) + "const " + cpp_type(if_e->resolved_type) + " " + res +
               " = std::move(*" + slot + ");\n";
        return res;
    }

    if (const auto* let_e = dynamic_cast<const LetExpr*>(&expr)) {
        const std::string slot = fresh_temp("cai_let");
        out += indent_str(indent) + "std::optional<" + cpp_type(let_e->resolved_type) + "> " + slot + ";\n";
        out += indent_str(indent) + "{\n";
        const std::string val_code = emit_value_with_try(out, *let_e->value, indent + 1);
        const std::string local_cpp_name = bind_local_name(let_e->name);
        out += indent_str(indent + 1) + "[[maybe_unused]] const " + cpp_type(let_e->value->resolved_type) +
               " " + local_cpp_name + " = " + val_code + ";\n";
        push_local(let_e->name, local_cpp_name);
        const std::string body_v = emit_value_with_try(out, *let_e->body, indent + 1);
        out += indent_str(indent + 1) + slot + ".emplace(" + body_v + ");\n";
        pop_local(let_e->name);
        out += indent_str(indent) + "}\n";
        const std::string res = fresh_temp("cai_letv");
        out += indent_str(indent) + "const " + cpp_type(let_e->resolved_type) + " " + res +
               " = std::move(*" + slot + ");\n";
        return res;
    }

    if (const auto* m = dynamic_cast<const MatchExpr*>(&expr)) {
        const std::string slot = fresh_temp("cai_m");
        out += indent_str(indent) + "std::optional<" + cpp_type(m->resolved_type) + "> " + slot + ";\n";
        emit_match_stmt(out, *m, indent, nullptr, &slot);
        const std::string res = fresh_temp("cai_mv");
        out += indent_str(indent) + "const " + cpp_type(m->resolved_type) + " " + res +
               " = std::move(*" + slot + ");\n";
        return res;
    }

    if (const auto* pipe = dynamic_cast<const PipeExpr*>(&expr)) {
        const std::string res = fresh_temp("cai_pipe");
        emit_fused_pipe(out, *pipe, indent, &res);
        return res;
    }

    return emit_expr(expr);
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
        if (id->name == "None") {
            return cpp_type(id->resolved_type) + "(std::nullopt)";
        }
        if (id->is_nullary_variant) {
            const std::string s_name = sanitize_ident(id->sum_type_name);
            return s_name + "{" + s_name + "::cai_v_" + id->name + "{}}";
        }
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

    if (const auto* mp = dynamic_cast<const MapLitExpr*>(&expr)) {
        if (mp->entries.empty()) {
            return cpp_type(mp->resolved_type) + "{}";
        }
        if (mp->entries.size() == 1) {
            return cpp_type(mp->resolved_type) + "{{" + emit_expr(*mp->entries[0].key) + ", " +
                   emit_expr(*mp->entries[0].value) + "}}";
        }
        const std::string m_var = fresh_temp("cai_map");
        std::string iife = "[&]() -> " + cpp_type(mp->resolved_type) + " {\n";
        iife += "        " + cpp_type(mp->resolved_type) + " " + m_var + ";\n";
        for (const auto& entry : mp->entries) {
            const std::string k_tmp = fresh_temp("cai_mk");
            const std::string v_tmp = fresh_temp("cai_mv");
            iife += "        " + cpp_type(*mp->resolved_type.key_elem) + " " + k_tmp + " = " +
                    emit_expr(*entry.key) + ";\n";
            iife += "        " + cpp_type(*mp->resolved_type.elem) + " " + v_tmp + " = " +
                    emit_expr(*entry.value) + ";\n";
            iife += "        " + m_var + ".insert_or_assign(std::move(" + k_tmp +
                    "), std::move(" + v_tmp + "));\n";
        }
        iife += "        return " + m_var + ";\n    }()";
        return iife;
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
        if (call->callee == "bit_and") {
            return "static_cast<std::int64_t>(static_cast<std::uint64_t>(" + emit_expr(*call->args[0]) +
                   ") & static_cast<std::uint64_t>(" + emit_expr(*call->args[1]) + "))";
        }
        if (call->callee == "bit_or") {
            return "static_cast<std::int64_t>(static_cast<std::uint64_t>(" + emit_expr(*call->args[0]) +
                   ") | static_cast<std::uint64_t>(" + emit_expr(*call->args[1]) + "))";
        }
        if (call->callee == "bit_xor") {
            return "static_cast<std::int64_t>(static_cast<std::uint64_t>(" + emit_expr(*call->args[0]) +
                   ") ^ static_cast<std::uint64_t>(" + emit_expr(*call->args[1]) + "))";
        }
        if (call->callee == "bit_not") {
            return "static_cast<std::int64_t>(~static_cast<std::uint64_t>(" + emit_expr(*call->args[0]) + "))";
        }
        if (call->callee == "Some") {
            return cpp_type(call->resolved_type) + "(std::in_place, " + emit_expr(*call->args[0]) + ")";
        }
        if (call->callee == "Ok") {
            return cpp_type(call->resolved_type) + "{cai_ok<" + cpp_type(*call->resolved_type.elem) +
                   ">{" + emit_expr(*call->args[0]) + "}}";
        }
        if (call->callee == "Err") {
            return cpp_type(call->resolved_type) + "{cai_err<" + cpp_type(*call->resolved_type.err_elem) +
                   ">{" + emit_expr(*call->args[0]) + "}}";
        }
        if (call->is_variant_ctor) {
            const std::string s_name = sanitize_ident(call->sum_type_name);
            std::string res = s_name + "{" + s_name + "::cai_v_" + call->callee + "{";
            for (std::size_t idx = 0; idx < call->args.size(); ++idx) {
                if (idx > 0) res += ", ";
                res += emit_expr(*call->args[idx]);
            }
            res += "}}";
            return res;
        }
        const char open_delim = call->is_struct_ctor ? '{' : '(';
        const char close_delim = call->is_struct_ctor ? '}' : ')';
        std::string res;
        if (call->callee == "to_str") {
            const auto& arg = *call->args[0];
            if (arg.resolved_type.kind == TypeKind::Str) return emit_expr(arg);
            res = "cai_" + arg.resolved_type.to_string() + "_to_str";
        } else if (is_builtin_fn(call->callee)) {
            res = "cai_" + call->callee;
        } else {
            res = call_target(call->callee);
        }
        res += open_delim;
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

    if (const auto* m = dynamic_cast<const MatchExpr*>(&expr)) {
        std::string iife = "[&]() -> " + cpp_type(m->resolved_type) + " {\n";
        emit_match_stmt(iife, *m, 1);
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
