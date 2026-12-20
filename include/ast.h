#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace cai {

enum class TypeKind {
    Int,
    Float,
    Bool,
    Str,
    List,
    Unknown,
    Error
};

struct Type {
    TypeKind kind = TypeKind::Unknown;
    std::shared_ptr<Type> elem; // Non-null iff kind == TypeKind::List

    static Type make_int()     { return Type{TypeKind::Int, nullptr}; }
    static Type make_float()   { return Type{TypeKind::Float, nullptr}; }
    static Type make_bool()    { return Type{TypeKind::Bool, nullptr}; }
    static Type make_str()     { return Type{TypeKind::Str, nullptr}; }
    static Type make_unknown() { return Type{TypeKind::Unknown, nullptr}; }
    static Type make_error()   { return Type{TypeKind::Error, nullptr}; }
    static Type make_list(Type elem_type) {
        return Type{TypeKind::List, std::make_shared<Type>(std::move(elem_type))};
    }

    [[nodiscard]] bool is_numeric() const noexcept {
        return kind == TypeKind::Int || kind == TypeKind::Float;
    }

    [[nodiscard]] bool is_error() const noexcept {
        if (kind == TypeKind::Error) {
            return true;
        }
        if (kind == TypeKind::List && elem) {
            return elem->is_error();
        }
        return false;
    }

    [[nodiscard]] bool is_concrete() const noexcept {
        if (kind == TypeKind::Unknown || kind == TypeKind::Error) {
            return false;
        }
        if (kind == TypeKind::List) {
            return elem != nullptr && elem->is_concrete();
        }
        return true;
    }

    [[nodiscard]] bool operator==(const Type& other) const noexcept {
        if (kind != other.kind) {
            return false;
        }
        if (kind == TypeKind::List) {
            if (!elem || !other.elem) {
                return elem == other.elem;
            }
            return *elem == *other.elem;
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
    CallExpr(int l, int c, std::string fn, std::vector<ExprPtr> arguments)
        : Expr(l, c), callee(std::move(fn)), args(std::move(arguments)) {}
};

struct IndexExpr final : Expr {
    ExprPtr target;
    ExprPtr index;
    IndexExpr(int l, int c, ExprPtr tgt, ExprPtr idx)
        : Expr(l, c), target(std::move(tgt)), index(std::move(idx)) {}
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

enum class StageKind {
    Filter,
    Map,
    Any,
    All,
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
        case StageKind::Any:    return "any";
        case StageKind::All:    return "all";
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

struct Param {
    std::string name;
    Type type;
    int line = 1;
    int col = 1;
};

struct FnDecl {
    std::string name;
    std::vector<Param> params;
    Type return_type = Type::make_unknown();
    ExprPtr req_expr; // Optional precondition
    ExprPtr ens_expr; // Optional postcondition
    ExprPtr body;
    int line = 1;
    int col = 1;
};

struct TestDecl {
    ExprPtr expr;
    int line = 1;
    int col = 1;
};

struct Program {
    std::vector<FnDecl> functions;
    std::vector<TestDecl> tests;
};

} // namespace cai
