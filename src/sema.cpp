#include "sema.h"
#include "cpp_keywords.h"

#include <algorithm>
#include <typeinfo>
#include <unordered_set>
#include <utility>

namespace cai {

SemanticAnalyzer::SemanticAnalyzer(DiagBag& diags) noexcept : diags_(diags) {}

void SemanticAnalyzer::push_scope() {
    scope_marks_.push_back(local_bindings_.size());
}

void SemanticAnalyzer::pop_scope() {
    if (!scope_marks_.empty()) {
        local_bindings_.resize(scope_marks_.back());
        scope_marks_.pop_back();
    }
}

void SemanticAnalyzer::define_local(const std::string& name, Type type) {
    if (scope_marks_.empty()) {
        push_scope();
    }
    const std::size_t base = scope_marks_.back();
    for (std::size_t i = local_bindings_.size(); i > base; --i) {
        if (local_bindings_[i - 1].first == name) {
            local_bindings_[i - 1].second = std::move(type);
            return;
        }
    }
    local_bindings_.emplace_back(name, std::move(type));
}

std::optional<Type> SemanticAnalyzer::lookup_local(std::string_view name) const {
    for (auto it = local_bindings_.rbegin(); it != local_bindings_.rend(); ++it) {
        if (it->first == name) {
            return it->second;
        }
    }
    return std::nullopt;
}

std::optional<Type> SemanticAnalyzer::unify_types(const Type& a, const Type& b) {
    if (a.is_error()) return b;
    if (b.is_error()) return a;
    if (a.kind == TypeKind::Unknown) return b;
    if (b.kind == TypeKind::Unknown) return a;
    if (a.kind != b.kind) {
        return std::nullopt;
    }
    if (a.kind == TypeKind::List) {
        if (!a.elem || !b.elem) {
            return std::nullopt;
        }
        auto inner = unify_types(*a.elem, *b.elem);
        if (!inner) {
            return std::nullopt;
        }
        return Type::make_list(std::move(*inner));
    }
    if (a.kind == TypeKind::Option) {
        if (!a.elem || !b.elem) {
            return std::nullopt;
        }
        auto inner = unify_types(*a.elem, *b.elem);
        if (!inner) {
            return std::nullopt;
        }
        return Type::make_option(std::move(*inner));
    }
    if (a.kind == TypeKind::Map) {
        if (!a.key_elem || !b.key_elem || !a.elem || !b.elem) {
            return std::nullopt;
        }
        auto u_key = unify_types(*a.key_elem, *b.key_elem);
        auto u_val = unify_types(*a.elem, *b.elem);
        if (!u_key || !u_val) {
            return std::nullopt;
        }
        return Type::make_map(std::move(*u_key), std::move(*u_val));
    }
    if (a.kind == TypeKind::Result) {
        if (!a.elem || !b.elem || !a.err_elem || !b.err_elem) {
            return std::nullopt;
        }
        auto u_ok = unify_types(*a.elem, *b.elem);
        auto u_err = unify_types(*a.err_elem, *b.err_elem);
        if (!u_ok || !u_err) {
            return std::nullopt;
        }
        return Type::make_result(std::move(*u_ok), std::move(*u_err));
    }
    if (a.kind == TypeKind::Struct) {
        if (a.name != b.name) {
            return std::nullopt;
        }
        return a;
    }
    if (a.kind == TypeKind::Tuple) {
        if (!a.tuple_elems || !b.tuple_elems || a.tuple_elems->size() != b.tuple_elems->size()) {
            return std::nullopt;
        }
        std::vector<Type> unified_elems;
        unified_elems.reserve(a.tuple_elems->size());
        for (std::size_t i = 0; i < a.tuple_elems->size(); ++i) {
            auto u = unify_types((*a.tuple_elems)[i], (*b.tuple_elems)[i]);
            if (!u) {
                return std::nullopt;
            }
            unified_elems.push_back(std::move(*u));
        }
        return Type::make_tuple(std::move(unified_elems));
    }
    return a;
}

bool SemanticAnalyzer::is_valid_map_key_type(const Type& t) noexcept {
    if (t.kind == TypeKind::Int || t.kind == TypeKind::Bool || t.kind == TypeKind::Str) {
        return true;
    }
    if (t.kind == TypeKind::Tuple && t.tuple_elems && t.tuple_elems->size() >= 2) {
        for (const auto& el : *t.tuple_elems) {
            if (!is_valid_map_key_type(el)) {
                return false;
            }
        }
        return true;
    }
    return false;
}

bool SemanticAnalyzer::is_valid_sort_key_type(const Type& t) noexcept {
    if (t.kind == TypeKind::Int || t.kind == TypeKind::Float ||
        t.kind == TypeKind::Bool || t.kind == TypeKind::Str) {
        return true;
    }
    if (t.kind == TypeKind::Tuple && t.tuple_elems && t.tuple_elems->size() >= 2) {
        for (const auto& el : *t.tuple_elems) {
            if (!is_valid_sort_key_type(el)) {
                return false;
            }
        }
        return true;
    }
    return false;
}

bool SemanticAnalyzer::type_contains_float(const Type& t) noexcept {
    if (t.kind == TypeKind::Float) {
        return true;
    }
    if (t.kind == TypeKind::Tuple && t.tuple_elems) {
        for (const auto& el : *t.tuple_elems) {
            if (type_contains_float(el)) {
                return true;
            }
        }
    }
    return false;
}

bool SemanticAnalyzer::contains_unknown_option_or_result(const Type& t) noexcept {
    if (t.kind == TypeKind::Option || t.kind == TypeKind::Result || t.kind == TypeKind::Map) {
        return !t.is_concrete();
    }
    if (t.kind == TypeKind::List && t.elem) {
        return contains_unknown_option_or_result(*t.elem);
    }
    if (t.kind == TypeKind::Tuple && t.tuple_elems) {
        for (const auto& el : *t.tuple_elems) {
            if (contains_unknown_option_or_result(el)) {
                return true;
            }
        }
    }
    return false;
}

Type SemanticAnalyzer::default_concrete_type(const Type& t) {
    if (t.kind == TypeKind::List && t.elem) {
        return Type::make_list(default_concrete_type(*t.elem));
    }
    if (t.kind == TypeKind::Map && t.key_elem && t.elem) {
        return Type::make_map(default_concrete_type(*t.key_elem), default_concrete_type(*t.elem));
    }
    if (t.kind == TypeKind::Option && t.elem) {
        return Type::make_option(default_concrete_type(*t.elem));
    }
    if (t.kind == TypeKind::Result && t.elem && t.err_elem) {
        return Type::make_result(default_concrete_type(*t.elem), default_concrete_type(*t.err_elem));
    }
    if (t.kind == TypeKind::Tuple && t.tuple_elems) {
        std::vector<Type> concrete_elems;
        concrete_elems.reserve(t.tuple_elems->size());
        for (const auto& el : *t.tuple_elems) {
            concrete_elems.push_back(default_concrete_type(el));
        }
        return Type::make_tuple(std::move(concrete_elems));
    }
    if (t.kind == TypeKind::Unknown) {
        return Type::make_int();
    }
    return t;
}

void SemanticAnalyzer::apply_concrete_type(Expr& expr, const Type& concrete) const {
    if (!concrete.is_concrete() || expr.resolved_type.is_concrete()) {
        return;
    }
    if (auto* ident = dynamic_cast<IdentExpr*>(&expr)) {
        if (ident->name == "None" && concrete.kind == TypeKind::Option) {
            ident->resolved_type = concrete;
        }
    } else if (auto* call = dynamic_cast<CallExpr*>(&expr)) {
        if (call->callee == "Some" && concrete.kind == TypeKind::Option && concrete.elem) {
            call->resolved_type = concrete;
            if (call->args.size() == 1 && call->args[0]) {
                apply_concrete_type(*call->args[0], *concrete.elem);
            }
        } else if (call->callee == "Ok" && concrete.kind == TypeKind::Result && concrete.elem) {
            call->resolved_type = concrete;
            if (call->args.size() == 1 && call->args[0]) {
                apply_concrete_type(*call->args[0], *concrete.elem);
            }
        } else if (call->callee == "Err" && concrete.kind == TypeKind::Result && concrete.err_elem) {
            call->resolved_type = concrete;
            if (call->args.size() == 1 && call->args[0]) {
                apply_concrete_type(*call->args[0], *concrete.err_elem);
            }
        } else if (call->callee == "get" && concrete.kind == TypeKind::Option && concrete.elem &&
                   call->args.size() == 2 && call->args[0] && call->args[1]) {
            Type key_t = call->args[1]->resolved_type;
            if (!key_t.is_concrete() && call->args[0]->resolved_type.kind == TypeKind::Map &&
                call->args[0]->resolved_type.key_elem) {
                key_t = *call->args[0]->resolved_type.key_elem;
            }
            if (key_t.is_concrete()) {
                call->resolved_type = concrete;
                const Type map_concrete = Type::make_map(key_t, *concrete.elem);
                apply_concrete_type(*call->args[0], map_concrete);
                apply_concrete_type(*call->args[1], key_t);
            }
        } else if (call->callee == "put" && concrete.kind == TypeKind::Map &&
                   concrete.key_elem && concrete.elem && call->args.size() == 3) {
            call->resolved_type = concrete;
            if (call->args[0]) apply_concrete_type(*call->args[0], concrete);
            if (call->args[1]) apply_concrete_type(*call->args[1], *concrete.key_elem);
            if (call->args[2]) apply_concrete_type(*call->args[2], *concrete.elem);
        } else if (call->callee == "del" && concrete.kind == TypeKind::Map &&
                   concrete.key_elem && concrete.elem && call->args.size() == 2) {
            call->resolved_type = concrete;
            if (call->args[0]) apply_concrete_type(*call->args[0], concrete);
            if (call->args[1]) apply_concrete_type(*call->args[1], *concrete.key_elem);
        } else if (call->callee == "zip" && concrete.kind == TypeKind::List && concrete.elem &&
                   concrete.elem->kind == TypeKind::Tuple && concrete.elem->tuple_elems &&
                   concrete.elem->tuple_elems->size() == 2 && call->args.size() == 2) {
            call->resolved_type = concrete;
            if (call->args[0]) {
                apply_concrete_type(*call->args[0], Type::make_list((*concrete.elem->tuple_elems)[0]));
            }
            if (call->args[1]) {
                apply_concrete_type(*call->args[1], Type::make_list((*concrete.elem->tuple_elems)[1]));
            }
        } else if (call->is_struct_ctor) {
            call->resolved_type = concrete;
            if (auto it = types_.find(call->callee); it != types_.end()) {
                for (std::size_t i = 0; i < call->args.size() && i < it->second.fields.size(); ++i) {
                    if (call->args[i] && it->second.fields[i].type.is_concrete()) {
                        apply_concrete_type(*call->args[i], it->second.fields[i].type);
                    }
                }
            }
        } else if (call->is_variant_ctor) {
            call->resolved_type = concrete;
            if (auto it = variants_.find(call->callee); it != variants_.end()) {
                for (std::size_t i = 0; i < call->args.size() && i < it->second.payload_types.size(); ++i) {
                    if (call->args[i] && it->second.payload_types[i].is_concrete()) {
                        apply_concrete_type(*call->args[i], it->second.payload_types[i]);
                    }
                }
            }
        }
    } else if (auto* list_lit = dynamic_cast<ListLitExpr*>(&expr)) {
        if (concrete.kind == TypeKind::List && concrete.elem) {
            list_lit->resolved_type = concrete;
            for (auto& el : list_lit->elements) {
                if (el) {
                    apply_concrete_type(*el, *concrete.elem);
                }
            }
        }
    } else if (auto* map_lit = dynamic_cast<MapLitExpr*>(&expr)) {
        if (concrete.kind == TypeKind::Map && concrete.key_elem && concrete.elem) {
            map_lit->resolved_type = concrete;
            for (auto& entry : map_lit->entries) {
                if (entry.key) {
                    apply_concrete_type(*entry.key, *concrete.key_elem);
                }
                if (entry.value) {
                    apply_concrete_type(*entry.value, *concrete.elem);
                }
            }
        }
    } else if (auto* tup_lit = dynamic_cast<TupleLitExpr*>(&expr)) {
        if (concrete.kind == TypeKind::Tuple && concrete.tuple_elems &&
            concrete.tuple_elems->size() == tup_lit->elements.size()) {
            tup_lit->resolved_type = concrete;
            for (std::size_t i = 0; i < tup_lit->elements.size(); ++i) {
                if (tup_lit->elements[i]) {
                    apply_concrete_type(*tup_lit->elements[i], (*concrete.tuple_elems)[i]);
                }
            }
        }
    } else if (auto* tup_idx = dynamic_cast<TupleIndexExpr*>(&expr)) {
        tup_idx->resolved_type = concrete;
        if (tup_idx->target && tup_idx->target->resolved_type.kind == TypeKind::Tuple &&
            tup_idx->target->resolved_type.tuple_elems &&
            tup_idx->index < tup_idx->target->resolved_type.tuple_elems->size()) {
            std::vector<Type> patched = *tup_idx->target->resolved_type.tuple_elems;
            patched[tup_idx->index] = concrete;
            for (std::size_t i = 0; i < patched.size(); ++i) {
                if (i != tup_idx->index && !patched[i].is_concrete()) {
                    patched[i] = default_concrete_type(patched[i]);
                }
            }
            const Type patched_tup = Type::make_tuple(std::move(patched));
            if (patched_tup.is_concrete()) {
                apply_concrete_type(*tup_idx->target, patched_tup);
            }
        }
    } else if (auto* if_expr = dynamic_cast<IfExpr*>(&expr)) {
        if_expr->resolved_type = concrete;
        if (if_expr->then_branch) apply_concrete_type(*if_expr->then_branch, concrete);
        if (if_expr->else_branch) apply_concrete_type(*if_expr->else_branch, concrete);
    } else if (auto* let_expr = dynamic_cast<LetExpr*>(&expr)) {
        let_expr->resolved_type = concrete;
        if (let_expr->body) apply_concrete_type(*let_expr->body, concrete);
    } else if (auto* match_expr = dynamic_cast<MatchExpr*>(&expr)) {
        match_expr->resolved_type = concrete;
        for (auto& arm : match_expr->arms) {
            if (arm.body) {
                apply_concrete_type(*arm.body, concrete);
            }
        }
    } else if (auto* try_expr = dynamic_cast<TryExpr*>(&expr)) {
        try_expr->resolved_type = concrete;
        if (try_expr->operand) {
            if (try_expr->operand->resolved_type.kind == TypeKind::Option) {
                apply_concrete_type(*try_expr->operand, Type::make_option(concrete));
            } else if (try_expr->operand->resolved_type.kind == TypeKind::Result &&
                       try_expr->operand->resolved_type.err_elem &&
                       try_expr->operand->resolved_type.err_elem->is_concrete()) {
                apply_concrete_type(
                    *try_expr->operand,
                    Type::make_result(concrete, *try_expr->operand->resolved_type.err_elem));
            }
        }
    } else if (auto* pipe_expr = dynamic_cast<PipeExpr*>(&expr)) {
        // E.g. '[] | filter >0' or 'xs | fold(init) ...' receiving concrete output type
        if (!pipe_expr->stages.empty()) {
            const auto& last = pipe_expr->stages.back();
            if (last.kind == StageKind::Fold) {
                pipe_expr->resolved_type = concrete;
                if (last.init_expr) apply_concrete_type(*last.init_expr, concrete);
                if (last.arg) apply_concrete_type(*last.arg, concrete);
            } else if (concrete.kind == TypeKind::List) {
                pipe_expr->resolved_type = concrete;
            }
        }
    }
}

void SemanticAnalyzer::concretize_tuple_siblings(Expr& expr, std::size_t keep_index) const {
    if (expr.resolved_type.kind != TypeKind::Tuple || !expr.resolved_type.tuple_elems) {
        return;
    }
    if (auto* tup_lit = dynamic_cast<TupleLitExpr*>(&expr)) {
        std::vector<Type> next_elems = *tup_lit->resolved_type.tuple_elems;
        for (std::size_t i = 0; i < tup_lit->elements.size() && i < next_elems.size(); ++i) {
            if (i != keep_index && !next_elems[i].is_concrete()) {
                const Type fallback = default_concrete_type(next_elems[i]);
                if (tup_lit->elements[i]) {
                    apply_concrete_type(*tup_lit->elements[i], fallback);
                }
                next_elems[i] = fallback;
            }
        }
        tup_lit->resolved_type = Type::make_tuple(std::move(next_elems));
    } else if (auto* if_expr = dynamic_cast<IfExpr*>(&expr)) {
        if (if_expr->then_branch) concretize_tuple_siblings(*if_expr->then_branch, keep_index);
        if (if_expr->else_branch) concretize_tuple_siblings(*if_expr->else_branch, keep_index);
        std::vector<Type> next_elems = *if_expr->resolved_type.tuple_elems;
        for (std::size_t i = 0; i < next_elems.size(); ++i) {
            if (i != keep_index && !next_elems[i].is_concrete()) {
                next_elems[i] = default_concrete_type(next_elems[i]);
            }
        }
        if_expr->resolved_type = Type::make_tuple(std::move(next_elems));
    } else if (auto* let_expr = dynamic_cast<LetExpr*>(&expr)) {
        if (let_expr->body) {
            concretize_tuple_siblings(*let_expr->body, keep_index);
            let_expr->resolved_type = let_expr->body->resolved_type;
        }
    }
}

bool SemanticAnalyzer::contains_placeholder(const Expr& expr) noexcept {
    if (dynamic_cast<const PlaceholderExpr*>(&expr) != nullptr) {
        return true;
    }
    if (const auto* u = dynamic_cast<const UnaryExpr*>(&expr)) {
        return u->operand && contains_placeholder(*u->operand);
    }
    if (const auto* b = dynamic_cast<const BinaryExpr*>(&expr)) {
        return (b->lhs && contains_placeholder(*b->lhs)) ||
               (b->rhs && contains_placeholder(*b->rhs));
    }
    if (const auto* r = dynamic_cast<const RangeExpr*>(&expr)) {
        return (r->start && contains_placeholder(*r->start)) ||
               (r->end && contains_placeholder(*r->end));
    }
    if (const auto* c = dynamic_cast<const CallExpr*>(&expr)) {
        for (const auto& a : c->args) {
            if (a && contains_placeholder(*a)) return true;
        }
        return false;
    }
    if (const auto* idx = dynamic_cast<const IndexExpr*>(&expr)) {
        return (idx->target && contains_placeholder(*idx->target)) ||
               (idx->index && contains_placeholder(*idx->index));
    }
    if (const auto* lst = dynamic_cast<const ListLitExpr*>(&expr)) {
        for (const auto& el : lst->elements) {
            if (el && contains_placeholder(*el)) return true;
        }
        return false;
    }
    if (const auto* mp = dynamic_cast<const MapLitExpr*>(&expr)) {
        for (const auto& entry : mp->entries) {
            if ((entry.key && contains_placeholder(*entry.key)) ||
                (entry.value && contains_placeholder(*entry.value))) {
                return true;
            }
        }
        return false;
    }
    if (const auto* tup = dynamic_cast<const TupleLitExpr*>(&expr)) {
        for (const auto& el : tup->elements) {
            if (el && contains_placeholder(*el)) return true;
        }
        return false;
    }
    if (const auto* fld = dynamic_cast<const FieldExpr*>(&expr)) {
        return fld->target && contains_placeholder(*fld->target);
    }
    if (const auto* tidx = dynamic_cast<const TupleIndexExpr*>(&expr)) {
        return tidx->target && contains_placeholder(*tidx->target);
    }
    if (const auto* let_e = dynamic_cast<const LetExpr*>(&expr)) {
        return (let_e->value && contains_placeholder(*let_e->value)) ||
               (let_e->body && contains_placeholder(*let_e->body));
    }
    if (const auto* if_e = dynamic_cast<const IfExpr*>(&expr)) {
        return (if_e->cond && contains_placeholder(*if_e->cond)) ||
               (if_e->then_branch && contains_placeholder(*if_e->then_branch)) ||
               (if_e->else_branch && contains_placeholder(*if_e->else_branch));
    }
    if (const auto* m = dynamic_cast<const MatchExpr*>(&expr)) {
        if (m->scrutinee && contains_placeholder(*m->scrutinee)) {
            return true;
        }
        for (const auto& arm : m->arms) {
            if (arm.body && contains_placeholder(*arm.body)) {
                return true;
            }
        }
        return false;
    }
    if (const auto* tr = dynamic_cast<const TryExpr*>(&expr)) {
        return tr->operand && contains_placeholder(*tr->operand);
    }
    // Nested PipeExpr binds its own '_' for its stages, except in its source and fold init expressions!
    if (const auto* p = dynamic_cast<const PipeExpr*>(&expr)) {
        if (p->source && contains_placeholder(*p->source)) {
            return true;
        }
        for (const auto& st : p->stages) {
            if (st.kind == StageKind::Fold && st.init_expr && contains_placeholder(*st.init_expr)) {
                return true;
            }
        }
        return false;
    }
    return false;
}

namespace {

template <typename T>
struct ValueScopeGuard {
    T& target;
    T prev;

    ValueScopeGuard(T& ref, T value) noexcept : target(ref), prev(ref) {
        target = value;
    }
    ~ValueScopeGuard() noexcept {
        target = prev;
    }

    ValueScopeGuard(const ValueScopeGuard&) = delete;
    ValueScopeGuard& operator=(const ValueScopeGuard&) = delete;
};

bool is_ens_return_alias(std::string_view name) noexcept {
    return name == "result" || name == "ret" || name == "res" ||
           name == "out" || name == "return_value";
}

bool is_identifier_start(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

bool is_identifier_char(char c) noexcept {
    return is_identifier_start(c) || (c >= '0' && c <= '9');
}

struct DiagFileScopeGuard {
    DiagBag& diags;
    std::string prev;
    bool active = false;

    DiagFileScopeGuard(DiagBag& d, const std::string& file) : diags(d) {
        if (d.default_file() != file) {
            prev = d.default_file();
            diags.set_default_file(file);
            active = true;
        }
    }
    ~DiagFileScopeGuard() {
        if (active) {
            diags.set_default_file(std::move(prev));
        }
    }

    DiagFileScopeGuard(const DiagFileScopeGuard&) = delete;
    DiagFileScopeGuard& operator=(const DiagFileScopeGuard&) = delete;
};

bool valid_extern_header(std::string_view path) noexcept {
    return is_valid_extern_header_path(path);
}

bool valid_extern_symbol(std::string_view symbol) noexcept {
    if (symbol.starts_with("::")) {
        symbol.remove_prefix(2);
    }
    for (;;) {
        const auto sep = symbol.find("::");
        const auto part = symbol.substr(0, sep);
        if (part.empty() || !is_identifier_start(part.front()) || is_cpp_keyword(part)) {
            return false;
        }
        for (char c : part) {
            if (!is_identifier_char(c)) {
                return false;
            }
        }
        if (sep == std::string_view::npos) {
            return true;
        }
        symbol.remove_prefix(sep + 2);
    }
}

template <typename LookupFn>
void collect_type_deps(const Type& t,
                       const LookupFn& lookup_decl_index,
                       std::vector<std::size_t>& out) {
    if (t.kind == TypeKind::Struct) {
        if (auto idx = lookup_decl_index(t.name)) {
            if (std::find(out.begin(), out.end(), *idx) == out.end()) {
                out.push_back(*idx);
            }
        }
    } else if ((t.kind == TypeKind::List || t.kind == TypeKind::Option) && t.elem) {
        collect_type_deps(*t.elem, lookup_decl_index, out);
    } else if (t.kind == TypeKind::Map) {
        if (t.key_elem) collect_type_deps(*t.key_elem, lookup_decl_index, out);
        if (t.elem) collect_type_deps(*t.elem, lookup_decl_index, out);
    } else if (t.kind == TypeKind::Result) {
        if (t.elem) collect_type_deps(*t.elem, lookup_decl_index, out);
        if (t.err_elem) collect_type_deps(*t.err_elem, lookup_decl_index, out);
    } else if (t.kind == TypeKind::Tuple && t.tuple_elems) {
        for (const auto& el : *t.tuple_elems) {
            collect_type_deps(el, lookup_decl_index, out);
        }
    }
}

std::optional<std::int64_t> extract_const_int(const Expr& e) noexcept {
    if (const auto* lit = dynamic_cast<const IntLitExpr*>(&e)) {
        return lit->value;
    }
    if (const auto* u = dynamic_cast<const UnaryExpr*>(&e);
        u && u->op == UnaryOp::Neg && u->operand) {
        if (auto inner = extract_const_int(*u->operand)) {
            return static_cast<std::int64_t>(0ULL - static_cast<std::uint64_t>(*inner));
        }
    }
    return std::nullopt;
}

std::optional<bool> extract_const_bool(const Expr& e) noexcept {
    if (const auto* lit = dynamic_cast<const BoolLitExpr*>(&e)) {
        return lit->value;
    }
    if (const auto* u = dynamic_cast<const UnaryExpr*>(&e);
        u && u->op == UnaryOp::Not && u->operand) {
        if (auto inner = extract_const_bool(*u->operand)) {
            return !(*inner);
        }
    }
    return std::nullopt;
}

std::optional<std::string> extract_const_map_key(const Expr& e) {
    if (auto iv = extract_const_int(e)) {
        return "i:" + std::to_string(*iv);
    }
    if (auto bv = extract_const_bool(e)) {
        return std::string("b:") + (*bv ? "1" : "0");
    }
    if (const auto* s = dynamic_cast<const StrLitExpr*>(&e)) {
        return "s:" + std::to_string(s->value.size()) + ":" + s->value;
    }
    if (const auto* tup = dynamic_cast<const TupleLitExpr*>(&e)) {
        std::string out = "t:" + std::to_string(tup->elements.size()) + "(";
        for (std::size_t i = 0; i < tup->elements.size(); ++i) {
            if (!tup->elements[i]) {
                return std::nullopt;
            }
            auto part = extract_const_map_key(*tup->elements[i]);
            if (!part) {
                return std::nullopt;
            }
            if (i > 0) {
                out += ",";
            }
            out += *part;
        }
        out += ")";
        return out;
    }
    return std::nullopt;
}

} // namespace

std::string SemanticAnalyzer::format_struct_fields(const StructInfo& info, bool with_types) {
    std::string res;
    for (std::size_t i = 0; i < info.fields.size(); ++i) {
        if (i > 0) {
            res += ", ";
        }
        res += info.fields[i].name;
        if (with_types) {
            res += ":" + info.fields[i].type.to_string();
        }
    }
    return res;
}

std::string SemanticAnalyzer::format_variant_sig(const VariantDecl& v) {
    if (v.payload_types.empty()) {
        return v.name;
    }
    std::string res = v.name + "(";
    for (std::size_t i = 0; i < v.payload_types.size(); ++i) {
        if (i > 0) {
            res += ", ";
        }
        res += v.payload_types[i].to_string();
    }
    res += ")";
    return res;
}

std::string SemanticAnalyzer::format_sum_variants(const StructInfo& info) {
    std::string res;
    for (std::size_t i = 0; i < info.variants.size(); ++i) {
        if (i > 0) {
            res += ", ";
        }
        res += format_variant_sig(info.variants[i]);
    }
    return res;
}

bool SemanticAnalyzer::validate_declared_type(const Type& t, int line, int col) {
    switch (t.kind) {
        case TypeKind::Int:
        case TypeKind::Float:
        case TypeKind::Bool:
        case TypeKind::Str:
        case TypeKind::Error:
            return true;
        case TypeKind::List:
        case TypeKind::Option:
            return t.elem != nullptr && validate_declared_type(*t.elem, line, col);
        case TypeKind::Map: {
            if (!t.key_elem || !t.elem) {
                return false;
            }
            const bool k_decl_ok = validate_declared_type(*t.key_elem, line, col);
            const bool v_decl_ok = validate_declared_type(*t.elem, line, col);
            if (!k_decl_ok) {
                return false;
            }
            if (!is_valid_map_key_type(*t.key_elem)) {
                std::string hint = "map key type must be int, str, bool, or a tuple of them (got '" +
                                   t.key_elem->to_string() + "')";
                if (type_contains_float(*t.key_elem)) {
                    hint = "float cannot be used as a map key (IEEE-754 NaN breaks strict weak ordering); use int, str, bool, or a tuple of them";
                }
                diags_.report("E_TYPE", line, col, t.key_elem->to_string(),
                              "int, str, bool, or tuple of them", hint);
                return false;
            }
            return v_decl_ok;
        }
        case TypeKind::Result: {
            const bool ok_ok = t.elem != nullptr && validate_declared_type(*t.elem, line, col);
            const bool err_ok = t.err_elem != nullptr && validate_declared_type(*t.err_elem, line, col);
            return ok_ok && err_ok;
        }
        case TypeKind::Tuple: {
            if (!t.tuple_elems || t.tuple_elems->size() < 2) {
                return false;
            }
            bool ok = true;
            for (const auto& el : *t.tuple_elems) {
                if (!validate_declared_type(el, line, col)) {
                    ok = false;
                }
            }
            return ok;
        }
        case TypeKind::Struct: {
            const auto it = types_.find(t.name);
            if (it == types_.end()) {
                diags_.report("E_TYPE", line, col, t.name, "declared type",
                              "unknown type '" + t.name + "' (declare it with 'type " + t.name +
                                  " = { ... }' or 'type " + t.name +
                                  " = A | B', or use int, float, bool, str, [T], {K:V}, (T1, T2), Option[T], Result[T, E])");
                return false;
            }
            if (!is_module_visible(it->second.module_id)) {
                diags_.report("E_TYPE", line, col, t.name, "visible declared type",
                              missing_import_hint("type", t.name, it->second.module_id));
                return false;
            }
            return true;
        }
        case TypeKind::Unknown:
            return false;
    }
    return false;
}

Type SemanticAnalyzer::sanitize_invalid_type(const Type& t) const {
    switch (t.kind) {
        case TypeKind::Int:
        case TypeKind::Float:
        case TypeKind::Bool:
        case TypeKind::Str:
        case TypeKind::Error:
            return t;
        case TypeKind::List: {
            if (!t.elem) {
                return Type::make_error();
            }
            Type inner = sanitize_invalid_type(*t.elem);
            return inner.is_error() ? Type::make_error() : Type::make_list(std::move(inner));
        }
        case TypeKind::Option: {
            if (!t.elem) {
                return Type::make_error();
            }
            Type inner = sanitize_invalid_type(*t.elem);
            return inner.is_error() ? Type::make_error() : Type::make_option(std::move(inner));
        }
        case TypeKind::Map: {
            if (!t.key_elem || !t.elem) {
                return Type::make_error();
            }
            Type ks = sanitize_invalid_type(*t.key_elem);
            Type vs = sanitize_invalid_type(*t.elem);
            if (ks.is_error() || vs.is_error() || !is_valid_map_key_type(ks)) {
                return Type::make_error();
            }
            return Type::make_map(std::move(ks), std::move(vs));
        }
        case TypeKind::Result: {
            if (!t.elem || !t.err_elem) {
                return Type::make_error();
            }
            Type ok_s = sanitize_invalid_type(*t.elem);
            Type err_s = sanitize_invalid_type(*t.err_elem);
            return (ok_s.is_error() || err_s.is_error())
                       ? Type::make_error()
                       : Type::make_result(std::move(ok_s), std::move(err_s));
        }
        case TypeKind::Tuple: {
            if (!t.tuple_elems || t.tuple_elems->size() < 2) {
                return Type::make_error();
            }
            std::vector<Type> elems;
            elems.reserve(t.tuple_elems->size());
            for (const auto& el : *t.tuple_elems) {
                Type s = sanitize_invalid_type(el);
                if (s.is_error()) {
                    return Type::make_error();
                }
                elems.push_back(std::move(s));
            }
            return Type::make_tuple(std::move(elems));
        }
        case TypeKind::Struct: {
            const auto it = types_.find(t.name);
            return (it != types_.end() && is_module_visible(it->second.module_id)) ? t : Type::make_error();
        }
        case TypeKind::Unknown:
            return Type::make_error();
    }
    return Type::make_error();
}

void SemanticAnalyzer::register_types(Program& program) {
    program.type_topo_order.clear();
    if (program.types.empty()) {
        return;
    }
    std::vector<std::size_t> unique_indices;
    unique_indices.reserve(program.types.size());
    types_.reserve(program.types.size());

    for (std::size_t idx = 0; idx < program.types.size(); ++idx) {
        const auto& td = program.types[idx];
        const ValueScopeGuard<std::size_t> mod_guard(current_module_id_, td.module_id);
        const DiagFileScopeGuard file_guard(diags_, td.source_file);

        if (is_builtin_fn(td.name)) {
            diags_.report("E_NAME", td.line, td.col, td.name, "unique type name",
                          "'" + td.name + "' is a reserved built-in function");
            continue;
        }
        if (is_reserved_type_or_variant(td.name)) {
            diags_.report("E_NAME", td.line, td.col, td.name, "unique type name",
                          "'" + td.name + "' is a reserved built-in type or variant constructor");
            continue;
        }
        if (auto prev = types_.find(td.name); prev != types_.end()) {
            std::string hint = "duplicate definition of type '" + td.name + "'";
            if (multi_module_mode_) {
                hint += " (already defined in " + format_decl_location(prev->second.module_id, prev->second.line) + ")";
            }
            diags_.report("E_NAME", td.line, td.col, td.name, "unique type name", hint);
            continue;
        }

        StructInfo info;
        info.decl_index = idx;
        info.is_sum = td.is_sum;
        info.line = td.line;
        info.col = td.col;
        info.module_id = td.module_id;
        if (!td.is_sum) {
            info.fields.reserve(td.fields.size());
            for (const auto& f : td.fields) {
                bool dup = false;
                for (const auto& prev_f : info.fields) {
                    if (prev_f.name == f.name) {
                        dup = true;
                        break;
                    }
                }
                if (dup) {
                    diags_.report("E_NAME", f.line, f.col, f.name, "unique field name",
                                  "duplicate field '" + f.name + "' in struct '" + td.name + "'");
                    info.is_valid = false;
                    continue;
                }
                info.fields.push_back(f);
            }
        } else {
            info.variants = td.variants;
        }

        types_.emplace(td.name, std::move(info));
        unique_indices.push_back(idx);
    }

    // Validate types and register globally unique sum-type variant constructors
    for (std::size_t idx : unique_indices) {
        auto& td = program.types[idx];
        const ValueScopeGuard<std::size_t> mod_guard(current_module_id_, td.module_id);
        const DiagFileScopeGuard file_guard(diags_, td.source_file);
        auto it = types_.find(td.name);
        if (it == types_.end()) {
            continue;
        }
        if (!td.is_sum) {
            for (auto& f : it->second.fields) {
                if (!validate_declared_type(f.type, f.line, f.col)) {
                    f.type = sanitize_invalid_type(f.type);
                    it->second.is_valid = false;
                }
            }
            for (auto& f : td.fields) {
                f.type = sanitize_invalid_type(f.type);
            }
        } else {
            for (std::size_t vi = 0; vi < it->second.variants.size(); ++vi) {
                auto& v = it->second.variants[vi];
                bool var_valid = true;
                for (auto& pt : v.payload_types) {
                    if (!validate_declared_type(pt, v.line, v.col)) {
                        pt = sanitize_invalid_type(pt);
                        var_valid = false;
                        it->second.is_valid = false;
                    }
                }
                for (auto& pt : td.variants[vi].payload_types) {
                    pt = sanitize_invalid_type(pt);
                }

                if (is_builtin_fn(v.name)) {
                    diags_.report("E_NAME", v.line, v.col, v.name, "unique variant name",
                                  "variant '" + v.name + "' collides with reserved built-in function '" + v.name + "'");
                    it->second.is_valid = false;
                    continue;
                }
                if (is_reserved_type_or_variant(v.name)) {
                    diags_.report("E_NAME", v.line, v.col, v.name, "unique variant name",
                                  "variant '" + v.name + "' collides with built-in type or variant '" + v.name + "'");
                    it->second.is_valid = false;
                    continue;
                }
                if (types_.contains(v.name)) {
                    diags_.report("E_NAME", v.line, v.col, v.name, "unique variant name",
                                  "variant constructor '" + v.name + "' collides with declared type '" +
                                      v.name + "' (CAI does not support type aliases)");
                    it->second.is_valid = false;
                    continue;
                }
                if (auto prev = variants_.find(v.name); prev != variants_.end()) {
                    std::string hint = "duplicate variant constructor '" + v.name + "' (already defined in '" +
                                       prev->second.sum_type_name + "'";
                    if (multi_module_mode_) {
                        hint += " at " + format_decl_location(prev->second.module_id, prev->second.line);
                    }
                    hint += ")";
                    diags_.report("E_NAME", v.line, v.col, v.name, "unique variant name", hint);
                    it->second.is_valid = false;
                    continue;
                }
                variants_.emplace(v.name, VariantInfo{
                                              td.name,
                                              vi,
                                              v.payload_types,
                                              v.line,
                                              v.col,
                                              td.module_id,
                                              var_valid,
                                          });
            }
        }
    }

    // 3-color DFS cycle detection (0 = Unvisited, 1 = Visiting, 2 = Visited) & topological sort
    std::vector<int> color(program.types.size(), 0);
    std::vector<std::size_t> path;
    path.reserve(unique_indices.size());
    program.type_topo_order.reserve(unique_indices.size());

    auto lookup_decl_index = [&](const std::string& tname) -> std::optional<std::size_t> {
        auto it = types_.find(tname);
        if (it == types_.end()) {
            return std::nullopt;
        }
        return it->second.decl_index;
    };

    auto dfs = [&](auto& self, std::size_t idx) -> void {
        color[idx] = 1;
        path.push_back(idx);

        const std::string& name = program.types[idx].name;
        auto it = types_.find(name);
        if (it != types_.end()) {
            std::vector<std::size_t> deps;
            if (!it->second.is_sum) {
                for (const auto& f : it->second.fields) {
                    collect_type_deps(f.type, lookup_decl_index, deps);
                }
            } else {
                for (const auto& v : it->second.variants) {
                    for (const auto& pt : v.payload_types) {
                        collect_type_deps(pt, lookup_decl_index, deps);
                    }
                }
            }
            for (std::size_t dep_idx : deps) {
                const int c = color[dep_idx];
                if (c == 1) {
                    std::size_t start_idx = 0;
                    for (std::size_t i = 0; i < path.size(); ++i) {
                        if (path[i] == dep_idx) {
                            start_idx = i;
                            break;
                        }
                    }
                    std::string cycle_str;
                    for (std::size_t i = start_idx; i < path.size(); ++i) {
                        cycle_str += program.types[path[i]].name + " -> ";
                    }
                    cycle_str += program.types[dep_idx].name;

                    const auto& head_decl = program.types[dep_idx];
                    diags_.report_in_file(
                        head_decl.source_file, "E_TYPE", head_decl.line, head_decl.col,
                        cycle_str, "acyclic value type",
                        "recursive type cycle '" + cycle_str +
                            "' is not supported in CAI acyclic value types (for trees use a flat '[Node]' list with int indices)");
                    for (std::size_t i = start_idx; i < path.size(); ++i) {
                        auto pit = types_.find(program.types[path[i]].name);
                        if (pit != types_.end()) {
                            pit->second.is_valid = false;
                        }
                    }
                } else if (c == 0) {
                    self(self, dep_idx);
                }
            }
        }

        path.pop_back();
        color[idx] = 2;
        if (it != types_.end()) {
            program.type_topo_order.push_back(it->second.decl_index);
        }
    };

    for (std::size_t idx : unique_indices) {
        if (color[idx] == 0) {
            dfs(dfs, idx);
        }
    }
}

bool SemanticAnalyzer::is_module_visible(std::size_t decl_module_id) const noexcept {
    if (!multi_module_mode_) {
        return true;
    }
    if (current_module_id_ >= module_visible_ids_.size()) {
        return false;
    }
    return module_visible_ids_[current_module_id_].contains(decl_module_id);
}

bool SemanticAnalyzer::is_fn_visible(const FnSignature& sig) const noexcept {
    if (is_module_visible(sig.module_id)) {
        return true;
    }
    if (!multi_module_mode_) {
        return true;
    }
    for (std::size_t mod_id : sig.extra_visible_modules) {
        if (is_module_visible(mod_id)) {
            return true;
        }
    }
    return false;
}

std::string SemanticAnalyzer::format_decl_location(std::size_t mod_id, int line) const {
    if (mod_id < module_display_paths_.size() && !module_display_paths_[mod_id].empty()) {
        return "'" + module_display_paths_[mod_id] + ":" + std::to_string(line) + "'";
    }
    return "line " + std::to_string(line);
}

std::string SemanticAnalyzer::missing_import_hint(std::string_view kind_label,
                                                  std::string_view name,
                                                  std::size_t def_mod_id) const {
    if (def_mod_id < module_display_paths_.size() && !module_display_paths_[def_mod_id].empty()) {
        return std::string(kind_label) + " '" + std::string(name) + "' is defined in '" +
               module_display_paths_[def_mod_id] + "'; add 'import \"" +
               module_display_paths_[def_mod_id] + "\"' to use it";
    }
    return std::string(kind_label) + " '" + std::string(name) +
           "' is defined in the root module and is not visible in imported modules";
}

bool SemanticAnalyzer::analyze(Program& program) {
    types_.clear();
    variants_.clear();
    functions_.clear();
    local_bindings_.clear();
    scope_marks_.clear();
    local_bindings_.reserve(16);
    scope_marks_.reserve(8);
    placeholder_stack_.clear();
    current_body_fn_ = nullptr;
    in_req_ = false;
    in_ens_ = false;
    in_wildcard_match_arm_ = false;
    pipe_stage_ctx_ = PipeStageContext::None;
    multi_module_mode_ = false;
    root_module_id_ = 0;
    current_module_id_ = 0;
    module_visible_ids_.clear();
    module_display_paths_.clear();
    program.has_cli_main = false;

    register_types(program);
    functions_.reserve(program.externs.size() + program.functions.size());
    for (auto& ext : program.externs) {
        if (!valid_extern_header(ext.header)) {
            diags_.report("E_SYNTAX", ext.header_line, ext.header_col, ext.header, "C++ header",
                          "use '<cmath>' or a relative header path like 'sub/helper.hpp' "
                          "with only [A-Za-z0-9_./+-], no leading '/', '..' or '//'");
        }
        if (!valid_extern_symbol(ext.cpp_symbol)) {
            diags_.report("E_SYNTAX", ext.symbol_line, ext.symbol_col, ext.cpp_symbol, "C++ symbol",
                          "use a C++ identifier or qualified name like 'std::sqrt' "
                          "without keywords, template arguments or parentheses");
        }
        register_signature(ext, /*is_extern=*/true, program, &ext, nullptr);
    }
    for (auto& fn : program.functions) {
        register_signature(fn, /*is_extern=*/false, program, nullptr, nullptr);
    }
    for (auto& ext : program.externs) {
        check_callable(ext, nullptr);
    }
    for (auto& fn : program.functions) {
        check_callable(fn, fn.body.get());
    }
    for (auto& test : program.tests) {
        check_test(test);
    }
    return !diags_.has_errors();
}

bool SemanticAnalyzer::analyze_modules(std::vector<LoadedModule>& modules, Program& merged_out) {
    merged_out = Program{};
    types_.clear();
    variants_.clear();
    functions_.clear();
    local_bindings_.clear();
    scope_marks_.clear();
    local_bindings_.reserve(16);
    scope_marks_.reserve(8);
    placeholder_stack_.clear();
    current_body_fn_ = nullptr;
    in_req_ = false;
    in_ens_ = false;
    in_wildcard_match_arm_ = false;
    pipe_stage_ctx_ = PipeStageContext::None;

    if (modules.empty()) {
        return !diags_.has_errors();
    }

    multi_module_mode_ = (modules.size() > 1);
    module_visible_ids_.clear();
    module_display_paths_.clear();
    module_visible_ids_.reserve(modules.size());
    module_display_paths_.reserve(modules.size());
    root_module_id_ = modules.size() - 1;
    for (const auto& mod : modules) {
        if (mod.is_root) {
            root_module_id_ = mod.id;
        }
        module_visible_ids_.push_back(mod.visible_ids);
        module_display_paths_.push_back(mod.display_path);
    }

    // Collect types, externs, and functions in topological order; keep imported tests separate
    // so imported tests are statically checked under their own visibility but NOT emitted into merged_out.tests.
    std::vector<ExternDecl> all_externs;
    std::vector<TestDecl> imported_tests;
    for (auto& mod : modules) {
        for (auto& td : mod.program.types) {
            merged_out.types.push_back(std::move(td));
        }
        for (auto& ext : mod.program.externs) {
            all_externs.push_back(std::move(ext));
        }
        for (auto& fn : mod.program.functions) {
            merged_out.functions.push_back(std::move(fn));
        }
        if (mod.is_root) {
            for (auto& t : mod.program.tests) {
                merged_out.tests.push_back(std::move(t));
            }
        } else {
            for (auto& t : mod.program.tests) {
                imported_tests.push_back(std::move(t));
            }
        }
    }

    register_types(merged_out);
    functions_.reserve(all_externs.size() + merged_out.functions.size());

    for (auto& ext : all_externs) {
        const ValueScopeGuard<std::size_t> mod_guard(current_module_id_, ext.module_id);
        const DiagFileScopeGuard file_guard(diags_, ext.source_file);
        if (!valid_extern_header(ext.header)) {
            diags_.report("E_SYNTAX", ext.header_line, ext.header_col, ext.header, "C++ header",
                          "use '<cmath>' or a relative header path like 'sub/helper.hpp' "
                          "with only [A-Za-z0-9_./+-], no leading '/', '..' or '//'");
        }
        if (!valid_extern_symbol(ext.cpp_symbol)) {
            diags_.report("E_SYNTAX", ext.symbol_line, ext.symbol_col, ext.cpp_symbol, "C++ symbol",
                          "use a C++ identifier or qualified name like 'std::sqrt' "
                          "without keywords, template arguments or parentheses");
        }
        bool deduped = false;
        register_signature(ext, /*is_extern=*/true, merged_out, &ext, &deduped);
        if (!deduped) {
            merged_out.externs.push_back(std::move(ext));
        }
    }
    for (auto& fn : merged_out.functions) {
        const ValueScopeGuard<std::size_t> mod_guard(current_module_id_, fn.module_id);
        const DiagFileScopeGuard file_guard(diags_, fn.source_file);
        register_signature(fn, /*is_extern=*/false, merged_out, nullptr, nullptr);
    }
    for (auto& ext : merged_out.externs) {
        const ValueScopeGuard<std::size_t> mod_guard(current_module_id_, ext.module_id);
        const DiagFileScopeGuard file_guard(diags_, ext.source_file);
        check_callable(ext, nullptr);
    }
    for (auto& fn : merged_out.functions) {
        const ValueScopeGuard<std::size_t> mod_guard(current_module_id_, fn.module_id);
        const DiagFileScopeGuard file_guard(diags_, fn.source_file);
        check_callable(fn, fn.body.get());
    }
    for (auto& test : imported_tests) {
        const ValueScopeGuard<std::size_t> mod_guard(current_module_id_, test.module_id);
        const DiagFileScopeGuard file_guard(diags_, test.source_file);
        check_test(test);
    }
    for (auto& test : merged_out.tests) {
        const ValueScopeGuard<std::size_t> mod_guard(current_module_id_, test.module_id);
        const DiagFileScopeGuard file_guard(diags_, test.source_file);
        check_test(test);
    }
    return !diags_.has_errors();
}

void SemanticAnalyzer::register_signature(CallableDecl& fn,
                                          bool is_extern,
                                          Program& program,
                                          const ExternDecl* ext_decl,
                                          bool* deduplicated_extern) {
    if (deduplicated_extern) {
        *deduplicated_extern = false;
    }
    if (is_builtin_fn(fn.name)) {
        diags_.report("E_NAME", fn.line, fn.col, fn.name, "unique function name",
                      "'" + fn.name + "' is a reserved built-in function");
        return;
    }
    if (is_reserved_type_or_variant(fn.name)) {
        diags_.report("E_NAME", fn.line, fn.col, fn.name, "unique function name",
                      "'" + fn.name + "' is a reserved built-in type or variant constructor");
        return;
    }
    if (!types_.empty()) {
        if (auto tit = types_.find(fn.name); tit != types_.end()) {
            std::string hint = "function '" + fn.name + "' collides with declared type '" + fn.name + "'";
            if (multi_module_mode_) {
                hint += " (defined in " + format_decl_location(tit->second.module_id, tit->second.line) + ")";
            }
            diags_.report("E_NAME", fn.line, fn.col, fn.name, "unique function name", hint);
            return;
        }
    }
    if (!variants_.empty()) {
        if (auto vit = variants_.find(fn.name); vit != variants_.end()) {
            std::string hint = "function '" + fn.name + "' collides with variant constructor '" + fn.name +
                               "' of sum type '" + vit->second.sum_type_name + "'";
            if (multi_module_mode_) {
                hint += " (defined in " + format_decl_location(vit->second.module_id, vit->second.line) + ")";
            }
            diags_.report("E_NAME", fn.line, fn.col, fn.name, "unique function name", hint);
            return;
        }
    }

    for (auto& p : fn.params) {
        if (!validate_declared_type(p.type, p.line, p.col)) {
            p.type = sanitize_invalid_type(p.type);
        }
    }
    if (!validate_declared_type(fn.return_type, fn.line, fn.col)) {
        fn.return_type = sanitize_invalid_type(fn.return_type);
    }

    // CLI entrypoint 'fn main(args:[str])int' validation
    if (fn.name == "main") {
        if (is_extern) {
            diags_.report("E_NAME", fn.line, fn.col, "main", "non-main extern name",
                          "extern declaration cannot be named 'main' (reserved for CLI entrypoint 'fn main(args:[str])int')");
            return;
        }
        if (multi_module_mode_ && fn.module_id != root_module_id_) {
            diags_.report("E_NAME", fn.line, fn.col, "main", "library function name",
                          "imported module '" + fn.source_file +
                              "' cannot define CLI entrypoint 'fn main'; move shared logic into a library function");
            return;
        }
        bool main_sig_ok = true;
        const Type str_list_t = Type::make_list(Type::make_str());
        if (fn.params.empty()) {
            diags_.report("E_TYPE", fn.line, fn.col, "fn main()", "fn main(args:[str])int",
                          "CLI entrypoint requires a '[str]' argument list: 'fn main(args:[str])int'");
            main_sig_ok = false;
        } else if (fn.params.size() != 1) {
            diags_.report("E_ARITY", fn.line, fn.col, std::to_string(fn.params.size()), "1",
                          "CLI entrypoint takes a single '[str]' parameter: 'fn main(args:[str])int'");
            main_sig_ok = false;
        } else if (!fn.params[0].type.is_error() && fn.params[0].type != str_list_t) {
            diags_.report("E_TYPE", fn.params[0].line, fn.params[0].col,
                          fn.params[0].type.to_string(), "[str]",
                          "CLI entrypoint parameter must have type '[str]': 'fn main(args:[str])int'");
            main_sig_ok = false;
        }
        if (!fn.return_type.is_error() && fn.return_type != Type::make_int()) {
            diags_.report("E_TYPE", fn.line, fn.col, fn.return_type.to_string(), "int",
                          "'fn main(args:[str])int' must return an 'int' exit code; match Option/Result inside 'main'");
            main_sig_ok = false;
        }
        if (main_sig_ok && functions_.find("main") == functions_.end()) {
            program.has_cli_main = true;
        }
    }

    if (auto prev = functions_.find(fn.name); prev != functions_.end()) {
        // Idempotent deduplication of identical contract-free extern declarations across distinct modules
        if (multi_module_mode_ && is_extern && ext_decl != nullptr &&
            prev->second.is_extern && !prev->second.has_contracts && !ext_decl->needs_wrapper() &&
            prev->second.module_id != fn.module_id &&
            prev->second.extern_header == ext_decl->header &&
            prev->second.extern_symbol == ext_decl->cpp_symbol &&
            prev->second.return_type == fn.return_type &&
            prev->second.param_types.size() == fn.params.size()) {
            bool params_match = true;
            for (std::size_t i = 0; i < fn.params.size(); ++i) {
                if (prev->second.param_types[i] != fn.params[i].type) {
                    params_match = false;
                    break;
                }
            }
            if (params_match) {
                auto& extra = prev->second.extra_visible_modules;
                if (std::find(extra.begin(), extra.end(), fn.module_id) == extra.end()) {
                    extra.push_back(fn.module_id);
                }
                if (deduplicated_extern) {
                    *deduplicated_extern = true;
                }
                return;
            }
        }
        std::string hint = "duplicate definition of function '" + fn.name + "'";
        if (multi_module_mode_) {
            hint += " (already defined in " + format_decl_location(prev->second.module_id, prev->second.line) + ")";
        }
        diags_.report("E_NAME", fn.line, fn.col, fn.name, "unique function name", hint);
        return;
    }

    FnSignature sig;
    sig.return_type = fn.return_type;
    sig.line = fn.line;
    sig.col = fn.col;
    sig.module_id = fn.module_id;
    sig.is_extern = is_extern;
    if (ext_decl != nullptr) {
        sig.has_contracts = ext_decl->needs_wrapper();
        sig.extern_header = ext_decl->header;
        sig.extern_symbol = ext_decl->cpp_symbol;
    }
    sig.param_types.reserve(fn.params.size());
    for (const auto& p : fn.params) {
        sig.param_types.push_back(p.type);
    }
    functions_.emplace(fn.name, std::move(sig));
}

void SemanticAnalyzer::check_callable(CallableDecl& fn, Expr* body) {
    push_scope();
    const std::size_t scope_base = scope_marks_.back();
    for (const auto& p : fn.params) {
        if (!variants_.empty()) {
            if (auto vit = variants_.find(p.name); vit != variants_.end() && is_module_visible(vit->second.module_id)) {
                diags_.report("E_NAME", p.line, p.col, p.name, "unique parameter",
                              "parameter '" + p.name + "' cannot shadow variant constructor of sum type '" +
                                  vit->second.sum_type_name + "'");
                continue;
            }
        }
        bool duplicate_param = false;
        for (std::size_t i = scope_base; i < local_bindings_.size(); ++i) {
            if (local_bindings_[i].first == p.name) {
                duplicate_param = true;
                break;
            }
        }
        if (duplicate_param) {
            diags_.report("E_NAME", p.line, p.col, p.name, "unique parameter",
                          "duplicate parameter name '" + p.name + "' in function '" + fn.name + "'");
        } else {
            local_bindings_.emplace_back(p.name, p.type);
        }
    }

    if (fn.req_expr) {
        const ValueScopeGuard<bool> req_guard(in_req_, true);
        const Type bool_t = Type::make_bool();
        const Type req_type = check_expr(*fn.req_expr, &bool_t);
        if (!req_type.is_error() && req_type != bool_t) {
            diags_.report("E_TYPE", fn.req_expr->line, fn.req_expr->col,
                          req_type.to_string(), "bool",
                          "'req' precondition contract must evaluate to bool");
        }
    }

    if (body) {
        const ValueScopeGuard<const CallableDecl*> fn_guard(current_body_fn_, &fn);
        const Type body_type = check_expr(*body, &fn.return_type);
        if (!body_type.is_error()) {
            auto unified = unify_types(body_type, fn.return_type);
            if (!unified || *unified != fn.return_type) {
                diags_.report("E_TYPE", body->line, body->col,
                              body_type.to_string(), fn.return_type.to_string(),
                              "function '" + fn.name + "' body type does not match declared return type");
            } else {
                apply_concrete_type(*body, fn.return_type);
            }
        }
    }

    if (fn.ens_expr) {
        placeholder_stack_.push_back(fn.return_type);
        const ValueScopeGuard<bool> ens_guard(in_ens_, true);
        const Type bool_t = Type::make_bool();
        const Type ens_type = check_expr(*fn.ens_expr, &bool_t);
        placeholder_stack_.pop_back();
        if (!ens_type.is_error() && ens_type != bool_t) {
            diags_.report("E_TYPE", fn.ens_expr->line, fn.ens_expr->col,
                          ens_type.to_string(), "bool",
                          "'ens' postcondition contract must evaluate to bool");
        }
    }

    pop_scope();
}

void SemanticAnalyzer::check_test(TestDecl& test) {
    if (!test.expr) {
        return;
    }
    push_scope();
    const Type bool_t = Type::make_bool();
    const Type t = check_expr(*test.expr, &bool_t);
    if (!t.is_error() && t != bool_t) {
        diags_.report("E_TYPE", test.expr->line, test.expr->col,
                      t.to_string(), "bool",
                      "'test' assertion must evaluate to bool (e.g. 'test f(1) == 2')");
    }
    pop_scope();
}

Type SemanticAnalyzer::check_expr(Expr& expr, const Type* expected) {
    Type result = Type::make_error();

    // All expression nodes are final. Inspect the dynamic type once per node
    // instead of walking the class hierarchy for each possible expression.
    const auto& kind = typeid(expr);
    if (kind == typeid(IntLitExpr)) {
        result = Type::make_int();
    } else if (kind == typeid(FloatLitExpr)) {
        result = Type::make_float();
    } else if (kind == typeid(BoolLitExpr)) {
        result = Type::make_bool();
    } else if (kind == typeid(StrLitExpr)) {
        result = Type::make_str();
    } else if (kind == typeid(IdentExpr)) {
        auto& ident = static_cast<IdentExpr&>(expr);
        if (auto local = lookup_local(ident.name)) {
            result = *local;
        } else if (ident.name == "None") {
            if (expected && expected->kind == TypeKind::Option && expected->elem &&
                expected->elem->is_concrete()) {
                result = *expected;
            } else {
                result = Type::make_option(Type::make_unknown());
            }
        } else if (ident.name == "Some" || ident.name == "Ok" || ident.name == "Err") {
            std::string hint =
                "variant constructor '" + ident.name + "' must be called with '" + ident.name + "(...)'";
            if (pipe_stage_ctx_ == PipeStageContext::Unary) {
                hint = "call '" + ident.name +
                       "(_)' with the pipeline element '_' (CAI has no point-free function passing)";
            }
            diags_.report("E_TYPE", ident.line, ident.col, ident.name, "value expression", hint);
            result = Type::make_error();
        } else if (ident.name == "Option" || ident.name == "Result") {
            diags_.report("E_TYPE", ident.line, ident.col, ident.name, "value expression",
                          "'" + ident.name + "' is a type; construct values with " +
                              (ident.name == "Option" ? "'Some(v)' or 'None'" : "'Ok(v)' or 'Err(e)'"));
            result = Type::make_error();
        } else if (auto vit = variants_.empty() ? variants_.end() : variants_.find(ident.name);
                   vit != variants_.end()) {
            const VariantInfo& vinfo = vit->second;
            if (!is_module_visible(vinfo.module_id)) {
                diags_.report("E_NAME", ident.line, ident.col, ident.name, "visible identifier",
                              missing_import_hint("variant", ident.name, vinfo.module_id));
                result = Type::make_error();
            } else if (vinfo.payload_types.empty()) {
                ident.is_nullary_variant = true;
                ident.sum_type_name = vinfo.sum_type_name;
                ident.variant_index = vinfo.variant_index;
                result = vinfo.is_valid ? Type::make_struct(vinfo.sum_type_name) : Type::make_error();
            } else {
                std::string hint = "variant constructor '" + ident.name + "' expects " +
                                   std::to_string(vinfo.payload_types.size()) + " argument(s)";
                if (pipe_stage_ctx_ == PipeStageContext::Unary && vinfo.payload_types.size() == 1) {
                    hint = "call '" + ident.name +
                           "(_)' with the pipeline element '_' (CAI has no point-free function passing)";
                }
                diags_.report("E_TYPE", ident.line, ident.col, ident.name, "value expression", hint);
                result = Type::make_error();
            }
        } else if (auto fit = functions_.find(ident.name); fit != functions_.end() || is_builtin_fn(ident.name)) {
            if (fit != functions_.end() && !is_fn_visible(fit->second)) {
                diags_.report("E_NAME", ident.line, ident.col, ident.name, "visible identifier",
                              missing_import_hint("function", ident.name, fit->second.module_id));
                result = Type::make_error();
            } else {
                std::string hint = "function '" + ident.name + "' must be called with '(...)'";
                if (pipe_stage_ctx_ == PipeStageContext::Unary) {
                    hint = "call '" + ident.name + "(_)' with the pipeline element '_' (CAI has no point-free function passing)";
                } else if (pipe_stage_ctx_ == PipeStageContext::Fold) {
                    hint = "call '" + ident.name + "(acc, _)' with the fold accumulator 'acc' and element '_' (CAI has no point-free function passing)";
                }
                diags_.report("E_TYPE", ident.line, ident.col, ident.name, "value expression", hint);
                result = Type::make_error();
            }
        } else if (auto tit = types_.empty() ? types_.end() : types_.find(ident.name);
                   tit != types_.end()) {
            if (!is_module_visible(tit->second.module_id)) {
                diags_.report("E_NAME", ident.line, ident.col, ident.name, "visible identifier",
                              missing_import_hint("type", ident.name, tit->second.module_id));
            } else if (tit->second.is_sum) {
                diags_.report("E_TYPE", ident.line, ident.col, ident.name, "value expression",
                              "sum type '" + ident.name + "' must be constructed via a variant: " +
                                  format_sum_variants(tit->second));
            } else {
                diags_.report("E_TYPE", ident.line, ident.col, ident.name, "value expression",
                              "struct '" + ident.name + "' must be constructed with '" + ident.name + "(...)'");
            }
            result = Type::make_error();
        } else {
            std::string hint = "unknown identifier '" + ident.name + "'";
            if (ident.name == "null" || ident.name == "nil" || ident.name == "nullptr") {
                hint = "CAI has no null; use 'None' with 'Option[T]'";
            } else if (in_ens_ && pipe_stage_ctx_ == PipeStageContext::None && is_ens_return_alias(ident.name)) {
                hint = "use '_' for the return value in 'ens' postconditions (not '" + ident.name + "')";
            }
            diags_.report("E_NAME", ident.line, ident.col, ident.name, "declared variable", hint);
            result = Type::make_error();
        }
    } else if (kind == typeid(PlaceholderExpr)) {
        if (placeholder_stack_.empty()) {
            std::string hint =
                "placeholder '_' can only be used inside a pipeline stage (filter, map, sort_by, find, any, all, fold) or 'ens' postcondition";
            if (in_wildcard_match_arm_) {
                hint = "wildcard pattern '_' does not bind a variable; use the matched value or match explicit variants";
            }
            diags_.report("E_PIPE", expr.line, expr.col, "_", "variable or literal", hint);
            result = Type::make_error();
        } else {
            result = placeholder_stack_.back();
        }
    } else if (kind == typeid(ListLitExpr)) {
        result = check_list_lit(static_cast<ListLitExpr&>(expr), expected);
    } else if (kind == typeid(MapLitExpr)) {
        result = check_map_lit(static_cast<MapLitExpr&>(expr), expected);
    } else if (kind == typeid(TupleLitExpr)) {
        result = check_tuple_lit(static_cast<TupleLitExpr&>(expr), expected);
    } else if (kind == typeid(UnaryExpr)) {
        result = check_unary(static_cast<UnaryExpr&>(expr));
    } else if (kind == typeid(BinaryExpr)) {
        result = check_binary(static_cast<BinaryExpr&>(expr));
    } else if (kind == typeid(RangeExpr)) {
        result = check_range(static_cast<RangeExpr&>(expr));
    } else if (kind == typeid(CallExpr)) {
        result = check_call(static_cast<CallExpr&>(expr), expected);
    } else if (kind == typeid(IndexExpr)) {
        result = check_index(static_cast<IndexExpr&>(expr));
    } else if (kind == typeid(FieldExpr)) {
        result = check_field(static_cast<FieldExpr&>(expr));
    } else if (kind == typeid(TupleIndexExpr)) {
        result = check_tuple_index(static_cast<TupleIndexExpr&>(expr), expected);
    } else if (kind == typeid(LetExpr)) {
        result = check_let(static_cast<LetExpr&>(expr), expected);
    } else if (kind == typeid(IfExpr)) {
        result = check_if(static_cast<IfExpr&>(expr), expected);
    } else if (kind == typeid(MatchExpr)) {
        result = check_match(static_cast<MatchExpr&>(expr), expected);
    } else if (kind == typeid(TryExpr)) {
        result = check_try(static_cast<TryExpr&>(expr), expected);
    } else if (kind == typeid(PipeExpr)) {
        result = check_pipe(static_cast<PipeExpr&>(expr), expected);
    }

    expr.resolved_type = result;
    return result;
}

Type SemanticAnalyzer::check_list_lit(ListLitExpr& expr, const Type* expected) {
    const Type* expected_elem =
        (expected && expected->kind == TypeKind::List && expected->elem) ? expected->elem.get() : nullptr;

    if (expr.elements.empty()) {
        if (expected_elem && expected_elem->is_concrete()) {
            return Type::make_list(*expected_elem);
        }
        return Type::make_list(Type::make_unknown());
    }

    Type unified_elem = expected_elem ? *expected_elem : Type::make_unknown();
    bool had_error = false;

    for (auto& el : expr.elements) {
        const Type* hint = unified_elem.is_concrete() ? &unified_elem : expected_elem;
        const Type el_type = check_expr(*el, hint);
        if (el_type.is_error()) {
            had_error = true;
            continue;
        }
        auto next = unify_types(unified_elem, el_type);
        if (!next) {
            diags_.report("E_TYPE", el->line, el->col,
                          el_type.to_string(), unified_elem.to_string(),
                          "all elements in a list literal must have the same type");
            had_error = true;
        } else {
            unified_elem = std::move(*next);
        }
    }

    if (had_error) {
        return Type::make_error();
    }

    if (unified_elem.is_concrete()) {
        for (auto& el : expr.elements) {
            apply_concrete_type(*el, unified_elem);
        }
    }

    return Type::make_list(std::move(unified_elem));
}

Type SemanticAnalyzer::check_map_lit(MapLitExpr& expr, const Type* expected) {
    const Type* expected_key =
        (expected && expected->kind == TypeKind::Map && expected->key_elem) ? expected->key_elem.get() : nullptr;
    const Type* expected_val =
        (expected && expected->kind == TypeKind::Map && expected->elem) ? expected->elem.get() : nullptr;

    if (expr.entries.empty()) {
        Type k = (expected_key && expected_key->is_concrete()) ? *expected_key : Type::make_unknown();
        Type v = (expected_val && expected_val->is_concrete()) ? *expected_val : Type::make_unknown();
        return Type::make_map(std::move(k), std::move(v));
    }

    Type unified_key = expected_key ? *expected_key : Type::make_unknown();
    Type unified_val = expected_val ? *expected_val : Type::make_unknown();
    std::unordered_set<std::string> seen_const_keys;
    bool had_error = false;

    for (auto& entry : expr.entries) {
        const Type* k_hint = unified_key.is_concrete() ? &unified_key : expected_key;
        const Type* v_hint = unified_val.is_concrete() ? &unified_val : expected_val;
        const Type kt = check_expr(*entry.key, k_hint);
        const Type vt = check_expr(*entry.value, v_hint);

        if (!kt.is_error()) {
            if (auto ck = extract_const_map_key(*entry.key)) {
                if (!seen_const_keys.insert(*ck).second) {
                    diags_.report(
                        "E_TYPE", entry.key->line, entry.key->col,
                        "duplicate constant map key", "unique constant map keys",
                        "duplicate constant key in map literal; remove the duplicate entry or use 'put(m, key, val)' for sequential updates");
                    had_error = true;
                }
            }
            auto next_k = unify_types(unified_key, kt);
            if (!next_k) {
                diags_.report("E_TYPE", entry.key->line, entry.key->col,
                              kt.to_string(), unified_key.to_string(),
                              "all keys in a map literal must have the same type");
                had_error = true;
            } else {
                unified_key = std::move(*next_k);
            }
        } else {
            had_error = true;
        }

        if (!vt.is_error()) {
            auto next_v = unify_types(unified_val, vt);
            if (!next_v) {
                diags_.report("E_TYPE", entry.value->line, entry.value->col,
                              vt.to_string(), unified_val.to_string(),
                              "all values in a map literal must have the same type");
                had_error = true;
            } else {
                unified_val = std::move(*next_v);
            }
        } else {
            had_error = true;
        }
    }

    if (had_error) {
        return Type::make_error();
    }

    if (!unified_key.is_concrete()) {
        diags_.report("E_TYPE", expr.line, expr.col,
                      unified_key.to_string(), "int, str, bool, or tuple of them",
                      "cannot infer concrete key type of map literal");
        return Type::make_error();
    }
    if (!is_valid_map_key_type(unified_key)) {
        std::string hint = "map key type must be int, str, bool, or a tuple of them (got '" +
                           unified_key.to_string() + "')";
        if (type_contains_float(unified_key)) {
            hint = "float cannot be used as a map key (IEEE-754 NaN breaks strict weak ordering); use int, str, bool, or a tuple of them";
        }
        diags_.report("E_TYPE", expr.entries[0].key->line, expr.entries[0].key->col,
                      unified_key.to_string(), "int, str, bool, or tuple of them", hint);
        return Type::make_error();
    }

    for (auto& entry : expr.entries) {
        apply_concrete_type(*entry.key, unified_key);
        if (unified_val.is_concrete()) {
            apply_concrete_type(*entry.value, unified_val);
        }
    }

    return Type::make_map(std::move(unified_key), std::move(unified_val));
}

Type SemanticAnalyzer::check_tuple_lit(TupleLitExpr& expr, const Type* expected) {
    const std::vector<Type>* exp_elems =
        (expected && expected->kind == TypeKind::Tuple && expected->tuple_elems &&
         expected->tuple_elems->size() == expr.elements.size())
            ? expected->tuple_elems.get()
            : nullptr;

    std::vector<Type> elem_types;
    elem_types.reserve(expr.elements.size());
    bool had_error = false;

    for (std::size_t i = 0; i < expr.elements.size(); ++i) {
        const Type* hint = exp_elems ? &(*exp_elems)[i] : nullptr;
        Type el_t = check_expr(*expr.elements[i], hint);
        if (el_t.is_error()) {
            had_error = true;
            elem_types.push_back(Type::make_error());
            continue;
        }
        if (hint && hint->is_concrete()) {
            if (auto u = unify_types(el_t, *hint); u && *u == *hint) {
                apply_concrete_type(*expr.elements[i], *hint);
                el_t = *hint;
            }
        }
        elem_types.push_back(std::move(el_t));
    }

    if (had_error) {
        return Type::make_error();
    }
    return Type::make_tuple(std::move(elem_types));
}

Type SemanticAnalyzer::check_unary(UnaryExpr& expr) {
    const Type t = check_expr(*expr.operand);
    if (t.is_error()) {
        return Type::make_error();
    }
    if (expr.op == UnaryOp::Neg) {
        if (!t.is_numeric()) {
            diags_.report("E_TYPE", expr.line, expr.col, t.to_string(), "int or float",
                          "unary '-' requires int or float");
            return Type::make_error();
        }
        return t;
    }
    // UnaryOp::Not
    if (t.kind != TypeKind::Bool) {
        diags_.report("E_TYPE", expr.line, expr.col, t.to_string(), "bool",
                      "logical '!' requires bool (CAI has no truthy ints/lists)");
        return Type::make_error();
    }
    return Type::make_bool();
}

Type SemanticAnalyzer::check_binary(BinaryExpr& expr) {
    const Type lhs_t = check_expr(*expr.lhs);
    const Type* rhs_hint =
        ((expr.op == BinaryOp::Eq || expr.op == BinaryOp::Ne) && !lhs_t.is_error() &&
         lhs_t.kind != TypeKind::Unknown)
            ? &lhs_t
            : nullptr;
    const Type rhs_t = check_expr(*expr.rhs, rhs_hint);

    if (lhs_t.is_error() || rhs_t.is_error()) {
        return Type::make_error();
    }

    switch (expr.op) {
        case BinaryOp::Add: {
            if (lhs_t != rhs_t || (!lhs_t.is_numeric() && lhs_t.kind != TypeKind::Str)) {
                std::string hint = "'+' requires matching int, float, or str operands";
                if (lhs_t.is_numeric() && rhs_t.is_numeric() && lhs_t != rhs_t) {
                    hint = "CAI does not implicitly mix int and float";
                }
                diags_.report("E_TYPE", expr.line, expr.col,
                              lhs_t.to_string() + " + " + rhs_t.to_string(),
                              "matching int, float, or str", hint);
                return Type::make_error();
            }
            return lhs_t;
        }
        case BinaryOp::Sub:
        case BinaryOp::Mul:
        case BinaryOp::Div: {
            if (lhs_t != rhs_t || !lhs_t.is_numeric()) {
                std::string hint = std::string("'") + binary_op_symbol(expr.op) +
                                   "' requires matching int or float operands";
                if (lhs_t.is_numeric() && rhs_t.is_numeric() && lhs_t != rhs_t) {
                    hint = "CAI does not implicitly mix int and float";
                }
                diags_.report("E_TYPE", expr.line, expr.col,
                              lhs_t.to_string() + " " + binary_op_symbol(expr.op) + " " + rhs_t.to_string(),
                              "matching int or float", hint);
                return Type::make_error();
            }
            return lhs_t;
        }
        case BinaryOp::Mod: {
            if (lhs_t.kind != TypeKind::Int || rhs_t.kind != TypeKind::Int) {
                diags_.report("E_TYPE", expr.line, expr.col,
                              lhs_t.to_string() + " % " + rhs_t.to_string(),
                              "int % int", "modulo '%' requires int operands");
                return Type::make_error();
            }
            return Type::make_int();
        }
        case BinaryOp::Lt:
        case BinaryOp::Le:
        case BinaryOp::Gt:
        case BinaryOp::Ge: {
            const bool orderable = lhs_t.is_numeric() || lhs_t.kind == TypeKind::Str;
            if (lhs_t != rhs_t || !orderable) {
                diags_.report("E_TYPE", expr.line, expr.col,
                              lhs_t.to_string() + " " + binary_op_symbol(expr.op) + " " + rhs_t.to_string(),
                              "matching int, float, or str",
                              "ordering comparisons require matching int, float, or str operands");
                return Type::make_error();
            }
            return Type::make_bool();
        }
        case BinaryOp::Eq:
        case BinaryOp::Ne: {
            auto unified = unify_types(lhs_t, rhs_t);
            if (!unified) {
                diags_.report("E_TYPE", expr.line, expr.col,
                              lhs_t.to_string() + " " + binary_op_symbol(expr.op) + " " + rhs_t.to_string(),
                              "matching types",
                              "equality comparison requires operands of the same type");
                return Type::make_error();
            }
            if (!unified->is_concrete()) {
                if (contains_unknown_option_or_result(*unified)) {
                    diags_.report("E_TYPE", expr.line, expr.col,
                                  lhs_t.to_string() + " " + binary_op_symbol(expr.op) + " " + rhs_t.to_string(),
                                  "concrete type",
                                  "cannot infer concrete type parameter of '" + unified->to_string() +
                                      "' in '" + std::string(binary_op_symbol(expr.op)) + "' comparison");
                    return Type::make_error();
                }
                // Default [] == [] (or [[]] == []) preserving list nesting depth so C++20 remains well-typed
                const Type fallback = default_concrete_type(*unified);
                apply_concrete_type(*expr.lhs, fallback);
                apply_concrete_type(*expr.rhs, fallback);
            } else {
                apply_concrete_type(*expr.lhs, *unified);
                apply_concrete_type(*expr.rhs, *unified);
            }
            return Type::make_bool();
        }
        case BinaryOp::And:
        case BinaryOp::Or: {
            if (lhs_t.kind != TypeKind::Bool || rhs_t.kind != TypeKind::Bool) {
                diags_.report("E_TYPE", expr.line, expr.col,
                              lhs_t.to_string() + " " + binary_op_symbol(expr.op) + " " + rhs_t.to_string(),
                              "bool", "logical '&&' and '||' require bool operands");
                return Type::make_error();
            }
            return Type::make_bool();
        }
    }
    return Type::make_error();
}

Type SemanticAnalyzer::check_range(RangeExpr& expr) {
    const Type int_t = Type::make_int();
    const Type start_t = check_expr(*expr.start, &int_t);
    const Type end_t = check_expr(*expr.end, &int_t);
    if (start_t.is_error() || end_t.is_error()) {
        return Type::make_error();
    }
    if (start_t != int_t) {
        diags_.report("E_TYPE", expr.start->line, expr.start->col,
                      start_t.to_string(), "int",
                      "range operator 'a..b' requires int start bound");
        return Type::make_error();
    }
    if (end_t != int_t) {
        diags_.report("E_TYPE", expr.end->line, expr.end->col,
                      end_t.to_string(), "int",
                      "range operator 'a..b' requires int end bound");
        return Type::make_error();
    }
    return Type::make_list(Type::make_int());
}

Type SemanticAnalyzer::check_call(CallExpr& expr, const Type* expected) {
    // Built-in Option / Result constructors
    if (expr.callee == "None") {
        diags_.report("E_ARITY", expr.line, expr.col, std::to_string(expr.args.size()), "0 (no parentheses)",
                      "'None' takes no arguments; write 'None' without '()'");
        return Type::make_error();
    }
    if (expr.callee == "Some") {
        if (expr.args.size() != 1) {
            diags_.report("E_ARITY", expr.line, expr.col, std::to_string(expr.args.size()), "1",
                          "Some(value) expects exactly 1 argument");
            return Type::make_error();
        }
        const Type* inner_hint =
            (expected && expected->kind == TypeKind::Option && expected->elem) ? expected->elem.get() : nullptr;
        Type arg_t = check_expr(*expr.args[0], inner_hint);
        if (arg_t.is_error()) {
            return Type::make_error();
        }
        if (inner_hint && inner_hint->is_concrete()) {
            if (auto u = unify_types(arg_t, *inner_hint); u && *u == *inner_hint) {
                apply_concrete_type(*expr.args[0], *inner_hint);
                arg_t = *inner_hint;
            }
        }
        return Type::make_option(std::move(arg_t));
    }
    if (expr.callee == "Ok") {
        if (expr.args.size() != 1) {
            diags_.report("E_ARITY", expr.line, expr.col, std::to_string(expr.args.size()), "1",
                          "Ok(value) expects exactly 1 argument");
            return Type::make_error();
        }
        const Type* ok_hint =
            (expected && expected->kind == TypeKind::Result && expected->elem) ? expected->elem.get() : nullptr;
        Type err_t = (expected && expected->kind == TypeKind::Result && expected->err_elem)
                         ? *expected->err_elem
                         : Type::make_unknown();
        Type arg_t = check_expr(*expr.args[0], ok_hint);
        if (arg_t.is_error()) {
            return Type::make_error();
        }
        if (ok_hint && ok_hint->is_concrete()) {
            if (auto u = unify_types(arg_t, *ok_hint); u && *u == *ok_hint) {
                apply_concrete_type(*expr.args[0], *ok_hint);
                arg_t = *ok_hint;
            }
        }
        return Type::make_result(std::move(arg_t), std::move(err_t));
    }
    if (expr.callee == "Err") {
        if (expr.args.size() != 1) {
            diags_.report("E_ARITY", expr.line, expr.col, std::to_string(expr.args.size()), "1",
                          "Err(error) expects exactly 1 argument");
            return Type::make_error();
        }
        const Type* err_hint = (expected && expected->kind == TypeKind::Result && expected->err_elem)
                                   ? expected->err_elem.get()
                                   : nullptr;
        Type ok_t = (expected && expected->kind == TypeKind::Result && expected->elem)
                        ? *expected->elem
                        : Type::make_unknown();
        Type arg_t = check_expr(*expr.args[0], err_hint);
        if (arg_t.is_error()) {
            return Type::make_error();
        }
        if (err_hint && err_hint->is_concrete()) {
            if (auto u = unify_types(arg_t, *err_hint); u && *u == *err_hint) {
                apply_concrete_type(*expr.args[0], *err_hint);
                arg_t = *err_hint;
            }
        }
        return Type::make_result(std::move(ok_t), std::move(arg_t));
    }

    // Built-in: len(xs) -> int
    if (expr.callee == "len") {
        if (expr.args.size() != 1) {
            diags_.report("E_ARITY", expr.line, expr.col,
                          std::to_string(expr.args.size()), "1",
                          "len(x) expects exactly 1 argument of type [T], {K:V}, or str");
            return Type::make_error();
        }
        const Type arg_t = check_expr(*expr.args[0]);
        if (arg_t.is_error()) {
            return Type::make_error();
        }
        if (arg_t.kind != TypeKind::List && arg_t.kind != TypeKind::Map && arg_t.kind != TypeKind::Str) {
            std::string hint = "len(x) requires a list [T], map {K:V}, or str";
            if (arg_t.kind == TypeKind::Tuple && arg_t.tuple_elems) {
                hint = "tuple arity is fixed statically (" +
                       std::to_string(arg_t.tuple_elems->size()) +
                       " elements); 'len(x)' is only for [T], {K:V}, or str";
            }
            diags_.report("E_TYPE", expr.args[0]->line, expr.args[0]->col,
                          arg_t.to_string(), "[T], {K:V}, or str", hint);
            return Type::make_error();
        }
        if ((arg_t.kind == TypeKind::List || arg_t.kind == TypeKind::Map) && !arg_t.is_concrete()) {
            apply_concrete_type(*expr.args[0], default_concrete_type(arg_t));
        }
        return Type::make_int();
    }

    // Built-in map operations: get, has, put, del, keys
    if (expr.callee == "get") {
        if (expr.args.size() != 2) {
            diags_.report("E_ARITY", expr.line, expr.col, std::to_string(expr.args.size()), "2",
                          "get(m, key) expects exactly 2 arguments");
            return Type::make_error();
        }
        const Type* exp_val =
            (expected && expected->kind == TypeKind::Option && expected->elem) ? expected->elem.get() : nullptr;
        std::optional<Type> map_hint;
        if (exp_val && exp_val->is_concrete()) {
            map_hint = Type::make_map(Type::make_unknown(), *exp_val);
        }
        const Type m_t = check_expr(*expr.args[0], map_hint ? &*map_hint : nullptr);
        const Type* k_hint =
            (m_t.kind == TypeKind::Map && m_t.key_elem && m_t.key_elem->is_concrete())
                ? m_t.key_elem.get()
                : nullptr;
        const Type k_t = check_expr(*expr.args[1], k_hint);
        if (m_t.is_error() || k_t.is_error()) {
            return Type::make_error();
        }
        if (m_t.kind != TypeKind::Map || !m_t.key_elem || !m_t.elem) {
            std::string hint = "get(m, key) requires a map '{K:V}' as argument 1";
            if (m_t.kind == TypeKind::List || m_t.kind == TypeKind::Str) {
                hint = "use 'xs[i]' for list/str indexing; 'get(m, key)' is for maps '{K:V}'";
            }
            diags_.report("E_TYPE", expr.args[0]->line, expr.args[0]->col,
                          m_t.to_string(), "{K:V}", hint);
            return Type::make_error();
        }
        auto u_key = unify_types(*m_t.key_elem, k_t);
        if (!u_key) {
            diags_.report("E_TYPE", expr.args[1]->line, expr.args[1]->col,
                          k_t.to_string(), m_t.key_elem->to_string(),
                          "key type in 'get(m, key)' does not match map key type '" +
                              m_t.key_elem->to_string() + "'");
            return Type::make_error();
        }
        if (!u_key->is_concrete() || !is_valid_map_key_type(*u_key)) {
            std::string hint = "map key type must be int, str, bool, or a tuple of them (got '" +
                               u_key->to_string() + "')";
            if (type_contains_float(*u_key)) {
                hint = "float cannot be used as a map key (IEEE-754 NaN breaks strict weak ordering); use int, str, bool, or a tuple of them";
            }
            diags_.report("E_TYPE", expr.args[1]->line, expr.args[1]->col,
                          u_key->to_string(), "int, str, bool, or tuple of them", hint);
            return Type::make_error();
        }
        Type val_t = *m_t.elem;
        if (exp_val && exp_val->is_concrete()) {
            if (auto uv = unify_types(val_t, *exp_val); uv && *uv == *exp_val) {
                val_t = *exp_val;
            }
        }
        apply_concrete_type(*expr.args[1], *u_key);
        if (val_t.is_concrete()) {
            apply_concrete_type(*expr.args[0], Type::make_map(*u_key, val_t));
        }
        return Type::make_option(std::move(val_t));
    }
    if (expr.callee == "has") {
        if (expr.args.size() != 2) {
            diags_.report("E_ARITY", expr.line, expr.col, std::to_string(expr.args.size()), "2",
                          "has(m, key) expects exactly 2 arguments");
            return Type::make_error();
        }
        const Type m_t = check_expr(*expr.args[0]);
        const Type* k_hint =
            (m_t.kind == TypeKind::Map && m_t.key_elem && m_t.key_elem->is_concrete())
                ? m_t.key_elem.get()
                : nullptr;
        const Type k_t = check_expr(*expr.args[1], k_hint);
        if (m_t.is_error() || k_t.is_error()) {
            return Type::make_error();
        }
        if (m_t.kind != TypeKind::Map || !m_t.key_elem || !m_t.elem) {
            std::string hint = "has(m, key) requires a map '{K:V}' as argument 1";
            if (m_t.kind == TypeKind::Str) {
                hint = "use 'contains(s, needle)' for string search; 'has(m, key)' is for maps '{K:V}'";
            } else if (m_t.kind == TypeKind::List) {
                hint = "use 'xs | any == val' for list membership; 'has(m, key)' is for maps '{K:V}'";
            }
            diags_.report("E_TYPE", expr.args[0]->line, expr.args[0]->col,
                          m_t.to_string(), "{K:V}", hint);
            return Type::make_error();
        }
        auto u_key = unify_types(*m_t.key_elem, k_t);
        if (!u_key) {
            diags_.report("E_TYPE", expr.args[1]->line, expr.args[1]->col,
                          k_t.to_string(), m_t.key_elem->to_string(),
                          "key type in 'has(m, key)' does not match map key type '" +
                              m_t.key_elem->to_string() + "'");
            return Type::make_error();
        }
        if (!u_key->is_concrete() || !is_valid_map_key_type(*u_key)) {
            std::string hint = "map key type must be int, str, bool, or a tuple of them (got '" +
                               u_key->to_string() + "')";
            if (type_contains_float(*u_key)) {
                hint = "float cannot be used as a map key (IEEE-754 NaN breaks strict weak ordering); use int, str, bool, or a tuple of them";
            }
            diags_.report("E_TYPE", expr.args[1]->line, expr.args[1]->col,
                          u_key->to_string(), "int, str, bool, or tuple of them", hint);
            return Type::make_error();
        }
        Type concrete_val = m_t.elem->is_concrete() ? *m_t.elem : default_concrete_type(*m_t.elem);
        apply_concrete_type(*expr.args[0], Type::make_map(*u_key, std::move(concrete_val)));
        apply_concrete_type(*expr.args[1], *u_key);
        return Type::make_bool();
    }
    if (expr.callee == "put") {
        if (expr.args.size() != 3) {
            diags_.report("E_ARITY", expr.line, expr.col, std::to_string(expr.args.size()), "3",
                          "put(m, key, val) expects exactly 3 arguments");
            return Type::make_error();
        }
        const Type* exp_k =
            (expected && expected->kind == TypeKind::Map && expected->key_elem) ? expected->key_elem.get() : nullptr;
        const Type* exp_v =
            (expected && expected->kind == TypeKind::Map && expected->elem) ? expected->elem.get() : nullptr;
        const Type* m_hint = (expected && expected->kind == TypeKind::Map) ? expected : nullptr;
        const Type m_t = check_expr(*expr.args[0], m_hint);
        const Type* k_hint =
            (m_t.kind == TypeKind::Map && m_t.key_elem && m_t.key_elem->is_concrete())
                ? m_t.key_elem.get()
                : exp_k;
        const Type* v_hint =
            (m_t.kind == TypeKind::Map && m_t.elem && m_t.elem->is_concrete())
                ? m_t.elem.get()
                : exp_v;
        const Type k_t = check_expr(*expr.args[1], k_hint);
        const Type v_t = check_expr(*expr.args[2], v_hint);
        if (m_t.is_error() || k_t.is_error() || v_t.is_error()) {
            return Type::make_error();
        }
        if (m_t.kind != TypeKind::Map || !m_t.key_elem || !m_t.elem) {
            diags_.report("E_TYPE", expr.args[0]->line, expr.args[0]->col,
                          m_t.to_string(), "{K:V}",
                          "put(m, key, val) requires a map '{K:V}' as argument 1");
            return Type::make_error();
        }
        auto u_key = unify_types(*m_t.key_elem, k_t);
        if (!u_key) {
            diags_.report("E_TYPE", expr.args[1]->line, expr.args[1]->col,
                          k_t.to_string(), m_t.key_elem->to_string(),
                          "key type in 'put(m, key, val)' does not match map key type '" +
                              m_t.key_elem->to_string() + "'");
            return Type::make_error();
        }
        if (exp_k && exp_k->is_concrete()) {
            if (auto uk2 = unify_types(*u_key, *exp_k); uk2 && *uk2 == *exp_k) {
                u_key = *exp_k;
            }
        }
        if (!u_key->is_concrete() || !is_valid_map_key_type(*u_key)) {
            std::string hint = "map key type must be int, str, bool, or a tuple of them (got '" +
                               u_key->to_string() + "')";
            if (type_contains_float(*u_key)) {
                hint = "float cannot be used as a map key (IEEE-754 NaN breaks strict weak ordering); use int, str, bool, or a tuple of them";
            }
            diags_.report("E_TYPE", expr.args[1]->line, expr.args[1]->col,
                          u_key->to_string(), "int, str, bool, or tuple of them", hint);
            return Type::make_error();
        }
        auto u_val = unify_types(*m_t.elem, v_t);
        if (!u_val) {
            diags_.report("E_TYPE", expr.args[2]->line, expr.args[2]->col,
                          v_t.to_string(), m_t.elem->to_string(),
                          "value type in 'put(m, key, val)' does not match map value type '" +
                              m_t.elem->to_string() + "'");
            return Type::make_error();
        }
        if (exp_v && exp_v->is_concrete()) {
            if (auto uv2 = unify_types(*u_val, *exp_v); uv2 && *uv2 == *exp_v) {
                u_val = *exp_v;
            }
        }
        Type res_map = Type::make_map(*u_key, *u_val);
        apply_concrete_type(*expr.args[1], *u_key);
        if (u_val->is_concrete()) {
            apply_concrete_type(*expr.args[0], res_map);
            apply_concrete_type(*expr.args[2], *u_val);
        }
        return res_map;
    }
    if (expr.callee == "del") {
        if (expr.args.size() != 2) {
            diags_.report("E_ARITY", expr.line, expr.col, std::to_string(expr.args.size()), "2",
                          "del(m, key) expects exactly 2 arguments");
            return Type::make_error();
        }
        const Type* exp_k =
            (expected && expected->kind == TypeKind::Map && expected->key_elem) ? expected->key_elem.get() : nullptr;
        const Type* exp_v =
            (expected && expected->kind == TypeKind::Map && expected->elem) ? expected->elem.get() : nullptr;
        const Type* m_hint = (expected && expected->kind == TypeKind::Map) ? expected : nullptr;
        const Type m_t = check_expr(*expr.args[0], m_hint);
        const Type* k_hint =
            (m_t.kind == TypeKind::Map && m_t.key_elem && m_t.key_elem->is_concrete())
                ? m_t.key_elem.get()
                : exp_k;
        const Type k_t = check_expr(*expr.args[1], k_hint);
        if (m_t.is_error() || k_t.is_error()) {
            return Type::make_error();
        }
        if (m_t.kind != TypeKind::Map || !m_t.key_elem || !m_t.elem) {
            diags_.report("E_TYPE", expr.args[0]->line, expr.args[0]->col,
                          m_t.to_string(), "{K:V}",
                          "del(m, key) requires a map '{K:V}' as argument 1");
            return Type::make_error();
        }
        auto u_key = unify_types(*m_t.key_elem, k_t);
        if (!u_key) {
            diags_.report("E_TYPE", expr.args[1]->line, expr.args[1]->col,
                          k_t.to_string(), m_t.key_elem->to_string(),
                          "key type in 'del(m, key)' does not match map key type '" +
                              m_t.key_elem->to_string() + "'");
            return Type::make_error();
        }
        if (exp_k && exp_k->is_concrete()) {
            if (auto uk2 = unify_types(*u_key, *exp_k); uk2 && *uk2 == *exp_k) {
                u_key = *exp_k;
            }
        }
        if (!u_key->is_concrete() || !is_valid_map_key_type(*u_key)) {
            std::string hint = "map key type must be int, str, bool, or a tuple of them (got '" +
                               u_key->to_string() + "')";
            if (type_contains_float(*u_key)) {
                hint = "float cannot be used as a map key (IEEE-754 NaN breaks strict weak ordering); use int, str, bool, or a tuple of them";
            }
            diags_.report("E_TYPE", expr.args[1]->line, expr.args[1]->col,
                          u_key->to_string(), "int, str, bool, or tuple of them", hint);
            return Type::make_error();
        }
        Type val_t = *m_t.elem;
        if (exp_v && exp_v->is_concrete()) {
            if (auto uv = unify_types(val_t, *exp_v); uv && *uv == *exp_v) {
                val_t = *exp_v;
            }
        }
        Type res_map = Type::make_map(*u_key, std::move(val_t));
        apply_concrete_type(*expr.args[1], *u_key);
        if (res_map.is_concrete()) {
            apply_concrete_type(*expr.args[0], res_map);
        }
        return res_map;
    }
    if (expr.callee == "keys") {
        if (expr.args.size() != 1) {
            diags_.report("E_ARITY", expr.line, expr.col, std::to_string(expr.args.size()), "1",
                          "keys(m) expects exactly 1 argument of type {K:V}");
            return Type::make_error();
        }
        const Type* exp_key =
            (expected && expected->kind == TypeKind::List && expected->elem && expected->elem->is_concrete())
                ? expected->elem.get()
                : nullptr;
        const Type m_t = check_expr(*expr.args[0]);
        if (m_t.is_error()) {
            return Type::make_error();
        }
        if (m_t.kind != TypeKind::Map || !m_t.key_elem || !m_t.elem) {
            diags_.report("E_TYPE", expr.args[0]->line, expr.args[0]->col,
                          m_t.to_string(), "{K:V}",
                          "keys(m) requires a map '{K:V}'");
            return Type::make_error();
        }
        Type key_t = *m_t.key_elem;
        if (!key_t.is_concrete() && exp_key) {
            if (auto uk = unify_types(key_t, *exp_key); uk && uk->is_concrete()) {
                key_t = *uk;
            }
        }
        if (!key_t.is_concrete()) {
            diags_.report("E_TYPE", expr.args[0]->line, expr.args[0]->col,
                          m_t.to_string(), "typed {K:V}",
                          "cannot infer key type of empty map '{:}' in 'keys(m)'");
            return Type::make_error();
        }
        if (!is_valid_map_key_type(key_t)) {
            std::string hint = "map key type must be int, str, bool, or a tuple of them (got '" +
                               key_t.to_string() + "')";
            if (type_contains_float(key_t)) {
                hint = "float cannot be used as a map key (IEEE-754 NaN breaks strict weak ordering); use int, str, bool, or a tuple of them";
            }
            diags_.report("E_TYPE", expr.args[0]->line, expr.args[0]->col,
                          key_t.to_string(), "int, str, bool, or tuple of them", hint);
            return Type::make_error();
        }
        Type concrete_val = m_t.elem->is_concrete() ? *m_t.elem : default_concrete_type(*m_t.elem);
        apply_concrete_type(*expr.args[0], Type::make_map(key_t, std::move(concrete_val)));
        return Type::make_list(std::move(key_t));
    }

    // Built-in: zip(xs:[A], ys:[B]) -> [(A, B)]
    if (expr.callee == "zip") {
        if (expr.args.size() != 2) {
            diags_.report("E_ARITY", expr.line, expr.col, std::to_string(expr.args.size()), "2",
                          "zip(xs, ys) expects exactly 2 list arguments ([A], [B])");
            return Type::make_error();
        }
        std::optional<Type> hint_xs;
        std::optional<Type> hint_ys;
        const Type* exp_a = nullptr;
        const Type* exp_b = nullptr;
        if (expected && expected->kind == TypeKind::List && expected->elem &&
            expected->elem->kind == TypeKind::Tuple && expected->elem->tuple_elems &&
            expected->elem->tuple_elems->size() == 2) {
            exp_a = &(*expected->elem->tuple_elems)[0];
            exp_b = &(*expected->elem->tuple_elems)[1];
            hint_xs = Type::make_list(*exp_a);
            hint_ys = Type::make_list(*exp_b);
        }
        const Type xs_t = check_expr(*expr.args[0], hint_xs ? &*hint_xs : nullptr);
        const Type ys_t = check_expr(*expr.args[1], hint_ys ? &*hint_ys : nullptr);
        if (xs_t.is_error() || ys_t.is_error()) {
            return Type::make_error();
        }
        bool ok_lists = true;
        if (xs_t.kind != TypeKind::List || !xs_t.elem) {
            std::string hint = "zip(xs, ys) requires a list '[A]' as argument 1";
            if (xs_t.kind == TypeKind::Str) {
                hint = "zip(xs, ys) requires lists ([A], [B]); convert strings with 's | map _' first";
            }
            diags_.report("E_TYPE", expr.args[0]->line, expr.args[0]->col, xs_t.to_string(), "[A]", hint);
            ok_lists = false;
        }
        if (ys_t.kind != TypeKind::List || !ys_t.elem) {
            std::string hint = "zip(xs, ys) requires a list '[B]' as argument 2";
            if (ys_t.kind == TypeKind::Str) {
                hint = "zip(xs, ys) requires lists ([A], [B]); convert strings with 's | map _' first";
            }
            diags_.report("E_TYPE", expr.args[1]->line, expr.args[1]->col, ys_t.to_string(), "[B]", hint);
            ok_lists = false;
        }
        if (!ok_lists) {
            return Type::make_error();
        }
        Type elem_a = *xs_t.elem;
        Type elem_b = *ys_t.elem;
        if (exp_a && exp_a->is_concrete()) {
            if (auto ua = unify_types(elem_a, *exp_a); ua && *ua == *exp_a) {
                elem_a = *exp_a;
            }
        }
        if (exp_b && exp_b->is_concrete()) {
            if (auto ub = unify_types(elem_b, *exp_b); ub && *ub == *exp_b) {
                elem_b = *exp_b;
            }
        }
        if (elem_a.is_concrete()) {
            apply_concrete_type(*expr.args[0], Type::make_list(elem_a));
        }
        if (elem_b.is_concrete()) {
            apply_concrete_type(*expr.args[1], Type::make_list(elem_b));
        }
        return Type::make_list(Type::make_tuple({std::move(elem_a), std::move(elem_b)}));
    }

    // Built-in 64-bit bitwise operations on int
    if (expr.callee == "bit_and" || expr.callee == "bit_or" || expr.callee == "bit_xor" ||
        expr.callee == "shl" || expr.callee == "shr") {
        static const FnSignature sig{{Type::make_int(), Type::make_int()}, Type::make_int()};
        return check_arguments(expr, sig);
    }
    if (expr.callee == "bit_not") {
        static const FnSignature sig{{Type::make_int()}, Type::make_int()};
        return check_arguments(expr, sig);
    }

    // Use ordinary signature checking so empty lists get the same context as in user calls.
    if (expr.callee == "sub") {
        static const FnSignature sig{{Type::make_str(), Type::make_int(), Type::make_int()}, Type::make_str()};
        return check_arguments(expr, sig);
    }
    if (expr.callee == "split") {
        static const FnSignature sig{{Type::make_str(), Type::make_str()}, Type::make_list(Type::make_str())};
        return check_arguments(expr, sig);
    }
    if (expr.callee == "join") {
        static const FnSignature sig{{Type::make_list(Type::make_str()), Type::make_str()}, Type::make_str()};
        return check_arguments(expr, sig);
    }
    if (expr.callee == "contains") {
        static const FnSignature sig{{Type::make_str(), Type::make_str()}, Type::make_bool()};
        return check_arguments(expr, sig);
    }
    if (expr.callee == "parse_int") {
        static const FnSignature sig{{Type::make_str()}, Type::make_option(Type::make_int())};
        return check_arguments(expr, sig);
    }
    if (expr.callee == "parse_float") {
        static const FnSignature sig{{Type::make_str()}, Type::make_option(Type::make_float())};
        return check_arguments(expr, sig);
    }
    if (expr.callee == "to_str") {
        if (expr.args.size() != 1) {
            diags_.report("E_ARITY", expr.line, expr.col, std::to_string(expr.args.size()), "1",
                          "to_str(x) expects exactly 1 argument");
            return Type::make_error();
        }
        auto& arg = *expr.args[0];
        const Type t = check_expr(arg);
        if (t.is_error()) {
            return Type::make_error();
        }
        if (!t.is_numeric() && t.kind != TypeKind::Bool && t.kind != TypeKind::Str) {
            diags_.report("E_TYPE", arg.line, arg.col, t.to_string(), "int, float, bool or str",
                          "to_str(x) accepts int, float, bool or str; format list elements or fields explicitly");
            return Type::make_error();
        }
        return Type::make_str();
    }

    // Legacy v0.1 migration hint: range(start, end) -> start..end
    if (expr.callee == "range" && functions_.find("range") == functions_.end() &&
        types_.find("range") == types_.end()) {
        for (auto& a : expr.args) {
            if (a) (void)check_expr(*a);
        }
        diags_.report("E_NAME", expr.line, expr.col, "range", "a..b",
                      "'range(a, b)' was replaced by 'a..b' in CAI v0.2 (e.g. '0..n')");
        return Type::make_error();
    }

    // User sum-type variant constructor: Variant(arg1, arg2, ...)
    if (!variants_.empty()) {
        if (auto var_it = variants_.find(expr.callee); var_it != variants_.end()) {
            const VariantInfo& vinfo = var_it->second;
            if (!is_module_visible(vinfo.module_id)) {
                diags_.report("E_NAME", expr.line, expr.col, expr.callee, "visible variant constructor",
                              missing_import_hint("variant", expr.callee, vinfo.module_id));
                return Type::make_error();
            }
            if (vinfo.payload_types.empty()) {
                diags_.report("E_ARITY", expr.line, expr.col, std::to_string(expr.args.size()),
                              "0 (no parentheses)",
                              "variant '" + expr.callee + "' of '" + vinfo.sum_type_name +
                                  "' takes no arguments; write '" + expr.callee + "' without '()'");
                return Type::make_error();
            }
            expr.is_variant_ctor = true;
            expr.sum_type_name = vinfo.sum_type_name;
            expr.variant_index = vinfo.variant_index;
            if (expr.args.size() != vinfo.payload_types.size()) {
                diags_.report("E_ARITY", expr.line, expr.col,
                              std::to_string(expr.args.size()),
                              std::to_string(vinfo.payload_types.size()),
                              "variant '" + expr.callee + "' of '" + vinfo.sum_type_name + "' expects " +
                                  std::to_string(vinfo.payload_types.size()) + " argument(s)");
                return Type::make_error();
            }
            bool ok = vinfo.is_valid;
            for (std::size_t i = 0; i < expr.args.size(); ++i) {
                const Type& want = vinfo.payload_types[i];
                const Type got = check_expr(*expr.args[i], &want);
                if (got.is_error() || want.is_error()) {
                    ok = false;
                    continue;
                }
                auto unified = unify_types(got, want);
                if (!unified || *unified != want) {
                    diags_.report("E_TYPE", expr.args[i]->line, expr.args[i]->col,
                                  got.to_string(), want.to_string(),
                                  "argument " + std::to_string(i + 1) + " of variant '" + expr.callee +
                                      "' expects '" + want.to_string() + "'");
                    ok = false;
                } else {
                    apply_concrete_type(*expr.args[i], want);
                }
            }
            return ok ? Type::make_struct(vinfo.sum_type_name) : Type::make_error();
        }
    }

    // Positional struct constructor: TypeName(arg1, arg2, ...)
    if (!types_.empty()) {
        const auto type_it = types_.find(expr.callee);
        if (type_it != types_.end()) {
            const StructInfo& info = type_it->second;
            if (!is_module_visible(info.module_id)) {
                diags_.report("E_NAME", expr.line, expr.col, expr.callee, "visible type constructor",
                              missing_import_hint("type", expr.callee, info.module_id));
                return Type::make_error();
            }
            if (info.is_sum) {
                diags_.report("E_TYPE", expr.line, expr.col, expr.callee, "variant constructor",
                              "sum type '" + expr.callee + "' cannot be constructed directly; use a variant: " +
                                  format_sum_variants(info));
                return Type::make_error();
            }
            expr.is_struct_ctor = true;
            if (expr.args.size() != info.fields.size()) {
                diags_.report("E_ARITY", expr.line, expr.col,
                              std::to_string(expr.args.size()),
                              std::to_string(info.fields.size()),
                              "struct '" + expr.callee + "' expects " +
                                  std::to_string(info.fields.size()) + " field argument(s) (" +
                                  format_struct_fields(info, /*with_types=*/true) + ")");
                return Type::make_error();
            }
            bool ok = info.is_valid;
            for (std::size_t i = 0; i < expr.args.size(); ++i) {
                const Type& want = info.fields[i].type;
                const Type got = check_expr(*expr.args[i], &want);
                if (got.is_error() || want.is_error()) {
                    ok = false;
                    continue;
                }
                auto unified = unify_types(got, want);
                if (!unified || *unified != want) {
                    diags_.report("E_TYPE", expr.args[i]->line, expr.args[i]->col,
                                  got.to_string(), want.to_string(),
                                  "field '" + info.fields[i].name + "' (argument " + std::to_string(i + 1) +
                                      ") of struct '" + expr.callee + "' expects '" + want.to_string() + "'");
                    ok = false;
                } else {
                    apply_concrete_type(*expr.args[i], want);
                }
            }
            return ok ? Type::make_struct(expr.callee) : Type::make_error();
        }
    }

    const auto it = functions_.find(expr.callee);
    if (it == functions_.end()) {
        std::string hint = "unknown function or constructor '" + expr.callee + "'";
        if (expr.callee == "substr" || expr.callee == "substring") {
            hint += "; use 'sub(s, start, end)'";
        } else if (expr.callee == "to_string") {
            hint += "; use 'to_str(x)'";
        } else if (expr.callee == "stoi" || expr.callee == "stoll" || expr.callee == "atoi" ||
                   expr.callee == "atol" || expr.callee == "strtoll" || expr.callee == "to_int") {
            hint += "; use 'parse_int(s)' (returns Option[int])";
        } else if (expr.callee == "stod" || expr.callee == "stof" || expr.callee == "atof" ||
                   expr.callee == "strtod" || expr.callee == "to_float") {
            hint += "; use 'parse_float(s)' (returns Option[float])";
        } else if (expr.callee == "forall") {
            hint = "use pipeline 'xs | all <pred>' instead of 'forall(...)'";
        } else if (expr.callee == "exists") {
            hint = "use pipeline 'xs | any <pred>' instead of 'exists(...)'";
        } else if (expr.callee == "insert" || expr.callee == "set") {
            hint += "; use 'put(m, key, val)'";
        } else if (expr.callee == "remove" || expr.callee == "erase" || expr.callee == "delete") {
            hint += "; use 'del(m, key)'";
        } else if (expr.callee == "contains_key" || expr.callee == "has_key") {
            hint += "; use 'has(m, key)'";
        } else if (expr.callee == "sort" || expr.callee == "sorted") {
            hint = "use pipeline 'xs | sort_by _' or 'xs | sort_by <key_expr>'";
        }
        diags_.report("E_NAME", expr.line, expr.col, expr.callee, "declared function or constructor", hint);
        return Type::make_error();
    }
    if (!is_fn_visible(it->second)) {
        diags_.report("E_NAME", expr.line, expr.col, expr.callee, "visible function",
                      missing_import_hint("function", expr.callee, it->second.module_id));
        return Type::make_error();
    }
    return check_arguments(expr, it->second);
}

Type SemanticAnalyzer::check_arguments(CallExpr& expr, const FnSignature& sig) {
    if (expr.args.size() != sig.param_types.size()) {
        diags_.report("E_ARITY", expr.line, expr.col,
                      std::to_string(expr.args.size()),
                      std::to_string(sig.param_types.size()),
                      "function '" + expr.callee + "' expects " +
                          std::to_string(sig.param_types.size()) + " argument(s)");
        return Type::make_error();
    }

    bool ok = true;
    for (std::size_t i = 0; i < expr.args.size(); ++i) {
        const Type& want = sig.param_types[i];
        const Type got = check_expr(*expr.args[i], &want);
        if (got.is_error()) {
            ok = false;
            continue;
        }
        auto unified = unify_types(got, want);
        if (!unified || *unified != want) {
            std::string hint = "argument " + std::to_string(i + 1) + " of '" + expr.callee + "' has wrong type";
            if (expr.callee == "contains" && i == 0 && got.kind == TypeKind::List) {
                hint = "contains(s, needle) only accepts str; for lists use 'xs | any == x'";
            } else if (expr.callee == "contains" && i == 0 && got.kind == TypeKind::Map) {
                hint = "contains(s, needle) only accepts str; for maps use 'has(m, key)'";
            } else if ((expr.callee == "bit_and" || expr.callee == "bit_or" || expr.callee == "bit_xor" ||
                        expr.callee == "bit_not") &&
                       got.kind == TypeKind::Bool) {
                hint = "use '&&', '||', or '!' for bool; bitwise builtins operate on 64-bit int";
            }
            diags_.report("E_TYPE", expr.args[i]->line, expr.args[i]->col,
                          got.to_string(), want.to_string(), hint);
            ok = false;
        } else {
            apply_concrete_type(*expr.args[i], want);
        }
    }

    return ok ? sig.return_type : Type::make_error();
}

Type SemanticAnalyzer::check_index(IndexExpr& expr) {
    const Type tgt_t = check_expr(*expr.target);
    const Type int_t = Type::make_int();
    const Type idx_t = check_expr(*expr.index, &int_t);

    if (tgt_t.is_error() || idx_t.is_error()) {
        return Type::make_error();
    }

    if (tgt_t.kind == TypeKind::Tuple) {
        std::string hint =
            "tuples do not support '[i]' indexing; use static '.0', '.1' for tuple element access (use '[T]' for dynamic indexing)";
        if (const auto* int_idx = dynamic_cast<const IntLitExpr*>(expr.index.get());
            int_idx && int_idx->value >= 0) {
            hint = "tuples do not support '[i]' indexing; use '." + std::to_string(int_idx->value) +
                   "' for tuple element access instead of '[" + std::to_string(int_idx->value) + "]'";
        }
        diags_.report("E_TYPE", expr.line, expr.col, tgt_t.to_string(), "[T] or str", hint);
        return Type::make_error();
    }

    if (tgt_t.kind == TypeKind::Map) {
        diags_.report("E_TYPE", expr.line, expr.col, tgt_t.to_string(), "[T] or str",
                      "maps do not support 'm[k]' indexing; use 'get(m, key)' (returns Option[V], unwrap with '?' or 'match') or 'has(m, key)'");
        return Type::make_error();
    }

    if (tgt_t.kind == TypeKind::Struct) {
        if (auto it = types_.find(tgt_t.name); it != types_.end() && it->second.is_sum) {
            diags_.report("E_TYPE", expr.line, expr.col, tgt_t.to_string(), "[T] or str",
                          "sum type '" + tgt_t.name + "' does not support '[...]' indexing; inspect variants with 'match'");
            return Type::make_error();
        }
        std::string avail;
        if (auto it = types_.find(tgt_t.name); it != types_.end()) {
            avail = " (available fields: " + format_struct_fields(it->second, /*with_types=*/false) + ")";
        }
        diags_.report("E_TYPE", expr.line, expr.col, tgt_t.to_string(), "[T] or str",
                      "structs do not support '[...]' indexing; use '.field' access" + avail);
        return Type::make_error();
    }

    if (idx_t != int_t) {
        diags_.report("E_TYPE", expr.index->line, expr.index->col,
                      idx_t.to_string(), "int",
                      "index expression inside '[...]' must be int");
        return Type::make_error();
    }

    if (tgt_t.kind == TypeKind::List) {
        if (!tgt_t.is_concrete() || !tgt_t.elem) {
            diags_.report("E_TYPE", expr.target->line, expr.target->col,
                           tgt_t.to_string(), "concrete [T]",
                          "cannot index an untyped empty list '[]'");
            return Type::make_error();
        }
        return *tgt_t.elem;
    }

    if (tgt_t.kind == TypeKind::Str) {
        // Clarification #3: str[int] returns a 1-character str
        return Type::make_str();
    }

    diags_.report("E_TYPE", expr.target->line, expr.target->col,
                  tgt_t.to_string(), "[T] or str",
                  "only lists [T] and strings str support '[index]' access");
    return Type::make_error();
}

Type SemanticAnalyzer::check_field(FieldExpr& expr) {
    const Type tgt_t = check_expr(*expr.target);
    if (tgt_t.is_error()) {
        return Type::make_error();
    }

    if (tgt_t.kind == TypeKind::Struct) {
        const auto it = types_.find(tgt_t.name);
        if (it == types_.end()) {
            return Type::make_error();
        }
        if (it->second.is_sum) {
            diags_.report("E_TYPE", expr.line, expr.col,
                          "." + expr.field, "match expression",
                          "sum type '" + tgt_t.name + "' has no direct fields; destructure variants with 'match x { ... }'");
            return Type::make_error();
        }
        for (const auto& f : it->second.fields) {
            if (f.name == expr.field) {
                return f.type;
            }
        }
        diags_.report("E_TYPE", expr.line, expr.col,
                      expr.field, "field of " + tgt_t.name,
                      "struct '" + tgt_t.name + "' has no field '" + expr.field +
                          "' (available fields: " + format_struct_fields(it->second, /*with_types=*/false) + ")");
        return Type::make_error();
    }

    if (tgt_t.kind == TypeKind::Option) {
        diags_.report("E_TYPE", expr.line, expr.col, "." + expr.field, "match or '?'",
                      "Option values have no fields; unwrap with 'x?' or 'match x { Some(v) => ..., None => ... }'");
        return Type::make_error();
    }
    if (tgt_t.kind == TypeKind::Result) {
        diags_.report("E_TYPE", expr.line, expr.col, "." + expr.field, "match or '?'",
                      "Result values have no fields; unwrap with 'x?' or 'match x { Ok(v) => ..., Err(e) => ... }'");
        return Type::make_error();
    }
    if (tgt_t.kind == TypeKind::Map) {
        diags_.report("E_TYPE", expr.line, expr.col, "." + expr.field, "map built-in",
                      "maps have no fields; use 'get(m, key)', 'has(m, key)', 'put(m, key, val)', 'del(m, key)', 'keys(m)', or 'len(m)'");
        return Type::make_error();
    }

    if (tgt_t.kind == TypeKind::Tuple && tgt_t.tuple_elems) {
        const std::size_t arity = tgt_t.tuple_elems->size();
        const std::string max_idx = std::to_string(arity > 0 ? arity - 1 : 0);
        diags_.report("E_TYPE", expr.line, expr.col,
                      "." + expr.field, ".0.." + max_idx,
                      "tuples have no named fields; use '.0', '.1' element access (valid indices for '" +
                          tgt_t.to_string() + "': 0.." + max_idx + ")");
        return Type::make_error();
    }

    std::string hint = "field access '." + expr.field + "' requires a struct value";
    if ((tgt_t.kind == TypeKind::List || tgt_t.kind == TypeKind::Str) &&
        (expr.field == "len" || expr.field == "length" || expr.field == "size")) {
        hint = "use built-in 'len(x)' instead of '." + expr.field + "'";
    }
    diags_.report("E_TYPE", expr.line, expr.col, tgt_t.to_string(), "struct", hint);
    return Type::make_error();
}

Type SemanticAnalyzer::check_tuple_index(TupleIndexExpr& expr, const Type* expected) {
    const Type tgt_t = check_expr(*expr.target);
    if (tgt_t.is_error()) {
        return Type::make_error();
    }

    if (tgt_t.kind == TypeKind::Tuple && tgt_t.tuple_elems) {
        const std::size_t arity = tgt_t.tuple_elems->size();
        if (expr.index >= arity) {
            const std::string max_idx = std::to_string(arity - 1);
            diags_.report("E_TYPE", expr.line, expr.col,
                          "." + std::to_string(expr.index),
                          ".0.." + max_idx,
                          "tuple index ." + std::to_string(expr.index) + " is out of bounds for '" +
                              tgt_t.to_string() + "' (valid indices: 0.." + max_idx + ")");
            return Type::make_error();
        }

        Type elem_t = (*tgt_t.tuple_elems)[expr.index];
        if (!elem_t.is_concrete() && expected != nullptr && !expected->is_error()) {
            if (auto u = unify_types(elem_t, *expected)) {
                elem_t = std::move(*u);
            }
        }

        if (!tgt_t.is_concrete()) {
            std::vector<Type> patched = *tgt_t.tuple_elems;
            patched[expr.index] = elem_t;
            for (std::size_t j = 0; j < arity; ++j) {
                if (j != expr.index && !patched[j].is_concrete()) {
                    patched[j] = default_concrete_type(patched[j]);
                }
            }
            const Type patched_tup = Type::make_tuple(std::move(patched));
            if (patched_tup.is_concrete()) {
                apply_concrete_type(*expr.target, patched_tup);
            } else {
                concretize_tuple_siblings(*expr.target, expr.index);
            }
        }
        return elem_t;
    }

    if (tgt_t.kind == TypeKind::Struct) {
        if (auto it = types_.find(tgt_t.name); it != types_.end() && it->second.is_sum) {
            diags_.report("E_TYPE", expr.line, expr.col,
                          "." + std::to_string(expr.index), "match expression",
                          "sum type '" + tgt_t.name + "' does not support tuple indices; destructure variants with 'match x { ... }'");
            return Type::make_error();
        }
        std::string avail;
        if (auto it = types_.find(tgt_t.name); it != types_.end()) {
            avail = " (available fields: " + format_struct_fields(it->second, /*with_types=*/false) + ")";
        }
        diags_.report("E_TYPE", expr.line, expr.col,
                      "." + std::to_string(expr.index), "field of " + tgt_t.name,
                      "struct '" + tgt_t.name + "' uses named field access, not tuple indices" + avail);
        return Type::make_error();
    }

    if (tgt_t.kind == TypeKind::List || tgt_t.kind == TypeKind::Str) {
        const std::string idx_s = std::to_string(expr.index);
        diags_.report("E_TYPE", expr.line, expr.col,
                      "." + idx_s, "[" + idx_s + "]",
                      "lists and strings use '[i]' indexing (e.g. 'xs[" + idx_s + "]'); '." + idx_s +
                          "' is only for tuples");
        return Type::make_error();
    }

    diags_.report("E_TYPE", expr.line, expr.col,
                  tgt_t.to_string(), "tuple (T1, T2, ...)",
                  "tuple element access '." + std::to_string(expr.index) + "' requires a tuple type");
    return Type::make_error();
}

Type SemanticAnalyzer::check_let(LetExpr& expr, const Type* expected) {
    if (!variants_.empty()) {
        if (auto vit = variants_.find(expr.name); vit != variants_.end() && is_module_visible(vit->second.module_id)) {
            diags_.report("E_NAME", expr.line, expr.col, expr.name, "variable name",
                          "'let' variable '" + expr.name + "' cannot shadow variant constructor of sum type '" +
                              vit->second.sum_type_name + "'");
            return Type::make_error();
        }
    }

    const Type val_t = check_expr(*expr.value);
    if (!val_t.is_error() && !val_t.is_concrete()) {
        std::string hint = "cannot infer concrete type of '" + val_t.to_string() + "' in 'let " + expr.name + "'";
        if (val_t.kind == TypeKind::List) {
            hint = "cannot infer element type of empty list '[]' in 'let " + expr.name + "'";
        } else if (val_t.kind == TypeKind::Map) {
            hint = "cannot infer key/value type of '" + val_t.to_string() + "' in 'let " +
                   expr.name + "' (initialize with '{k: v}' or 'put({:}, k, v)')";
        } else if (val_t.kind == TypeKind::Option || val_t.kind == TypeKind::Result) {
            hint = "cannot infer concrete type parameter of '" + val_t.to_string() + "' in 'let " +
                   expr.name + "' (return it from a typed function or unify with a concrete value)";
        }
        diags_.report("E_TYPE", expr.value->line, expr.value->col,
                      val_t.to_string(), "concrete type", hint);
        return Type::make_error();
    }

    push_scope();
    define_local(expr.name, val_t);
    const Type body_t = check_expr(*expr.body, expected);
    pop_scope();

    return body_t;
}

Type SemanticAnalyzer::check_if(IfExpr& expr, const Type* expected) {
    const Type bool_t = Type::make_bool();
    const Type cond_t = check_expr(*expr.cond, &bool_t);
    if (!cond_t.is_error() && cond_t != bool_t) {
        diags_.report("E_TYPE", expr.cond->line, expr.cond->col,
                      cond_t.to_string(), "bool",
                      "'if' condition must evaluate to bool");
    }

    const Type then_t = check_expr(*expr.then_branch, expected);
    const Type* else_hint = then_t.is_concrete() ? &then_t : expected;
    const Type else_t = check_expr(*expr.else_branch, else_hint);

    if (then_t.is_error() || else_t.is_error()) {
        return Type::make_error();
    }

    auto unified = unify_types(then_t, else_t);
    if (!unified) {
        diags_.report("E_TYPE", expr.else_branch->line, expr.else_branch->col,
                      else_t.to_string(), then_t.to_string(),
                      "'then' and 'else' branches of 'if' must produce the same type");
        return Type::make_error();
    }

    if (unified->is_concrete()) {
        apply_concrete_type(*expr.then_branch, *unified);
        apply_concrete_type(*expr.else_branch, *unified);
    }

    return *unified;
}

Type SemanticAnalyzer::check_match(MatchExpr& expr, const Type* expected) {
    const Type scrut_t = check_expr(*expr.scrutinee);
    if (scrut_t.is_error()) {
        return Type::make_error();
    }
    if (!scrut_t.is_concrete()) {
        diags_.report("E_TYPE", expr.scrutinee->line, expr.scrutinee->col,
                      scrut_t.to_string(), "concrete sum type, Option[T], or Result[T, E]",
                      "cannot infer full type of match scrutinee '" + scrut_t.to_string() + "'");
        return Type::make_error();
    }

    struct ArmSpec {
        std::string name;
        std::vector<Type> payload_types;
    };
    std::vector<ArmSpec> specs;
    std::string sum_display = scrut_t.to_string();

    if (scrut_t.kind == TypeKind::Option && scrut_t.elem) {
        specs.push_back(ArmSpec{"Some", {*scrut_t.elem}});
        specs.push_back(ArmSpec{"None", {}});
    } else if (scrut_t.kind == TypeKind::Result && scrut_t.elem && scrut_t.err_elem) {
        specs.push_back(ArmSpec{"Ok", {*scrut_t.elem}});
        specs.push_back(ArmSpec{"Err", {*scrut_t.err_elem}});
    } else if (scrut_t.kind == TypeKind::Struct) {
        auto it = types_.find(scrut_t.name);
        if (it == types_.end()) {
            return Type::make_error();
        }
        if (!it->second.is_sum) {
            diags_.report("E_MATCH", expr.scrutinee->line, expr.scrutinee->col,
                          scrut_t.to_string(), "sum type, Option[T], or Result[T, E]",
                          "'match' is only for sum types, Option[T], and Result[T, E]; access struct fields with '.field'");
            return Type::make_error();
        }
        for (const auto& v : it->second.variants) {
            specs.push_back(ArmSpec{v.name, v.payload_types});
        }
    } else {
        std::string hint =
            "'match' is only for sum types, Option[T], and Result[T, E]; use 'if ... then ... else ...' for scalar values";
        if (scrut_t.kind == TypeKind::Tuple) {
            hint = "'match' is only for sum types, Option[T], and Result[T, E]; access tuple elements with '.0', '.1'";
        } else if (scrut_t.kind == TypeKind::Map) {
            hint = "'match' is only for sum types, Option[T], and Result[T, E]; look up map entries with 'match get(m, key) { Some(v) => ..., None => ... }'";
        }
        diags_.report("E_MATCH", expr.scrutinee->line, expr.scrutinee->col,
                      scrut_t.to_string(), "sum type, Option[T], or Result[T, E]", hint);
        return Type::make_error();
    }

    std::string valid_variant_list;
    for (std::size_t i = 0; i < specs.size(); ++i) {
        if (i > 0) valid_variant_list += ", ";
        valid_variant_list += specs[i].name;
        if (!specs[i].payload_types.empty()) {
            valid_variant_list += "(...)";
        }
    }

    std::vector<bool> covered(specs.size(), false);
    auto all_covered = [&]() -> bool {
        for (bool c : covered) {
            if (!c) return false;
        }
        return true;
    };

    bool wildcard_seen = false;
    bool had_error = false;
    Type unified_arm = expected ? *expected : Type::make_unknown();

    for (auto& arm : expr.arms) {
        const auto& pat = arm.pattern;
        if (wildcard_seen || all_covered()) {
            const std::string pat_desc = pat.is_wildcard ? "_" : pat.variant_name;
            diags_.report("E_MATCH", pat.line, pat.col, pat_desc, "reachable match arm",
                          "unreachable match arm '" + pat_desc + "': all variants of '" +
                              sum_display + "' are already covered");
            had_error = true;
            continue;
        }

        push_scope();
        const ValueScopeGuard<bool> wild_guard(in_wildcard_match_arm_, pat.is_wildcard);

        if (pat.is_wildcard) {
            wildcard_seen = true;
            for (std::size_t i = 0; i < covered.size(); ++i) {
                covered[i] = true;
            }
        } else {
            std::size_t matched_idx = specs.size();
            for (std::size_t i = 0; i < specs.size(); ++i) {
                if (specs[i].name == pat.variant_name) {
                    matched_idx = i;
                    break;
                }
            }
            if (matched_idx == specs.size()) {
                diags_.report("E_MATCH", pat.line, pat.col, pat.variant_name,
                              valid_variant_list + ", or '_'",
                              "'" + pat.variant_name + "' is not a variant of '" + sum_display +
                                  "' (expected " + valid_variant_list + ", or '_')");
                had_error = true;
                pop_scope();
                continue;
            }
            if (covered[matched_idx]) {
                diags_.report("E_MATCH", pat.line, pat.col, pat.variant_name, "uncovered variant",
                              "unreachable duplicate match arm for variant '" + pat.variant_name + "'");
                had_error = true;
                pop_scope();
                continue;
            }

            covered[matched_idx] = true;
            arm.resolved_variant_index = matched_idx;
            const auto& payload_types = specs[matched_idx].payload_types;

            if (payload_types.empty()) {
                if (pat.has_parens || !pat.bindings.empty()) {
                    diags_.report("E_ARITY", pat.line, pat.col,
                                  std::to_string(pat.bindings.size()), "0 (no parentheses)",
                                  "variant '" + pat.variant_name + "' takes no arguments; write '" +
                                      pat.variant_name + " => ...' without '()'");
                    had_error = true;
                }
            } else {
                if (pat.bindings.size() != payload_types.size()) {
                    diags_.report("E_ARITY", pat.line, pat.col,
                                  std::to_string(pat.bindings.size()),
                                  std::to_string(payload_types.size()),
                                  "variant pattern '" + pat.variant_name + "' expects " +
                                      std::to_string(payload_types.size()) + " binding(s)");
                    had_error = true;
                } else {
                    std::unordered_set<std::string> seen_binds;
                    for (std::size_t bi = 0; bi < pat.bindings.size(); ++bi) {
                        const std::string& bname = pat.bindings[bi];
                        if (bname == "_") {
                            continue;
                        }
                        const int bline = (bi < pat.binding_lines.size()) ? pat.binding_lines[bi] : pat.line;
                        const int bcol = (bi < pat.binding_cols.size()) ? pat.binding_cols[bi] : pat.col;
                        if (is_reserved_type_or_variant(bname)) {
                            diags_.report("E_NAME", bline, bcol, bname, "binding name",
                                          "'" + bname + "' is a reserved built-in type or variant name");
                            had_error = true;
                            continue;
                        }
                        if (!variants_.empty()) {
                            if (auto vit = variants_.find(bname); vit != variants_.end() && is_module_visible(vit->second.module_id)) {
                                diags_.report("E_NAME", bline, bcol, bname, "binding name",
                                              "match binding '" + bname +
                                                  "' cannot shadow variant constructor of sum type '" +
                                                  vit->second.sum_type_name + "'");
                                had_error = true;
                                continue;
                            }
                        }
                        if (!seen_binds.insert(bname).second) {
                            diags_.report("E_NAME", bline, bcol, bname, "unique binding name",
                                          "duplicate pattern binding '" + bname + "' in match arm");
                            had_error = true;
                            continue;
                        }
                        define_local(bname, payload_types[bi]);
                    }
                }
            }
        }

        const Type* arm_hint = unified_arm.is_concrete() ? &unified_arm : expected;
        const Type arm_t = check_expr(*arm.body, arm_hint);
        pop_scope();

        if (arm_t.is_error()) {
            had_error = true;
            continue;
        }
        auto next_u = unify_types(unified_arm, arm_t);
        if (!next_u) {
            diags_.report("E_TYPE", arm.body->line, arm.body->col,
                          arm_t.to_string(), unified_arm.to_string(),
                          "all arms of 'match' must produce the same type");
            had_error = true;
        } else {
            unified_arm = std::move(*next_u);
        }
    }

    if (!all_covered()) {
        std::string missing;
        for (std::size_t i = 0; i < specs.size(); ++i) {
            if (!covered[i]) {
                if (!missing.empty()) missing += ", ";
                missing += "'" + specs[i].name;
                if (!specs[i].payload_types.empty()) {
                    missing += "(";
                    for (std::size_t k = 0; k < specs[i].payload_types.size(); ++k) {
                        if (k > 0) missing += ", ";
                        missing += specs[i].payload_types[k].to_string();
                    }
                    missing += ")";
                }
                missing += "'";
            }
        }
        diags_.report("E_MATCH", expr.line, expr.col, "non-exhaustive match", "exhaustive match arms",
                      "non-exhaustive 'match' on '" + sum_display + "': missing variant(s) " +
                          missing + " (or add '_ => ...')");
        return Type::make_error();
    }

    if (had_error) {
        return Type::make_error();
    }

    if (unified_arm.is_concrete()) {
        for (auto& arm : expr.arms) {
            if (arm.body) {
                apply_concrete_type(*arm.body, unified_arm);
            }
        }
    }
    return unified_arm;
}

Type SemanticAnalyzer::check_try(TryExpr& expr, const Type* expected) {
    if (!current_body_fn_) {
        if (in_req_ || in_ens_) {
            diags_.report("E_TYPE", expr.line, expr.col, "?", "match expression",
                          "'?' error propagation cannot be used inside 'req' or 'ens' contracts; use 'match'");
        } else {
            diags_.report("E_TYPE", expr.line, expr.col, "?", "Option/Result function body",
                          "'?' error propagation can only be used inside a 'fn' body returning 'Option[T]' or 'Result[T, E]'");
        }
        return Type::make_error();
    }

    const Type& fn_ret = current_body_fn_->return_type;
    std::optional<Type> op_hint;
    if (fn_ret.kind == TypeKind::Option) {
        op_hint = Type::make_option((expected && !expected->is_error()) ? *expected : Type::make_unknown());
    } else if (fn_ret.kind == TypeKind::Result && fn_ret.err_elem) {
        op_hint = Type::make_result((expected && !expected->is_error()) ? *expected : Type::make_unknown(),
                                    *fn_ret.err_elem);
    }

    const Type op_t = check_expr(*expr.operand, op_hint ? &*op_hint : nullptr);
    if (op_t.is_error()) {
        return Type::make_error();
    }

    if (op_t.kind == TypeKind::Option && op_t.elem) {
        if (fn_ret.kind != TypeKind::Option) {
            std::string hint = "'?' on 'Option' requires enclosing function '" + current_body_fn_->name +
                               "' to return 'Option[...]', got '" + fn_ret.to_string() +
                               "' (use 'match' to handle 'None')";
            if (fn_ret.kind == TypeKind::Result) {
                hint = "'?' on '" + op_t.to_string() + "' cannot propagate into '" + fn_ret.to_string() +
                       "'; convert with 'match x { Some(v) => ..., None => Err(...) }'";
            }
            diags_.report("E_TYPE", expr.line, expr.col, op_t.to_string(), fn_ret.to_string(), hint);
            return Type::make_error();
        }
        if (!op_t.elem->is_concrete()) {
            diags_.report("E_TYPE", expr.operand->line, expr.operand->col,
                          op_t.to_string(), "concrete Option[T]",
                          "cannot infer unwrapped type of '" + op_t.to_string() + "' in '?' expression");
            return Type::make_error();
        }
        apply_concrete_type(*expr.operand, op_t);
        return *op_t.elem;
    }

    if (op_t.kind == TypeKind::Result && op_t.elem && op_t.err_elem) {
        if (fn_ret.kind != TypeKind::Result || !fn_ret.err_elem) {
            std::string hint = "'?' on 'Result' requires enclosing function '" + current_body_fn_->name +
                               "' to return 'Result[..., E]', got '" + fn_ret.to_string() +
                               "' (use 'match' to handle 'Err')";
            if (fn_ret.kind == TypeKind::Option) {
                hint = "'?' on '" + op_t.to_string() + "' cannot propagate into '" + fn_ret.to_string() +
                       "'; convert with 'match x { Ok(v) => ..., Err(_) => None }'";
            }
            diags_.report("E_TYPE", expr.line, expr.col, op_t.to_string(), fn_ret.to_string(), hint);
            return Type::make_error();
        }
        auto u_err = unify_types(*op_t.err_elem, *fn_ret.err_elem);
        if (!u_err || *u_err != *fn_ret.err_elem) {
            diags_.report("E_TYPE", expr.line, expr.col,
                          op_t.err_elem->to_string(), fn_ret.err_elem->to_string(),
                          "'?' error type '" + op_t.err_elem->to_string() +
                              "' does not match enclosing function error type '" +
                              fn_ret.err_elem->to_string() + "'");
            return Type::make_error();
        }
        if (!op_t.elem->is_concrete()) {
            diags_.report("E_TYPE", expr.operand->line, expr.operand->col,
                          op_t.to_string(), "concrete Result[T, " + fn_ret.err_elem->to_string() + "]",
                          "cannot infer unwrapped Ok type of '" + op_t.to_string() + "' in '?' expression");
            return Type::make_error();
        }
        const Type concrete_op = Type::make_result(*op_t.elem, *fn_ret.err_elem);
        apply_concrete_type(*expr.operand, concrete_op);
        return *op_t.elem;
    }

    diags_.report("E_TYPE", expr.line, expr.col,
                  op_t.to_string(), "Option[T] or Result[T, E]",
                  "'?' operator requires an 'Option[T]' or 'Result[T, E]' operand");
    return Type::make_error();
}

Type SemanticAnalyzer::check_pipe(PipeExpr& expr, const Type* expected) {
    Type cur_t = check_expr(*expr.source);
    if (cur_t.is_error()) {
        return Type::make_error();
    }

    for (std::size_t i = 0; i < expr.stages.size(); ++i) {
        PipeStage& st = expr.stages[i];
        if (i > 0 && expr.stages[i - 1].kind == StageKind::Fold) {
            diags_.report(
                "E_PIPE",
                st.line,
                st.col,
                stage_kind_name(st.kind),
                "end of pipeline",
                "'fold' is a terminal reduction stage; wrap '(... | fold(...) ...)' in parentheses if piping a sequence result");
            return Type::make_error();
        }
        if (i > 0 && expr.stages[i - 1].kind == StageKind::Find) {
            diags_.report(
                "E_PIPE",
                st.line,
                st.col,
                stage_kind_name(st.kind),
                "end of pipeline",
                "'find' is a terminal stage returning 'Option[T]'; unwrap with '?' or 'match' instead of piping directly");
            return Type::make_error();
        }
        const bool is_str_stream = (cur_t.kind == TypeKind::Str);
        const bool is_list_stream = (cur_t.kind == TypeKind::List && cur_t.elem != nullptr);

        if (!is_list_stream && !is_str_stream) {
            std::string hint = std::string("pipeline stage '") + stage_kind_name(st.kind) +
                               "' requires a list [T] or str input (previous stage already reduced to a scalar)";
            if (cur_t.kind == TypeKind::Map) {
                hint = "maps cannot be piped directly; iterate keys in sorted order with 'keys(m) | ...' (and look up values with 'get(m, _)')";
            }
            diags_.report("E_PIPE", st.line, st.col, cur_t.to_string(), "[T] or str", hint);
            return Type::make_error();
        }

        // Handle untyped empty list '[] | count' cleanly, while rejecting ambiguous '[] | sum'
        if (is_list_stream && !cur_t.elem->is_concrete()) {
            if (st.kind == StageKind::Count && i + 1 == expr.stages.size()) {
                const Type fallback = default_concrete_type(cur_t);
                apply_concrete_type(*expr.source, fallback);
                cur_t = fallback;
            } else if (expected && expected->kind == TypeKind::List && expected->is_concrete() &&
                       (st.kind == StageKind::Filter || st.kind == StageKind::SortBy)) {
                apply_concrete_type(*expr.source, *expected);
                cur_t = *expected;
            } else if (expected && expected->kind == TypeKind::Option && expected->elem &&
                       expected->elem->is_concrete() && st.kind == StageKind::Find &&
                       i + 1 == expr.stages.size()) {
                const Type list_exp = Type::make_list(*expected->elem);
                apply_concrete_type(*expr.source, list_exp);
                cur_t = list_exp;
            } else {
                diags_.report("E_TYPE", expr.source->line, expr.source->col,
                              cur_t.to_string(), "typed [T]",
                              "cannot infer element type of empty list '[]' entering stage '" +
                                  std::string(stage_kind_name(st.kind)) + "'");
                return Type::make_error();
            }
        }

        const Type elem_t = is_str_stream ? Type::make_str() : *cur_t.elem;
        st.elem_in_type = elem_t;

        // Guard against accidental '_' on RHS of an operator section such as 'map -_'
        if (st.is_op_section && st.arg) {
            const auto* bin = dynamic_cast<const BinaryExpr*>(st.arg.get());
            if (bin && bin->rhs && contains_placeholder(*bin->rhs)) {
                std::string hint = "operator shorthand already uses '_' as left operand; write explicit '_' expression without leading operator";
                if (bin->op == BinaryOp::Sub) {
                    hint = "leading '-' in pipeline stage is subtraction (_ - rhs); write 'map (-_)' or 'map *-1' to negate elements";
                }
                diags_.report("E_PIPE", bin->rhs->line, bin->rhs->col, "_", "operand without '_'", hint);
                return Type::make_error();
            }
        }

        switch (st.kind) {
            case StageKind::Filter:
            case StageKind::Find:
            case StageKind::Any:
            case StageKind::All: {
                placeholder_stack_.push_back(elem_t);
                const Type bool_t = Type::make_bool();
                Type pred_t = Type::make_error();
                {
                    const ValueScopeGuard<PipeStageContext> stage_guard(pipe_stage_ctx_, PipeStageContext::Unary);
                    pred_t = check_expr(*st.arg, &bool_t);
                }
                placeholder_stack_.pop_back();
                if (pred_t.is_error()) {
                    return Type::make_error();
                }
                if (pred_t != bool_t) {
                    diags_.report("E_TYPE", st.arg->line, st.arg->col,
                                  pred_t.to_string(), "bool",
                                  std::string("'") + stage_kind_name(st.kind) +
                                      "' stage predicate must evaluate to bool");
                    return Type::make_error();
                }
                if (st.kind == StageKind::Filter) {
                    st.stage_out_type = Type::make_list(elem_t);
                } else if (st.kind == StageKind::Find) {
                    st.stage_out_type = Type::make_option(elem_t);
                } else {
                    st.stage_out_type = Type::make_bool();
                }
                break;
            }
            case StageKind::SortBy: {
                placeholder_stack_.push_back(elem_t);
                Type key_t = Type::make_error();
                {
                    const ValueScopeGuard<PipeStageContext> stage_guard(pipe_stage_ctx_, PipeStageContext::Unary);
                    key_t = check_expr(*st.arg);
                }
                placeholder_stack_.pop_back();
                if (key_t.is_error()) {
                    return Type::make_error();
                }
                if (!key_t.is_concrete() || !is_valid_sort_key_type(key_t)) {
                    diags_.report("E_TYPE", st.arg->line, st.arg->col,
                                  key_t.to_string(), "int, float, str, bool, or tuple of them",
                                  "'sort_by' key must be int, float, str, bool, or a tuple of them (e.g. 'sort_by _', 'sort_by _.score', or 'sort_by (_.a, _.b)')");
                    return Type::make_error();
                }
                st.stage_out_type = Type::make_list(elem_t);
                break;
            }
            case StageKind::Map: {
                placeholder_stack_.push_back(elem_t);
                const Type* map_elem_hint =
                    (i + 1 == expr.stages.size() && expected && expected->kind == TypeKind::List && expected->elem)
                        ? expected->elem.get()
                        : nullptr;
                Type mapped_t = Type::make_error();
                {
                    const ValueScopeGuard<PipeStageContext> stage_guard(pipe_stage_ctx_, PipeStageContext::Unary);
                    mapped_t = check_expr(*st.arg, map_elem_hint);
                }
                placeholder_stack_.pop_back();
                if (mapped_t.is_error()) {
                    return Type::make_error();
                }
                if (!mapped_t.is_concrete()) {
                    diags_.report("E_TYPE", st.arg->line, st.arg->col,
                                  mapped_t.to_string(), "concrete type",
                                  "cannot infer output element type of 'map' stage");
                    return Type::make_error();
                }
                apply_concrete_type(*st.arg, mapped_t);
                st.stage_out_type = Type::make_list(mapped_t);
                break;
            }
            case StageKind::Sum:
            case StageKind::Min:
            case StageKind::Max: {
                if (!elem_t.is_numeric()) {
                    diags_.report("E_TYPE", st.line, st.col,
                                  cur_t.to_string(), "[int] or [float]",
                                  std::string("'") + stage_kind_name(st.kind) +
                                      "' requires a numeric list ([int] or [float])");
                    return Type::make_error();
                }
                st.stage_out_type = elem_t;
                break;
            }
            case StageKind::Count: {
                st.stage_out_type = Type::make_int();
                break;
            }
            case StageKind::Fold: {
                const Type* init_hint = (i + 1 == expr.stages.size()) ? expected : nullptr;
                const Type init_t = check_expr(*st.init_expr, init_hint);
                if (init_t.is_error()) {
                    return Type::make_error();
                }
                const bool init_was_concrete = init_t.is_concrete();
                if (!init_was_concrete && init_t.kind != TypeKind::Map) {
                    std::string hint = "cannot infer concrete type of '" + init_t.to_string() + "' in 'fold(init)'";
                    if (init_t.kind == TypeKind::List) {
                        hint = "cannot infer element type of empty list '[]' in 'fold(init)'";
                    }
                    diags_.report("E_TYPE", st.init_expr->line, st.init_expr->col,
                                  init_t.to_string(), "concrete type", hint);
                    return Type::make_error();
                }
                if (init_was_concrete) {
                    apply_concrete_type(*st.init_expr, init_t);
                }

                const std::size_t errs_before = diags_.size();
                push_scope();
                define_local("acc", init_t);
                placeholder_stack_.push_back(elem_t);
                Type body_t = Type::make_error();
                {
                    const ValueScopeGuard<PipeStageContext> stage_guard(pipe_stage_ctx_, PipeStageContext::Fold);
                    body_t = check_expr(*st.arg, init_was_concrete ? &init_t : init_hint);
                }
                placeholder_stack_.pop_back();
                pop_scope();

                if (body_t.is_error()) {
                    return Type::make_error();
                }
                auto unified = unify_types(body_t, init_t);
                if (!unified || (init_was_concrete && *unified != init_t)) {
                    diags_.report("E_TYPE", st.arg->line, st.arg->col,
                                  body_t.to_string(), init_t.to_string(),
                                  "'fold' body type must match initial accumulator type '" +
                                      init_t.to_string() + "'");
                    return Type::make_error();
                }
                if (!unified->is_concrete()) {
                    diags_.report("E_TYPE", st.init_expr->line, st.init_expr->col,
                                  init_t.to_string(), "concrete type",
                                  "cannot infer concrete type of '" + init_t.to_string() + "' in 'fold(init)'");
                    return Type::make_error();
                }
                apply_concrete_type(*st.init_expr, *unified);
                if (!init_was_concrete && diags_.size() == errs_before) {
                    // Re-check fold body under the concrete map accumulator type so every 'acc' node is concrete.
                    push_scope();
                    define_local("acc", *unified);
                    placeholder_stack_.push_back(elem_t);
                    {
                        const ValueScopeGuard<PipeStageContext> stage_guard(pipe_stage_ctx_, PipeStageContext::Fold);
                        (void)check_expr(*st.arg, &*unified);
                    }
                    placeholder_stack_.pop_back();
                    pop_scope();
                }
                apply_concrete_type(*st.arg, *unified);
                st.stage_out_type = *unified;
                break;
            }
        }

        cur_t = st.stage_out_type;
    }

    return cur_t;
}

} // namespace cai
