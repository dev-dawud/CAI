#include "ast.h"
#include "diag.h"
#include "lexer.h"
#include "parser.h"
#include "token.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

int g_failures = 0;

void check_true(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "[FAIL] tests/test_main.cpp:" << line << ": expected true: " << expr << "\n";
        ++g_failures;
    }
}

#define CHECK(cond) check_true((cond), #cond, __LINE__)

cai::Program parse_source(std::string_view src, cai::DiagBag& diags) {
    cai::Lexer lexer(src, diags);
    const auto tokens = lexer.tokenize();
    if (diags.has_errors()) {
        return {};
    }
    cai::Parser parser(tokens, diags);
    return parser.parse_program();
}

void test_diag_formatting() {
    cai::DiagBag ok_bag;
    CHECK(!ok_bag.has_errors());
    CHECK(ok_bag.format_ai_json(0.125) == "{\"ok\":true,\"ms\":0.125}");
    CHECK(ok_bag.format_human("demo.cai") == "demo.cai: ok\n");

    cai::DiagBag err_bag;
    err_bag.report("E_TYPE", 3, 22, "str", "int", "use \"quoted\" hint\nline2");
    CHECK(err_bag.has_errors());
    CHECK(err_bag.size() == 1);

    const std::string json = err_bag.format_ai_json(0.25);
    CHECK(json.find("\"ok\":false") != std::string::npos);
    CHECK(json.find("\"code\":\"E_TYPE\"") != std::string::npos);
    CHECK(json.find("\"line\":3,\"col\":22") != std::string::npos);
    CHECK(json.find("\\\"quoted\\\" hint\\nline2") != std::string::npos);

    const std::string human = err_bag.format_human("demo.cai");
    CHECK(human.find("demo.cai:3:22: error[E_TYPE]: got 'str', want 'int'") != std::string::npos);
}

void test_lexer_keywords_and_pipelines() {
    const std::string_view src = R"(
// First CAI program
fn spd(xs:[int])int
  req len(xs) > 0
  = xs | filter >0 | map _ * 2 | sum
)";
    cai::DiagBag diags;
    cai::Lexer lexer(src, diags);
    const std::vector<cai::Token> toks = lexer.tokenize();

    CHECK(!diags.has_errors());
    const std::vector<cai::TokenKind> expected = {
        cai::TokenKind::KwFn,
        cai::TokenKind::Ident,
        cai::TokenKind::LParen,
        cai::TokenKind::Ident,
        cai::TokenKind::Colon,
        cai::TokenKind::LBracket,
        cai::TokenKind::KwInt,
        cai::TokenKind::RBracket,
        cai::TokenKind::RParen,
        cai::TokenKind::KwInt,
        cai::TokenKind::KwReq,
        cai::TokenKind::Ident,
        cai::TokenKind::LParen,
        cai::TokenKind::Ident,
        cai::TokenKind::RParen,
        cai::TokenKind::Gt,
        cai::TokenKind::IntLit,
        cai::TokenKind::Assign,
        cai::TokenKind::Ident,
        cai::TokenKind::Pipe,
        cai::TokenKind::KwFilter,
        cai::TokenKind::Gt,
        cai::TokenKind::IntLit,
        cai::TokenKind::Pipe,
        cai::TokenKind::KwMap,
        cai::TokenKind::Underscore,
        cai::TokenKind::Star,
        cai::TokenKind::IntLit,
        cai::TokenKind::Pipe,
        cai::TokenKind::KwSum,
        cai::TokenKind::Eof,
    };

    CHECK(toks.size() == expected.size());
    if (toks.size() == expected.size()) {
        for (std::size_t i = 0; i < expected.size(); ++i) {
            CHECK(toks[i].kind == expected[i]);
        }
    }
    CHECK(toks[0].line == 3 && toks[0].col == 1);
}

void test_lexer_literals_and_operators() {
    const std::string_view src =
        R"(let x = 3.14; if true && !false || 1 <= 2 && 3 != 4 && 5 >= 5 then "a\nb\"c\\" else _foo % -1)";
    cai::DiagBag diags;
    cai::Lexer lexer(src, diags);
    const auto toks = lexer.tokenize();

    CHECK(!diags.has_errors());
    bool saw_float = false;
    bool saw_str = false;
    bool saw_underscore_ident = false;
    for (const auto& t : toks) {
        if (t.kind == cai::TokenKind::FloatLit) {
            CHECK(t.lexeme == "3.14");
            saw_float = true;
        } else if (t.kind == cai::TokenKind::StrLit) {
            CHECK(t.str_value == "a\nb\"c\\");
            saw_str = true;
        } else if (t.kind == cai::TokenKind::Ident && t.lexeme == "_foo") {
            saw_underscore_ident = true;
        }
    }
    CHECK(saw_float);
    CHECK(saw_str);
    CHECK(saw_underscore_ident);
}

void test_lexer_error_diagnostics() {
    {
        cai::DiagBag diags;
        cai::Lexer lexer("fn f(x:int)int { x & 1 }", diags);
        (void)lexer.tokenize();
        CHECK(diags.has_errors());
        CHECK(diags.size() == 3);
        CHECK(diags.errors()[0].code == "E_LEX");
        CHECK(diags.errors()[1].got == "&");
        CHECK(diags.errors()[1].want == "&&");
    }
    {
        cai::DiagBag diags;
        cai::Lexer lexer("\"unterminated", diags);
        (void)lexer.tokenize();
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_LEX");
    }
    {
        cai::DiagBag diags;
        cai::Lexer lexer("let x = 3.; x", diags);
        (void)lexer.tokenize();
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_LEX");
    }
}

void test_parser_functions_and_pipelines() {
    const std::string_view src = R"(
fn add(a:int, b:int)int = a + b

fn spd(xs:[int])int
  req len(xs) > 0
  = xs | filter >0 | map *2 | sum

fn clamp_count(xs:[int])int
  = xs | map if _ > 10 then 10 else _ | filter >=0 | count

fn sub_vs_neg(xs:[int])[int]
  = xs | map -1 | map (-_) | map (-1)

test add(2, 3) == 5
test spd([1, -2, 3]) == 8
test spd([]) == 0
)";
    cai::DiagBag diags;
    const cai::Program prog = parse_source(src, diags);
    CHECK(!diags.has_errors());
    CHECK(prog.functions.size() == 4);
    CHECK(prog.tests.size() == 3);

    if (prog.functions.size() == 4) {
        // Verify clamp_count: 'if _ > 10 then 10 else _' stops before '| filter >=0 | count'
        const auto* clamp_pipe = dynamic_cast<const cai::PipeExpr*>(prog.functions[2].body.get());
        CHECK(clamp_pipe != nullptr);
        if (clamp_pipe) {
            CHECK(clamp_pipe->stages.size() == 3);
            CHECK(clamp_pipe->stages[0].kind == cai::StageKind::Map);
            CHECK(dynamic_cast<const cai::IfExpr*>(clamp_pipe->stages[0].arg.get()) != nullptr);
            CHECK(clamp_pipe->stages[1].kind == cai::StageKind::Filter);
            CHECK(clamp_pipe->stages[2].kind == cai::StageKind::Count);
        }

        // Verify sub_vs_neg: 'map -1' is OpSection (_ - 1), 'map (-_)' is UnaryExpr(-, _), 'map (-1)' is UnaryExpr(-, 1)
        const auto* neg_pipe = dynamic_cast<const cai::PipeExpr*>(prog.functions[3].body.get());
        CHECK(neg_pipe != nullptr);
        if (neg_pipe && neg_pipe->stages.size() == 3) {
            CHECK(neg_pipe->stages[0].is_op_section);
            const auto* bin = dynamic_cast<const cai::BinaryExpr*>(neg_pipe->stages[0].arg.get());
            CHECK(bin != nullptr && bin->op == cai::BinaryOp::Sub);

            CHECK(!neg_pipe->stages[1].is_op_section);
            const auto* u_neg = dynamic_cast<const cai::UnaryExpr*>(neg_pipe->stages[1].arg.get());
            CHECK(u_neg != nullptr && u_neg->op == cai::UnaryOp::Neg);
            CHECK(u_neg && dynamic_cast<const cai::PlaceholderExpr*>(u_neg->operand.get()) != nullptr);

            CHECK(!neg_pipe->stages[2].is_op_section);
            const auto* u_const = dynamic_cast<const cai::UnaryExpr*>(neg_pipe->stages[2].arg.get());
            CHECK(u_const != nullptr && u_const->op == cai::UnaryOp::Neg);
            CHECK(u_const && dynamic_cast<const cai::IntLitExpr*>(u_const->operand.get()) != nullptr);
        }
    }
}

void test_parser_precedence_and_let_if() {
    const std::string_view src = R"(
fn calc(a:int, b:int, s:str)int
  = let d = a + b * 2;
    let ch = s[0];
    if d > 10 && ch == "x" || !false then d % 3 else (range(0, 5) | sum)
)";
    cai::DiagBag diags;
    const cai::Program prog = parse_source(src, diags);
    CHECK(!diags.has_errors());
    CHECK(prog.functions.size() == 1);
    if (!prog.functions.empty()) {
        const auto* let1 = dynamic_cast<const cai::LetExpr*>(prog.functions[0].body.get());
        CHECK(let1 != nullptr && let1->name == "d");
        // Verify a + (b * 2) precedence
        if (let1) {
            const auto* add = dynamic_cast<const cai::BinaryExpr*>(let1->value.get());
            CHECK(add != nullptr && add->op == cai::BinaryOp::Add);
            if (add) {
                const auto* mul = dynamic_cast<const cai::BinaryExpr*>(add->rhs.get());
                CHECK(mul != nullptr && mul->op == cai::BinaryOp::Mul);
            }
        }
    }
}

void test_parser_targeted_ai_hints() {
    // 1. Compound operator after OpSection: filter > n + 1
    {
        cai::DiagBag diags;
        (void)parse_source("fn f(xs:[int], n:int)[int] = xs | filter > n + 1", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_SYNTAX");
        CHECK(diags.errors()[0].got == "+");
        CHECK(diags.errors()[0].hint.find("use '_'") != std::string::npos);
    }
    // 2. Legacy parenthesized stage: filter(>0)
    {
        cai::DiagBag diags;
        (void)parse_source("fn f(xs:[int])[int] = xs | filter(>0)", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].hint.find("omit outer parentheses") != std::string::npos);
    }
    // 3. OOD 'keep' stage keyword
    {
        cai::DiagBag diags;
        (void)parse_source("fn f(xs:[int])[int] = xs | keep >0", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].hint.find("use 'filter' instead of 'keep'") != std::string::npos);
    }
    // 4. OOD '->' return type syntax
    {
        cai::DiagBag diags;
        (void)parse_source("fn f(x:int) -> int = x", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].got == "->");
    }
    // 5. OOD 'flt' type keyword
    {
        cai::DiagBag diags;
        (void)parse_source("fn f(x:flt)float = x", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].hint.find("use 'float'") != std::string::npos);
    }
}

} // namespace

int main() {
    test_diag_formatting();
    test_lexer_keywords_and_pipelines();
    test_lexer_literals_and_operators();
    test_lexer_error_diagnostics();
    test_parser_functions_and_pipelines();
    test_parser_precedence_and_let_if();
    test_parser_targeted_ai_hints();

    if (g_failures > 0) {
        std::cerr << g_failures << " test check(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All CAI compiler tests passed.\n";
    return EXIT_SUCCESS;
}
