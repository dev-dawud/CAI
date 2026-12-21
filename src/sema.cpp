#include "sema.h"

#include <unordered_set>
#include <utility>

namespace cai {

SemanticAnalyzer::SemanticAnalyzer(DiagBag& diags) noexcept : diags_(diags) {}

void SemanticAnalyzer::push_scope() {
    scopes_.emplace_back();
}

void SemanticAnalyzer::pop_scope() {
    if (!scopes_.empty()) {
        scopes_.pop_back();
    }
}

void SemanticAnalyzer::define_local(const std::string& name, Type type) {
    if (scopes_.empty()) {
        push_scope();
    }
    scopes_.back()[name] = std::move(type);
}

std::optional<Type> SemanticAnalyzer::lookup_local(std::string_view name) const {
    const std::string key(name);
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        auto found = it->find(key);
        if (found != it->end()) {
            return found->second;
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
    return a;
}

Type SemanticAnalyzer::default_concrete_type(const Type& t) {
    if (t.kind == TypeKind::List && t.elem) {
        return Type::make_list(default_concrete_type(*t.elem));
    }
    if (t.kind == TypeKind::Unknown) {
        return Type::make_int();
    }
    return t;
}

void SemanticAnalyzer::apply_concrete_type(Expr& expr, const Type& concrete) {
    if (!concrete.is_concrete() || expr.resolved_type.is_concrete()) {
        return;
    }
    if (auto* list_lit = dynamic_cast<ListLitExpr*>(&expr)) {
        if (concrete.kind == TypeKind::List && concrete.elem) {
            list_lit->resolved_type = concrete;
            for (auto& el : list_lit->elements) {
                if (el) {
                    apply_concrete_type(*el, *concrete.elem);
                }
            }
        }
    } else if (auto* if_expr = dynamic_cast<IfExpr*>(&expr)) {
        if_expr->resolved_type = concrete;
        if (if_expr->then_branch) apply_concrete_type(*if_expr->then_branch, concrete);
        if (if_expr->else_branch) apply_concrete_type(*if_expr->else_branch, concrete);
    } else if (auto* let_expr = dynamic_cast<LetExpr*>(&expr)) {
        let_expr->resolved_type = concrete;
        if (let_expr->body) apply_concrete_type(*let_expr->body, concrete);
    } else if (auto* pipe_expr = dynamic_cast<PipeExpr*>(&expr)) {
        // E.g. '[] | filter >0' or '[] | map ...' receiving concrete output list type
        if (concrete.kind == TypeKind::List && !pipe_expr->stages.empty()) {
            pipe_expr->resolved_type = concrete;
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
    if (const auto* let_e = dynamic_cast<const LetExpr*>(&expr)) {
        return (let_e->value && contains_placeholder(*let_e->value)) ||
               (let_e->body && contains_placeholder(*let_e->body));
    }
    if (const auto* if_e = dynamic_cast<const IfExpr*>(&expr)) {
        return (if_e->cond && contains_placeholder(*if_e->cond)) ||
               (if_e->then_branch && contains_placeholder(*if_e->then_branch)) ||
               (if_e->else_branch && contains_placeholder(*if_e->else_branch));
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

bool SemanticAnalyzer::analyze(Program& program) {
    functions_.clear();
    scopes_.clear();
    placeholder_stack_.clear();

    register_functions(program);
    for (auto& fn : program.functions) {
        check_function(fn);
    }
    for (auto& test : program.tests) {
        check_test(test);
    }
    return !diags_.has_errors();
}

void SemanticAnalyzer::register_functions(const Program& program) {
    for (const auto& fn : program.functions) {
        if (fn.name == "len") {
            diags_.report("E_NAME", fn.line, fn.col, fn.name, "unique function name",
                          "'" + fn.name + "' is a reserved built-in function");
            continue;
        }
        if (functions_.find(fn.name) != functions_.end()) {
            diags_.report("E_NAME", fn.line, fn.col, fn.name, "unique function name",
                          "duplicate definition of function '" + fn.name + "'");
            continue;
        }
        FnSignature sig;
        sig.return_type = fn.return_type;
        sig.line = fn.line;
        sig.col = fn.col;
        for (const auto& p : fn.params) {
            sig.param_types.push_back(p.type);
        }
        functions_.emplace(fn.name, std::move(sig));
    }
}

void SemanticAnalyzer::check_function(FnDecl& fn) {
    push_scope();
    std::unordered_set<std::string> seen_params;
    for (const auto& p : fn.params) {
        if (!seen_params.insert(p.name).second) {
            diags_.report("E_NAME", p.line, p.col, p.name, "unique parameter",
                          "duplicate parameter name '" + p.name + "' in function '" + fn.name + "'");
        }
        define_local(p.name, p.type);
    }

    if (fn.req_expr) {
        const Type bool_t = Type::make_bool();
        const Type req_type = check_expr(*fn.req_expr, &bool_t);
        if (!req_type.is_error() && req_type != bool_t) {
            diags_.report("E_TYPE", fn.req_expr->line, fn.req_expr->col,
                          req_type.to_string(), "bool",
                          "'req' precondition contract must evaluate to bool");
        }
    }

    if (fn.body) {
        const Type body_type = check_expr(*fn.body, &fn.return_type);
        if (!body_type.is_error()) {
            auto unified = unify_types(body_type, fn.return_type);
            if (!unified || *unified != fn.return_type) {
                diags_.report("E_TYPE", fn.body->line, fn.body->col,
                              body_type.to_string(), fn.return_type.to_string(),
                              "function '" + fn.name + "' body type does not match declared return type");
            } else {
                apply_concrete_type(*fn.body, fn.return_type);
            }
        }
    }

    if (fn.ens_expr) {
        placeholder_stack_.push_back(fn.return_type);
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

    if (dynamic_cast<IntLitExpr*>(&expr) != nullptr) {
        result = Type::make_int();
    } else if (dynamic_cast<FloatLitExpr*>(&expr) != nullptr) {
        result = Type::make_float();
    } else if (dynamic_cast<BoolLitExpr*>(&expr) != nullptr) {
        result = Type::make_bool();
    } else if (dynamic_cast<StrLitExpr*>(&expr) != nullptr) {
        result = Type::make_str();
    } else if (auto* ident = dynamic_cast<IdentExpr*>(&expr)) {
        if (auto local = lookup_local(ident->name)) {
            result = *local;
        } else if (functions_.find(ident->name) != functions_.end() || ident->name == "len") {
            diags_.report("E_TYPE", ident->line, ident->col, ident->name, "value expression",
                          "function '" + ident->name + "' must be called with '(...)'");
            result = Type::make_error();
        } else {
            diags_.report("E_NAME", ident->line, ident->col, ident->name, "declared variable",
                          "unknown identifier '" + ident->name + "'");
            result = Type::make_error();
        }
    } else if (auto* ph = dynamic_cast<PlaceholderExpr*>(&expr)) {
        if (placeholder_stack_.empty()) {
            diags_.report("E_PIPE", ph->line, ph->col, "_", "variable or literal",
                          "placeholder '_' can only be used inside a pipeline stage (filter, map, any, all, fold) or 'ens' postcondition");
            result = Type::make_error();
        } else {
            result = placeholder_stack_.back();
        }
    } else if (auto* list_lit = dynamic_cast<ListLitExpr*>(&expr)) {
        result = check_list_lit(*list_lit, expected);
    } else if (auto* unary = dynamic_cast<UnaryExpr*>(&expr)) {
        result = check_unary(*unary);
    } else if (auto* binary = dynamic_cast<BinaryExpr*>(&expr)) {
        result = check_binary(*binary);
    } else if (auto* rng = dynamic_cast<RangeExpr*>(&expr)) {
        result = check_range(*rng);
    } else if (auto* call = dynamic_cast<CallExpr*>(&expr)) {
        result = check_call(*call);
    } else if (auto* idx = dynamic_cast<IndexExpr*>(&expr)) {
        result = check_index(*idx);
    } else if (auto* let_e = dynamic_cast<LetExpr*>(&expr)) {
        result = check_let(*let_e, expected);
    } else if (auto* if_e = dynamic_cast<IfExpr*>(&expr)) {
        result = check_if(*if_e, expected);
    } else if (auto* pipe = dynamic_cast<PipeExpr*>(&expr)) {
        result = check_pipe(*pipe, expected);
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
    const Type* rhs_hint = ((expr.op == BinaryOp::Eq || expr.op == BinaryOp::Ne) && lhs_t.is_concrete())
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

Type SemanticAnalyzer::check_call(CallExpr& expr) {
    // Built-in: len(xs) -> int
    if (expr.callee == "len") {
        if (expr.args.size() != 1) {
            diags_.report("E_ARITY", expr.line, expr.col,
                          std::to_string(expr.args.size()), "1",
                          "len(x) expects exactly 1 argument of type [T] or str");
            return Type::make_error();
        }
        const Type arg_t = check_expr(*expr.args[0]);
        if (arg_t.is_error()) {
            return Type::make_error();
        }
        if (arg_t.kind != TypeKind::List && arg_t.kind != TypeKind::Str) {
            diags_.report("E_TYPE", expr.args[0]->line, expr.args[0]->col,
                          arg_t.to_string(), "[T] or str",
                          "len(x) requires a list [T] or str");
            return Type::make_error();
        }
        if (arg_t.kind == TypeKind::List && !arg_t.is_concrete()) {
            apply_concrete_type(*expr.args[0], default_concrete_type(arg_t));
        }
        return Type::make_int();
    }

    // Legacy v0.1 migration hint: range(start, end) -> start..end
    if (expr.callee == "range" && functions_.find("range") == functions_.end()) {
        for (auto& a : expr.args) {
            if (a) (void)check_expr(*a);
        }
        diags_.report("E_NAME", expr.line, expr.col, "range", "a..b",
                      "'range(a, b)' was replaced by 'a..b' in CAI v0.2 (e.g. '0..n')");
        return Type::make_error();
    }

    const auto it = functions_.find(expr.callee);
    if (it == functions_.end()) {
        diags_.report("E_NAME", expr.line, expr.col, expr.callee, "declared function",
                      "unknown function '" + expr.callee + "'");
        return Type::make_error();
    }

    const FnSignature& sig = it->second;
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
            diags_.report("E_TYPE", expr.args[i]->line, expr.args[i]->col,
                          got.to_string(), want.to_string(),
                          "argument " + std::to_string(i + 1) + " of '" + expr.callee + "' has wrong type");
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

Type SemanticAnalyzer::check_let(LetExpr& expr, const Type* expected) {
    const Type val_t = check_expr(*expr.value);
    if (!val_t.is_error() && !val_t.is_concrete()) {
        diags_.report("E_TYPE", expr.value->line, expr.value->col,
                      val_t.to_string(), "concrete type",
                      "cannot infer element type of empty list '[]' in 'let " + expr.name + "'");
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
        const bool is_str_stream = (cur_t.kind == TypeKind::Str);
        const bool is_list_stream = (cur_t.kind == TypeKind::List && cur_t.elem != nullptr);

        if (!is_list_stream && !is_str_stream) {
            diags_.report("E_PIPE", st.line, st.col, cur_t.to_string(), "[T] or str",
                          std::string("pipeline stage '") + stage_kind_name(st.kind) +
                              "' requires a list [T] or str input (previous stage already reduced to a scalar)");
            return Type::make_error();
        }

        // Handle untyped empty list '[] | count' cleanly, while rejecting ambiguous '[] | sum'
        if (is_list_stream && !cur_t.elem->is_concrete()) {
            if (st.kind == StageKind::Count && i + 1 == expr.stages.size()) {
                const Type fallback = default_concrete_type(cur_t);
                apply_concrete_type(*expr.source, fallback);
                cur_t = fallback;
            } else if (expected && expected->kind == TypeKind::List && expected->is_concrete() &&
                       st.kind == StageKind::Filter) {
                apply_concrete_type(*expr.source, *expected);
                cur_t = *expected;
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
            case StageKind::Any:
            case StageKind::All: {
                placeholder_stack_.push_back(elem_t);
                const Type bool_t = Type::make_bool();
                const Type pred_t = check_expr(*st.arg, &bool_t);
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
                st.stage_out_type =
                    (st.kind == StageKind::Filter) ? Type::make_list(elem_t) : Type::make_bool();
                break;
            }
            case StageKind::Map: {
                placeholder_stack_.push_back(elem_t);
                const Type* map_elem_hint =
                    (i + 1 == expr.stages.size() && expected && expected->kind == TypeKind::List && expected->elem)
                        ? expected->elem.get()
                        : nullptr;
                const Type mapped_t = check_expr(*st.arg, map_elem_hint);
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
                if (!init_t.is_concrete()) {
                    diags_.report("E_TYPE", st.init_expr->line, st.init_expr->col,
                                  init_t.to_string(), "concrete type",
                                  "cannot infer element type of empty list '[]' in 'fold(init)'");
                    return Type::make_error();
                }
                apply_concrete_type(*st.init_expr, init_t);

                push_scope();
                define_local("acc", init_t);
                placeholder_stack_.push_back(elem_t);
                const Type body_t = check_expr(*st.arg, &init_t);
                placeholder_stack_.pop_back();
                pop_scope();

                if (body_t.is_error()) {
                    return Type::make_error();
                }
                auto unified = unify_types(body_t, init_t);
                if (!unified || *unified != init_t) {
                    diags_.report("E_TYPE", st.arg->line, st.arg->col,
                                  body_t.to_string(), init_t.to_string(),
                                  "'fold' body type must match initial accumulator type '" +
                                      init_t.to_string() + "'");
                    return Type::make_error();
                }
                apply_concrete_type(*st.arg, init_t);
                st.stage_out_type = init_t;
                break;
            }
        }

        cur_t = st.stage_out_type;
    }

    return cur_t;
}

} // namespace cai
