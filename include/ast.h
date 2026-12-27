#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cai {

enum class TypeKind {
    Int,
    Float,
    Bool,
    Str,
    List,
    Map,
    Option,
    Result,
    Struct,
    Tuple,
    Unknown,
    Error
};

struct Type {
    TypeKind kind = TypeKind::Unknown;
    std::shared_ptr<Type> elem;                     // Non-null iff kind == List, Map (value V), Option, or Result (Ok T)
    std::shared_ptr<Type> err_elem;                 // Non-null iff kind == Result (Err E)
    std::shared_ptr<Type> key_elem;                 // Non-null iff kind == Map (key K)
    std::string name;                               // Non-empty iff kind == Struct (value struct or sum type)
    std::shared_ptr<std::vector<Type>> tuple_elems; // Non-null (size >= 2) iff kind == Tuple

    static Type make_int()     { return Type{TypeKind::Int, nullptr, nullptr, nullptr, {}, nullptr}; }
    static Type make_float()   { return Type{TypeKind::Float, nullptr, nullptr, nullptr, {}, nullptr}; }
    static Type make_bool()    { return Type{TypeKind::Bool, nullptr, nullptr, nullptr, {}, nullptr}; }
    static Type make_str()     { return Type{TypeKind::Str, nullptr, nullptr, nullptr, {}, nullptr}; }
    static Type make_unknown() { return Type{TypeKind::Unknown, nullptr, nullptr, nullptr, {}, nullptr}; }
    static Type make_error()   { return Type{TypeKind::Error, nullptr, nullptr, nullptr, {}, nullptr}; }
    static Type make_list(Type elem_type) {
        return Type{TypeKind::List, std::make_shared<Type>(std::move(elem_type)), nullptr, nullptr, {}, nullptr};
    }
    static Type make_map(Type key_type, Type val_type) {
        return Type{TypeKind::Map,
                    std::make_shared<Type>(std::move(val_type)),
                    nullptr,
                    std::make_shared<Type>(std::move(key_type)),
                    {},
                    nullptr};
    }
    static Type make_option(Type elem_type) {
        return Type{TypeKind::Option, std::make_shared<Type>(std::move(elem_type)), nullptr, nullptr, {}, nullptr};
    }
    static Type make_result(Type ok_type, Type err_type) {
        return Type{TypeKind::Result,
                    std::make_shared<Type>(std::move(ok_type)),
                    std::make_shared<Type>(std::move(err_type)),
                    nullptr,
                    {},
                    nullptr};
    }
    static Type make_struct(std::string struct_name) {
        return Type{TypeKind::Struct, nullptr, nullptr, nullptr, std::move(struct_name), nullptr};
    }
    static Type make_tuple(std::vector<Type> elems) {
        return Type{TypeKind::Tuple, nullptr, nullptr, nullptr, {},
                    std::make_shared<std::vector<Type>>(std::move(elems))};
    }

    [[nodiscard]] bool is_numeric() const noexcept {
        return kind == TypeKind::Int || kind == TypeKind::Float;
    }

    [[nodiscard]] bool is_error() const noexcept {
        if (kind == TypeKind::Error) {
            return true;
        }
        if ((kind == TypeKind::List || kind == TypeKind::Option) && elem) {
            return elem->is_error();
        }
        if (kind == TypeKind::Map) {
            return !key_elem || !elem || key_elem->is_error() || elem->is_error();
        }
        if (kind == TypeKind::Result) {
            return !elem || !err_elem || elem->is_error() || err_elem->is_error();
        }
        if (kind == TypeKind::Tuple) {
            if (!tuple_elems) {
                return true;
            }
            for (const auto& el : *tuple_elems) {
                if (el.is_error()) {
                    return true;
                }
            }
        }
        return false;
    }

    [[nodiscard]] bool is_concrete() const noexcept {
        if (kind == TypeKind::Unknown || kind == TypeKind::Error) {
            return false;
        }
        if (kind == TypeKind::List || kind == TypeKind::Option) {
            return elem != nullptr && elem->is_concrete();
        }
        if (kind == TypeKind::Map) {
            return key_elem != nullptr && elem != nullptr &&
                   key_elem->is_concrete() && elem->is_concrete();
        }
        if (kind == TypeKind::Result) {
            return elem != nullptr && err_elem != nullptr &&
                   elem->is_concrete() && err_elem->is_concrete();
        }
        if (kind == TypeKind::Struct) {
            return !name.empty();
        }
        if (kind == TypeKind::Tuple) {
            if (!tuple_elems || tuple_elems->empty()) {
                return false;
            }
            for (const auto& el : *tuple_elems) {
                if (!el.is_concrete()) {
                    return false;
                }
            }
        }
        return true;
    }

    [[nodiscard]] bool operator==(const Type& other) const noexcept {
        if (kind != other.kind) {
            return false;
        }
        if (kind == TypeKind::List || kind == TypeKind::Option) {
            if (!elem || !other.elem) {
                return elem == other.elem;
            }
            return *elem == *other.elem;
        }
        if (kind == TypeKind::Map) {
            const bool k_eq =
                (!key_elem || !other.key_elem) ? (key_elem == other.key_elem) : (*key_elem == *other.key_elem);
            const bool v_eq = (!elem || !other.elem) ? (elem == other.elem) : (*elem == *other.elem);
            return k_eq && v_eq;
        }
        if (kind == TypeKind::Result) {
            const bool ok_eq = (!elem || !other.elem) ? (elem == other.elem) : (*elem == *other.elem);
            const bool err_eq =
                (!err_elem || !other.err_elem) ? (err_elem == other.err_elem) : (*err_elem == *other.err_elem);
            return ok_eq && err_eq;
        }
        if (kind == TypeKind::Struct) {
            return name == other.name;
        }
        if (kind == TypeKind::Tuple) {
            if (!tuple_elems || !other.tuple_elems) {
                return tuple_elems == other.tuple_elems;
            }
            return *tuple_elems == *other.tuple_elems;
        }
        return true;
    }

    [[nodiscard]] bool operator!=(const Type& other) const noexcept {
        return !(*this == other);
    }

    [[nodiscard]] std::string to_string() const {
        switch (kind) {
            case TypeKind::Int:     return "int";
            case TypeKind::Float:   return "float";
            case TypeKind::Bool:    return "bool";
            case TypeKind::Str:     return "str";
            case TypeKind::List:    return "[" + (elem ? elem->to_string() : "?") + "]";
            case TypeKind::Map:
                return "{" + (key_elem ? key_elem->to_string() : "?") + ":" +
                       (elem ? elem->to_string() : "?") + "}";
            case TypeKind::Option:  return "Option[" + (elem ? elem->to_string() : "?") + "]";
            case TypeKind::Result:
                return "Result[" + (elem ? elem->to_string() : "?") + ", " +
                       (err_elem ? err_elem->to_string() : "?") + "]";
            case TypeKind::Struct:  return name.empty() ? "<type>" : name;
            case TypeKind::Tuple: {
                std::string res = "(";
                if (tuple_elems) {
                    for (std::size_t i = 0; i < tuple_elems->size(); ++i) {
                        if (i > 0) {
                            res += ", ";
                        }
                        res += (*tuple_elems)[i].to_string();
                    }
                }
                res += ")";
                return res;
            }
            case TypeKind::Unknown: return "?";
            case TypeKind::Error:   return "<error>";
        }
        return "?";
    }
};

struct Expr {
    int line = 1;
    int col = 1;
    Type resolved_type = Type::make_unknown();

    Expr(int l, int c) noexcept : line(l), col(c) {}
    virtual ~Expr() = default;
};

using ExprPtr = std::unique_ptr<Expr>;

struct IntLitExpr final : Expr {
    std::int64_t value = 0;
    IntLitExpr(int l, int c, std::int64_t v) noexcept : Expr(l, c), value(v) {}
};

struct FloatLitExpr final : Expr {
    double value = 0.0;
    std::string raw;
    FloatLitExpr(int l, int c, double v, std::string r)
        : Expr(l, c), value(v), raw(std::move(r)) {}
};

struct BoolLitExpr final : Expr {
    bool value = false;
    BoolLitExpr(int l, int c, bool v) noexcept : Expr(l, c), value(v) {}
};

struct StrLitExpr final : Expr {
    std::string value;
    StrLitExpr(int l, int c, std::string v) : Expr(l, c), value(std::move(v)) {}
};

struct IdentExpr final : Expr {
    std::string name;
    bool is_nullary_variant = false;
    std::string sum_type_name;
    std::size_t variant_index = 0;
    IdentExpr(int l, int c, std::string n) : Expr(l, c), name(std::move(n)) {}
};

struct PlaceholderExpr final : Expr {
    PlaceholderExpr(int l, int c) noexcept : Expr(l, c) {}
};

struct ListLitExpr final : Expr {
    std::vector<ExprPtr> elements;
    ListLitExpr(int l, int c, std::vector<ExprPtr> elems)
        : Expr(l, c), elements(std::move(elems)) {}
};

struct MapEntry {
    ExprPtr key;
    ExprPtr value;
    int line = 1;
    int col = 1;
};

struct MapLitExpr final : Expr {
    std::vector<MapEntry> entries;
    MapLitExpr(int l, int c, std::vector<MapEntry> items)
        : Expr(l, c), entries(std::move(items)) {}
};

struct TupleLitExpr final : Expr {
    std::vector<ExprPtr> elements;
    TupleLitExpr(int l, int c, std::vector<ExprPtr> elems)
        : Expr(l, c), elements(std::move(elems)) {}
};

enum class UnaryOp {
    Neg, // -x
    Not  // !x
};

struct UnaryExpr final : Expr {
    UnaryOp op;
    ExprPtr operand;
    UnaryExpr(int l, int c, UnaryOp o, ExprPtr expr)
        : Expr(l, c), op(o), operand(std::move(expr)) {}
};

enum class BinaryOp {
    Add, // +
    Sub, // -
    Mul, // *
    Div, // /
    Mod, // %
    Eq,  // ==
    Ne,  // !=
    Lt,  // <
    Le,  // <=
    Gt,  // >
    Ge,  // >=
    And, // &&
    Or   // ||
};

[[nodiscard]] inline const char* binary_op_symbol(BinaryOp op) noexcept {
    switch (op) {
        case BinaryOp::Add: return "+";
        case BinaryOp::Sub: return "-";
        case BinaryOp::Mul: return "*";
        case BinaryOp::Div: return "/";
        case BinaryOp::Mod: return "%";
        case BinaryOp::Eq:  return "==";
        case BinaryOp::Ne:  return "!=";
        case BinaryOp::Lt:  return "<";
        case BinaryOp::Le:  return "<=";
        case BinaryOp::Gt:  return ">";
        case BinaryOp::Ge:  return ">=";
        case BinaryOp::And: return "&&";
        case BinaryOp::Or:  return "||";
    }
    return "?";
}

struct BinaryExpr final : Expr {
    BinaryOp op;
    ExprPtr lhs;
    ExprPtr rhs;
    BinaryExpr(int l, int c, BinaryOp o, ExprPtr left, ExprPtr right)
        : Expr(l, c), op(o), lhs(std::move(left)), rhs(std::move(right)) {}
};

struct RangeExpr final : Expr {
    ExprPtr start;
    ExprPtr end;
    RangeExpr(int l, int c, ExprPtr s, ExprPtr e)
        : Expr(l, c), start(std::move(s)), end(std::move(e)) {}
};

struct CallExpr final : Expr {
    std::string callee;
    std::vector<ExprPtr> args;
    bool is_struct_ctor = false;
    bool is_variant_ctor = false;
    std::string sum_type_name;
    std::size_t variant_index = 0;
    CallExpr(int l, int c, std::string fn, std::vector<ExprPtr> arguments)
        : Expr(l, c), callee(std::move(fn)), args(std::move(arguments)) {}
};

struct IndexExpr final : Expr {
    ExprPtr target;
    ExprPtr index;
    IndexExpr(int l, int c, ExprPtr tgt, ExprPtr idx)
        : Expr(l, c), target(std::move(tgt)), index(std::move(idx)) {}
};

struct FieldExpr final : Expr {
    ExprPtr target;
    std::string field;
    FieldExpr(int l, int c, ExprPtr tgt, std::string f)
        : Expr(l, c), target(std::move(tgt)), field(std::move(f)) {}
};

struct TupleIndexExpr final : Expr {
    ExprPtr target;
    std::size_t index = 0;
    TupleIndexExpr(int l, int c, ExprPtr tgt, std::size_t idx)
        : Expr(l, c), target(std::move(tgt)), index(idx) {}
};

struct LetExpr final : Expr {
    std::string name;
    ExprPtr value;
    ExprPtr body;
    LetExpr(int l, int c, std::string n, ExprPtr val, ExprPtr b)
        : Expr(l, c), name(std::move(n)), value(std::move(val)), body(std::move(b)) {}
};

struct IfExpr final : Expr {
    ExprPtr cond;
    ExprPtr then_branch;
    ExprPtr else_branch;
    IfExpr(int l, int c, ExprPtr condition, ExprPtr t, ExprPtr e)
        : Expr(l, c), cond(std::move(condition)), then_branch(std::move(t)), else_branch(std::move(e)) {}
};

struct MatchPattern {
    bool is_wildcard = false;
    std::string variant_name;
    bool has_parens = false;
    std::vector<std::string> bindings;
    std::vector<int> binding_lines;
    std::vector<int> binding_cols;
    int line = 1;
    int col = 1;
};

struct MatchArm {
    MatchPattern pattern;
    ExprPtr body;
    std::size_t resolved_variant_index = 0;
};

struct MatchExpr final : Expr {
    ExprPtr scrutinee;
    std::vector<MatchArm> arms;
    MatchExpr(int l, int c, ExprPtr scrut, std::vector<MatchArm> match_arms)
        : Expr(l, c), scrutinee(std::move(scrut)), arms(std::move(match_arms)) {}
};

struct TryExpr final : Expr {
    ExprPtr operand;
    TryExpr(int l, int c, ExprPtr op)
        : Expr(l, c), operand(std::move(op)) {}
};

enum class StageKind {
    Filter,
    Map,
    SortBy,
    Any,
    All,
    Find,
    Sum,
    Count,
    Min,
    Max,
    Fold
};

[[nodiscard]] inline const char* stage_kind_name(StageKind k) noexcept {
    switch (k) {
        case StageKind::Filter: return "filter";
        case StageKind::Map:    return "map";
        case StageKind::SortBy: return "sort_by";
        case StageKind::Any:    return "any";
        case StageKind::All:    return "all";
        case StageKind::Find:   return "find";
        case StageKind::Sum:    return "sum";
        case StageKind::Count:  return "count";
        case StageKind::Min:    return "min";
        case StageKind::Max:    return "max";
        case StageKind::Fold:   return "fold";
    }
    return "?";
}

struct PipeStage {
    StageKind kind = StageKind::Filter;
    int line = 1;
    int col = 1;
    ExprPtr init_expr; // Non-null iff kind == StageKind::Fold
    ExprPtr arg;       // Non-null for Filter, Map, Any, All, Fold (body_expr for Fold)
    bool is_op_section = false;
    Type elem_in_type = Type::make_unknown();
    Type stage_out_type = Type::make_unknown();
};

struct PipeExpr final : Expr {
    ExprPtr source;
    std::vector<PipeStage> stages;
    PipeExpr(int l, int c, ExprPtr src, std::vector<PipeStage> st)
        : Expr(l, c), source(std::move(src)), stages(std::move(st)) {}
};

struct FieldDecl {
    std::string name;
    Type type;
    int line = 1;
    int col = 1;
};

struct VariantDecl {
    std::string name;
    std::vector<Type> payload_types;
    int line = 1;
    int col = 1;
};

struct ImportDecl {
    std::string path;
    int line = 1;
    int col = 1;
};

struct TypeDecl {
    std::string name;
    bool is_sum = false;
    std::vector<FieldDecl> fields;
    std::vector<VariantDecl> variants;
    int line = 1;
    int col = 1;
    std::string source_file;
    std::size_t module_id = 0;
};

struct Param {
    std::string name;
    Type type;
    int line = 1;
    int col = 1;
};

[[nodiscard]] constexpr bool is_builtin_fn(std::string_view name) noexcept {
    return name == "len" || name == "sub" || name == "split" || name == "join" ||
           name == "contains" || name == "to_str" ||
           name == "parse_int" || name == "parse_float" ||
           name == "get" || name == "has" || name == "put" || name == "del" || name == "keys" ||
           name == "zip" ||
           name == "bit_and" || name == "bit_or" || name == "bit_xor" ||
           name == "bit_not" || name == "shl" || name == "shr";
}

[[nodiscard]] constexpr bool is_reserved_type_or_variant(std::string_view name) noexcept {
    return name == "Option" || name == "Result" ||
           name == "Some" || name == "None" ||
           name == "Ok" || name == "Err";
}

struct CallableDecl {
    std::string name;
    std::vector<Param> params;
    Type return_type = Type::make_unknown();
    ExprPtr req_expr; // Optional precondition
    ExprPtr ens_expr; // Optional postcondition
    int line = 1;
    int col = 1;
    std::string source_file;
    std::size_t module_id = 0;
};

struct FnDecl : CallableDecl {
    ExprPtr body;
};

struct ExternDecl : CallableDecl {
    std::string header;
    std::string cpp_symbol;
    int header_line = 1;
    int header_col = 1;
    int symbol_line = 1;
    int symbol_col = 1;

    [[nodiscard]] bool needs_wrapper() const noexcept { return req_expr || ens_expr; }
};

struct TestDecl {
    ExprPtr expr;
    int line = 1;
    int col = 1;
    std::string source_file;
    std::size_t module_id = 0;
};

struct Program {
    std::vector<ImportDecl> imports;
    std::vector<TypeDecl> types;
    std::vector<std::size_t> type_topo_order;
    std::vector<ExternDecl> externs;
    std::vector<FnDecl> functions;
    std::vector<TestDecl> tests;
    bool has_cli_main = false;
};

} // namespace cai
