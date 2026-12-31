#include "ast.h"
#include "codegen.h"
#include "diag.h"
#include "driver.h"
#include "grammar_export.h"
#include "lexer.h"
#include "module_loader.h"
#include "parser.h"
#include "proc_runner.h"
#include "sema.h"
#include "token.h"
#include "toolchain.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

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

    // Verify 5-error cap and "omitted": <N> in --ai-json output
    cai::DiagBag cap_bag;
    for (int i = 1; i <= 5; ++i) {
        cap_bag.report("E_LEX", i, 1, "?", "token", "err" + std::to_string(i));
    }
    const std::string json_5 = cap_bag.format_ai_json(0.1);
    CHECK(json_5.find("\"omitted\"") == std::string::npos);
    CHECK(json_5.find("err5") != std::string::npos);

    for (int i = 6; i <= 8; ++i) {
        cap_bag.report("E_LEX", i, 1, "?", "token", "err" + std::to_string(i));
    }
    const std::string json_8 = cap_bag.format_ai_json(0.1);
    CHECK(json_8.find("\"omitted\":3") != std::string::npos);
    CHECK(json_8.find("err5") != std::string::npos);
    CHECK(json_8.find("err6") == std::string::npos);

    // End-to-end lexer outlier burst (>5 invalid characters) must cap at 5 in --ai-json
    cai::DiagBag lex_burst_bag;
    cai::Lexer burst_lexer("@ @ @ @ @ @ @", lex_burst_bag);
    (void)burst_lexer.tokenize();
    CHECK(lex_burst_bag.size() == 7);
    const std::string burst_json = lex_burst_bag.format_ai_json(0.05);
    CHECK(burst_json.find("\"omitted\":2") != std::string::npos);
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
        const auto toks = lexer.tokenize();
        CHECK(diags.has_errors());
        CHECK(diags.size() == 1);
        CHECK(diags.errors()[0].code == "E_LEX");
        CHECK(diags.errors()[0].got == "&");
        CHECK(diags.errors()[0].want == "&&");
        bool saw_lbrace = false;
        bool saw_rbrace = false;
        for (const auto& t : toks) {
            if (t.kind == cai::TokenKind::LBrace) saw_lbrace = true;
            if (t.kind == cai::TokenKind::RBrace) saw_rbrace = true;
        }
        CHECK(saw_lbrace && saw_rbrace);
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
    if d > 10 && ch == "x" || !false then d % 3 else (0..5 | sum)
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
    // 6. Trailing ';' at end of function body (strict 1-way grammar + targeted removal hint)
    {
        cai::DiagBag diags;
        (void)parse_source("fn f(x:int)int = x + 1;", diags);
        CHECK(diags.has_errors());
        CHECK(diags.size() == 1);
        CHECK(diags.errors()[0].got == ";");
        CHECK(diags.errors()[0].hint.find("remove trailing ';'") != std::string::npos);
    }
    // 7. Python boolean words 'or', 'and', 'not'
    {
        cai::DiagBag d_or;
        (void)parse_source("fn f(s:str)int = s | filter _ == \"a\" or _ == \"e\" | count", d_or);
        CHECK(d_or.has_errors());
        CHECK(d_or.errors()[0].got == "or");
        CHECK(d_or.errors()[0].hint.find("use '||', '&&', '!'") != std::string::npos);

        cai::DiagBag d_and;
        (void)parse_source("fn f(a:bool, b:bool)bool = if a and b then true else false", d_and);
        CHECK(d_and.has_errors());
        CHECK(d_and.errors()[0].got == "and");
        CHECK(d_and.errors()[0].hint.find("use '||', '&&', '!'") != std::string::npos);

        cai::DiagBag d_not;
        (void)parse_source("fn f(a:bool)bool = not a", d_not);
        CHECK(d_not.has_errors());
        CHECK(d_not.errors()[0].got == "not");
        CHECK(d_not.errors()[0].hint.find("use '||', '&&', '!'") != std::string::npos);
    }
    // 8. Misused '=>' outside grouped test cases
    {
        cai::DiagBag diags;
        (void)parse_source("fn f(x:int)int = x == 0 => 1", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].got == "=>");
        CHECK(diags.errors()[0].hint.find("only valid in 'test f: args => expected'") != std::string::npos);
    }
    // 9. Python 'in' membership operator
    {
        cai::DiagBag diags;
        (void)parse_source("fn f(xs:[int])[int] = xs | filter _ in 0..5", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].got == "in");
        CHECK(diags.errors()[0].hint.find("CAI has no 'in' operator") != std::string::npos);
    }
    // 10. Paren-free call 'len s' (Ident immediately followed by Ident)
    {
        cai::DiagBag diags;
        (void)parse_source("fn f(s:str)bool = len s == 0", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].got == "s");
        CHECK(diags.errors()[0].hint.find("function calls require parentheses") != std::string::npos);
    }
    // 11. Lambda syntax inside pipeline stage ('map fn x => ...', 'map i => ...', 'map (k -> ...)')
    {
        cai::DiagBag d1;
        (void)parse_source("fn f(xs:[int])[int] = xs | map fn x => x + 1", d1);
        CHECK(d1.has_errors());
        CHECK(d1.errors()[0].hint.find("CAI has no lambdas") != std::string::npos);

        cai::DiagBag d2;
        (void)parse_source("fn f(xs:[int])[bool] = (xs | map i => i > 0)", d2);
        CHECK(d2.has_errors());
        CHECK(d2.errors()[0].hint.find("CAI has no lambdas") != std::string::npos);

        cai::DiagBag d3;
        (void)parse_source("fn f(xs:[int])[int] = xs | map (k -> k * 3)", d3);
        CHECK(d3.has_errors());
        CHECK(d3.errors()[0].hint.find("CAI has no lambdas") != std::string::npos);
    }
    // 12. Type keyword used as conversion function ('str(_)', 'int(x)')
    {
        cai::DiagBag diags;
        (void)parse_source("fn f(s:str)[str] = s | map str(_)", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].got == "str");
        CHECK(diags.errors()[0].hint.find("type keyword, not a conversion function") != std::string::npos);
    }
}

cai::Program analyze_source(std::string_view src, cai::DiagBag& diags) {
    cai::Program prog = parse_source(src, diags);
    if (diags.has_errors()) {
        return prog;
    }
    cai::SemanticAnalyzer sema(diags);
    (void)sema.analyze(prog);
    return prog;
}

void test_parser_run4_ood_diagnostics() {
    // 1. Missing '=' after function return type (no cascading errors, recovers for next top-level fn)
    {
        cai::DiagBag diags;
        const cai::Program prog = parse_source(
            "fn count_vowels(s:str)int\n"
            "  s | filter == \"a\" | count\n"
            "fn ok_next(x:int)int = x + 1\n",
            diags);
        CHECK(diags.has_errors());
        CHECK(diags.size() == 1);
        CHECK(prog.functions.size() == 1);
        const std::string json = diags.format_ai_json(0.05);
        CHECK(json.find("\"ok\":false") != std::string::npos);
        CHECK(json.find("\"code\":\"E_SYNTAX\"") != std::string::npos);
        CHECK(json.find("expected '=', 'req', or 'ens' after return type (e.g. 'fn f(x:int)int = expr')") !=
              std::string::npos);
    }

    // 2. Trailing argument after nullary pipeline stages ('min', 'max', 'sum', 'count')
    {
        cai::DiagBag d_min;
        (void)parse_source(
            "fn min_pos(xs:[int], fallback:int)int = xs | filter > 0 | min fallback", d_min);
        CHECK(d_min.has_errors());
        CHECK(d_min.size() == 1);
        const std::string j_min = d_min.format_ai_json(0.05);
        CHECK(j_min.find("\"code\":\"E_SYNTAX\"") != std::string::npos);
        CHECK(j_min.find("\"want\":\"(\"") == std::string::npos);
        CHECK(j_min.find(
                  "'min' takes no arguments; bind filtered list first, e.g. 'let ys = ...; if len(ys) == 0 then fallback else ys | min'") !=
              std::string::npos);

        cai::DiagBag d_max;
        (void)parse_source("fn max_pos(xs:[int], fallback:int)int = xs | filter > 0 | max (fallback)", d_max);
        CHECK(d_max.has_errors());
        CHECK(d_max.size() == 1);
        const std::string j_max = d_max.format_ai_json(0.05);
        CHECK(j_max.find("\"code\":\"E_SYNTAX\"") != std::string::npos);
        CHECK(j_max.find(
                  "'max' takes no arguments; bind filtered list first, e.g. 'let ys = ...; if len(ys) == 0 then fallback else ys | max'") !=
              std::string::npos);

        cai::DiagBag d_sum;
        (void)parse_source("fn s_all(xs:[int])int = xs | sum 0", d_sum);
        CHECK(d_sum.has_errors());
        CHECK(d_sum.size() == 1);
        const std::string j_sum = d_sum.format_ai_json(0.05);
        CHECK(j_sum.find("\"code\":\"E_SYNTAX\"") != std::string::npos);
        CHECK(j_sum.find("'sum' takes no arguments; write '... | sum' directly") != std::string::npos);

        cai::DiagBag d_cnt;
        (void)parse_source("fn c_a(s:str)int = s | count \"a\"", d_cnt);
        CHECK(d_cnt.has_errors());
        CHECK(d_cnt.size() == 1);
        const std::string j_cnt = d_cnt.format_ai_json(0.05);
        CHECK(j_cnt.find("\"code\":\"E_SYNTAX\"") != std::string::npos);
        CHECK(j_cnt.find("'count' takes no arguments; write '... | count' directly") !=
              std::string::npos);
    }

    // 2b. Regression: valid expressions & delimiters following nullary stages must parse & typecheck cleanly
    {
        cai::DiagBag ok_diags;
        const std::string_view valid_nullary_continuations = R"(
fn id_int(x:int)int = x
fn combo(xs:[int])int
  req (xs | count) > 0
  = let m = xs | max;
    let pair = [m, xs | min];
    if (xs | count) == 0 then 0 else (xs | sum) + pair[0] - pair[1]

test id_int: [1, 2, 3] | sum => 6; [4, 9] | max => 9
test ([1, 2, 3] | min) + 1 == 2
)";
        (void)analyze_source(valid_nullary_continuations, ok_diags);
        if (ok_diags.has_errors()) {
            std::cerr << ok_diags.format_human("valid_nullary.cai");
        }
        CHECK(!ok_diags.has_errors());
    }

    // 3. Local 'fn' closure inside an expression (no cascading 'want function name' error)
    {
        cai::DiagBag diags;
        (void)parse_source(
            "fn total_tax(xs:[int], exempt:int)int req exempt >= 0 =\n"
            "  let tax = fn(x:int)int = if x <= exempt then 0 else x - exempt;\n"
            "  xs | map tax | sum\n",
            diags);
        CHECK(diags.has_errors());
        CHECK(diags.size() == 1);
        const std::string json = diags.format_ai_json(0.05);
        CHECK(json.find("\"code\":\"E_SYNTAX\"") != std::string::npos);
        CHECK(json.find(
                  "CAI has no local closures; define a top-level 'fn helper(...)' or inline the expression (e.g. 'map if ...')") !=
              std::string::npos);
    }

    // 4. Lambda arrow '_ =>' or '<ident> =>' after pipeline stages ('filter', 'map', 'any', 'all')
    {
        cai::DiagBag d_under;
        (void)parse_source(
            "fn fb(n:int)int = 1..n | map _ => if _ % 3 == 0 then 1 else 0 | sum", d_under);
        CHECK(d_under.has_errors());
        CHECK(d_under.size() == 1);
        const std::string j_under = d_under.format_ai_json(0.05);
        CHECK(j_under.find("\"code\":\"E_SYNTAX\"") != std::string::npos);
        CHECK(j_under.find(
                  "remove '_ =>' and write the stage expression directly using '_' (e.g. 'map if _ > 0 then ... else ...')") !=
              std::string::npos);

        cai::DiagBag d_ident;
        (void)parse_source("fn pos(xs:[int])[int] = xs | filter k => k > 0", d_ident);
        CHECK(d_ident.has_errors());
        CHECK(d_ident.size() == 1);
        const std::string j_ident = d_ident.format_ai_json(0.05);
        CHECK(j_ident.find("\"code\":\"E_SYNTAX\"") != std::string::npos);
        CHECK(j_ident.find(
                  "remove 'k =>' and write the stage expression directly using '_' (e.g. 'map if _ > 0 then ... else ...')") !=
              std::string::npos);

        // Verify RAII reset: a malformed grouped test case must not leak grouped-test-arg state into subsequent fns
        cai::DiagBag d_raii;
        (void)parse_source(
            "fn id(x:int)int = x\n"
            "test id: let bad = 1; bad => 1\n"
            "fn after_bad(n:int)[int] = 1..n | any _ => _ > 0\n",
            d_raii);
        CHECK(d_raii.size() == 2);
        const std::string j_raii = d_raii.format_ai_json(0.05);
        CHECK(j_raii.find("remove '_ =>' and write the stage expression directly using '_'") !=
              std::string::npos);
    }

    // 5. Accidental single '=' instead of '==' inside 'req' precondition
    {
        cai::DiagBag d_simple;
        (void)parse_source("fn check_empty(s:str)int req s = \"\" = 0", d_simple);
        CHECK(d_simple.has_errors());
        CHECK(d_simple.size() == 1);
        const std::string j_simple = d_simple.format_ai_json(0.05);
        CHECK(j_simple.find("\"code\":\"E_SYNTAX\"") != std::string::npos);
        CHECK(j_simple.find(
                  "unexpected second '='; did you mean '==' inside 'req'/'ens'? Single '=' starts the function body") !=
              std::string::npos);

        cai::DiagBag d_run4;
        (void)parse_source(
            "fn extract_digits(s:str)[str] req s = \"\" = [] = s | filter _ >= \"0\" && _ <= \"9\"",
            d_run4);
        CHECK(d_run4.has_errors());
        CHECK(d_run4.size() == 1);
        const std::string j_run4 = d_run4.format_ai_json(0.05);
        CHECK(j_run4.find("\"code\":\"E_SYNTAX\"") != std::string::npos);
        CHECK(j_run4.find(
                  "unexpected second '='; did you mean '==' inside 'req'/'ens'? Single '=' starts the function body") !=
              std::string::npos);
    }
}

void test_sema_valid_types_and_empty_lists() {
    const std::string_view src = R"(
fn is_even(n:int)bool = if n == 0 then true else is_odd(n - 1)
fn is_odd(n:int)bool  = if n == 0 then false else is_even(n - 1)

fn spd_safe(xs:[int])int = xs | filter >0 | map *2 | sum

fn empty_strs()[str] = []

fn pick_list(flag:bool)[int] = if flag then [] else [1, 2]
fn pick_list2(flag:bool)[int] = if flag then [1, 2] else []

fn first_char(s:str)str req len(s) > 0 = s[0] + "!"

fn bool_Flags(xs:[int])[bool] = xs | map >0

test is_even(4)
test spd_safe([]) == 0
test empty_strs() == []
test [] == pick_list(true)
test len([]) == 0
test ([] | count) == 0
test first_char("hi") == "h!"
test (1..5 | all >0)
test (bool_Flags([-1, 2]) | any == true)
)";
    cai::DiagBag diags;
    const cai::Program prog = analyze_source(src, diags);
    if (diags.has_errors()) {
        std::cerr << diags.format_human("sema_valid.cai");
    }
    CHECK(!diags.has_errors());

    // Verify spd_safe([]) call resolved '[]' argument concrete type to [int]
    if (prog.tests.size() >= 2) {
        const auto* eq = dynamic_cast<const cai::BinaryExpr*>(prog.tests[1].expr.get());
        CHECK(eq != nullptr);
        if (eq) {
            const auto* call = dynamic_cast<const cai::CallExpr*>(eq->lhs.get());
            CHECK(call != nullptr && call->args.size() == 1);
            if (call && call->args.size() == 1) {
                CHECK(call->args[0]->resolved_type == cai::Type::make_list(cai::Type::make_int()));
            }
        }
    }
}

void test_sema_error_diagnostics() {
    // 1. Numeric map on [str] -> E_TYPE
    {
        cai::DiagBag diags;
        (void)analyze_source("fn bad(xs:[str])[str] = xs | map *2", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_TYPE");
    }
    // 2. Mixing int and float without coercion -> E_TYPE
    {
        cai::DiagBag diags;
        (void)analyze_source("fn bad(a:int, b:float)float = a + b", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_TYPE");
        CHECK(diags.errors()[0].hint.find("mix int and float") != std::string::npos);
    }
    // 3. Piping scalar output of 'sum' into 'map' -> E_PIPE
    {
        cai::DiagBag diags;
        (void)analyze_source("fn bad(xs:[int])int = xs | sum | map *2", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_PIPE");
    }
    // 4. Accidental 'map -_' (placeholder inside OpSection RHS) -> E_PIPE with negation hint
    {
        cai::DiagBag diags;
        (void)analyze_source("fn bad(xs:[int])[int] = xs | map -_", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_PIPE");
        CHECK(diags.errors()[0].hint.find("map (-_)") != std::string::npos);
    }
    // 5. Placeholder '_' outside pipeline -> E_PIPE
    {
        cai::DiagBag diags;
        (void)analyze_source("fn bad(x:int)int = _ + x", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_PIPE");
    }
    // 6. Wrong arity -> E_ARITY
    {
        cai::DiagBag diags;
        (void)analyze_source("fn f(x:int)int = x\ntest f(1, 2) == 1", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_ARITY");
    }
    // 7. Unknown variable -> E_NAME
    {
        cai::DiagBag diags;
        (void)analyze_source("fn f(x:int)int = y", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_NAME");
    }
}

void test_codegen_loop_fusion_and_features() {
    const std::string_view src = R"(
fn spd(xs:[int])int
  req len(xs) > 0
  = xs | filter >0 | map *2 | sum

fn even_sq(n:int)int
  = 1..n + 1 | filter _ % 2 == 0 | map _ * _ | sum

fn count_char(s:str, ch:str)int
  = s | filter == ch | count

fn best(xs:[int])int
  = xs | min

test spd: [1, -2, 3] => 8
test even_sq: 6 => 56; 0 => 0
test count_char: "banana", "a" => 3; "", "a" => 0
test best([4, 2, 9]) == 2
)";
    cai::DiagBag diags;
    const cai::Program prog = analyze_source(src, diags);
    CHECK(!diags.has_errors());
    CHECK(prog.tests.size() == 6);

    cai::CppCodeGenerator gen;
    const std::string cpp = gen.generate(prog, cai::CodegenOptions{true});

    // 1. Verify single fused loop for spd and str without intermediate vector push_back
    CHECK(cpp.find("for (const std::int64_t ") != std::string::npos);
    CHECK(cpp.find("for (const char ") != std::string::npos);
    CHECK(cpp.find("push_back") == std::string::npos);
    // 2. Verify '1..n + 1' fused directly into C++ for-loop without cai_range helper!
    CHECK(cpp.find("cai_range") == std::string::npos);
    // 3. Verify empty-sequence std::runtime_error guard on min
    CHECK(cpp.find("std::runtime_error(\"CAI min on empty sequence\")") != std::string::npos);
    // 4. Verify test main emitted
    CHECK(cpp.find("int main()") != std::string::npos);
}

void test_v02_ranges_str_pipes_and_grouped_tests() {
    // 1. Lexer & Parser: '1..5' vs float '1.5', precedence '0..n + 1', empty '5..2 == []', 0-arg grouped test
    const std::string_view valid_v02 = R"(
fn answer()int = 42
fn dot(a:[int], b:[int])int req len(a) == len(b) = 0..len(a) | map a[_] * b[_] | sum
fn strip_spaces(s:str)[str] = s | filter != " "

test answer: () => 42
test dot: [1, 2], [3, 4] => 11; [], [] => 0; [5], [(let k = 2; k + 1)] => 15
test strip_spaces: "a b" => ["a", "b"]; "" => []
test 5..2 == []
test 2..2 == []
test 0..3 == [0, 1, 2]
)";
    {
        cai::DiagBag diags;
        const cai::Program prog = analyze_source(valid_v02, diags);
        if (diags.has_errors()) {
            std::cerr << diags.format_human("valid_v02.cai");
        }
        CHECK(!diags.has_errors());
        CHECK(prog.tests.size() == 9);

        cai::CppCodeGenerator gen;
        const std::string cpp = gen.generate(prog, cai::CodegenOptions{true});
        // Standalone '5..2 == []' uses cai_range helper
        CHECK(cpp.find("cai_range") != std::string::npos);
    }

    // 2. Legacy 'range(0, 5)' rejected with migration hint to 'a..b'
    {
        cai::DiagBag diags;
        (void)analyze_source("fn f(n:int)int = range(0, n) | sum", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_NAME");
        CHECK(diags.errors()[0].want == "a..b");
    }

    // 3. Chained '1..2..3' rejected cleanly
    {
        cai::DiagBag diags;
        (void)analyze_source("test 1..2..3 == []", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_SYNTAX");
    }

    // 4. Unparenthesized 'let' inside grouped test case rejected with ';' hint
    {
        cai::DiagBag diags;
        (void)analyze_source("fn f(x:int)int = x\ntest f: let a = 1; a => 1", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_SYNTAX");
        CHECK(diags.errors()[0].hint.find("wrap 'let' in parentheses") != std::string::npos);
    }

    // 5. Accidental '==' instead of '=>' in grouped test case gets targeted hint
    {
        cai::DiagBag diags;
        (void)analyze_source("fn f(x:int)int = x\ntest f: 1 == 1; 2 == 2", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_SYNTAX");
        CHECK(diags.errors()[0].hint.find("use '=>' instead of '=='") != std::string::npos);
    }
}

void test_v03_fold() {
    // 1. Valid fold patterns: Horner, filtered+mapped fused fold, range fold, string fold,
    //    if-inside-fold, nested fold reading outer acc in init_expr, sequential folds, outer param 'acc', let-shadow 'acc'
    const std::string_view valid_fold_src = R"(
fn horner(coeffs:[float], x:float)float
  = coeffs | fold(0.0) acc * x + _

fn fused_pos_double(xs:[int])int
  = xs | filter >0 | map *2 | fold(0) acc + _

fn fact_fold(n:int)int
  req n >= 0
  = 1..n + 1 | fold(1) acc * _

fn rev_str(s:str)str
  = s | fold("") _ + acc

fn max_or_zero(xs:[int])int
  = xs | fold(0) if _ > acc then _ else acc

fn nested_fold_outer_acc(xs:[int], ys:[int])int
  = xs | fold(0) (ys | fold(acc + _) acc + _)

fn param_acc_ok(xs:[int], acc:int)int
  = let a = xs | fold(acc) acc + _;
    let b = xs | fold(0) (let acc = acc + 1; acc + _);
    a + b + acc
)";
    {
        cai::DiagBag diags;
        const cai::Program prog = analyze_source(valid_fold_src, diags);
        if (diags.has_errors()) {
            std::cerr << diags.format_human("v03_fold.cai");
        }
        CHECK(!diags.has_errors());
        CHECK(prog.functions.size() == 7);

        cai::CppCodeGenerator gen;
        const std::string cpp = gen.generate(prog, cai::CodegenOptions{false});
        // Verify single fused loop for filter+map+fold (zero intermediate vector push_back)
        CHECK(cpp.find("push_back") == std::string::npos);
        CHECK(cpp.find("cai_acc_") != std::string::npos);
        CHECK(cpp.find("cai_let_acc_") != std::string::npos);
        CHECK(cpp.find("// Generated by CAI v0.5.0 C++20 transpiler") != std::string::npos);
    }

    // 2. OOD parser hint: missing '(' after fold
    {
        cai::DiagBag diags;
        (void)parse_source("fn f(xs:[int])int = xs | fold 0 acc + _", diags);
        CHECK(diags.has_errors());
        CHECK(diags.size() == 1);
        const std::string j = diags.format_ai_json(0.05);
        CHECK(j.find("\"code\":\"E_SYNTAX\"") != std::string::npos);
        CHECK(j.find("fold requires parentheses around the initial value: 'fold(init) expr' using 'acc' and '_'") !=
              std::string::npos);
    }

    // 3. OOD parser hint: comma inside fold(...)
    {
        cai::DiagBag diags;
        (void)parse_source("fn f(xs:[int])int = xs | fold(0, acc + _)", diags);
        CHECK(diags.has_errors());
        CHECK(diags.size() == 1);
        const std::string j = diags.format_ai_json(0.05);
        CHECK(j.find("\"code\":\"E_SYNTAX\"") != std::string::npos);
        CHECK(j.find("write 'fold(init) expr' with the body after ')', not inside parentheses (use 'acc' and '_')") !=
              std::string::npos);
    }

    // 4. OOD parser hints: lambda arrows after fold(init)
    {
        cai::DiagBag d1;
        (void)parse_source("fn f(xs:[int])int = xs | fold(0) (acc, x) => acc + x", d1);
        CHECK(d1.has_errors());
        CHECK(d1.size() == 1);
        CHECK(d1.errors()[0].code == "E_SYNTAX");
        CHECK(d1.errors()[0].hint.find("CAI has no lambdas; write 'fold(init) expr' directly using 'acc' and '_'") !=
              std::string::npos);

        cai::DiagBag d2;
        (void)parse_source("fn f(xs:[int])int = xs | fold(0) acc, x => acc + x", d2);
        CHECK(d2.has_errors());
        CHECK(d2.size() == 1);
        CHECK(d2.errors()[0].code == "E_SYNTAX");
        CHECK(d2.errors()[0].hint.find("CAI has no lambdas; write 'fold(init) expr' directly using 'acc' and '_'") !=
              std::string::npos);

        cai::DiagBag d3;
        (void)parse_source("fn f(xs:[int])int = xs | fold(0) _ => acc + _", d3);
        CHECK(d3.has_errors());
        CHECK(d3.size() == 1);
        CHECK(d3.errors()[0].code == "E_SYNTAX");
        CHECK(d3.errors()[0].hint.find("CAI has no lambdas; write 'fold(init) expr' directly using 'acc' and '_'") !=
              std::string::npos);
    }

    // 5. Sema: body type mismatch -> E_TYPE
    {
        cai::DiagBag diags;
        (void)analyze_source("fn f(xs:[int])int = xs | fold(0) \"bad\"", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_TYPE");
    }

    // 6. Sema: untyped empty list in fold(init) without contextual element type -> E_TYPE
    {
        cai::DiagBag diags;
        (void)analyze_source("fn f(xs:[int])int = let ys = xs | fold([]) acc; len(ys)", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_TYPE");
    }

    // 7. Sema: piping directly after terminal fold -> E_PIPE with parenthesis hint
    {
        cai::DiagBag diags;
        (void)analyze_source("fn f(s:str)int = s | fold(\"\") _ + acc | count", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_PIPE");
        CHECK(diags.errors()[0].hint.find("'fold' is a terminal reduction stage") != std::string::npos);
    }
}

void test_v03_indexing_and_slicing() {
    // 1. Valid indexing: palindrome, strictly increasing, chained 2D indexing, [bool] indexing
    const std::string_view valid_idx_src = R"(
fn is_palindrome(s:str)bool
  = 0..len(s) / 2 | all s[_] == s[len(s) - 1 - _]

fn is_strictly_inc(xs:[int])bool
  = 1..len(xs) | all xs[_ - 1] < xs[_]

fn cell(grid:[[int]], i:int, j:int)int
  = grid[i][j]

fn flag_at(flags:[bool], i:int)bool
  = flags[i]
)";
    {
        cai::DiagBag diags;
        const cai::Program prog = analyze_source(valid_idx_src, diags);
        if (diags.has_errors()) {
            std::cerr << diags.format_human("v03_index.cai");
        }
        CHECK(!diags.has_errors());

        cai::CppCodeGenerator gen;
        const std::string cpp = gen.generate(prog, cai::CodegenOptions{false});
        CHECK(cpp.find("#include <stdexcept>") != std::string::npos);
        CHECK(cpp.find("#include <cstddef>") != std::string::npos);
        CHECK(cpp.find("inline const T& cai_at(") != std::string::npos);
        CHECK(cpp.find("inline bool cai_at(const std::vector<bool>&") != std::string::npos);
        CHECK(cpp.find("inline std::string cai_str_at(") != std::string::npos);
        CHECK(cpp.find("throw std::out_of_range(\"index out of bounds\")") != std::string::npos);
    }

    // 2. OOD parser hints: slicing with '..' or ':'
    {
        cai::DiagBag d_range;
        (void)parse_source("fn f(s:str)str = s[0..3]", d_range);
        CHECK(d_range.has_errors());
        CHECK(d_range.size() == 1);
        CHECK(d_range.errors()[0].code == "E_SYNTAX");
        CHECK(d_range.errors()[0].hint.find("indexing takes a single int index (slicing is not supported") !=
              std::string::npos);
        CHECK(d_range.errors()[0].hint.find("map s[_]' yields [str], not str") != std::string::npos);
        CHECK(d_range.errors()[0].hint.find("map xs[_]") == std::string::npos);

        cai::DiagBag d_colon;
        (void)parse_source("fn f(xs:[int])[int] = xs[1:3]", d_colon);
        CHECK(d_colon.has_errors());
        CHECK(d_colon.size() == 1);
        CHECK(d_colon.errors()[0].code == "E_SYNTAX");
        CHECK(d_colon.errors()[0].hint.find("indexing takes a single int index (slicing is not supported") !=
              std::string::npos);
        CHECK(d_colon.errors()[0].hint.find("map s[_]' yields [str], not str") != std::string::npos);

        cai::DiagBag d_prefix_colon;
        (void)parse_source("fn f(s:str)str = s[:3]", d_prefix_colon);
        CHECK(d_prefix_colon.has_errors());
        CHECK(d_prefix_colon.size() == 1);
        CHECK(d_prefix_colon.errors()[0].code == "E_SYNTAX");
        CHECK(d_prefix_colon.errors()[0].hint.find("indexing takes a single int index (slicing is not supported") !=
              std::string::npos);
    }

    // 3. Sema: invalid index type and invalid base type -> E_TYPE
    {
        cai::DiagBag d_idx;
        (void)analyze_source("fn f(xs:[int])int = xs[\"0\"]", d_idx);
        CHECK(d_idx.has_errors());
        CHECK(d_idx.errors()[0].code == "E_TYPE");

        cai::DiagBag d_base;
        (void)analyze_source("fn f(x:int)int = x[0]", d_base);
        CHECK(d_base.has_errors());
        CHECK(d_base.errors()[0].code == "E_TYPE");
    }
}

void test_v03_ens_postconditions() {
    // 1. Valid ens: standalone ens, combined req+ens, nested pipeline inside ens ('ens _ | all _ > 0')
    const std::string_view valid_ens_src = R"(
fn abs_val(x:int)int
  ens _ >= 0
  = if x < 0 then -x else x

fn pos_double(xs:[int])[int]
  req len(xs) >= 0
  ens _ | all _ > 0
  = xs | filter >0 | map *2

fn broken_ens(x:int)int
  ens _ > 0
  = x - 10
)";
    {
        cai::DiagBag diags;
        const cai::Program prog = analyze_source(valid_ens_src, diags);
        if (diags.has_errors()) {
            std::cerr << diags.format_human("v03_ens.cai");
        }
        CHECK(!diags.has_errors());

        cai::CppCodeGenerator gen;
        const std::string cpp = gen.generate(prog, cai::CodegenOptions{false});
        CHECK(cpp.find("#include <stdexcept>") != std::string::npos);
        CHECK(cpp.find("const auto cai_res = (") != std::string::npos);
        CHECK(cpp.find("throw std::logic_error(\"postcondition failed: abs_val\")") != std::string::npos);
        CHECK(cpp.find("throw std::logic_error(\"postcondition failed: pos_double\")") != std::string::npos);
        // Zero-copy PlaceholderExpr pipeline iteration in ens: 'for (const std::int64_t cai_el_... : cai_res)'
        CHECK(cpp.find(" : cai_res)") != std::string::npos);
    }

    // 2. OOD parser hint: reversed 'ens ... req ...'
    {
        cai::DiagBag diags;
        (void)parse_source("fn f(x:int)int ens _ >= 0 req x > 0 = x", diags);
        CHECK(diags.has_errors());
        CHECK(diags.size() == 1);
        const std::string j = diags.format_ai_json(0.05);
        CHECK(j.find("\"code\":\"E_SYNTAX\"") != std::string::npos);
        CHECK(j.find("write 'req' before 'ens' (e.g. 'fn f(x:int)int req ... ens ... = expr')") !=
              std::string::npos);
    }

    // 3. OOD parser hint: accidental single '=' inside 'ens'
    {
        cai::DiagBag diags;
        (void)parse_source("fn f(x:int)int ens _ = 0 = 0", diags);
        CHECK(diags.has_errors());
        CHECK(diags.size() == 1);
        const std::string j = diags.format_ai_json(0.05);
        CHECK(j.find("\"code\":\"E_SYNTAX\"") != std::string::npos);
        CHECK(j.find("unexpected second '='; did you mean '==' inside 'req'/'ens'? Single '=' starts the function body") !=
              std::string::npos);
    }

    // 4. Sema: non-bool ens -> E_TYPE
    {
        cai::DiagBag diags;
        (void)analyze_source("fn f(x:int)int ens _ + 1 = x", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_TYPE");
    }
}

void test_v031_diagnostics_and_hardening() {
    // 1. 'ens' placed after '= body' gives accurate ordering hint instead of claiming a second '='
    {
        cai::DiagBag d1;
        (void)parse_source("fn f(x:int)int req x > 0 = x ens _ >= 0", d1);
        CHECK(d1.has_errors());
        CHECK(d1.errors()[0].code == "E_SYNTAX");
        CHECK(d1.errors()[0].hint.find("place 'ens' before '= body'") != std::string::npos);

        cai::DiagBag d2;
        (void)parse_source("fn f(x:int)int = x ens _ >= 0", d2);
        CHECK(d2.has_errors());
        CHECK(d2.errors()[0].code == "E_SYNTAX");
        CHECK(d2.errors()[0].hint.find("place 'ens' before '= body'") != std::string::npos);
    }

    // 2. Prose on next line after function body is not misdiagnosed as paren-free call
    {
        cai::DiagBag diags;
        (void)parse_source("fn f(x:int)int = x\nThis explains f", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_SYNTAX");
        CHECK(diags.errors()[0].hint.find("unexpected token after function body") != std::string::npos);
    }

    // 3. Type keyword conversion hint is accurate for non-str types, and no stale "v0.1"
    {
        cai::DiagBag d_int;
        (void)parse_source("fn f(x:float)int = int(x)", d_int);
        CHECK(d_int.has_errors());
        CHECK(d_int.errors()[0].hint.find("type keyword, not a conversion function") != std::string::npos);
        CHECK(d_int.errors()[0].hint.find("1-char 'str'") == std::string::npos);

        cai::DiagBag d_keep;
        (void)parse_source("fn f(xs:[int])[int] = xs | keep >0", d_keep);
        CHECK(d_keep.has_errors());
        CHECK(d_keep.errors()[0].hint.find("v0.1") == std::string::npos);
    }

    // 4. INT64_MIN literal parses, typechecks, and emits exact safe C++20 expression
    {
        cai::DiagBag diags;
        const cai::Program prog = analyze_source("fn min_i64()int = -9223372036854775808", diags);
        CHECK(!diags.has_errors());
        cai::CppCodeGenerator gen;
        const std::string cpp = gen.generate(prog);
        CHECK(cpp.find("(-9223372036854775807LL - 1LL)") != std::string::npos);
    }

    // 5. 'req' referencing '_' is rejected cleanly with E_PIPE
    {
        cai::DiagBag diags;
        (void)analyze_source("fn f(x:int)int req _ > 0 = x", diags);
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_PIPE");
    }

    // 6. UTF-8 BOM at byte 0 is silently skipped without shifting line/col
    {
        const std::string bom_src = std::string("\xEF\xBB\xBF") + "fn ok()int = 42\n";
        cai::DiagBag diags;
        cai::Lexer lex(bom_src, diags);
        const auto toks = lex.tokenize();
        CHECK(!diags.has_errors());
        CHECK(!toks.empty() && toks[0].kind == cai::TokenKind::KwFn);
        CHECK(!toks.empty() && toks[0].line == 1 && toks[0].col == 1);
    }

    // 7. Non-ASCII valid UTF-8 and lone invalid bytes produce valid UTF-8 --ai-json
    {
        // Valid 2-byte UTF-8 U+00E9 ('é') outside string => single E_LEX diagnostic, valid UTF-8
        const std::string utf8_src = std::string("fn f()int = 1 ") + "\xC3\xA9" + "\n";
        cai::DiagBag diags;
        cai::Lexer lex(utf8_src, diags);
        (void)lex.tokenize();
        CHECK(diags.size() == 1);
        CHECK(diags.errors()[0].code == "E_LEX");
        CHECK(diags.errors()[0].got == "\xC3\xA9");

        // Invalid lone byte 0xFF => pure ASCII '<0xFF>' in got
        const std::string bad_src = std::string("fn f()int = 1 ") + "\xFF" + "\n";
        cai::DiagBag bad_diags;
        cai::Lexer bad_lex(bad_src, bad_diags);
        (void)bad_lex.tokenize();
        CHECK(bad_diags.size() == 1);
        CHECK(bad_diags.errors()[0].got == "<0xFF>");
    }

    // 8. DiagBag::json_escape handles quotes, backslashes, control chars, valid & invalid UTF-8
    {
        std::string raw;
        raw.push_back('"');
        raw.push_back('\\');
        raw.push_back('\b');
        raw.push_back('\f');
        raw.push_back('\n');
        raw.push_back('\r');
        raw.push_back('\t');
        raw.push_back('\x01');
        raw += "\xC3\xA9"; // valid UTF-8 'é'
        raw.push_back(static_cast<char>(0xFF)); // invalid lone byte
        raw.push_back(static_cast<char>(0xC3)); // truncated UTF-8 lead byte
        const std::string esc = cai::DiagBag::json_escape(raw);
        CHECK(esc.find("\\\"\\\\\\b\\f\\n\\r\\t\\u0001") != std::string::npos);
        CHECK(esc.find("\xC3\xA9") != std::string::npos);
        CHECK(esc.find("\\u00ff\\u00c3") != std::string::npos);
    }

    // 9. Huge integer literal produces bounded --ai-json payload (< 512 bytes)
    {
        const std::string huge_src = "fn f()int = " + std::string(20000, '9') + "\n";
        cai::DiagBag diags;
        (void)parse_source(huge_src, diags);
        CHECK(diags.has_errors());
        const std::string json = diags.format_ai_json(0.1);
        CHECK(json.size() < 512);
        CHECK(json.find("...") != std::string::npos);
    }

    // 10. Deep nesting & long chains fail gracefully with E_SYNTAX instead of stack-overflowing
    {
        const std::string deep_parens =
            "fn f()int = " + std::string(300, '(') + "1" + std::string(300, ')') + "\n";
        cai::DiagBag d_parens;
        (void)parse_source(deep_parens, d_parens);
        CHECK(d_parens.has_errors());
        CHECK(d_parens.errors()[0].code == "E_SYNTAX");
        CHECK(d_parens.errors()[0].hint.find("maximum depth") != std::string::npos);

        const std::string deep_type =
            "fn f(x:" + std::string(150, '[') + "int" + std::string(150, ']') + ")int = 0\n";
        cai::DiagBag d_type;
        (void)parse_source(deep_type, d_type);
        CHECK(d_type.has_errors());
        CHECK(d_type.errors()[0].code == "E_SYNTAX");
        CHECK(d_type.errors()[0].hint.find("maximum depth") != std::string::npos);

        std::string deep_unary = "fn f()int = ";
        for (int i = 0; i < 300; ++i) deep_unary += "- ";
        deep_unary += "1\n";
        cai::DiagBag d_unary;
        (void)parse_source(deep_unary, d_unary);
        CHECK(d_unary.has_errors());
        CHECK(d_unary.errors()[0].code == "E_SYNTAX");
        CHECK(d_unary.errors()[0].hint.find("maximum depth") != std::string::npos);

        std::string long_chain = "fn f()int = 1";
        for (int i = 0; i < 600; ++i) long_chain += " + 1";
        long_chain += "\n";
        cai::DiagBag d_chain;
        (void)parse_source(long_chain, d_chain);
        CHECK(d_chain.has_errors());
        CHECK(d_chain.errors()[0].code == "E_SYNTAX");
        CHECK(d_chain.errors()[0].hint.find("maximum length") != std::string::npos);

        std::string long_idx = "fn f(x:[int])int = x";
        for (int i = 0; i < 600; ++i) long_idx += "[0]";
        long_idx += "\n";
        cai::DiagBag d_idx;
        (void)parse_source(long_idx, d_idx);
        CHECK(d_idx.has_errors());
        CHECK(d_idx.errors()[0].code == "E_SYNTAX");
        CHECK(d_idx.errors()[0].hint.find("maximum length") != std::string::npos);
    }
}

void test_v031_codegen_and_sema_fixes() {
    // 1. Nested empty lists preserve nesting depth in fallback typing ([[?]] -> [[int]])
    {
        const std::string_view src = R"(
test len([[]]) == 1
test ([[]] | count) == 1
test ([[]] == []) == false
test ([] == [[]]) == false
)";
        cai::DiagBag diags;
        const cai::Program prog = analyze_source(src, diags);
        CHECK(!diags.has_errors());
        cai::CppCodeGenerator gen;
        const std::string cpp = gen.generate(prog, cai::CodegenOptions{true});
        CHECK(cpp.find("std::vector<std::vector<std::int64_t>>{std::vector<std::int64_t>{}}") !=
              std::string::npos);
    }

    // 2. 'let' self-shadowing & chained shadowing emit distinct C++ names (no UB self-init)
    {
        const std::string_view src = R"(
fn self_sh(x:int)int = let x = x + 1; x
fn chain_sh(n:int)int = let a = n * 2; let a = a + 1; a
fn nested_sh(x:int)int = let y = (let x = x + 1; x * 2); x + y
fn fold_sh(xs:[int])int = xs | fold(0) (let acc = acc + _; let acc = acc * 2; acc)
)";
        cai::DiagBag diags;
        const cai::Program prog = analyze_source(src, diags);
        CHECK(!diags.has_errors());
        cai::CppCodeGenerator gen;
        const std::string cpp = gen.generate(prog);
        CHECK(cpp.find("const std::int64_t x = (x + 1LL)") == std::string::npos);
        CHECK(cpp.find("const std::int64_t a = (a + 1LL)") == std::string::npos);
        CHECK(cpp.find("cai_v_") != std::string::npos);
        CHECK(cpp.find("cai_let_acc_") != std::string::npos);
    }

    // 3. C++ keyword, macro, reserved-impl, global ::abs, fn-shadowing & 'failures' safety
    {
        const std::string_view src = R"(
fn abs(x:int)int = if x < 0 then -x else x
fn failures()int = 3
fn sq(x:int)int = x * x
fn shadow_param(sq:int)int = sq(sq)
fn shadow_let(n:int)int = let sq = sq(n); sq + 1
fn cpp_names(class:int, stdout:int, stdin:int, stderr:int, errno:int, EOF:int, NULL:int, INT64_MAX:int, __cdecl:int, _Upper:int)int
  = class + stdout + stdin + stderr + errno + EOF + NULL + INT64_MAX + __cdecl + _Upper

test abs(-3) == 3
test failures() == 3
test shadow_param(3) == 9
test shadow_let(3) == 10
)";
        cai::DiagBag diags;
        const cai::Program prog = analyze_source(src, diags);
        CHECK(!diags.has_errors());
        cai::CppCodeGenerator gen;
        const std::string cpp = gen.generate(prog, cai::CodegenOptions{true});
        CHECK(cpp.find("cai_id_abs") != std::string::npos);
        CHECK(cpp.find("cai_id_class") != std::string::npos);
        CHECK(cpp.find("cai_id_stdout") != std::string::npos);
        CHECK(cpp.find("cai_id_stdin") != std::string::npos);
        CHECK(cpp.find("cai_id_stderr") != std::string::npos);
        CHECK(cpp.find("cai_id_errno") != std::string::npos);
        CHECK(cpp.find("cai_id_EOF") != std::string::npos);
        CHECK(cpp.find("cai_id_NULL") != std::string::npos);
        CHECK(cpp.find("cai_id_INT64_MAX") != std::string::npos);
        CHECK(cpp.find("cai_id___cdecl") != std::string::npos);
        CHECK(cpp.find("cai_id__Upper") != std::string::npos);
        CHECK(cpp.find("int cai_failures = 0;") != std::string::npos);
        CHECK(cpp.find("#include <exception>") != std::string::npos);
        CHECK(cpp.find("catch (const std::exception& cai_ex)") != std::string::npos);
    }

    // 4. String escaping: octal escapes (no greedy \x) and length-explicit NUL strings + <cstddef>
    {
        const std::string src =
            std::string("fn s1()str = \"") + "\xC3\xA9" + "a\"\n"
            "fn s2()str = \"a\\0b\"\n";
        cai::DiagBag diags;
        const cai::Program prog = analyze_source(src, diags);
        CHECK(!diags.has_errors());
        cai::CppCodeGenerator gen;
        const std::string cpp = gen.generate(prog);
        CHECK(cpp.find("#include <cstddef>") != std::string::npos);
        CHECK(cpp.find("\\x") == std::string::npos);
        CHECK(cpp.find("\\303\\251a") != std::string::npos);
        CHECK(cpp.find("std::string(\"a\\000b\", static_cast<std::size_t>(3ULL))") != std::string::npos);
    }

    // 5. cai_range uses unsigned subtraction to prevent signed overflow UB
    {
        cai::DiagBag diags;
        const cai::Program prog = analyze_source("test 5..2 == []\n", diags);
        CHECK(!diags.has_errors());
        cai::CppCodeGenerator gen;
        const std::string cpp = gen.generate(prog, cai::CodegenOptions{true});
        CHECK(cpp.find("static_cast<std::uint64_t>(end) - static_cast<std::uint64_t>(start)") !=
              std::string::npos);
    }
}

bool all_expr_types_concrete(const cai::Expr& expr) {
    if (!expr.resolved_type.is_concrete()) {
        return false;
    }
    if (const auto* lst = dynamic_cast<const cai::ListLitExpr*>(&expr)) {
        for (const auto& el : lst->elements) {
            if (el && !all_expr_types_concrete(*el)) return false;
        }
    } else if (const auto* mp = dynamic_cast<const cai::MapLitExpr*>(&expr)) {
        for (const auto& entry : mp->entries) {
            if (entry.key && !all_expr_types_concrete(*entry.key)) return false;
            if (entry.value && !all_expr_types_concrete(*entry.value)) return false;
        }
    } else if (const auto* tup = dynamic_cast<const cai::TupleLitExpr*>(&expr)) {
        for (const auto& el : tup->elements) {
            if (el && !all_expr_types_concrete(*el)) return false;
        }
    } else if (const auto* u = dynamic_cast<const cai::UnaryExpr*>(&expr)) {
        return !u->operand || all_expr_types_concrete(*u->operand);
    } else if (const auto* b = dynamic_cast<const cai::BinaryExpr*>(&expr)) {
        return (!b->lhs || all_expr_types_concrete(*b->lhs)) &&
               (!b->rhs || all_expr_types_concrete(*b->rhs));
    } else if (const auto* r = dynamic_cast<const cai::RangeExpr*>(&expr)) {
        return (!r->start || all_expr_types_concrete(*r->start)) &&
               (!r->end || all_expr_types_concrete(*r->end));
    } else if (const auto* c = dynamic_cast<const cai::CallExpr*>(&expr)) {
        for (const auto& a : c->args) {
            if (a && !all_expr_types_concrete(*a)) return false;
        }
    } else if (const auto* idx = dynamic_cast<const cai::IndexExpr*>(&expr)) {
        return (!idx->target || all_expr_types_concrete(*idx->target)) &&
               (!idx->index || all_expr_types_concrete(*idx->index));
    } else if (const auto* fld = dynamic_cast<const cai::FieldExpr*>(&expr)) {
        return !fld->target || all_expr_types_concrete(*fld->target);
    } else if (const auto* tidx = dynamic_cast<const cai::TupleIndexExpr*>(&expr)) {
        return !tidx->target || all_expr_types_concrete(*tidx->target);
    } else if (const auto* let_e = dynamic_cast<const cai::LetExpr*>(&expr)) {
        return (!let_e->value || all_expr_types_concrete(*let_e->value)) &&
               (!let_e->body || all_expr_types_concrete(*let_e->body));
    } else if (const auto* if_e = dynamic_cast<const cai::IfExpr*>(&expr)) {
        return (!if_e->cond || all_expr_types_concrete(*if_e->cond)) &&
               (!if_e->then_branch || all_expr_types_concrete(*if_e->then_branch)) &&
               (!if_e->else_branch || all_expr_types_concrete(*if_e->else_branch));
    } else if (const auto* m = dynamic_cast<const cai::MatchExpr*>(&expr)) {
        if (m->scrutinee && !all_expr_types_concrete(*m->scrutinee)) return false;
        for (const auto& arm : m->arms) {
            if (arm.body && !all_expr_types_concrete(*arm.body)) return false;
        }
    } else if (const auto* tr = dynamic_cast<const cai::TryExpr*>(&expr)) {
        return !tr->operand || all_expr_types_concrete(*tr->operand);
    } else if (const auto* p = dynamic_cast<const cai::PipeExpr*>(&expr)) {
        if (p->source && !all_expr_types_concrete(*p->source)) return false;
        for (const auto& st : p->stages) {
            if (st.init_expr && !all_expr_types_concrete(*st.init_expr)) return false;
            if (st.arg && !all_expr_types_concrete(*st.arg)) return false;
        }
    }
    return true;
}

void test_v04a_lexer_and_parser_structs_tuples() {
    // 1. Critical lexer disambiguation: t.0.1, t.0.x, t.0..t.1, and error-token reset t.&0.5
    {
        cai::DiagBag diags;
        cai::Lexer lex("t.0.1 t.0.x t.0..t.1", diags);
        const auto toks = lex.tokenize();
        CHECK(!diags.has_errors());
        const std::vector<cai::TokenKind> expected = {
            cai::TokenKind::Ident, cai::TokenKind::Dot, cai::TokenKind::IntLit, cai::TokenKind::Dot, cai::TokenKind::IntLit,
            cai::TokenKind::Ident, cai::TokenKind::Dot, cai::TokenKind::IntLit, cai::TokenKind::Dot, cai::TokenKind::Ident,
            cai::TokenKind::Ident, cai::TokenKind::Dot, cai::TokenKind::IntLit, cai::TokenKind::DotDot,
            cai::TokenKind::Ident, cai::TokenKind::Dot, cai::TokenKind::IntLit,
            cai::TokenKind::Eof,
        };
        CHECK(toks.size() == expected.size());
        if (toks.size() == expected.size()) {
            for (std::size_t i = 0; i < expected.size(); ++i) {
                CHECK(toks[i].kind == expected[i]);
            }
        }
    }
    {
        // Reset prev_kind_ after skipped invalid token '&' so '0.5' still tokenizes as FloatLit
        cai::DiagBag diags;
        cai::Lexer lex("t.&0.5", diags);
        const auto toks = lex.tokenize();
        CHECK(diags.size() == 1);
        CHECK(diags.errors()[0].code == "E_LEX");
        bool saw_float = false;
        for (const auto& t : toks) {
            if (t.kind == cai::TokenKind::FloatLit && t.lexeme == "0.5") {
                saw_float = true;
            }
        }
        CHECK(saw_float);
    }

    // 2. Valid parsing of structs, tuples, chained access, nullary pipe followed by type, and grouped tests
    {
        const std::string_view src = R"(
fn sum_all(xs:[int])int = xs | sum
type Point = { x:float, y:float }
type Rect = { origin:Point, size:(float, float) }
fn swap(p:(int, int))(int, int) = (p.1, p.0)
fn deep(t:((int, Point), [str]))float = t.0.1.x + Point(1.0, 2.0).y
fn span(b:(int, int))int = b.0..b.1 | sum
fn fold_pair(xs:[int])(int, int) = (xs | fold(0) acc, xs | count)

test swap: (1, 2) => (2, 1); (0, -5) => (-5, 0)
test span: (1, 4) => 6
)";
        cai::DiagBag diags;
        const cai::Program prog = parse_source(src, diags);
        if (diags.has_errors()) {
            std::cerr << diags.format_human("v04a_parse.cai");
        }
        CHECK(!diags.has_errors());
        CHECK(prog.types.size() == 2);
        CHECK(prog.functions.size() == 5);
        CHECK(prog.tests.size() == 3);
    }

    // 3. Invalid struct / tuple syntax & bounds guards
    {
        // Empty struct '{}'
        cai::DiagBag d_empty;
        (void)parse_source("type Empty = {}", d_empty);
        CHECK(d_empty.has_errors());
        CHECK(d_empty.errors()[0].code == "E_SYNTAX");
        CHECK(d_empty.errors()[0].hint.find("at least 1 field") != std::string::npos);

        // Missing '=' in type decl
        cai::DiagBag d_no_eq;
        (void)parse_source("type Point { x:float, y:float }", d_no_eq);
        CHECK(d_no_eq.has_errors());
        CHECK(d_no_eq.errors()[0].hint.find("missing '='") != std::string::npos);

        // Type alias rejected
        cai::DiagBag d_alias;
        (void)parse_source("type Pair = (int, int)", d_alias);
        CHECK(d_alias.has_errors());
        CHECK(d_alias.errors()[0].hint.find("type aliases are not supported") != std::string::npos);

        // Built-in type redefinition rejected
        cai::DiagBag d_builtin;
        (void)parse_source("type int = { x:int }", d_builtin);
        CHECK(d_builtin.has_errors());
        CHECK(d_builtin.errors()[0].hint.find("cannot redefine built-in type") != std::string::npos);

        // 1-tuple type '(int)' and 0-tuple type '()'
        cai::DiagBag d_1tup_t;
        (void)parse_source("fn f(x:(int))int = 0", d_1tup_t);
        CHECK(d_1tup_t.has_errors());
        CHECK(d_1tup_t.errors()[0].hint.find("at least 2 element types") != std::string::npos);

        cai::DiagBag d_0tup_t;
        (void)parse_source("fn f()() = 0", d_0tup_t);
        CHECK(d_0tup_t.has_errors());
        CHECK(d_0tup_t.errors()[0].hint.find("empty unit type '()'") != std::string::npos);

        // 1-tuple literal '(1,)' and empty '()' expression
        cai::DiagBag d_1tup_e;
        (void)parse_source("fn f()int = (1,)", d_1tup_e);
        CHECK(d_1tup_e.has_errors());
        CHECK(d_1tup_e.errors()[0].hint.find("1-element tuples") != std::string::npos);

        cai::DiagBag d_0tup_e;
        (void)parse_source("fn f()int = ()", d_0tup_e);
        CHECK(d_0tup_e.has_errors());
        CHECK(d_0tup_e.errors()[0].hint.find("empty '()'") != std::string::npos);

        // Leading-zero tuple index 't.01', negative 't.-1', and huge overflowing tuple index
        cai::DiagBag d_lz;
        (void)parse_source("fn f(t:(int, int))int = t.01", d_lz);
        CHECK(d_lz.has_errors());
        CHECK(d_lz.errors()[0].hint.find(".0.1") != std::string::npos);

        cai::DiagBag d_neg;
        (void)parse_source("fn f(t:(int, int))int = t.-1", d_neg);
        CHECK(d_neg.has_errors());
        CHECK(d_neg.errors()[0].hint.find("non-negative") != std::string::npos);

        cai::DiagBag d_huge;
        const std::string huge_idx = "fn f(t:(int, int))int = t." + std::string(5000, '9') + "\n";
        (void)parse_source(huge_idx, d_huge);
        CHECK(d_huge.has_errors());
        CHECK(d_huge.errors()[0].code == "E_SYNTAX");
        CHECK(d_huge.format_ai_json(0.05).size() < 512);

        // Deep nested tuple types exceeding kMaxParseDepth (64)
        std::string deep_tup_t = "fn f(x:";
        for (int i = 0; i < 90; ++i) deep_tup_t += "(int, ";
        deep_tup_t += "int";
        for (int i = 0; i < 90; ++i) deep_tup_t += ")";
        deep_tup_t += ")int = 0\n";
        cai::DiagBag d_deep_t;
        (void)parse_source(deep_tup_t, d_deep_t);
        CHECK(d_deep_t.has_errors());
        CHECK(d_deep_t.errors()[0].hint.find("maximum depth") != std::string::npos);

        // Long '.0.0...' chain exceeding kMaxChainLen (128)
        std::string long_dot = "fn f(t:(int, int))int = t";
        for (int i = 0; i < 200; ++i) long_dot += ".0";
        long_dot += "\n";
        cai::DiagBag d_long_dot;
        (void)parse_source(long_dot, d_long_dot);
        CHECK(d_long_dot.has_errors());
        CHECK(d_long_dot.errors()[0].hint.find("maximum length") != std::string::npos);
    }
}

void test_v04a_ood_diagnostics() {
    // 1. 'struct Foo { ... }' at top-level and after a function
    {
        cai::DiagBag d1;
        (void)parse_source("struct Point { x:float, y:float }", d1);
        CHECK(d1.size() == 1);
        CHECK(d1.errors()[0].code == "E_SYNTAX");
        CHECK(d1.errors()[0].hint.find("type Point = { x:int, y:int }") != std::string::npos);

        cai::DiagBag d2;
        const cai::Program p2 = parse_source(
            "fn s(xs:[int])int = xs | sum\n"
            "struct Item { id:int }\n"
            "fn next_ok(x:int)int = x + 1\n",
            d2);
        CHECK(d2.size() == 1);
        CHECK(p2.functions.size() == 2);
        CHECK(d2.errors()[0].hint.find("type Item = { x:int, y:int }") != std::string::npos);
    }

    // 2. 'Point { x: 1, y: 2 }', 'Point{1, 2}', 'if (Point { 1, 2 }).x > 0 ...', vs 'if ok { 1 } else { 2 }'
    {
        cai::DiagBag d_named;
        (void)parse_source("type Point = { x:int, y:int }\nfn f()Point = Point { x: 1, y: 2 }", d_named);
        CHECK(d_named.size() == 1);
        CHECK(d_named.errors()[0].hint.find("construct structs positionally with 'Point(...)'") !=
              std::string::npos);

        cai::DiagBag d_brace_pos;
        (void)parse_source("type Point = { x:int, y:int }\nfn f()Point = Point{1, 2}", d_brace_pos);
        CHECK(d_brace_pos.size() == 1);
        CHECK(d_brace_pos.errors()[0].hint.find("construct structs positionally with 'Point(...)'") !=
              std::string::npos);

        cai::DiagBag d_if_paren_struct;
        (void)parse_source(
            "type Point = { x:int, y:int }\n"
            "fn f()int = if (Point { 1, 2 }).x > 0 then 1 else 2",
            d_if_paren_struct);
        CHECK(d_if_paren_struct.size() == 1);
        CHECK(d_if_paren_struct.errors()[0].hint.find("construct structs positionally with 'Point(...)'") !=
              std::string::npos);

        // Regression: 'if ok { 1 } else { 2 }' must still hint missing 'then', NOT struct constructor!
        cai::DiagBag d_if_block;
        (void)parse_source("fn f(ok:bool)int = if ok { 1 } else { 2 }", d_if_block);
        CHECK(d_if_block.has_errors());
        CHECK(d_if_block.errors()[0].want == "then");
        CHECK(d_if_block.errors()[0].hint.find("if cond then a else b") != std::string::npos);

        // Named arguments inside '(...)' call: Point(x: 1, y: 2) and Point(x = 1, y = 2)
        cai::DiagBag d_kw_colon;
        (void)parse_source("type Point = { x:int, y:int }\nfn f()Point = Point(x: 1, y: 2)", d_kw_colon);
        CHECK(d_kw_colon.size() == 1);
        CHECK(d_kw_colon.errors()[0].hint.find("positional arguments only") != std::string::npos);

        cai::DiagBag d_kw_eq;
        (void)parse_source("type Point = { x:int, y:int }\nfn f()Point = Point(x = 1, y = 2)", d_kw_eq);
        CHECK(d_kw_eq.size() == 1);
        CHECK(d_kw_eq.errors()[0].hint.find("positional arguments only") != std::string::npos);

        // C-style '{ ... }' function body block
        cai::DiagBag d_fn_brace;
        (void)parse_source("fn f(x:int)int { x + 1 }", d_fn_brace);
        CHECK(d_fn_brace.size() == 1);
        CHECK(d_fn_brace.errors()[0].hint.find("CAI omits '{' and '}' blocks") != std::string::npos);
    }

    // 3. 'let (a, b) = ...' destructuring & 'map (a, b) => ...' lambda OOD hints
    {
        cai::DiagBag d_let_tup;
        (void)parse_source("fn f(t:(int, int))int = let (a, b) = t; a + b", d_let_tup);
        CHECK(d_let_tup.size() == 1);
        CHECK(d_let_tup.errors()[0].code == "E_SYNTAX");
        CHECK(d_let_tup.errors()[0].hint.find("bind 'let t = ...;' and access 't.0', 't.1'") !=
              std::string::npos);

        cai::DiagBag d_let_brace;
        (void)parse_source("fn f(p:int)int = let { x } = p; x", d_let_brace);
        CHECK(d_let_brace.size() == 1);
        CHECK(d_let_brace.errors()[0].hint.find("struct destructuring") != std::string::npos);

        cai::DiagBag d_map_lam;
        (void)parse_source("fn f(ps:[(int, int)])[int] = ps | map (a, b) => a + b", d_map_lam);
        CHECK(d_map_lam.size() == 1);
        CHECK(d_map_lam.errors()[0].hint.find("CAI has no lambdas") != std::string::npos);

        // Ensure 'map (_.1, _.0)' and 'fold((0, 0)) (acc.1, _)' are NEVER false-positives!
        cai::DiagBag d_valid_pipe_tuples;
        (void)analyze_source(
            "fn flip(ps:[(int, int)])[(int, int)] = ps | map (_.1, _.0)\n"
            "fn roll(xs:[int])(int, int) = xs | fold((0, 0)) (acc.1, _)\n",
            d_valid_pipe_tuples);
        CHECK(!d_valid_pipe_tuples.has_errors());

        // Leading '.x' in pipeline stage and method-call hallucination 'xs.len()'
        cai::DiagBag d_lead_dot;
        (void)parse_source("type P = { x:int }\nfn f(ps:[P])[int] = ps | map .x", d_lead_dot);
        CHECK(d_lead_dot.has_errors());
        CHECK(d_lead_dot.errors()[0].hint.find("write '_.x'") != std::string::npos);

        cai::DiagBag d_method;
        (void)parse_source("fn f(xs:[int])int = xs.len()", d_method);
        CHECK(d_method.has_errors());
        CHECK(d_method.errors()[0].hint.find("CAI has no methods; use built-in 'len(x)'") !=
              std::string::npos);
    }

    // 4. 't[0]' on tuple, 'p["x"]' on struct, 'p.bad_field', and 't.9'
    {
        cai::DiagBag d_t_idx;
        (void)analyze_source("fn f(t:(int, str))int = t[0]", d_t_idx);
        CHECK(d_t_idx.size() == 1);
        CHECK(d_t_idx.errors()[0].code == "E_TYPE");
        CHECK(d_t_idx.errors()[0].hint.find("use '.0'") != std::string::npos);

        cai::DiagBag d_p_idx;
        (void)analyze_source("type Point = { x:float, y:float }\nfn f(p:Point)float = p[\"x\"]", d_p_idx);
        CHECK(d_p_idx.size() == 1);
        CHECK(d_p_idx.errors()[0].code == "E_TYPE");
        CHECK(d_p_idx.errors()[0].hint.find("available fields: x, y") != std::string::npos);

        cai::DiagBag d_bad_f;
        (void)analyze_source("type Point = { x:float, y:float }\nfn f(p:Point)float = p.z", d_bad_f);
        CHECK(d_bad_f.size() == 1);
        CHECK(d_bad_f.errors()[0].code == "E_TYPE");
        CHECK(d_bad_f.errors()[0].hint.find("available fields: x, y") != std::string::npos);

        cai::DiagBag d_oob_t;
        (void)analyze_source("fn f(t:(int, str, bool))int = t.9", d_oob_t);
        CHECK(d_oob_t.size() == 1);
        CHECK(d_oob_t.errors()[0].code == "E_TYPE");
        CHECK(d_oob_t.errors()[0].hint.find("0..2") != std::string::npos);

        cai::DiagBag d_tup_named;
        (void)analyze_source("fn f(t:(int, str))int = t.first", d_tup_named);
        CHECK(d_tup_named.size() == 1);
        CHECK(d_tup_named.errors()[0].code == "E_TYPE");
        CHECK(d_tup_named.errors()[0].hint.find("0..1") != std::string::npos);

        cai::DiagBag d_struct_num;
        (void)analyze_source("type Point = { x:float, y:float }\nfn f(p:Point)float = p.0", d_struct_num);
        CHECK(d_struct_num.size() == 1);
        CHECK(d_struct_num.errors()[0].code == "E_TYPE");
        CHECK(d_struct_num.errors()[0].hint.find("available fields: x, y") != std::string::npos);
    }
}

void test_v04a_sema_structs_and_tuples() {
    // 1. Declaration-order independence, local shadowing of struct names, contextual '[]', bidirectional '=='/'!='
    const std::string_view valid_src = R"(
fn area(r:Rect)float = r.size.0 * r.size.1
fn make_empty_order(id:int)Order = Order(id, 0.0, [])
fn id_point(Point:Point)Point = Point
fn shadow_let_point()float = let Point = Point(1.5, 2.5); Point.x + Point.y

type Rect = { origin:Point, size:(float, float) }
type Point = { x:float, y:float }
type Order = { id:int, price:float, tags:[str] }

fn ctx_tup1()(int, [int]) = (1, [])
fn ctx_tup2(c:bool)int = (if c then (1, []) else (2, [])).0
fn ctx_tup3()[str] = (1, []).1
fn ctx_tup4(c:bool)[str] = if c then (1, []).1 else ["ok"]
fn ctx_tup5(c:bool)[str] = (let k = 1; if c then (k, []) else (2, [])).1

test (1, []) == (1, [2]) == false
test (1, [2]) == (1, []) == false
test [(1, [])] != [(1, [2])]
test [(1, [2])] != [(1, [])]
test (1, [], ["a"]) == (1, [2], []) == false
test (1, []) == (1, [])
test [Order(1, 0.0, [])] == [make_empty_order(1)]
)";
    {
        cai::DiagBag diags;
        const cai::Program prog = analyze_source(valid_src, diags);
        if (diags.has_errors()) {
            std::cerr << diags.format_human("v04a_sema_valid.cai");
        }
        CHECK(!diags.has_errors());
        // Topological order: Point (index 1) must appear before Rect (index 0)
        CHECK(prog.type_topo_order.size() == 3);
        if (prog.type_topo_order.size() == 3) {
            CHECK(prog.type_topo_order[0] == 1); // Point
            CHECK(prog.type_topo_order[1] == 0); // Rect
            CHECK(prog.type_topo_order[2] == 2); // Order
        }
        // Every single AST expression in functions and tests must have a 100% concrete resolved_type
        for (const auto& fn : prog.functions) {
            if (fn.body) {
                CHECK(all_expr_types_concrete(*fn.body));
            }
        }
        for (const auto& t : prog.tests) {
            if (t.expr) {
                CHECK(all_expr_types_concrete(*t.expr));
            }
        }
    }

    // 2. Cycle detection (direct, tuple-wrapped, list-wrapped, mutual, and sliced 'B -> C -> B')
    {
        cai::DiagBag d_self;
        (void)analyze_source("type A = { a:A }", d_self);
        CHECK(d_self.has_errors());
        CHECK(d_self.errors()[0].code == "E_TYPE");
        CHECK(d_self.errors()[0].got == "A -> A");

        cai::DiagBag d_tup_cyc;
        (void)analyze_source("type A = { t:(int, A) }", d_tup_cyc);
        CHECK(d_tup_cyc.has_errors());
        CHECK(d_tup_cyc.errors()[0].code == "E_TYPE");
        CHECK(d_tup_cyc.errors()[0].got == "A -> A");

        cai::DiagBag d_list_cyc;
        (void)analyze_source("type Node = { val:int, kids:[Node] }", d_list_cyc);
        CHECK(d_list_cyc.has_errors());
        CHECK(d_list_cyc.errors()[0].code == "E_TYPE");
        CHECK(d_list_cyc.errors()[0].got == "Node -> Node");

        cai::DiagBag d_mut_list;
        (void)analyze_source("type A = { bs:[B] }\ntype B = { a:A }", d_mut_list);
        CHECK(d_mut_list.has_errors());
        CHECK(d_mut_list.errors()[0].code == "E_TYPE");
        CHECK(d_mut_list.errors()[0].got == "A -> B -> A");

        // Prefix 'Entry -> B -> C -> B' must slice cycle path starting at 'B': 'B -> C -> B'
        cai::DiagBag d_sliced;
        (void)analyze_source(
            "type Entry = { b:B }\n"
            "type B = { c:C }\n"
            "type C = { b:B }\n",
            d_sliced);
        CHECK(d_sliced.size() == 1);
        CHECK(d_sliced.errors()[0].code == "E_TYPE");
        CHECK(d_sliced.errors()[0].got == "B -> C -> B");
    }

    // 3. Name collisions, duplicates (E_NAME), arity (E_ARITY), no int->float widening, and non-ordered ops (E_TYPE)
    {
        cai::DiagBag d_dup_t;
        (void)analyze_source("type P = { x:int }\ntype P = { y:int }", d_dup_t);
        CHECK(d_dup_t.has_errors());
        CHECK(d_dup_t.errors()[0].code == "E_NAME");

        cai::DiagBag d_dup_f;
        (void)analyze_source("type P = { x:int, x:float }", d_dup_f);
        CHECK(d_dup_f.has_errors());
        CHECK(d_dup_f.errors()[0].code == "E_NAME");

        cai::DiagBag d_len_t;
        (void)analyze_source("type len = { x:int }", d_len_t);
        CHECK(d_len_t.has_errors());
        CHECK(d_len_t.errors()[0].code == "E_NAME");

        cai::DiagBag d_fn_col;
        (void)analyze_source("type Foo = { x:int }\nfn Foo(x:int)int = x", d_fn_col);
        CHECK(d_fn_col.has_errors());
        CHECK(d_fn_col.errors()[0].code == "E_NAME");

        cai::DiagBag d_arity;
        (void)analyze_source("type P = { x:float, y:float }\nfn f()P = P(1.0)", d_arity);
        CHECK(d_arity.has_errors());
        CHECK(d_arity.errors()[0].code == "E_ARITY");
        CHECK(d_arity.errors()[0].hint.find("x:float, y:float") != std::string::npos);

        // No implicit int -> float widening in struct constructors
        cai::DiagBag d_widen;
        (void)analyze_source("type P = { x:float, y:float }\nfn f()P = P(1, 2)", d_widen);
        CHECK(d_widen.has_errors());
        CHECK(d_widen.errors()[0].code == "E_TYPE");

        // Unshadowed bare struct name as value expression -> E_TYPE
        cai::DiagBag d_bare;
        (void)analyze_source("type P = { x:int }\nfn f()P = P", d_bare);
        CHECK(d_bare.has_errors());
        CHECK(d_bare.errors()[0].code == "E_TYPE");
        CHECK(d_bare.errors()[0].hint.find("must be constructed with 'P(...)'") != std::string::npos);

        // Ordering / numeric reductions / len on structs & tuples -> E_TYPE
        cai::DiagBag d_cmp_s;
        (void)analyze_source("type P = { x:int }\ntest P(1) < P(2)", d_cmp_s);
        CHECK(d_cmp_s.has_errors() && d_cmp_s.errors()[0].code == "E_TYPE");

        cai::DiagBag d_cmp_t;
        (void)analyze_source("test (1, 2) < (1, 3)", d_cmp_t);
        CHECK(d_cmp_t.has_errors() && d_cmp_t.errors()[0].code == "E_TYPE");

        cai::DiagBag d_min_s;
        (void)analyze_source("type P = { x:int }\nfn f(ps:[P])P = ps | min", d_min_s);
        CHECK(d_min_s.has_errors() && d_min_s.errors()[0].code == "E_TYPE");

        cai::DiagBag d_max_t;
        (void)analyze_source("fn f(ts:[(int, int)])(int, int) = ts | max", d_max_t);
        CHECK(d_max_t.has_errors() && d_max_t.errors()[0].code == "E_TYPE");

        cai::DiagBag d_len_tup;
        (void)analyze_source("fn f(t:(int, str))int = len(t)", d_len_tup);
        CHECK(d_len_tup.has_errors() && d_len_tup.errors()[0].code == "E_TYPE");
        CHECK(d_len_tup.errors()[0].hint.find("2 elements") != std::string::npos);
    }
}

void test_v04a_codegen_features_and_sanitization() {
    // 1. Struct-only program does NOT emit #include <tuple>, orders structs topologically,
    //    and sanitizes 'std', 'class', 'default', and colliding 'Foo'/'cai_f_Foo' field names.
    {
        const std::string_view struct_only_src = R"(
type Outer = { inner:std, cls:class, clash:Foo }
type std = { x:int }
type class = { default:int, stdout:str }
type Foo = { Foo:int, cai_f_Foo:int }

fn make_outer(n:int)Outer = Outer(std(n), class(n + 1, "ok"), Foo(n * 2, n * 3))
test make_outer(5).inner.x == 5
test make_outer(5).clash.Foo == 10
test make_outer(5).clash.cai_f_Foo == 15
test make_outer(5) != make_outer(6)
)";
        cai::DiagBag diags;
        const cai::Program prog = analyze_source(struct_only_src, diags);
        if (diags.has_errors()) {
            std::cerr << diags.format_human("v04a_struct_only.cai");
        }
        CHECK(!diags.has_errors());
        cai::CppCodeGenerator gen;
        const std::string cpp = gen.generate(prog, cai::CodegenOptions{true});
        CHECK(cpp.find("#include <tuple>") == std::string::npos);
        CHECK(cpp.find("struct cai_id_std {") != std::string::npos);
        CHECK(cpp.find("struct cai_id_class {") != std::string::npos);
        CHECK(cpp.find("std::int64_t cai_f_Foo;") != std::string::npos);
        CHECK(cpp.find("std::int64_t cai_id_cai_f_Foo;") != std::string::npos);
        CHECK(cpp.find("bool operator==(const Outer&) const = default;") != std::string::npos);
        // Verify cai_id_std is emitted before Outer
        CHECK(cpp.find("struct cai_id_std") < cpp.find("struct Outer"));
    }

    // 2. Tuple & range-for C++20 lifetime safety + [bool] struct field indexing + fused fold
    {
        const std::string_view tup_src = R"(
type FlagBox = { label:str, flags:[bool] }

fn make_pair(n:int)(str, [int]) = ("nums", [n, n + 1, n + 2])
fn sum_rvalue_tuple(n:int)int = make_pair(n).1 | sum
fn first_rvalue_elem(n:int)int = make_pair(n).1[0]
fn make_box()FlagBox = FlagBox("b", [true, false, true])
fn flag_at_box(b:FlagBox, i:int)bool = b.flags[i]
fn rvalue_flag()bool = make_box().flags[0]

fn mean_stats(xs:[int])(int, int)
  ens _.1 >= 0
  = xs | filter >0 | fold((0, 0)) (acc.0 + _, acc.1 + 1)

test sum_rvalue_tuple: 10 => 33
test first_rvalue_elem: 7 => 7
test rvalue_flag: () => true
test mean_stats: [1, -2, 3, 5] => (9, 3); [] => (0, 0)
)";
        cai::DiagBag diags;
        const cai::Program prog = analyze_source(tup_src, diags);
        if (diags.has_errors()) {
            std::cerr << diags.format_human("v04a_tup.cai");
        }
        CHECK(!diags.has_errors());
        cai::CppCodeGenerator gen;
        const std::string cpp = gen.generate(prog, cai::CodegenOptions{true});
        CHECK(cpp.find("#include <tuple>") != std::string::npos);
        // CRITICAL C++20 lifetime check: make_pair(n).1 must materialize into a by-value cai_src vector
        CHECK(cpp.find("const std::vector<std::int64_t> cai_src_") != std::string::npos);
        CHECK(cpp.find(": std::get<1>(") == std::string::npos);
        // Verify rvalue cai_at overloads emitted for vector<T>&& and vector<bool>&&
        CHECK(cpp.find("inline T cai_at(std::vector<T>&& v, std::int64_t i)") != std::string::npos);
        CHECK(cpp.find("inline bool cai_at(std::vector<bool>&& v, std::int64_t i)") != std::string::npos);
        // Verify fused fold without intermediate vector push_back
        CHECK(cpp.find("push_back") == std::string::npos);
    }
}

void expect_diagnostic(std::string_view source, std::string_view code, std::string_view hint = {}) {
    cai::DiagBag diags;
    (void)analyze_source(source, diags);
    if (!diags.has_errors() || diags.errors().front().code != code ||
        diags.errors().front().hint.find(hint) == std::string::npos) {
        std::cerr << "Expected " << code << " with hint '" << hint << "' for " << source << "\n"
                  << diags.format_human("v04b.cai");
        ++g_failures;
    }
}

void test_v04b_string_builtins_sema_and_ood() {
    cai::DiagBag diags;
    const auto prog = analyze_source(R"(
fn render(s:str)str = join(split(s, ",") | filter contains(_, "a") | map to_str(len(_)), ":")
fn shadow(split:str)str = join(split(split, " "), "-")
test join([], ",") == ""
test join((1, []).1, ",") == ""
test sub("a\0b", 1, 3) == "\0b"
test split("a\0b\0", "\0") == ["a", "b", ""]
test !contains("a\0b", "\0c")
test to_str(-9223372036854775808) == "-9223372036854775808"
test to_str(-0.0) == "0"
test to_str(3.0) == "3"
test to_str(3.5) == "3.5"
test to_str(true) == "true"
test to_str("a\0b") == "a\0b"
)", diags);
    CHECK(!diags.has_errors());
    CHECK(prog.tests.size() == 11);
    for (const auto& t : prog.tests) CHECK(all_expr_types_concrete(*t.expr));
    for (const auto& fn : prog.functions) CHECK(all_expr_types_concrete(*fn.body));

    for (const std::string name : {"sub", "split", "join", "contains", "to_str"}) {
        expect_diagnostic("test " + name + "()", "E_ARITY");
        expect_diagnostic("test " + name, "E_TYPE", "must be called");
        expect_diagnostic("fn " + name + "()int = 1", "E_NAME", "reserved built-in");
        expect_diagnostic("type " + name + " = {x:int}", "E_NAME", "reserved built-in");
        expect_diagnostic("extern \"a.hpp\" fn " + name + "()int", "E_NAME", "reserved built-in");
        expect_diagnostic("test \"x\" | " + name + " \",\"", "E_SYNTAX", "not a pipeline stage");
    }
    for (const auto* bad : {R"(sub(7, 0, 1))", R"(sub("a", 0.0, 1))", R"(sub("a", 0, false))",
                            R"(split([], ","))", R"(split("a", 2))", R"(join([1], ","))",
                            R"(join("", "x"))", "join([], 2)", R"(contains("a", 1))"}) {
        expect_diagnostic(std::string("test ") + bad, "E_TYPE");
    }
    expect_diagnostic("test contains([1, 2], 1)", "E_TYPE", "xs | any == x");
    expect_diagnostic("test to_str([1])", "E_TYPE", "format");
    expect_diagnostic("test to_str((1, 2))", "E_TYPE", "format");
    expect_diagnostic("type P = {x:int} test to_str(P(1))", "E_TYPE", "format");
    expect_diagnostic("test to_str(1, 2)", "E_ARITY");
    expect_diagnostic("test str(42)", "E_SYNTAX", "to_str(x)");
    expect_diagnostic("test s[1:3]", "E_SYNTAX", "sub(s, start, end)");
    expect_diagnostic(R"(test s.split(","))", "E_SYNTAX", "split(s, sep)");
    expect_diagnostic(R"(test xs.join(","))", "E_SYNTAX", "join(xs, sep)");
    for (const std::string method : {"sub", "substr", "substring", "slice"}) {
        expect_diagnostic("test s." + method + "(0, 2)", "E_SYNTAX", "sub(s, start, end)");
    }
    for (const std::string method : {"contains", "includes"}) {
        expect_diagnostic("test s." + method + "(\"x\")", "E_SYNTAX", "contains(s, needle)");
    }
    for (const std::string method : {"to_str", "to_string", "toString"}) {
        expect_diagnostic("test s." + method + "()", "E_SYNTAX", "to_str(x)");
    }
    expect_diagnostic("test substring()", "E_NAME", "sub(s, start, end)");
    expect_diagnostic("test substr()", "E_NAME", "sub(s, start, end)");
    expect_diagnostic("test to_string(42)", "E_NAME", "to_str(x)");
}

void test_v04b_extern_parser_and_sema() {
    CHECK(cai::token_kind_name(cai::TokenKind::KwExtern) == "extern");
    cai::DiagBag diags;
    const auto prog = analyze_source(R"(
fn use(xs:[int])int = append(xs, 2) | sum
extern "foo/bar.hpp" fn append(xs:[int], n:int)[int] req positive(n) ens _ | all _ > 0
test append: [], 2 => [2]
extern "<cmath>" fn root(x:float)float = "std::sqrt" req x >= 0.0 ens _ >= 0.0
test root(9.0) == 3.0
extern "foo/bar.hpp" fn point(p:P, t:(int,[str]))P = "::geom::shift" ens _.x >= p.x
extern "foo/bar.hpp" fn answer()int
type P = { x:int }
fn positive(x:int)bool = x > 0
test point(P(1), (2, [])) == P(3)
test answer: () => 42
)", diags);
    if (diags.has_errors()) std::cerr << diags.format_human("extern.cai");
    CHECK(!diags.has_errors());
    CHECK(prog.externs.size() == 4);
    if (prog.externs.size() == 4) {
        CHECK(prog.externs[0].header == "foo/bar.hpp");
        CHECK(prog.externs[0].cpp_symbol == "append");
        CHECK(prog.externs[1].header == "<cmath>");
        CHECK(prog.externs[1].cpp_symbol == "std::sqrt");
        CHECK(prog.externs[1].req_expr && prog.externs[1].ens_expr);
        CHECK(prog.externs[2].cpp_symbol == "::geom::shift");
        CHECK(prog.externs[3].params.empty());
    }
    CHECK(prog.tests.size() == 4);
    for (const auto& t : prog.tests) CHECK(all_expr_types_concrete(*t.expr));

    expect_diagnostic("extern fn f()int", "E_SYNTAX", "header string");
    expect_diagnostic(R"(extern "<cmath>" f()int)", "E_SYNTAX", "write 'fn'");
    expect_diagnostic(R"(extern "a.h" fn f()->int)", "E_SYNTAX", "omit '->'");
    expect_diagnostic(R"(extern "a.h" fn f()int = std::f)", "E_SYNTAX", "quoted string literal");
    expect_diagnostic(R"(extern "a.h" fn f()int req true = "f")", "E_SYNTAX", "before 'req'/'ens'");
    expect_diagnostic(R"(extern "a.h" fn f()int ens _ > 0 req true)", "E_SYNTAX", "write 'req' before 'ens'");
    expect_diagnostic(R"(extern "a.h" fn f()int;)", "E_SYNTAX", "remove trailing ';'");
    expect_diagnostic(R"(extern "a.h" fn f()int {})", "E_SYNTAX", "unexpected token");
    expect_diagnostic(R"(fn g()int = extern "a.h" fn f()int)", "E_SYNTAX", "top level");
    expect_diagnostic(R"(fn f()int = 1 extern "a.h" fn f()int)", "E_NAME", "duplicate definition");
    expect_diagnostic(R"(extern "a.h" fn f()int extern "b.h" fn f()str)", "E_NAME", "duplicate definition");
    expect_diagnostic(R"(extern "a.h" fn P()int type P = {x:int})", "E_NAME", "collides");
    expect_diagnostic(R"(extern "a.h" fn len()int)", "E_NAME", "reserved built-in");
    expect_diagnostic(R"(extern "a.h" fn f(x:int, x:str)int)", "E_NAME", "duplicate parameter");
    expect_diagnostic(R"(extern "a.h" fn f(x:[Missing])int)", "E_TYPE", "unknown type");
    expect_diagnostic(R"(extern "a.h" fn f()(int, Missing))", "E_TYPE", "unknown type");
    expect_diagnostic(R"(extern "a.h" fn f()int req 1)", "E_TYPE", "precondition");
    expect_diagnostic(R"(extern "a.h" fn f()int ens _)", "E_TYPE", "postcondition");
    expect_diagnostic(R"(extern "a.h" fn f()int req _ > 0)", "E_PIPE", "placeholder");
    expect_diagnostic(R"(extern "a.h" fn f(x:float)int test f())", "E_ARITY");
    expect_diagnostic(R"(extern "a.h" fn f(x:float)int test f(2))", "E_TYPE", "argument 1");

    cai::DiagBag recovery;
    const auto next = parse_source("fn broken()int = 1;\nextern \"a.h\" fn ok()int\n"
                                   "struct Item { x:int }\ntest ok() == 1", recovery);
    CHECK(recovery.size() == 2);
    CHECK(next.externs.size() == 1);
    CHECK(next.tests.size() == 1);
}

void test_v04b_extern_validation() {
    for (const std::string header : {"", "<>", "<cmath", "cmath>", "<x>>", "/root.h", "../x", "a/../b",
                                     "</etc/passwd>", "<../bad>", "a//b", "<a//b>", "a;b", "a#b", "a*b",
                                     "a b", "a\\tb", "a\\nb", "a\\\"b", "a\\\\b", "a\\0b", "<x\\0y>",
                                     "sub/\xC3\xA9.h", "C:/bad.h"}) {
        expect_diagnostic("extern \"" + header + "\" fn f()int", "E_SYNTAX", "header");
    }
    for (const std::string symbol : {"", "std::", "::", "std:::sqrt", ":x", "x::::y", "x::1y", "123foo",
                                     "std::sqrt(0)", "a; system(0)", "std::sqrt<double>", "a b", "x.y",
                                     "a\\nb", "a\\0b", "std::x\\0", "a\\\"b", "class", "std::int",
                                     "true", "if::f", "ns::co_yield", "x::requires", "a::\xC3\xA9"}) {
        expect_diagnostic("extern \"a.hpp\" fn f()int = \"" + symbol + "\"", "E_SYNTAX", "C++ identifier");
    }
    for (const std::string op : {"and", "or", "not", "xor", "bitand", "bitor", "compl",
                                 "and_eq", "or_eq", "xor_eq", "not_eq"}) {
        expect_diagnostic("extern \"a.hpp\" fn f()int = \"ns::" + op + "\"", "E_SYNTAX", "keywords");
    }
    expect_diagnostic(R"(extern "a.h" fn class()int)", "E_SYNTAX", "keywords");
    cai::DiagBag diags;
    (void)analyze_source(R"(extern "sub/ffi-1+2.hpp" fn class()int = "::lib_2::value"
extern "<lib/path-2.hpp>" fn second()int = "std::abs")", diags);
    CHECK(!diags.has_errors());

    cai::DiagBag nul;
    (void)analyze_source("extern \"a\\0b\" fn f()int = \"abc\\0def\"", nul);
    CHECK(nul.size() == 2);
    if (nul.size() == 2) {
        CHECK(nul.errors()[0].col == 8);
        CHECK(nul.errors()[0].got.size() == 3);
        CHECK(nul.errors()[1].col == 27);
        CHECK(nul.errors()[1].got.size() == 7);
        CHECK(nul.format_ai_json(0).find("abc\\u0000def") != std::string::npos);
    }
}

void test_v04b_codegen_builtins_and_extern() {
    cai::CppCodeGenerator gen;
    const auto generate = [&](std::string_view source, bool tests = false) {
        cai::DiagBag diags;
        const auto prog = analyze_source(source, diags);
        if (diags.has_errors()) std::cerr << diags.format_human("codegen.cai");
        CHECK(!diags.has_errors());
        return diags.has_errors() ? std::string{} : gen.generate(prog, cai::CodegenOptions{tests});
    };
    const auto cpp = generate(R"(
extern "<cmath>" fn root(x:float)float = "std::sqrt" req ok(x) && guard(x) ens _ >= 0.0
extern "sub/helper.hpp" fn guard(x:float)bool = "native::guard" ens _ == (x >= 0.0)
extern "sub/helper.hpp" fn shift(p:Point)Point
extern "<cmath>" fn power(x:float,y:float)float = "std::pow"
extern "<string>" fn unused()int
extern "<charconv>" fn unused2()int
extern "sub/helper.hpp" fn answer()int
type Box = { p:Point }
type Point = { x:int }
fn ok(x:float)bool = x >= 0.0
fn calc(power:float)float = let root = root(power); power(root, 2.0)
fn cai_ext_root()int = answer()
test root: 4.0 => 2.0
test shift(Point(1)) == Point(2)
test join(split(sub("a\0b", 0, 3), "\0"), "") == "ab"
test contains("a\0b", "\0b")
test to_str(-0.0) == "0"
test to_str(2) == "2"
test to_str(false) == "false"
)", true);
    for (const auto* header : {"<cmath>", "<string>", "<charconv>", "\"sub/helper.hpp\""}) {
        const std::string include = std::string("#include ") + header;
        CHECK(cpp.find(include) != std::string::npos);
        CHECK(cpp.find(include) == cpp.rfind(include));
    }
    CHECK(cpp.find("#include <cmath>") < cpp.find("struct Point {"));
    CHECK(cpp.find("struct Point {") < cpp.find("struct Box {"));
    CHECK(cpp.find("struct Box {") < cpp.find("#include \"sub/helper.hpp\""));
    CHECK(cpp.find("#include \"sub/helper.hpp\"") < cpp.find("inline std::string cai_sub"));
    CHECK(cpp.find("bool ok(double);") < cpp.find("inline double cai_ext_root(double x) {"));
    CHECK(cpp.find("inline bool cai_ext_guard(double);") < cpp.find("inline double cai_ext_root(double x) {"));
    CHECK(cpp.find("const double cai_res = std::sqrt(x);") != std::string::npos);
    CHECK(cpp.find("std::sqrt(x)") == cpp.rfind("std::sqrt(x)"));
    CHECK(cpp.find("std::invalid_argument(\"CAI req contract failed in root\")") != std::string::npos);
    CHECK(cpp.find("std::logic_error(\"postcondition failed: root\")") != std::string::npos);
    CHECK(cpp.find("cai_ext_root(4.0)") != std::string::npos);
    CHECK(cpp.find("cai_id_cai_ext_root()") != std::string::npos);
    CHECK(cpp.find("return answer();") != std::string::npos);
    CHECK(cpp.find("std::pow(cai_v_") != std::string::npos);
    CHECK(cpp.find("cai_ext_power") == std::string::npos);
    CHECK(cpp.find("unused") == std::string::npos);
    CHECK(cpp.find("cai_join(cai_split(cai_sub(") != std::string::npos);
    CHECK(cpp.find("cai_contains(std::string(\"a\\000b\"") != std::string::npos);
    CHECK(cpp.find("cai_float_to_str((-0.0))") != std::string::npos);
    CHECK(cpp.find("cai_int_to_str(2LL)") != std::string::npos);
    CHECK(cpp.find("cai_bool_to_str(false)") != std::string::npos);
    CHECK(cpp.find("cai_to_str") == std::string::npos);
    CHECK(cpp.find("std::to_chars(") != std::string::npos);
    CHECK(cpp.find("if (v == 0.0) v = 0.0;") != std::string::npos);

    const auto minimal = generate(R"(
fn pass(s:str)str = to_str(s)
fn flag(b:bool)str = to_str(b)
test to_str(1) == "1"
)");
    CHECK(minimal.find("return s;") != std::string::npos);
    CHECK(minimal.find("cai_bool_to_str") != std::string::npos);
    CHECK(minimal.find("<charconv>") == std::string::npos);
    CHECK(minimal.find("<vector>") == std::string::npos);
    CHECK(minimal.find("cai_split") == std::string::npos);
    CHECK(minimal.find("cai_ext_") == std::string::npos);

    const auto numeric = generate("fn number(x:int)str = to_str(x)");
    CHECK(numeric.find("#include <charconv>") != std::string::npos);
    CHECK(numeric.find("cai_float_to_str") == std::string::npos);
    CHECK(numeric.find("cai_bool_to_str") == std::string::npos);
    const auto forced = generate(R"(extern "<charconv>" fn unused()int)");
    CHECK(forced.find("#include <charconv>") != std::string::npos);
    CHECK(forced.find("std::to_chars") == std::string::npos);
    const auto contract = generate(R"(extern "ffi.hpp" fn run()int req contains(to_str(1), "1")
test run() == 3)", true);
    CHECK(contract.find("#include <charconv>") != std::string::npos);
    CHECK(contract.find("cai_contains(cai_int_to_str(1LL)") != std::string::npos);
    CHECK(contract.find("cai_ext_run() == 3LL") != std::string::npos);
    CHECK(contract.find("return run();") != std::string::npos);
}

void test_v041_diagnostics_hardening() {
    // 1. Targeted 'ens' return-value alias hint on both 'fn' and 'extern', guarded outside nested pipe stages
    for (const std::string alias : {"result", "ret", "res", "out", "return_value"}) {
        const std::string want_hint =
            "use '_' for the return value in 'ens' postconditions (not '" + alias + "')";
        expect_diagnostic("fn f(x:int)int ens " + alias + " >= 0 = x", "E_NAME", want_hint);
        expect_diagnostic(R"(extern "<cmath>" fn root(x:float)float = "std::sqrt" ens )" + alias + " >= 0.0",
                          "E_NAME", want_hint);
        // Outside nested stage body (pipeline source in ens), '_' still refers to the return value
        expect_diagnostic("fn f(xs:[int])[int] ens " + alias + " | all _ >= 0 = xs", "E_NAME", want_hint);

        // Inside nested pipeline stage in 'ens', '_' is shadowed by the pipeline element — must NOT emit return-value '_' hint
        cai::DiagBag nested_bag;
        (void)analyze_source("fn f(xs:[int])[int] ens _ | all " + alias + " >= 0 = xs", nested_bag);
        CHECK(nested_bag.has_errors() && nested_bag.errors()[0].code == "E_NAME");
        if (nested_bag.has_errors()) {
            CHECK(nested_bag.errors()[0].hint == "unknown identifier '" + alias + "'");
        }

        // Outside 'ens' (in 'req' or body), preserve standard unknown identifier diagnostic
        cai::DiagBag req_bag;
        (void)analyze_source("fn f(x:int)int req " + alias + " >= 0 = x", req_bag);
        CHECK(req_bag.has_errors() && req_bag.errors()[0].hint == "unknown identifier '" + alias + "'");

        cai::DiagBag body_bag;
        (void)analyze_source("fn f(x:int)int = " + alias, body_bag);
        CHECK(body_bag.has_errors() && body_bag.errors()[0].hint == "unknown identifier '" + alias + "'");
    }

    // Locally bound 'let res = ...' or parameter 'out' inside 'ens' must resolve without error
    {
        cai::DiagBag ok_diags;
        (void)analyze_source(R"(
fn f(out:int)int ens (let res = _ + out; res >= out) = out
extern "<cmath>" fn g(result:float)float = "std::sqrt" req result >= 0.0 ens _ <= result + 1.0
)", ok_diags);
        CHECK(!ok_diags.has_errors());
    }

    // 2. Point-free function/builtin hints inside unary stages vs. fold vs. outside stage bodies
    expect_diagnostic("fn ok(x:int)bool = x >= 0\nfn f(xs:[int])bool = xs | all ok",
                      "E_TYPE", "call 'ok(_)' with the pipeline element '_' (CAI has no point-free function passing)");
    expect_diagnostic("fn ok(x:int)bool = x >= 0\nfn f(xs:[int])[int] = xs | filter ok",
                      "E_TYPE", "call 'ok(_)' with the pipeline element '_'");
    expect_diagnostic("fn ok(x:int)bool = x >= 0\nfn f(xs:[int])bool = xs | any ok",
                      "E_TYPE", "call 'ok(_)' with the pipeline element '_'");
    expect_diagnostic("fn inc(x:int)int = x + 1\nfn f(xs:[int])[int] = xs | map inc",
                      "E_TYPE", "call 'inc(_)' with the pipeline element '_'");
    expect_diagnostic("fn f(xs:[int])[str] = xs | map to_str",
                      "E_TYPE", "call 'to_str(_)' with the pipeline element '_'");
    expect_diagnostic("fn add(a:int, b:int)int = a + b\nfn f(xs:[int])int = xs | fold(0) add",
                      "E_TYPE", "call 'add(acc, _)' with the fold accumulator 'acc' and element '_' (CAI has no point-free function passing)");
    // Nested map inside fold and nested fold inside map switch contexts cleanly
    expect_diagnostic("fn inc(x:int)int = x + 1\nfn f(xs:[int])int = xs | fold(0) (acc + ([_] | map inc | sum))",
                      "E_TYPE", "call 'inc(_)' with the pipeline element '_'");
    expect_diagnostic("fn add(a:int, b:int)int = a + b\nfn f(xs:[int])[int] = xs | map ([_] | fold(0) add)",
                      "E_TYPE", "call 'add(acc, _)' with the fold accumulator 'acc' and element '_'");
    // Outside stage bodies (including fold init_expr and pipe source), preserve standard 'must be called' hint
    expect_diagnostic("fn init()int = 0\nfn f(xs:[int])int = xs | fold(init) acc + _",
                      "E_TYPE", "function 'init' must be called with '(...)'");
    expect_diagnostic("fn src()[int] = [1]\nfn f()int = src | sum",
                      "E_TYPE", "function 'src' must be called with '(...)'");

    // 3. Reserved pipeline keywords as variable or parameter names + clean recovery
    for (const std::string kw : {"filter", "map", "any", "all", "sum", "count", "min", "max", "fold"}) {
        const std::string want_kw_hint =
            "'" + kw + "' is a reserved pipeline keyword; choose another variable name";
        cai::DiagBag let_diags;
        const auto let_prog = parse_source(
            "fn bad(xs:[int])int = let " + kw + " = len(xs); 0\nfn good()int = 42", let_diags);
        CHECK(let_diags.size() == 1);
        if (!let_diags.errors().empty()) {
            CHECK(let_diags.errors()[0].code == "E_SYNTAX");
            CHECK(let_diags.errors()[0].got == kw);
            CHECK(let_diags.errors()[0].want == "variable name");
            CHECK(let_diags.errors()[0].hint == want_kw_hint);
        }
        CHECK(let_prog.functions.size() == 1 && let_prog.functions[0].name == "good");

        cai::DiagBag param_diags;
        const auto param_prog = parse_source(
            "fn bad(" + kw + ":int)int = 0\nextern \"a.h\" fn ext(x:int, " + kw + ":int)int\nfn ok()int = 7",
            param_diags);
        CHECK(param_diags.size() == 2);
        if (param_diags.size() == 2) {
            CHECK(param_diags.errors()[0].code == "E_SYNTAX");
            CHECK(param_diags.errors()[0].got == kw);
            CHECK(param_diags.errors()[0].want == "parameter name");
            CHECK(param_diags.errors()[0].hint == want_kw_hint);
            CHECK(param_diags.errors()[1].want == "parameter name");
            CHECK(param_diags.errors()[1].hint == want_kw_hint);
        }
        CHECK(param_prog.functions.size() == 1 && param_prog.functions[0].name == "ok");
    }
}

void test_v05a_tco_codegen_and_contracts() {
    const std::string_view src = R"(
type Step = Go(int) | Stop(int)

fn gcd(a:int, b:int)int
  req a >= 0 && b >= 0
  ens _ >= 0
  = if b == 0 then a else gcd(b, a % b)

fn add_tail(a:int, b:int)int
  req b >= 0
  ens _ == a + b
  = if b == 0 then a else add_tail(a + 1, b - 1)

fn scan_str(s:str, i:int, target:str)int
  = if i >= len(s) then -1
    else if s[i] == target then i
    else scan_str(s, i + 1, target)

fn shadow_loop(x:int, acc:int)int
  = if x <= 0 then acc
    else let x = x - 1; shadow_loop(x, acc + x)

fn match_tco(st:Step, acc:int)int
  = match st {
      Go(n) => if n <= 0 then match_tco(Stop(acc), acc) else match_tco(Go(n - 1), acc + n),
      Stop(v) => v
    }

fn spin(n:int)int = spin(n + 1)

fn non_tco_fact(n:int)int = if n <= 1 then 1 else n * non_tco_fact(n - 1)
)";
    cai::DiagBag diags;
    const cai::Program prog = analyze_source(src, diags);
    if (diags.has_errors()) {
        std::cerr << diags.format_human("v05a_tco.cai");
    }
    CHECK(!diags.has_errors());
    for (const auto& fn : prog.functions) {
        CHECK(all_expr_types_concrete(*fn.body));
    }

    cai::CppCodeGenerator gen;
    const std::string cpp = gen.generate(prog, cai::CodegenOptions{false});

    // TCO emits while (true), simultaneous cai_next temporaries, and continue
    CHECK(cpp.find("#include <utility>") != std::string::npos);
    CHECK(cpp.find("while (true)") != std::string::npos);
    CHECK(cpp.find("cai_next_") != std::string::npos);
    CHECK(cpp.find("continue;") != std::string::npos);

    // Contracted TCO wraps loop in single-call IIFE so 'ens' checks original entry params 'a' and 'b'
    const std::size_t add_pos = cpp.find("std::int64_t add_tail(");
    const std::size_t scan_pos = cpp.find("std::int64_t scan_str(");
    CHECK(add_pos != std::string::npos && scan_pos != std::string::npos);
    if (add_pos != std::string::npos && scan_pos != std::string::npos) {
        const std::string add_fn = cpp.substr(add_pos, scan_pos - add_pos);
        CHECK(add_fn.find("const std::int64_t cai_res = [&]() -> std::int64_t {") != std::string::npos);
        // 'req' must appear INSIDE while (true) reading cai_p_ (not entry 'b')
        const std::size_t while_pos = add_fn.find("while (true)");
        const std::size_t req_pos = add_fn.find("CAI req contract failed in add_tail");
        CHECK(while_pos != std::string::npos && req_pos != std::string::npos && req_pos > while_pos);
        // 'ens' must appear AFTER the IIFE reading original entry params 'a' and 'b'
        CHECK(add_fn.find("if (!((cai_res == (a + b))))") != std::string::npos);
    }

    // Invariant const std::string& parameters in scan_str must NOT be copied into cai_p_
    const std::size_t shadow_pos = cpp.find("std::int64_t shadow_loop(");
    CHECK(scan_pos != std::string::npos && shadow_pos != std::string::npos);
    if (scan_pos != std::string::npos && shadow_pos != std::string::npos) {
        const std::string scan_fn = cpp.substr(scan_pos, shadow_pos - scan_pos);
        CHECK(scan_fn.find("std::string cai_p_") == std::string::npos);
        CHECK(scan_fn.find("std::int64_t cai_p_") != std::string::npos);
    }

    // Non-TCO factorial must NOT emit while (true)
    const std::size_t fact_pos = cpp.find("std::int64_t non_tco_fact(");
    CHECK(fact_pos != std::string::npos);
    if (fact_pos != std::string::npos) {
        const std::string fact_fn = cpp.substr(fact_pos);
        CHECK(fact_fn.find("while (true)") == std::string::npos);
    }
}

void test_v05a_sum_types_option_result_sema_and_codegen() {
    const std::string_view src = R"(
type Token = Num(int) | Word(str) | Pair(int, str) | Eof
type DupPayload = Lit(int) | Var(int)
type Wrap = Only(int)

fn make_none()Option[int] = None
fn make_empty_opt()Option[[int]] = Some([])
fn nested_opt(flag:bool)Option[Option[int]] = if flag then Some(None) else None
fn same_result(ok:bool)Result[int, int] = if ok then Ok(42) else Err(42)
fn res_list()[Result[int, str]] = [Ok(1), Err("bad")]
fn pair_tok()Token = Pair(7, "hi")
fn dup_cmp()bool = Lit(5) != Var(5) && Lit(5) == Lit(5)

test make_none() == None
test None == make_none()
test nested_opt(true) != nested_opt(false)
test Some([]) == Some([1]) == false
test (Ok(1) == Err("e")) == false
test (Err("e") == Ok(1)) == false
test same_result(true) != same_result(false)
test pair_tok() == Pair(7, "hi")
test Eof == Eof
test dup_cmp()
)";
    cai::DiagBag diags;
    const cai::Program prog = analyze_source(src, diags);
    if (diags.has_errors()) {
        std::cerr << diags.format_human("v05a_sum.cai");
    }
    CHECK(!diags.has_errors());
    for (const auto& fn : prog.functions) CHECK(all_expr_types_concrete(*fn.body));
    for (const auto& t : prog.tests) CHECK(all_expr_types_concrete(*t.expr));

    cai::CppCodeGenerator gen;
    const std::string cpp = gen.generate(prog, cai::CodegenOptions{true});
    CHECK(cpp.find("#include <optional>") != std::string::npos);
    CHECK(cpp.find("#include <variant>") != std::string::npos);
    CHECK(cpp.find("struct cai_ok") != std::string::npos);
    CHECK(cpp.find("struct cai_err") != std::string::npos);
    CHECK(cpp.find("using cai_result = std::variant<cai_ok<T>, cai_err<E>>;") != std::string::npos);
    CHECK(cpp.find("struct Token {") != std::string::npos);
    CHECK(cpp.find("struct cai_v_Pair {") != std::string::npos);
    CHECK(cpp.find("std::in_place") != std::string::npos);
    CHECK(cpp.find("std::nullopt") != std::string::npos);

    // Acyclic type graph enforcement across sum types, Option, and Result
    expect_diagnostic("type Loop = Wrap(Loop)", "E_TYPE", "recursive type cycle");
    expect_diagnostic("type Json = JNull | JArr([Json])", "E_TYPE", "recursive type cycle");
    expect_diagnostic("type List = Nil | Cons(int, Option[List])", "E_TYPE", "recursive type cycle");
    expect_diagnostic("type R = Leaf | Node(Result[R, str])", "E_TYPE", "recursive type cycle");
    expect_diagnostic("type A = MakeB(B)\ntype B = { a:A }", "E_TYPE", "recursive type cycle");

    // Ambiguous non-concrete Option/Result in let and == / != rejected with E_TYPE
    expect_diagnostic("fn f()int = let x = None; 0", "E_TYPE", "cannot infer concrete type");
    expect_diagnostic("fn f()int = let r = Ok(1); 0", "E_TYPE", "cannot infer concrete type");
    expect_diagnostic("fn f()int = let r = Err(\"e\"); 0", "E_TYPE", "cannot infer concrete type");
    expect_diagnostic("test None == None", "E_TYPE", "cannot infer concrete type");
    expect_diagnostic("test Ok(1) == Ok(1)", "E_TYPE", "cannot infer concrete type");
    expect_diagnostic("test Err(\"a\") == Err(\"a\")", "E_TYPE", "cannot infer concrete type");

    // Variant name collisions & shadowing prevention (E_NAME)
    expect_diagnostic("type A = Same\ntype B = Same", "E_NAME", "duplicate variant");
    expect_diagnostic("type A = Same | Same", "E_NAME", "duplicate variant");
    expect_diagnostic("type A = P\ntype P = { x:int }", "E_NAME", "collides with declared type");
    expect_diagnostic("type A = Foo\nfn Foo()int = 1", "E_NAME", "collides with variant");
    expect_diagnostic("type A = Foo(int)\nfn f(Foo:int)int = Foo", "E_NAME", "cannot shadow variant");
    expect_diagnostic("type A = Foo(int)\nfn f()int = let Foo = 1; Foo", "E_NAME", "cannot shadow variant");
    expect_diagnostic("type A = Foo(int) | Bar\nfn f(x:A)int = match x { Foo(Bar) => Bar, Bar => 0 }",
                      "E_NAME", "cannot shadow variant");
    expect_diagnostic("type A = Foo(int) | Bar\nfn f()A = A(1)", "E_TYPE", "cannot be constructed directly");
}

void test_v05a_exhaustive_match() {
    const std::string_view src = R"(
type Tok = Num(int) | Pair(int, str) | Eof
type Single = Solo(int)

fn score(t:Tok)int = match t {
  Num(n) => n,
  Pair(a, _) => a * 2,
  Eof => 0
}

fn ignore_opt(o:Option[int])int = match o { _ => 99 }
fn unwrap_single(s:Single)int = match s { Solo(v) => v }
fn unused_bind(r:Result[int, str])bool = match r { Ok(v) => true, Err(e) => false }

fn pipe_and_wildcard(xs:[Option[int]])[int]
  = xs | map match _ { Some(v) => v + 1, _ => 0 }

fn pipe_outer_placeholder(xs:[int])[int]
  = xs | map (let o = if _ > 0 then Some(_) else None; match o { Some(v) => v + _, _ => -_ })

fn ens_match(x:int)Option[int]
  ens match _ { Some(v) => v > 0, None => true }
  = if x > 0 then Some(x) else None

fn unify_arms(t:Tok)Result[int, str]
  = match t {
      Num(n) => Ok(n),
      Pair(a, s) => if a > 0 then Ok(a) else Err(s),
      Eof => Err("eof")
    }

fn match_rvalue_elem(xs:[Option[int]])int
  req len(xs) > 0
  = match xs[0] { Some(v) => v, None => 0 }

test score(Pair(4, "x")) == 8
test ignore_opt(None) == 99
test unwrap_single(Solo(7)) == 7
test unused_bind(Ok(1))
test pipe_and_wildcard([Some(2), None]) == [3, 0]
test pipe_outer_placeholder([3, -2]) == [6, 2]
test ens_match(5) == Some(5)
test unify_arms(Eof) == Err("eof")
test match_rvalue_elem([Some(11)]) == 11
)";
    cai::DiagBag diags;
    const cai::Program prog = analyze_source(src, diags);
    if (diags.has_errors()) {
        std::cerr << diags.format_human("v05a_match.cai");
    }
    CHECK(!diags.has_errors());
    for (const auto& fn : prog.functions) CHECK(all_expr_types_concrete(*fn.body));
    for (const auto& t : prog.tests) CHECK(all_expr_types_concrete(*t.expr));

    cai::CppCodeGenerator gen;
    const std::string cpp = gen.generate(prog, cai::CodegenOptions{true});
    // Non-bare-local scrutinee 'xs[0]' materialized by value (no dangling reference!)
    CHECK(cpp.find("[[maybe_unused]] const std::optional<std::int64_t> cai_scrut_") != std::string::npos);
    // Pattern bindings carry [[maybe_unused]] for /W4 /WX safety
    CHECK(cpp.find("[[maybe_unused]] const std::int64_t v") != std::string::npos);

    // Exhaustiveness, reachability, wrong constructor, arity, duplicate binding, and non-sum scrutinee
    expect_diagnostic("fn f(o:Option[int])int = match o { Some(v) => v }", "E_MATCH", "missing variant");
    expect_diagnostic("type T = A | B | C\nfn f(x:T)int = match x { A => 1 }", "E_MATCH", "'B', 'C'");
    expect_diagnostic("fn f(o:Option[int])int = match o { Some(v) => v, Some(w) => w, None => 0 }",
                      "E_MATCH", "unreachable duplicate");
    expect_diagnostic("fn f(o:Option[int])int = match o { _ => 0, None => 1 }",
                      "E_MATCH", "unreachable match arm");
    expect_diagnostic("fn f(o:Option[int])int = match o { Some(v) => v, None => 0, _ => 1 }",
                      "E_MATCH", "unreachable match arm");
    expect_diagnostic("fn f(o:Option[int])int = match o { Ok(v) => v, None => 0 }",
                      "E_MATCH", "not a variant");
    expect_diagnostic("fn f(x:int)int = match x { _ => 0 }", "E_MATCH", "only for sum types");
    expect_diagnostic("type P = { x:int }\nfn f(p:P)int = match p { _ => 0 }", "E_MATCH", "access struct fields");
    expect_diagnostic("type T = Pair(int, int)\nfn f(x:T)int = match x { Pair(a, a) => a }",
                      "E_NAME", "duplicate pattern binding");
    expect_diagnostic("type T = Pair(int, int)\nfn f(x:T)int = match x { Pair(a) => a }", "E_ARITY");
    expect_diagnostic("fn f(o:Option[int])int = match o { Some(v) => v, _ => _ }",
                      "E_PIPE", "wildcard pattern '_' does not bind");
}

void test_v05a_try_operator() {
    const std::string_view src = R"(
type Cfg = { host:str, port:int }

fn make_cfg(s:str)Option[Cfg]
  = let p = parse_int(s)?;
    Some(Cfg("localhost", p))

fn cfg_port(s:str)Option[int] = Some(make_cfg(s)?.port)
fn pair_first(o:Option[(int, str)])Option[int] = Some(o?.0)

fn short_circuit_and(a:str, b:str)Option[bool]
  = Some(a != "" && parse_int(b)? > 0)

fn short_circuit_or(a:str, b:str)Option[bool]
  = Some(a == "ok" || parse_int(b)? > 0)

fn parse_all(xs:[str])Option[[int]]
  = Some(xs | map parse_int(_)?)

fn any_pos(xs:[str])Option[bool]
  = Some(xs | any parse_int(_)? > 0)

fn all_pos(xs:[str])Option[bool]
  = Some(xs | all parse_int(_)? > 0)

fn res_only_if(r:Result[int, str], flag:bool)Result[int, str]
  = Ok((if flag then r? else 0) + 1)

fn res_ens(r:Result[int, str])Result[int, str]
  ens match _ { Ok(v) => v > 0, Err(e) => len(e) > 0 }
  = let x = r?;
    Ok(x + 1)

fn tco_try(xs:[str], i:int, acc:int)Option[int]
  = if i >= len(xs) then Some(acc)
    else let v = parse_int(xs[i])?; tco_try(xs, i + 1, acc + v)

fn ok_empty_try()Result[[int], str] = Ok(Ok([])?)

test cfg_port("8080") == Some(8080)
test cfg_port("bad") == None
test short_circuit_and("", "bad") == Some(false)
test short_circuit_or("ok", "bad") == Some(true)
test parse_all(["1", "2", "3"]) == Some([1, 2, 3])
test parse_all(["1", "x", "3"]) == None
test any_pos(["-1", "5"]) == Some(true)
test all_pos(["1", "2"]) == Some(true)
test res_only_if(Ok(4), true) == Ok(5)
test res_only_if(Err("e"), false) == Ok(1)
test res_ens(Ok(1)) == Ok(2)
test tco_try(["10", "20", "30"], 0, 0) == Some(60)
test ok_empty_try() == Ok([])
)";
    cai::DiagBag diags;
    const cai::Program prog = analyze_source(src, diags);
    if (diags.has_errors()) {
        std::cerr << diags.format_human("v05a_try.cai");
    }
    CHECK(!diags.has_errors());
    for (const auto& fn : prog.functions) CHECK(all_expr_types_concrete(*fn.body));
    for (const auto& t : prog.tests) CHECK(all_expr_types_concrete(*t.expr));

    cai::CppCodeGenerator gen;
    const std::string cpp = gen.generate(prog, cai::CodegenOptions{true});
    // Non-IIFE any/all inside emit_value_with_try must use break, never return true/false
    const std::size_t any_pos = cpp.find("std::optional<bool> any_pos(");
    const std::size_t all_pos = cpp.find("std::optional<bool> all_pos(");
    CHECK(any_pos != std::string::npos && all_pos != std::string::npos);
    if (any_pos != std::string::npos && all_pos != std::string::npos) {
        const std::string any_fn = cpp.substr(any_pos, all_pos - any_pos);
        CHECK(any_fn.find("break;") != std::string::npos);
        CHECK(any_fn.find("return true;") == std::string::npos);
    }

    // Result-only program with try-bearing IfExpr/MatchExpr MUST still include <optional> & <utility>
    {
        cai::DiagBag d_res;
        const auto p_res = analyze_source(
            "fn f(r:Result[int, str], c:bool)Result[int, str] = Ok((if c then r? else 0) + 1)\n", d_res);
        CHECK(!d_res.has_errors());
        const std::string cpp_res = gen.generate(p_res);
        CHECK(cpp_res.find("#include <optional>") != std::string::npos);
        CHECK(cpp_res.find("#include <utility>") != std::string::npos);
        CHECK(cpp_res.find(".emplace(") != std::string::npos);
    }

    // Invalid '?' diagnostics
    expect_diagnostic("fn f(o:Option[int])int = o?", "E_TYPE", "Option[...]");
    expect_diagnostic("fn f(r:Result[int, str])int = r?", "E_TYPE", "Result[..., E]");
    expect_diagnostic("fn f(o:Option[int])Result[int, str] = Ok(o?)", "E_TYPE", "cannot propagate into");
    expect_diagnostic("fn f(r:Result[int, str])Option[int] = Some(r?)", "E_TYPE", "cannot propagate into");
    expect_diagnostic("fn f(r:Result[int, int])Result[int, str] = Ok(r?)", "E_TYPE", "does not match");
    expect_diagnostic("fn f(x:int)Option[int] = Some(x?)", "E_TYPE", "requires an 'Option[T]' or 'Result[T, E]'");
    expect_diagnostic("fn f(o:Option[int])Option[int] req o? > 0 = o", "E_TYPE", "cannot be used inside 'req' or 'ens'");
    expect_diagnostic("fn f(o:Option[int])Option[int] ens o? > 0 = o", "E_TYPE", "cannot be used inside 'req' or 'ens'");
    expect_diagnostic("test parse_int(\"1\")? == 1", "E_TYPE", "only be used inside a 'fn' body");
    expect_diagnostic("fn f()Option[int] = let x = None?; Some(1)", "E_TYPE", "cannot infer unwrapped");
    expect_diagnostic("fn f()Result[int, str] = let x = Err(\"e\")?; Ok(1)", "E_TYPE", "cannot infer unwrapped");
}

void test_v05a_parse_int_and_parse_float() {
    cai::DiagBag diags;
    const auto prog = analyze_source(R"(
fn pi(s:str)Option[int] = parse_int(s)
fn pf(s:str)Option[float] = parse_float(s)
test pi("42") == Some(42)
test pi("-9223372036854775808") == Some(-9223372036854775808)
test pi("9223372036854775807") == Some(9223372036854775807)
test pi("9223372036854775808") == None
test pi("+42") == None
test pi(" 42") == None
test pi("42\0") == None
test pf("3.5") == Some(3.5)
test pf("-0.0") == Some(0.0)
test pf("+1.5") == None
test pf("nan") == None
test pf("inf") == None
test pf("1e-500") == None
)", diags);
    if (diags.has_errors()) std::cerr << diags.format_human("v05a_parse.cai");
    CHECK(!diags.has_errors());

    cai::CppCodeGenerator gen;
    const std::string cpp = gen.generate(prog, cai::CodegenOptions{true});
    CHECK(cpp.find("#include <charconv>") != std::string::npos);
    CHECK(cpp.find("#include <cmath>") != std::string::npos);
    CHECK(cpp.find("#include <optional>") != std::string::npos);
    CHECK(cpp.find("cai_parse_int") != std::string::npos);
    CHECK(cpp.find("cai_parse_float") != std::string::npos);
    CHECK(cpp.find("std::isfinite(val)") != std::string::npos);
    CHECK(cpp.find("if (val == 0.0) val = 0.0;") != std::string::npos);

    // Header minimization: parse_int alone does NOT pull in <cmath> or <stdexcept>
    {
        cai::DiagBag d_pi;
        const auto p_pi = analyze_source("fn f(s:str)Option[int] = parse_int(s)\n", d_pi);
        CHECK(!d_pi.has_errors());
        const std::string cpp_pi = gen.generate(p_pi);
        CHECK(cpp_pi.find("#include <charconv>") != std::string::npos);
        CHECK(cpp_pi.find("#include <cmath>") == std::string::npos);
        CHECK(cpp_pi.find("#include <stdexcept>") == std::string::npos);
    }

    // Embedded NUL followed by ASCII digit splits literal to avoid MSVC C4125 warning
    {
        cai::DiagBag d_nul;
        const auto p_nul = analyze_source("fn f()str = \"12\\03\"\n", d_nul);
        CHECK(!d_nul.has_errors());
        const std::string cpp_nul = gen.generate(p_nul);
        CHECK(cpp_nul.find("\"12\\000\"\"3\"") != std::string::npos);
    }

    expect_diagnostic("fn f(xs:[str])[Option[int]] = xs | map parse_int", "E_TYPE", "call 'parse_int(_)'");
    expect_diagnostic("fn f(xs:[str])[Option[float]] = xs | map parse_float", "E_TYPE", "call 'parse_float(_)'");
    expect_diagnostic("fn parse_int()int = 1", "E_NAME", "reserved built-in");
    expect_diagnostic("fn parse_float()int = 1", "E_NAME", "reserved built-in");
}

void test_v05a_ood_diagnostics() {
    expect_diagnostic("fn f(x:Option<int>)int = 0", "E_SYNTAX", "square brackets 'Option[T]'");
    expect_diagnostic("fn f(x:Result<int, str>)int = 0", "E_SYNTAX", "square brackets 'Result[T, E]'");
    expect_diagnostic("fn f(x:Optional[int])int = 0", "E_SYNTAX", "Option[T]");
    expect_diagnostic("fn f(x:Vec<int>)int = 0", "E_SYNTAX", "'[T]'");
    expect_diagnostic("enum Token { Num(int), Eof }", "E_SYNTAX", "type Token = Variant(T) | Other");
    expect_diagnostic("type Tok = | A | B", "E_SYNTAX", "omit leading '|'");
    expect_diagnostic("type Tok = { A, B }", "E_SYNTAX", "omit braces");
    expect_diagnostic("type Tok = Eof()", "E_SYNTAX", "omit empty '()'");
    expect_diagnostic("fn f(o:Option[int])int = match o { Some(v) => v, None => 0, }",
                      "E_SYNTAX", "remove trailing ','");
    expect_diagnostic("fn f(o:Option[int])int = match o { Some(v) => v; None => 0 }",
                      "E_SYNTAX", "separate match arms with ','");
    expect_diagnostic("fn f(o:Option[int])int = match o { Some(v) -> v, None -> 0 }",
                      "E_SYNTAX", "use '=>' between match pattern");
    expect_diagnostic("fn f(o:Option[int])int = match o { None() => 0, _ => 1 }",
                      "E_SYNTAX", "omit '()' on zero-argument");
    expect_diagnostic("fn f(o:Option[int])int = match o { 0 => 1, _ => 2 }",
                      "E_MATCH", "only matches sum-type variants");
    expect_diagnostic("fn f(o:Option[Option[int]])int = match o { Some(None) => 0, _ => 1 }",
                      "E_MATCH", "nested patterns are not supported");
    expect_diagnostic("fn f(o:Option[int])int = if let Some(v) = o then v else 0",
                      "E_SYNTAX", "CAI has no 'if let'");
    expect_diagnostic("fn f(o:Option[int])int = o.unwrap()", "E_SYNTAX", "propagate with 'expr?'");
    expect_diagnostic("fn f(o:Option[int])bool = o.is_some()", "E_SYNTAX", "x != None");
    expect_diagnostic("fn f(o:Option[int])bool = o.is_none()", "E_SYNTAX", "x == None");
    expect_diagnostic("fn f(r:Result[int, str])bool = r.is_ok()", "E_SYNTAX", "match x");
    expect_diagnostic("fn f(s:str)Option[int] = int(s)", "E_SYNTAX", "parse_int(s)");
    expect_diagnostic("fn f(s:str)Option[float] = float(s)", "E_SYNTAX", "parse_float(s)");
    expect_diagnostic("fn f(s:str)Option[int] = stoi(s)", "E_NAME", "parse_int(s)");
    expect_diagnostic("fn f(s:str)Option[float] = stod(s)", "E_NAME", "parse_float(s)");
    expect_diagnostic("fn f()Option[int] = null", "E_NAME", "use 'None' with 'Option[T]'");
    expect_diagnostic("fn f()Option[int] = None()", "E_ARITY", "write 'None' without '()'");
    expect_diagnostic("fn f(o:Option[int])int = o.value", "E_TYPE", "Option values have no fields");

    // Depth & chain-length bounds preserved for Option/match/?
    {
        std::string deep_opt = "fn f(x:";
        for (int i = 0; i < 90; ++i) deep_opt += "Option[";
        deep_opt += "int";
        for (int i = 0; i < 90; ++i) deep_opt += "]";
        deep_opt += ")int = 0\n";
        expect_diagnostic(deep_opt, "E_SYNTAX", "maximum depth");

        std::string long_try = "fn f(x:Option[int])Option[int] = x";
        for (int i = 0; i < 200; ++i) long_try += "?";
        long_try += "\n";
        expect_diagnostic(long_try, "E_SYNTAX", "maximum length");
    }
}

void test_v05a_compound_try_and_ai_json_ematch() {
    // 1. Nested/chained '?', compound constructors, match scrutinee '?', full pipeline '?', and TCO + '?' + ens
    const std::string_view src = R"(
type Box = { x:int, y:int }
type Item = Pair(int, int) | Empty

fn get_opt(flag:bool, s:str)Option[str] = if flag then Some(s) else None
fn nested_try(flag:bool, s:str)Option[int] = Some(parse_int(get_opt(flag, s)?)?)

fn compound_ctors(a:Result[int, str], b:Result[int, str])Result[((int, int), [int], Box, Item), str]
  = Ok(((a?, b?), [a?, b?], Box(a?, b?), Pair(a?, b?)))

fn get_item(ok:bool, v:int)Option[Item] = if ok then Some(Pair(v, v + 1)) else None
fn match_scrut_try(ok:bool, v:int)Option[int]
  = match get_item(ok, v)? {
      Pair(a, b) => Some(a + b),
      Empty => Some(0)
    }

fn get_xs(ok:bool)Result[[int], str] = if ok then Ok([1, -2, 3, 4]) else Err("src_err")
fn init_acc(ok:bool)Result[int, str] = if ok then Ok(10) else Err("init_err")
fn filter_ok(x:int)Result[bool, str] = if x == -99 then Err("flt_err") else Ok(x > 0)
fn step_val(x:int)Result[int, str] = if x == 99 then Err("step_err") else Ok(x * 2)

fn full_pipe_try(src_ok:bool, init_ok:bool)Result[int, str]
  = Ok(get_xs(src_ok)? | filter filter_ok(_)? | fold(init_acc(init_ok)?) acc + step_val(_)?)

fn tco_try_all_forms(xs:[str], i:int, acc:int)Option[int]
  req i >= 0
  ens match _ { Some(v) => v >= acc, None => true }
  = if i >= len(xs) then Some(acc)
    else
      let v = parse_int(xs[i])?;
      let delta = match get_item(v >= 0, v)? {
        Pair(a, b) => if a > 0 then (let k = parse_int(to_str(b))?; k) else a,
        Empty => 0
      };
      tco_try_all_forms(xs, i + 1, acc + delta)

test nested_try(true, "42") == Some(42)
test nested_try(false, "42") == None
test nested_try(true, "bad") == None
test compound_ctors(Ok(1), Ok(2)) == Ok(((1, 2), [1, 2], Box(1, 2), Pair(1, 2)))
test compound_ctors(Err("e1"), Err("e2")) == Err("e1")
test match_scrut_try(true, 5) == Some(11)
test match_scrut_try(false, 5) == None
test full_pipe_try(true, true) == Ok(26)
test full_pipe_try(false, false) == Err("src_err")
test full_pipe_try(true, false) == Err("init_err")
test tco_try_all_forms(["1", "2"], 0, 0) == Some(5)
test tco_try_all_forms(["1", "-1"], 0, 0) == None
)";
    cai::DiagBag diags;
    const cai::Program prog = analyze_source(src, diags);
    if (diags.has_errors()) {
        std::cerr << diags.format_human("v05a_compound_try.cai");
    }
    CHECK(!diags.has_errors());
    for (const auto& fn : prog.functions) CHECK(all_expr_types_concrete(*fn.body));
    for (const auto& t : prog.tests) CHECK(all_expr_types_concrete(*t.expr));

    cai::CppCodeGenerator gen;
    const std::string cpp = gen.generate(prog, cai::CodegenOptions{true});
    // Left-to-right pipeline evaluation: get_xs(...) must precede init_acc(...) in full_pipe_try
    const std::size_t fp_pos = cpp.find("full_pipe_try(");
    const std::size_t tco_pos = cpp.find("tco_try_all_forms(");
    CHECK(fp_pos != std::string::npos && tco_pos != std::string::npos);
    if (fp_pos != std::string::npos && tco_pos != std::string::npos) {
        const std::string fp_fn = cpp.substr(fp_pos, tco_pos - fp_pos);
        CHECK(fp_fn.find("get_xs(") < fp_fn.find("init_acc("));
    }

    // 2. Verify --ai-json formatting emits "code":"E_MATCH" cleanly on non-exhaustive match
    {
        cai::DiagBag m_diags;
        (void)analyze_source("type Tok = Num(int) | Eof\nfn f(t:Tok)int = match t { Num(n) => n }", m_diags);
        CHECK(m_diags.has_errors());
        const std::string json = m_diags.format_ai_json(0.125);
        CHECK(json.find("\"ok\":false") != std::string::npos);
        CHECK(json.find("\"code\":\"E_MATCH\"") != std::string::npos);
        CHECK(json.find("Eof") != std::string::npos);
    }
}

void test_v05b_maps_sema_and_codegen() {
    const std::string_view src = R"(
type Entry = { tag:str, scores:{str:int} }
type Tok = Val(int) | Nil

fn empty_map(){str:int} = {:}
fn lookup_empty(k:str)Option[int] = get({:}, k)
fn lookup_if(c:bool, k:str)Option[int] = if c then get({:}, k) else Some(0)
fn put_empty_list(c:bool){str:[int]} = if c then put({:}, "a", []) else {"a": [1]}
fn del_empty(c:bool){str:int} = if c then del({:}, "a") else {"a": 1}
fn check_empty_has_len()bool = !has({:}, "a") && len({:}) == 0
fn empty_keys()[str] = keys({:})

fn nullary_key(xs:[int]){int:str}
  = {xs | sum: "sum", xs | count: "cnt"}

fn nested_match_in_map(t:Tok){str:int}
  = {"v": match t { Val(n) => n, Nil => 0 }}

fn match_map_get(m:{str:int}, k:str)int
  = match get(put(m, k, 5), k) { Some(v) => v, None => -1 }

fn map_in_pipe(xs:[int])[{int:int}]
  = xs | map {_: _ * 2}

fn map_try_lit(a:str, b:str)Option[{str:int}]
  = Some({"a": parse_int(a)?, "b": parse_int(b)?})

fn tuple_key_map()bool
  = let m = put({("a", 1): true, ("b", 2): false}, ("a", 2), true);
    keys(m) == [("a", 1), ("a", 2), ("b", 2)] && get(m, ("a", 2)) == Some(true)

fn freq_inplace(xs:[str]){str:int}
  = xs | fold({:}) match get(acc, _) {
      Some(c) => put(acc, _, c + 1),
      None => put(acc, _, 1)
    }

fn fold_try_inplace(xs:[str])Option[{str:int}]
  = Some(xs | fold({:}) put(acc, _, parse_int(_)?))

fn fold_cond_del(xs:[(str, Option[int])]){str:int}
  = xs | fold({"seed": 0}) match _.1 {
      Some(v) => if v > 0 then put(acc, _.0, v) else acc,
      None => del(acc, _.0)
    }

fn merge_two(a:{str:int}, b:{str:int}){str:int}
  = keys(b) | fold(a) match get(b, _) { Some(v) => put(acc, _, v), None => acc }

fn non_linear_fold(xs:[str]){str:int}
  = xs | fold({:}) merge_two(acc, put(acc, _, 1))

test empty_map() == {:}
test {:} == empty_map()
test lookup_empty("x") == None
test lookup_if(true, "x") == None
test put_empty_list(true) == {"a": []}
test del_empty(true) == {:}
test check_empty_has_len()
test empty_keys() == []
test nullary_key([10, 20]) == {30: "sum", 2: "cnt"}
test nested_match_in_map(Val(7)) == {"v": 7}
test match_map_get({:}, "k") == 5
test map_in_pipe([1, 2]) == [{1: 2}, {2: 4}]
test map_try_lit("1", "2") == Some({"a": 1, "b": 2})
test map_try_lit("1", "x") == None
test tuple_key_map()
test freq_inplace(["b", "a", "b"]) == {"a": 1, "b": 2}
test fold_try_inplace(["10", "20"]) == Some({"10": 10, "20": 20})
test fold_try_inplace(["10", "bad"]) == None
test fold_cond_del([("seed", None), ("x", Some(3)), ("y", Some(-1))]) == {"x": 3}
test non_linear_fold(["a", "b"]) == {"a": 1, "b": 1}
)";
    cai::DiagBag diags;
    const cai::Program prog = analyze_source(src, diags);
    if (diags.has_errors()) {
        std::cerr << diags.format_human("v05b_maps.cai");
    }
    CHECK(!diags.has_errors());
    for (const auto& fn : prog.functions) CHECK(all_expr_types_concrete(*fn.body));
    for (const auto& t : prog.tests) CHECK(all_expr_types_concrete(*t.expr));

    cai::CppCodeGenerator gen;
    const std::string cpp = gen.generate(prog, cai::CodegenOptions{true});
    CHECK(cpp.find("#include <map>") != std::string::npos);
    // Verify rvalue overloads on cai_put / cai_del
    CHECK(cpp.find("cai_put(std::map<K, V>&& m") != std::string::npos);
    CHECK(cpp.find("cai_del(std::map<K, V>&& m") != std::string::npos);

    // Verify freq_inplace uses direct .insert_or_assign(std::move( with non-const k_tmp/v_tmp (not cai_put)
    const std::size_t freq_pos = cpp.find("freq_inplace(");
    const std::size_t ftry_pos = cpp.find("fold_try_inplace(");
    const std::size_t fdel_pos = cpp.find("fold_cond_del(");
    const std::size_t mrg_pos = cpp.find("merge_two(");
    const std::size_t nonlin_pos = cpp.find("non_linear_fold(");
    CHECK(freq_pos != std::string::npos && ftry_pos != std::string::npos &&
          fdel_pos != std::string::npos && mrg_pos != std::string::npos &&
          nonlin_pos != std::string::npos);
    if (freq_pos != std::string::npos && ftry_pos != std::string::npos) {
        const std::string freq_fn = cpp.substr(freq_pos, ftry_pos - freq_pos);
        CHECK(freq_fn.find(".insert_or_assign(std::move(") != std::string::npos);
        CHECK(freq_fn.find("cai_put(") == std::string::npos);
        // Ensure k_tmp and v_tmp are NOT const-qualified (const defeats std::move!)
        CHECK(freq_fn.find("const std::string cai_mk_") == std::string::npos);
        CHECK(freq_fn.find("const std::int64_t cai_mv_") == std::string::npos);
    }
    if (ftry_pos != std::string::npos && fdel_pos != std::string::npos) {
        const std::string ftry_fn = cpp.substr(ftry_pos, fdel_pos - ftry_pos);
        CHECK(ftry_fn.find(".insert_or_assign(std::move(") != std::string::npos);
        CHECK(ftry_fn.find("cai_parse_int(") != std::string::npos);
    }
    if (fdel_pos != std::string::npos && mrg_pos != std::string::npos) {
        const std::string fdel_fn = cpp.substr(fdel_pos, mrg_pos - fdel_pos);
        CHECK(fdel_fn.find(".erase(") != std::string::npos);
    }
    if (nonlin_pos != std::string::npos) {
        const std::string nonlin_fn = cpp.substr(nonlin_pos);
        CHECK(nonlin_fn.find("merge_two(") != std::string::npos);
        CHECK(nonlin_fn.find("cai_put(") != std::string::npos);
    }

    // Invalid map keys, duplicate constant keys, cycle checks, and unknown type rejections
    expect_diagnostic("fn f(m:{float:int})int = len(m)", "E_TYPE", "NaN");
    expect_diagnostic("fn f(m:{(str, float):int})int = len(m)", "E_TYPE", "NaN");
    expect_diagnostic("fn f()int = len({1.5: 1})", "E_TYPE", "NaN");
    expect_diagnostic("fn f()[float] = keys({:})", "E_TYPE", "NaN");
    expect_diagnostic("fn f(m:{[int]:str})int = len(m)", "E_TYPE", "map key type");
    expect_diagnostic("type P = { x:int }\nfn f(m:{P:int})int = len(m)", "E_TYPE", "map key type");
    expect_diagnostic("fn f(m:{Option[int]:int})int = len(m)", "E_TYPE", "map key type");
    expect_diagnostic("type Node = { kids:{str:Node} }", "E_TYPE", "recursive type cycle");
    expect_diagnostic("fn f(){str:int} = {\"a\": 1, \"a\": 2}", "E_TYPE", "duplicate constant key");
    expect_diagnostic("fn f(){int:str} = {-1: \"a\", -1: \"b\"}", "E_TYPE", "duplicate constant key");
    expect_diagnostic("fn f(){int:int} = {-0: 1, 0: 2}", "E_TYPE", "duplicate constant key");
    expect_diagnostic("fn f(){bool:int} = {!false: 1, true: 2}", "E_TYPE", "duplicate constant key");
    expect_diagnostic("fn f(){(str, int):int} = {(\"x\", -1): 1, (\"x\", -1): 2}",
                      "E_TYPE", "duplicate constant key");
    expect_diagnostic("fn f()int = let m = {:}; 0", "E_TYPE", "cannot infer key/value type");
    expect_diagnostic("fn f()bool = {:} == {:}", "E_TYPE", "cannot infer concrete type");
    expect_diagnostic("fn f()int = let ks = keys({:}); len(ks)", "E_TYPE", "cannot infer key type");
}

void test_v05b_find_zip_sort_by() {
    const std::string_view src = R"(
type Rec = { k:int, a:str, b:str }

fn first_even(xs:[int])Option[int] = xs | find _ % 2 == 0
fn first_empty()Option[int] = [] | find > 0
fn first_vowel(s:str)Option[str] = s | find _ == "a" || _ == "e"
fn find_with_try(xs:[str])Option[Option[str]] = Some(xs | find parse_int(_)? > 10)

fn dot_fused(xs:[int], ys:[int])int = zip(xs, ys) | map _.0 * _.1 | sum
fn zip_try_fused(a:Option[[int]], b:Option[[int]])Option[int] = Some(zip(a?, b?) | map _.0 + _.1 | sum)
fn zip_standalone(xs:[int], ys:[str])[(int, str)] = zip(xs, ys)
fn zip_empty_infer(c:bool)[(int, str)] = if c then zip([], []) else [(1, "a")]

fn sort_ints(xs:[int])[int] = xs | sort_by _
fn sort_empty()[int] = [] | sort_by _
fn sort_chars(s:str)[str] = s | sort_by _
fn sort_nested_key(xs:[((int, float), str)])[((int, float), str)] = xs | sort_by _.0
fn sort_then_multi_read(rs:[Rec])[str] = rs | sort_by _.k | map _.a + ":" + _.b
fn sort_with_try(xs:[str])Option[[str]] = Some(xs | sort_by parse_int(_)?)
fn double_sort(rs:[Rec])[str] = rs | sort_by _.b | sort_by _.k | map _.a
fn double_sort_structs(rs:[Rec])[Rec] = rs | sort_by _.a | sort_by _.b
fn sort_chars_joined(s:str)str = join(s | sort_by _, "")
fn sort_then_find_op(xs:[int])Option[int] = xs | sort_by _ | find >5
fn sort_then_inplace_map_fold(xs:[str]){str:int}
  = xs | sort_by _ | fold({:}) match get(acc, _) {
      Some(v) => put(acc, _, v + 10),
      None => put(acc, _, len(acc) + 1)
    }

test first_even([1, 3, 4, 6]) == Some(4)
test first_even([1, 3]) == None
test first_empty() == None
test first_vowel("sky") == None
test first_vowel("sea") == Some("e")
test find_with_try(["3", "15", "bad"]) == Some(Some("15"))
test find_with_try(["3", "bad", "15"]) == None
test dot_fused([2, 3, 4], [10, 20]) == 80
test zip_try_fused(Some([1, 2]), Some([3, 4])) == Some(10)
test zip_try_fused(None, Some([3])) == None
test zip_standalone([1, 2], ["a"]) == [(1, "a")]
test zip_empty_infer(true) == []
test sort_ints([3, 1, 2]) == [1, 2, 3]
test sort_empty() == []
test sort_chars("cab") == ["a", "b", "c"]
test sort_then_multi_read([Rec(2, "x", "y"), Rec(1, "p", "q")]) == ["p:q", "x:y"]
test sort_with_try(["20", "3"]) == Some(["3", "20"])
test sort_with_try(["bad"]) == None
test double_sort([Rec(1, "b", "z"), Rec(1, "a", "a")]) == ["a", "b"]
test double_sort_structs([Rec(1, "b", "y"), Rec(2, "a", "y"), Rec(3, "c", "x")]) == [Rec(3, "c", "x"), Rec(2, "a", "y"), Rec(1, "b", "y")]
test sort_chars_joined("cba") == "abc"
test sort_then_find_op([9, 2, 7, 6, 1]) == Some(6)
test sort_then_inplace_map_fold(["c", "a", "b", "a"]) == {"a": 11, "b": 2, "c": 3}
)";
    cai::DiagBag diags;
    const cai::Program prog = analyze_source(src, diags);
    if (diags.has_errors()) {
        std::cerr << diags.format_human("v05b_seq.cai");
    }
    CHECK(!diags.has_errors());
    for (const auto& fn : prog.functions) CHECK(all_expr_types_concrete(*fn.body));
    for (const auto& t : prog.tests) CHECK(all_expr_types_concrete(*t.expr));

    cai::CppCodeGenerator gen;
    const std::string cpp = gen.generate(prog, cai::CodegenOptions{true});
    CHECK(cpp.find("#include <algorithm>") != std::string::npos);
    CHECK(cpp.find("struct cai_sort_less") != std::string::npos);
    // Strict weak ordering check: cmp_tuple must NEVER use '!='
    const std::size_t sl_pos = cpp.find("struct cai_sort_less");
    const std::size_t sl_end = cpp.find("};\n", sl_pos);
    CHECK(sl_pos != std::string::npos && sl_end != std::string::npos);
    if (sl_pos != std::string::npos && sl_end != std::string::npos) {
        const std::string sl_body = cpp.substr(sl_pos, sl_end - sl_pos);
        CHECK(sl_body.find("!=") == std::string::npos);
        CHECK(sl_body.find("std::isnan") != std::string::npos);
    }

    // Verify sort_then_multi_read binds downstream sorted element by const ref (never std::move)
    const std::size_t stmr_pos = cpp.find("sort_then_multi_read(");
    const std::size_t swt_pos = cpp.find("sort_with_try(");
    CHECK(stmr_pos != std::string::npos && swt_pos != std::string::npos);
    if (stmr_pos != std::string::npos && swt_pos != std::string::npos) {
        const std::string stmr_fn = cpp.substr(stmr_pos, swt_pos - stmr_pos);
        CHECK(stmr_fn.find("const Rec& ") != std::string::npos);
        CHECK(stmr_fn.find("std::move(") == std::string::npos);
    }

    // Verify find_with_try uses break; instead of premature return out of enclosing Option fn
    const std::size_t fwt_pos = cpp.find("find_with_try(");
    const std::size_t df_pos = cpp.find("dot_fused(");
    CHECK(fwt_pos != std::string::npos && df_pos != std::string::npos);
    if (fwt_pos != std::string::npos && df_pos != std::string::npos) {
        const std::string fwt_fn = cpp.substr(fwt_pos, df_pos - fwt_pos);
        CHECK(fwt_fn.find(".emplace(") != std::string::npos);
        CHECK(fwt_fn.find("break;") != std::string::npos);
    }

    // Header minimization checks for fused zip, find, and int-only sort_by
    {
        cai::DiagBag dz;
        const auto pz = analyze_source(
            "fn f(a:[int], b:[int])int = zip(a, b) | map _.0 + _.1 | sum\n", dz);
        CHECK(!dz.has_errors());
        const std::string cpp_z = gen.generate(pz);
        CHECK(cpp_z.find("#include <tuple>") != std::string::npos);
        CHECK(cpp_z.find("#include <cstddef>") != std::string::npos);
        CHECK(cpp_z.find("cai_zip") == std::string::npos);
        CHECK(cpp_z.find("#include <algorithm>") == std::string::npos);
    }
    {
        cai::DiagBag df;
        const auto pf = analyze_source("fn f(xs:[int])Option[int] = xs | find > 0\n", df);
        CHECK(!df.has_errors());
        const std::string cpp_f = gen.generate(pf);
        CHECK(cpp_f.find("#include <optional>") != std::string::npos);
        CHECK(cpp_f.find("#include <utility>") != std::string::npos);
        CHECK(cpp_f.find("#include <algorithm>") == std::string::npos);
        CHECK(cpp_f.find("#include <map>") == std::string::npos);
    }
    {
        cai::DiagBag ds;
        const auto ps = analyze_source("fn f(xs:[int])[int] = xs | sort_by _\n", ds);
        CHECK(!ds.has_errors());
        const std::string cpp_s = gen.generate(ps);
        CHECK(cpp_s.find("#include <algorithm>") != std::string::npos);
        CHECK(cpp_s.find("#include <utility>") != std::string::npos);
        CHECK(cpp_s.find("#include <cmath>") == std::string::npos);
    }

    // Verify sort_then_inplace_map_fold uses in-place .insert_or_assign downstream of sort_by
    const std::size_t simf_pos = cpp.find("sort_then_inplace_map_fold(");
    CHECK(simf_pos != std::string::npos);
    if (simf_pos != std::string::npos) {
        const std::string simf_fn = cpp.substr(simf_pos);
        CHECK(simf_fn.find("std::stable_sort(") != std::string::npos);
        CHECK(simf_fn.find(".insert_or_assign(std::move(") != std::string::npos);
        CHECK(simf_fn.find("cai_put(") == std::string::npos);
    }

    // Invalid find / zip / sort_by diagnostics
    expect_diagnostic("fn f()str = \"cba\" | sort_by _ | join \"\"",
                      "E_SYNTAX", "not a pipeline stage");
    expect_diagnostic("fn f(xs:[int])Option[int] = xs | find > 0 | map *2",
                      "E_PIPE", "'find' is a terminal stage");
    expect_diagnostic("fn f(xs:[int])Option[int] = xs | find _ + 1", "E_TYPE", "predicate must evaluate to bool");
    expect_diagnostic("fn f(a:str, b:str)[(str, str)] = zip(a, b)", "E_TYPE", "convert strings");
    expect_diagnostic("fn f(xs:[[int]])[[int]] = xs | sort_by _", "E_TYPE", "'sort_by' key must be");
    expect_diagnostic("type P = { x:int }\nfn f(ps:[P])[P] = ps | sort_by _", "E_TYPE", "'sort_by' key must be");
}

void test_v05b_bitwise_builtins() {
    const std::string_view src = R"(
fn masks(a:int, b:int)int
  = bit_xor(bit_and(a, b), bit_or(bit_not(a), shl(shr(b, 2), 1)))

fn high_bit_logical()bool
  = shr(shl(1, 63), 63) == 1 && shr(-1, 60) == 15 && bit_not(0) == -1

fn bitwise_with_try(a:str, b:str, n:str)Option[int]
  = Some(shl(bit_xor(parse_int(a)?, parse_int(b)?), parse_int(n)?))

test masks(12, 10) == bit_xor(8, bit_or(-13, 4))
test high_bit_logical()
test bitwise_with_try("6", "3", "2") == Some(20)
test bitwise_with_try("6", "bad", "2") == None
)";
    cai::DiagBag diags;
    const cai::Program prog = analyze_source(src, diags);
    if (diags.has_errors()) {
        std::cerr << diags.format_human("v05b_bits.cai");
    }
    CHECK(!diags.has_errors());
    for (const auto& fn : prog.functions) CHECK(all_expr_types_concrete(*fn.body));
    for (const auto& t : prog.tests) CHECK(all_expr_types_concrete(*t.expr));

    cai::CppCodeGenerator gen;
    const std::string cpp = gen.generate(prog, cai::CodegenOptions{true});
    CHECK(cpp.find("cai_shl(") != std::string::npos);
    CHECK(cpp.find("cai_shr(") != std::string::npos);
    CHECK(cpp.find("#include <stdexcept>") != std::string::npos);

    // Inline bitwise without shl/shr must NOT require <stdexcept>
    {
        cai::DiagBag db;
        const auto pb = analyze_source("fn f(a:int, b:int)int = bit_xor(a, bit_not(b))\n", db);
        CHECK(!db.has_errors());
        const std::string cpp_b = gen.generate(pb);
        CHECK(cpp_b.find("#include <cstdint>") != std::string::npos);
        CHECK(cpp_b.find("#include <stdexcept>") == std::string::npos);
    }

    expect_diagnostic("fn f(a:bool, b:bool)int = bit_and(a, b)", "E_TYPE", "use '&&', '||', or '!'");
    expect_diagnostic("fn f(x:float)int = bit_not(x)", "E_TYPE", "argument 1 of 'bit_not' has wrong type");
    expect_diagnostic("fn f(x:int)int = shl(x)", "E_ARITY", "2");
}

void test_v05b_ood_and_unused_let() {
    // 1. Uniform [[maybe_unused]] on unreferenced / shadowed non-TCO let bindings & unused params
    {
        cai::DiagBag diags;
        const auto prog = analyze_source(R"(
fn f_unused(x:int)int = let unused = x + 1; 0
fn f_let_shadow(o:Option[int])int = let x = 1; let x = 2; x
fn f_match_shadow(o:Option[int])int = let x = 1; match o { Some(x) => x, None => 0 }
fn f_param_shadow(x:int)int = let x = 1; x
)", diags);
        CHECK(!diags.has_errors());
        cai::CppCodeGenerator gen;
        const std::string cpp = gen.generate(prog);
        CHECK(cpp.find("[[maybe_unused]] const std::int64_t unused") != std::string::npos);
        const std::size_t fls_pos = cpp.find("f_let_shadow(");
        const std::size_t fms_pos = cpp.find("f_match_shadow(");
        const std::size_t fps_pos = cpp.find("f_param_shadow(");
        CHECK(fls_pos != std::string::npos && fms_pos != std::string::npos && fps_pos != std::string::npos);
        if (fls_pos != std::string::npos && fms_pos != std::string::npos && fps_pos != std::string::npos) {
            const std::string fls_fn = cpp.substr(fls_pos, fms_pos - fls_pos);
            const std::string fms_fn = cpp.substr(fms_pos, fps_pos - fms_pos);
            const std::string fps_fn = cpp.substr(fps_pos);
            CHECK(fls_fn.find("(void)o;") != std::string::npos);
            CHECK(fls_fn.find("[[maybe_unused]] const std::int64_t x = 1LL;") != std::string::npos);
            CHECK(fms_fn.find("(void)o;") == std::string::npos);
            CHECK(fms_fn.find("[[maybe_unused]] const std::int64_t x = 1LL;") != std::string::npos);
            CHECK(fps_fn.find("(void)x;") != std::string::npos);
        }
    }

    // 2. Lexer, Parser & Sema OOD hints for maps, sequences, and bitwise operators
    expect_diagnostic("fn f(a:int, b:int)int = a ^ b", "E_LEX", "bit_xor(a, b)");
    expect_diagnostic("fn f(a:int)int = ~a", "E_LEX", "bit_not(a)");
    expect_diagnostic("fn f(a:int, b:int)int = a & b", "E_LEX", "bit_and(a, b)");
    expect_diagnostic("fn f(a:int)int = a << 2", "E_SYNTAX", "shl(a, n)");
    expect_diagnostic("fn f(a:int)int = a >> 2", "E_SYNTAX", "shr(a, n)");
    expect_diagnostic("fn f(){str:int} = {}", "E_SYNTAX", "{:}");
    expect_diagnostic("fn f(){str:int} = {\"a\": 1,}", "E_SYNTAX", "remove trailing ','");
    expect_diagnostic("fn f(m:Map<str, int>)int = 0", "E_SYNTAX", "{K:V}");
    expect_diagnostic("fn f(m:HashMap<str, int>)int = 0", "E_SYNTAX", "{K:V}");
    expect_diagnostic("fn f(m:dict[str, int])int = 0", "E_SYNTAX", "{K:V}");
    expect_diagnostic("fn f(m:{})int = 0", "E_SYNTAX", "{K:V}");
    expect_diagnostic("fn f(p:{x:int, y:int})int = 0", "E_SYNTAX", "anonymous struct");
    expect_diagnostic("fn f(xs:[int])[int] = xs | sort", "E_SYNTAX", "sort_by _");
    expect_diagnostic("fn f(xs:[int])[int] = xs | sorted", "E_SYNTAX", "sort_by _");
    expect_diagnostic("fn f(xs:[int])Option[int] = xs | first", "E_SYNTAX", "find");
    expect_diagnostic("fn f(m:{str:int})Option[int] = m.get(\"a\")", "E_SYNTAX", "get(m, key)");
    expect_diagnostic("fn f(m:{str:int})bool = m.contains_key(\"a\")", "E_SYNTAX", "has(m, key)");
    expect_diagnostic("fn f(m:{str:int}){str:int} = m.insert(\"a\", 1)", "E_SYNTAX", "put(m, key, val)");
    expect_diagnostic("fn f(m:{str:int}){str:int} = m.remove(\"a\")", "E_SYNTAX", "del(m, key)");
    expect_diagnostic("fn f(m:{str:int})[str] = m.keys()", "E_SYNTAX", "keys(m)");
    expect_diagnostic("fn f(xs:[int])Option[int] = xs.find(1)", "E_SYNTAX", "xs | find");
    expect_diagnostic("fn f(xs:[int])[int] = xs.sort()", "E_SYNTAX", "xs | sort_by");
    expect_diagnostic("fn f(xs:[int], ys:[int])[(int, int)] = xs.zip(ys)", "E_SYNTAX", "zip(xs, ys)");
    expect_diagnostic("fn f(m:{str:int})int = m[\"a\"]", "E_TYPE", "get(m, key)");
    expect_diagnostic("fn f(m:{str:int})[str] = m | map _", "E_PIPE", "keys(m) | ...");
    expect_diagnostic("fn f(m:{str:int})bool = contains(m, \"a\")", "E_TYPE", "has(m, key)");
    expect_diagnostic("fn f(s:str)bool = has(s, \"a\")", "E_TYPE", "contains(s, needle)");

    // Reserved pipeline keywords 'sort_by' and 'find' rejected as variable names
    expect_diagnostic("fn f()int = let sort_by = 1; sort_by", "E_SYNTAX", "reserved pipeline keyword");
    expect_diagnostic("fn f()int = let find = 1; find", "E_SYNTAX", "reserved pipeline keyword");
}

void test_v05c_cli_main_entrypoint() {
    // 1. Valid fn main(args:[str])int with req, ens, and TCO lowers to cai_id_main + C++20 argc/argv wrapper
    {
        const std::string_view src = R"(
fn sum_args(xs:[str], i:int, acc:int)int
  = if i >= len(xs) then acc
    else match parse_int(xs[i]) {
      Some(n) => sum_args(xs, i + 1, acc + n),
      None => sum_args(xs, i + 1, acc)
    }

fn main(args:[str])int
  req len(args) >= 0
  ens _ >= 0
  = if len(args) == 0 then 0 else sum_args(args, 0, 0)

test main(["10", "20"]) == 30
test main([]) == 0
)";
        cai::DiagBag diags;
        const auto prog = analyze_source(src, diags);
        if (diags.has_errors()) std::cerr << diags.format_human("v05c_main.cai");
        CHECK(!diags.has_errors());
        CHECK(prog.has_cli_main);

        cai::CppCodeGenerator gen;
        const std::string cpp_cli = gen.generate(prog, cai::CodegenOptions{false});
        CHECK(cpp_cli.find("#include <cstddef>") != std::string::npos);
        CHECK(cpp_cli.find("std::int64_t cai_id_main(const std::vector<std::string>& args)") != std::string::npos);
        CHECK(cpp_cli.find("int main(int argc, char* argv[])") != std::string::npos);
        CHECK(cpp_cli.find("for (int i = 1; i < argc; ++i)") != std::string::npos);
        CHECK(cpp_cli.find("return static_cast<int>(cai_id_main(cai_args));") != std::string::npos);

        const std::string cpp_tests = gen.generate(prog, cai::CodegenOptions{true});
        CHECK(cpp_tests.find("int main() {") != std::string::npos);
        CHECK(cpp_tests.find("int main(int argc, char* argv[])") == std::string::npos);
        CHECK(cpp_tests.find("cai_id_main(std::vector<std::string>{") != std::string::npos);
    }

    // 2. Direct TCO inside fn main(args:[str])int
    {
        cai::DiagBag diags;
        const auto prog = analyze_source(R"(
fn main(args:[str])int
  req len(args) >= 0
  ens _ == 0
  = if len(args) == 0 then 0 else main([])
)", diags);
        CHECK(!diags.has_errors());
        CHECK(prog.has_cli_main);
        cai::CppCodeGenerator gen;
        const std::string cpp = gen.generate(prog, cai::CodegenOptions{false});
        CHECK(cpp.find("while (true)") != std::string::npos);
        CHECK(cpp.find("int main(int argc, char* argv[])") != std::string::npos);
    }

    // 3. Non-entrypoint local 'let main = 1' must NEVER set has_cli_main
    {
        cai::DiagBag diags;
        const auto prog = analyze_source("fn helper()int = let main = 1; main + 1\n", diags);
        CHECK(!diags.has_errors());
        CHECK(!prog.has_cli_main);
        cai::CppCodeGenerator gen;
        const std::string cpp = gen.generate(prog, cai::CodegenOptions{false});
        CHECK(cpp.find("int main(") == std::string::npos);
    }

    // 4. Invalid fn main signatures & '?' directly inside fn main
    expect_diagnostic("fn main()int = 0", "E_TYPE", "fn main(args:[str])int");
    expect_diagnostic("fn main(argc:int, argv:[str])int = 0", "E_ARITY", "fn main(args:[str])int");
    expect_diagnostic("fn main(x:int)int = x", "E_TYPE", "[str]");
    expect_diagnostic("fn main(args:[str])Option[int] = Some(0)", "E_TYPE", "must return an 'int' exit code");
    expect_diagnostic("extern \"x.hpp\" fn main(args:[str])int", "E_NAME", "cannot be named 'main'");
    expect_diagnostic("fn main(args:[str])int = parse_int(args[0])?", "E_TYPE", "Option[...]");
}

void test_v05c_multifile_imports_and_diagnostics() {
    namespace fs = std::filesystem;
    const fs::path base = fs::temp_directory_path() / "cai_v05c_unit_test_tmp";
    std::error_code ec;
    fs::remove_all(base, ec);
    fs::create_directories(base, ec);

    struct CleanupGuard {
        fs::path dir;
        ~CleanupGuard() {
            std::error_code e;
            fs::remove_all(dir, e);
        }
    } cleanup{base};

    auto write_text = [](const fs::path& p, std::string_view content) {
        std::error_code e;
        fs::create_directories(p.parent_path(), e);
        std::ofstream out(p, std::ios::binary);
        out << content;
    };

    // 1. Diamond DAG + duplicate import + extern local-header normalization + cross-module extern wrapper + test hygiene
    {
        const fs::path proj = base / "diamond";
        write_text(proj / "pkg" / "common.cai", R"(
type Item = { k:str, v:int }
extern "shim.hpp" fn native_mul(a:int, b:int)int = "native_mul"
fn base_val(x:int)int = x + 1
test to_str(base_val(41)) == "42"
)");
        write_text(proj / "pkg" / "left.cai", R"(
import "common.cai"
import "common.cai"
fn left_fn(it:Item)int = native_mul(base_val(it.v), 2)
)");
        write_text(proj / "pkg" / "right.cai", R"(
import "common.cai"
extern "shim.hpp" fn native_mul(a:int, b:int)int = "native_mul"
extern "shim.hpp" fn checked_add(a:int, b:int)int = "native_add" req base_val(a) > 0
fn right_fn(it:Item)int = checked_add(it.v, 3)
)");
        write_text(proj / "app.cai", R"(
import "pkg/left.cai"
import "pkg/right.cai"
extern "pkg/shim.hpp" fn native_mul(a:int, b:int)int = "native_mul"
fn main(args:[str])int = left_fn(Item("a", len(args))) + right_fn(Item("b", 4))
test left_fn(Item("a", 4)) == 10
test main(["x"]) == 11
)");

        cai::DiagBag diags;
        std::vector<cai::LoadedModule> mods;
        cai::ModuleLoader loader(diags);
        CHECK(loader.load((proj / "app.cai").string(), mods));
        CHECK(!diags.has_errors());
        CHECK(mods.size() == 4);

        cai::Program merged;
        cai::SemanticAnalyzer sema(diags);
        CHECK(sema.analyze_modules(mods, merged));
        if (diags.has_errors()) std::cerr << diags.format_human("app.cai");
        CHECK(!diags.has_errors());
        CHECK(merged.has_cli_main);
        CHECK(merged.types.size() == 1);
        CHECK(merged.externs.size() == 2); // native_mul deduplicated across 3 modules + checked_add
        CHECK(merged.tests.size() == 2);   // root tests only (imported test excluded from emission)

        cai::CppCodeGenerator gen;
        const std::string cpp = gen.generate(merged, cai::CodegenOptions{true});
        // Header normalized & deduplicated cleanly
        const std::size_t first_inc = cpp.find("#include \"pkg/shim.hpp\"");
        CHECK(first_inc != std::string::npos);
        CHECK(first_inc == cpp.rfind("#include \"pkg/shim.hpp\""));
        // Safeguard #3: CAI forward decl before extern contract wrapper, wrapper before CAI fn defs
        const std::size_t fwd_pos = cpp.find("std::int64_t base_val(std::int64_t);");
        const std::size_t wrap_pos = cpp.find("inline std::int64_t cai_ext_checked_add(std::int64_t a");
        const std::size_t def_pos = cpp.find("std::int64_t right_fn(const Item& it) {");
        CHECK(fwd_pos != std::string::npos && wrap_pos != std::string::npos && def_pos != std::string::npos);
        CHECK(fwd_pos < wrap_pos && wrap_pos < def_pos);
        // Safeguard #4: imported test used to_str(42), must NOT pull <charconv> or cai_int_to_str into root!
        CHECK(cpp.find("<charconv>") == std::string::npos);
        CHECK(cpp.find("cai_int_to_str") == std::string::npos);
    }

    // 2. Visibility isolation: imported test & function cannot access unimported sibling module
    {
        const fs::path proj = base / "vis";
        write_text(proj / "a.cai", "fn only_a()int = 1\n");
        write_text(proj / "b.cai", "test only_a() == 1\n");
        write_text(proj / "root.cai", "import \"a.cai\"\nimport \"b.cai\"\nfn f()int = only_a()\n");
        cai::DiagBag diags;
        std::vector<cai::LoadedModule> mods;
        cai::ModuleLoader loader(diags);
        CHECK(loader.load((proj / "root.cai").string(), mods));
        cai::Program merged;
        cai::SemanticAnalyzer sema(diags);
        CHECK(!sema.analyze_modules(mods, merged));
        CHECK(diags.has_errors());
        CHECK(diags.errors()[0].code == "E_NAME");
        CHECK(diags.errors()[0].file == "b.cai");
        CHECK(diags.errors()[0].hint.find("import \"a.cai\"") != std::string::npos);
        const std::string json = diags.format_ai_json(0.1);
        CHECK(json.find("\"file\":\"b.cai\"") != std::string::npos);
    }

    // 3. Import cycles (direct self-import & 2-node cycle) -> E_IMPORT with chain
    {
        const fs::path proj = base / "cycles";
        write_text(proj / "self.cai", "import \"self.cai\"\nfn f()int = 0\n");
        cai::DiagBag d_self;
        std::vector<cai::LoadedModule> m_self;
        cai::ModuleLoader l_self(d_self);
        CHECK(!l_self.load((proj / "self.cai").string(), m_self));
        CHECK(d_self.has_errors() && d_self.errors()[0].code == "E_IMPORT");
        CHECK(d_self.errors()[0].hint.find("self.cai -> self.cai") != std::string::npos);

        write_text(proj / "ca.cai", "import \"cb.cai\"\nfn a()int = 1\n");
        write_text(proj / "cb.cai", "import \"ca.cai\"\nfn b()int = 2\n");
        cai::DiagBag d_ab;
        std::vector<cai::LoadedModule> m_ab;
        cai::ModuleLoader l_ab(d_ab);
        CHECK(!l_ab.load((proj / "ca.cai").string(), m_ab));
        CHECK(d_ab.has_errors() && d_ab.errors()[0].code == "E_IMPORT");
        CHECK(d_ab.errors()[0].hint.find("ca.cai -> cb.cai -> ca.cai") != std::string::npos);
    }

    // 4. Path allowlist & missing file rejections (no uncaught std::filesystem exceptions!)
    {
        const fs::path proj = base / "paths";
        write_text(proj / "bad_dotdot.cai", "import \"../outside.cai\"\n");
        write_text(proj / "bad_abs.cai", "import \"/abs.cai\"\n");
        write_text(proj / "bad_bslash.cai", "import \"sub\\\\mod.cai\"\n");
        write_text(proj / "bad_ext.cai", "import \"util\"\n");
        write_text(proj / "bad_hpp.cai", "import \"util.hpp\"\n");
        write_text(proj / "missing.cai", "import \"nope.cai\"\n");

        auto check_load_err = [&](const char* fname, const char* want_code, const char* hint_sub) {
            cai::DiagBag d;
            std::vector<cai::LoadedModule> m;
            cai::ModuleLoader l(d);
            CHECK(!l.load((proj / fname).string(), m));
            CHECK(d.has_errors());
            if (d.has_errors()) {
                CHECK(d.errors()[0].code == want_code);
                CHECK(d.errors()[0].hint.find(hint_sub) != std::string::npos);
            }
        };
        check_load_err("bad_dotdot.cai", "E_IMPORT", "..");
        check_load_err("bad_abs.cai", "E_IMPORT", "relative path");
        check_load_err("bad_bslash.cai", "E_IMPORT", "forward slashes");
        check_load_err("bad_ext.cai", "E_IMPORT", ".cai");
        check_load_err("bad_hpp.cai", "E_IMPORT", "extern");
        check_load_err("missing.cai", "E_IO", "not found");
    }

    // 5. Imported fn main rejection & duplicate cross-module fn collision & invalid extern in subdir preserved
    {
        const fs::path proj = base / "collisions";
        write_text(proj / "lib_main.cai", "fn main(args:[str])int = len(args)\n");
        write_text(proj / "root_main.cai", "import \"lib_main.cai\"\nfn f()int = 0\n");
        cai::DiagBag d_im;
        std::vector<cai::LoadedModule> m_im;
        cai::ModuleLoader l_im(d_im);
        CHECK(l_im.load((proj / "root_main.cai").string(), m_im));
        cai::Program p_im;
        cai::SemanticAnalyzer s_im(d_im);
        CHECK(!s_im.analyze_modules(m_im, p_im));
        CHECK(d_im.has_errors() && d_im.errors()[0].code == "E_NAME");
        CHECK(d_im.errors()[0].file == "lib_main.cai");
        CHECK(d_im.errors()[0].hint.find("cannot define CLI entrypoint") != std::string::npos);

        write_text(proj / "sub" / "bad_ext.cai", "extern \"../evil.hpp\" fn e()int\n");
        write_text(proj / "root_ext.cai", "import \"sub/bad_ext.cai\"\nfn f()int = e()\n");
        cai::DiagBag d_be;
        std::vector<cai::LoadedModule> m_be;
        cai::ModuleLoader l_be(d_be);
        CHECK(l_be.load((proj / "root_ext.cai").string(), m_be));
        cai::Program p_be;
        cai::SemanticAnalyzer s_be(d_be);
        CHECK(!s_be.analyze_modules(m_be, p_be));
        CHECK(d_be.has_errors() && d_be.errors()[0].code == "E_SYNTAX");
        CHECK(d_be.errors()[0].got == "../evil.hpp");
        CHECK(d_be.errors()[0].file == "sub/bad_ext.cai");
    }

    // 6. Multi-file --ai-json escaping of Diagnostic::file (RFC-3629) & parser OOD hints for import
    {
        cai::DiagBag bag;
        bag.report_in_file("sub/\"quoted\"\\x.cai", "E_IMPORT", 2, 3, "g", "w", "h");
        const std::string j = bag.format_ai_json(0.05);
        CHECK(j.find("\"file\":\"sub/\\\"quoted\\\"\\\\x.cai\"") != std::string::npos);
        const std::string h = bag.format_human("root.cai");
        CHECK(h.find("sub/\"quoted\"\\x.cai:2:3:") != std::string::npos);
    }

    expect_diagnostic("import util", "E_SYNTAX", "import \"util.cai\"");
    expect_diagnostic("import { a } from \"u.cai\"", "E_SYNTAX", "flat namespace");
    expect_diagnostic("import \"u.cai\" as u", "E_SYNTAX", "omit 'as ...'");
    expect_diagnostic("import \"u.cai\";", "E_SYNTAX", "remove trailing ';'");
    expect_diagnostic("from \"u.cai\" import a", "E_SYNTAX", "import \"path/to/mod.cai\"");
    expect_diagnostic("use std::io", "E_SYNTAX", "import \"path/to/mod.cai\"");
    expect_diagnostic("#include <vector>", "E_LEX", "CAI has no '#include'");
}

// ============================================================================
// Phase v0.6a Tests: Subprocess Quoting, Toolchain, CLI Driver & Grammar CFG
// ============================================================================

void write_utf8_file(const std::filesystem::path& p, std::string_view content) {
    std::error_code ec;
    if (p.has_parent_path()) {
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    std::ofstream out(p, std::ios::binary);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string read_utf8_file(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::filesystem::path locate_repo_root() {
    std::error_code ec;
    std::filesystem::path cur = std::filesystem::current_path(ec);
    for (int depth = 0; depth < 5 && !cur.empty(); ++depth) {
        if (std::filesystem::is_directory(cur / "benchmarks" / "corpus", ec) &&
            std::filesystem::is_regular_file(cur / "examples" / "first.cai", ec)) {
            return cur;
        }
        const std::filesystem::path parent = cur.parent_path();
        if (parent == cur) {
            break;
        }
        cur = parent;
    }
    return {};
}

std::filesystem::path locate_cai_cli_binary() {
    std::error_code ec;
#ifdef _WIN32
    wchar_t self_buf[4096];
    const DWORD len = ::GetModuleFileNameW(nullptr, self_buf, 4096);
    if (len > 0 && len < 4096) {
        const std::filesystem::path sibling =
            std::filesystem::path(std::wstring_view(self_buf, len)).parent_path() / "cai.exe";
        if (std::filesystem::is_regular_file(sibling, ec)) {
            return sibling;
        }
    }
#endif
    const std::filesystem::path root = locate_repo_root();
    if (!root.empty()) {
        const std::filesystem::path candidates[] = {
            root / "build" / "Debug" / "cai.exe",
            root / "build" / "Release" / "cai.exe",
            root / "build" / "cai.exe",
            root / "build" / "cai",
        };
        for (const auto& c : candidates) {
            if (std::filesystem::is_regular_file(c, ec)) {
                return c;
            }
        }
    }
    return {};
}

void test_v06a_process_and_tempdir() {
    // 1. Codepage-safe UTF-8 <-> std::filesystem::path round-trip (Safeguard #1c)
    {
        const std::string tricky_u8 = "dir_\xC3\xBCmlaut_\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E/mod.cai";
        const std::filesystem::path p = cai::utf8_to_path(tricky_u8);
        const std::string back = cai::path_to_utf8(p);
        CHECK(back.find("dir_\xC3\xBCmlaut_\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E") != std::string::npos);
        CHECK(back.find("mod.cai") != std::string::npos);
    }

    // 2. Win32 CommandLineToArgvW-inverse quoting edge cases
    {
        CHECK(cai::quote_win32_arg_wide(L"") == L"\"\"");
        CHECK(cai::quote_win32_arg_wide(L"plain_arg-1.2") == L"plain_arg-1.2");
        CHECK(cai::quote_win32_arg_wide(L"hello world") == L"\"hello world\"");
        CHECK(cai::quote_win32_arg_wide(L"a\"b") == L"\"a\\\"b\"");
        CHECK(cai::quote_win32_arg_wide(L"a\\\"b") == L"\"a\\\\\\\"b\"");
        CHECK(cai::quote_win32_arg_wide(L"trailing\\") == L"trailin" ? false :
              cai::quote_win32_arg_wide(L"trailing\\") == L"trailing\\");
        CHECK(cai::quote_win32_arg_wide(L"space trailing\\") == L"\"space trailing\\\\\"");

#ifdef _WIN32
        const std::vector<std::wstring> cases = {
            L"",
            L"simple",
            L"hello world",
            L"a\"b",
            L"a\\\"b",
            L"\\\\\"quoted\\\\\"",
            L"C:\\dir with spaces\\",
            L"C:\\trailing\\\\",
            L"& | ; > < %PATH% $(whoami) `id`",
            L"--ai-json",
            L"\t\ntab_and_newline",
        };
        std::wstring cmdline = L"\"C:\\app.exe\"";
        for (const auto& c : cases) {
            cmdline.push_back(L' ');
            cmdline += cai::quote_win32_arg_wide(c);
        }
        int parsed_argc = 0;
        LPWSTR* parsed_argv = ::CommandLineToArgvW(cmdline.c_str(), &parsed_argc);
        CHECK(parsed_argv != nullptr);
        if (parsed_argv != nullptr) {
            CHECK(parsed_argc == static_cast<int>(cases.size() + 1));
            for (std::size_t i = 0; i < cases.size() && static_cast<int>(i + 1) < parsed_argc; ++i) {
                CHECK(std::wstring_view(parsed_argv[i + 1]) == cases[i]);
            }
            ::LocalFree(parsed_argv);
        }
#endif
    }

    // 3. vcvars64 `set` parser skips hidden `=C:=...` drive lines (Safeguard #1a)
    {
        const auto env = cai::parse_env_lines(
            "=::=::\\\r\n"
            "=C:=C:\\Dev\\projects\\cai\r\n"
            "=ExitCode=00000000\n"
            "PATH=C:\\bin;D:\\bin\r\n"
            "CL=/W4 /permissive- /DFOO=1\n"
            "\r\n");
        CHECK(env.size() == 2);
        if (env.size() == 2) {
            CHECK(env[0].first == "PATH" && env[0].second == "C:\\bin;D:\\bin");
            CHECK(env[1].first == "CL" && env[1].second == "/W4 /permissive- /DFOO=1");
        }
    }

    // 4. ScopedTempDir deterministic RAII cleanup
    std::filesystem::path created_dir;
    {
        cai::ScopedTempDir tmp;
        CHECK(tmp.ok());
        created_dir = tmp.path();
        std::error_code ec;
        CHECK(std::filesystem::is_directory(created_dir, ec));
        write_utf8_file(created_dir / "nested" / "probe.txt", "hello");
        CHECK(std::filesystem::is_regular_file(created_dir / "nested" / "probe.txt", ec));
    }
    {
        std::error_code ec;
        CHECK(!std::filesystem::exists(created_dir, ec));
    }
}

void test_v06a_toolchain_and_scrubbing() {
    CHECK(cai::classify_compiler_kind(cai::utf8_to_path("C:/VC/bin/cl.exe")) == cai::CompilerKind::Msvc);
    CHECK(cai::classify_compiler_kind(cai::utf8_to_path("/usr/bin/clang-cl")) == cai::CompilerKind::ClangCl);
    CHECK(cai::classify_compiler_kind(cai::utf8_to_path("clang-cl-18.exe")) == cai::CompilerKind::ClangCl);
    CHECK(cai::classify_compiler_kind(cai::utf8_to_path("/usr/bin/clang++")) == cai::CompilerKind::GccLike);
    CHECK(cai::classify_compiler_kind(cai::utf8_to_path("g++.exe")) == cai::CompilerKind::GccLike);

    // Invalid explicit --cxx must fail deterministically without silent fallback
    {
        std::string err;
        auto bad = cai::discover_cpp_toolchain("/nonexistent_dir_xyz/no_such_cai_compiler", err);
        CHECK(!bad.has_value());
        CHECK(err.find("--cxx") != std::string::npos);
    }

    // Auto-discovery on active dev/CI machine
    {
        std::string err;
        auto host_tc = cai::discover_cpp_toolchain("", err);
        CHECK(host_tc.has_value());
    }

    // OEM/malformed UTF-8 scrubbing & path stripping (Safeguard #2c)
    {
        const std::filesystem::path tmp_dir = cai::utf8_to_path("C:/Temp/cai_999_123");
        const std::filesystem::path cpp_file = tmp_dir / "module.cpp";
        const std::filesystem::path inc_root = cai::utf8_to_path("C:/SecretWorkspace/proj");

        std::string noisy = "module.cpp\r\n"
                            "C:\\Temp\\cai_999_123\\module.cpp(14,9): error C2039: 'nope' in "
                            "C:/SecretWorkspace/proj/pkg/shim.hpp: f\x81\xFC\xFFr ";
        noisy.append(800, 'x');

        const std::string scrubbed =
            cai::scrub_cpp_compiler_output(noisy, cpp_file, tmp_dir, inc_root, 600);
        CHECK(scrubbed.size() <= 603);
        CHECK(scrubbed.ends_with("..."));
        CHECK(scrubbed.find("cai_999_123") == std::string::npos);
        CHECK(scrubbed.find("SecretWorkspace") == std::string::npos);
        CHECK(scrubbed.find("<generated.cpp>(14,9)") != std::string::npos);
        CHECK(scrubbed.find("pkg/shim.hpp") != std::string::npos);

        // Resulting JSON string must have zero raw \u00xx fallback escapes from broken UTF-8
        const std::string escaped = cai::DiagBag::json_escape(scrubbed);
        CHECK(!escaped.empty());
    }
}

void test_v06a_cli_driver_e2e() {
    cai::ScopedTempDir sandbox;
    CHECK(sandbox.ok());
    if (!sandbox.ok()) {
        return;
    }
    const std::filesystem::path base = sandbox.path();
    const std::filesystem::path cai_cli = locate_cai_cli_binary();
    CHECK(!cai_cli.empty());

    // 1. Multi-file diamond project with subdirectory extern "shim.hpp" -> `cai test` & `cai build` & `cai run`
    {
        const std::filesystem::path proj =
            base / cai::utf8_to_path("proj_\xC3\xBCmlaut_\xE6\x97\xA5\xE6\x9C\xAC"); // Unicode path (Safeguard #1c)
        write_utf8_file(proj / "pkg" / "shim.hpp",
                        "#pragma once\n"
                        "#include <cstdint>\n"
                        "inline std::int64_t shim_triple(std::int64_t x) { return x * 3; }\n");
        write_utf8_file(proj / "pkg" / "util.cai",
                        "extern \"shim.hpp\" fn shim_triple(x:int)int\n"
                        "fn add_ten(x:int)int = shim_triple(x) + 10\n"
                        "test add_ten(2) == 16\n");
        write_utf8_file(proj / "app.cai",
                        "import \"pkg/util.cai\"\n"
                        "fn main(args:[str])int =\n"
                        "  if len(args) == 7 &&\n"
                        "     args[0] == \"hello world\" &&\n"
                        "     args[1] == \"a\\\"b\" &&\n"
                        "     args[2] == \"--ai-json\" &&\n"
                        "     args[3] == \"--release\" &&\n"
                        "     args[4] == \"\" &&\n"
                        "     args[5] == \"trail\\\\\" &&\n"
                        "     args[6] == \"& echo INJECTED\"\n"
                        "  then add_ten(10) + 2\n"
                        "  else 99\n"
                        "test add_ten(4) == 22\n"
                        "test main([\"only_one\"]) == 99\n");

        const std::string app_u8 = cai::path_to_utf8(proj / "app.cai");

        // Subprocess CLI flexible flag ordering:
        //  - `cai test --ai-json --debug <app.cai>` (cold child auto-discovery + Unicode multi-file extern)
        //  - `cai run --debug <app.cai> -- ...` (verbatim 7-arg injection & quoting round-trip)
        //  - `cai build --ai-json --release -o bin/my_cli <app.cai>` (relative -o from caller_cwd, 0 clutter)
        if (!cai_cli.empty()) {
            std::string tc_err;
            const auto cached_tc = cai::discover_cpp_toolchain("", tc_err);

            // Leave test_spec.env empty so cold child-process auto-discovery is verified end-to-end.
            cai::ProcessSpec test_spec;
            test_spec.executable = cai_cli;
            test_spec.args = {"test", "--ai-json", "--debug", app_u8};
            const cai::ProcessResult test_res = cai::run_process(test_spec);
            if (test_res.exit_code != 0) {
                std::cerr << "cai test unexpected failure: " << test_res.stdout_text << test_res.stderr_text << "\n";
            }
            CHECK(test_res.launched && test_res.exit_code == 0);
            CHECK(test_res.stdout_text.find("\"ok\":true") != std::string::npos);
            CHECK(test_res.stdout_text.find("\"tests\":2,\"passed\":2,\"failed\":0") != std::string::npos);

            cai::ProcessSpec run_spec;
            run_spec.executable = cai_cli;
            if (cached_tc) run_spec.env = cached_tc->env;
            run_spec.args = {
                "run", "--debug", app_u8, "--",
                "hello world", "a\"b", "--ai-json", "--release", "", "trail\\", "& echo INJECTED",
            };
            const cai::ProcessResult run_res = cai::run_process(run_spec);
            CHECK(run_res.launched);
            CHECK(run_res.exit_code == 42); // add_ten(10) + 2 = 30 + 10 + 2 = 42!

            // Relative `-o` path in `cai build --release` from caller's working directory (Safeguard #2a)
            const std::filesystem::path caller_cwd = base / "caller_cwd";
            std::error_code ec;
            std::filesystem::create_directories(caller_cwd, ec);

            cai::ProcessSpec build_spec;
            build_spec.executable = cai_cli;
            build_spec.cwd = caller_cwd;
            if (cached_tc) build_spec.env = cached_tc->env;
            build_spec.args = {"build", "--ai-json", "--release", "-o", "bin/my_cli", app_u8};
            const cai::ProcessResult build_res = cai::run_process(build_spec);
            if (build_res.exit_code != 0) {
                std::cerr << "cai build failed: " << build_res.stdout_text << build_res.stderr_text << "\n";
            }
            CHECK(build_res.launched && build_res.exit_code == 0);
            CHECK(build_res.stdout_text.find("\"ok\":true") != std::string::npos);
            CHECK(build_res.stdout_text.find("\"out\":") != std::string::npos);

#ifdef _WIN32
            const std::filesystem::path built_bin = caller_cwd / "bin" / "my_cli.exe";
#else
            const std::filesystem::path built_bin = caller_cwd / "bin" / "my_cli";
#endif
            CHECK(std::filesystem::is_regular_file(built_bin, ec));
            // Verify zero .obj / .ilk / .pdb clutter next to built binary
            CHECK(!std::filesystem::exists(caller_cwd / "bin" / "module.obj", ec));
            CHECK(!std::filesystem::exists(caller_cwd / "bin" / "my_cli.ilk", ec));
            CHECK(!std::filesystem::exists(caller_cwd / "bin" / "my_cli.pdb", ec));

            cai::ProcessSpec exec_built;
            exec_built.executable = built_bin;
            exec_built.args = {"hello world", "a\"b", "--ai-json", "--release", "", "trail\\", "& echo INJECTED"};
            const cai::ProcessResult exec_res = cai::run_process(exec_built);
            CHECK(exec_res.launched && exec_res.exit_code == 42);
        }
    }

    // 2. Zero-test module skips C++ compiler & returns 0 tests
    {
        const std::filesystem::path f = base / "no_tests.cai";
        write_utf8_file(f, "fn id(x:int)int = x\n");
        cai::DriverOptions opts;
        opts.input_path = cai::path_to_utf8(f);
        opts.cxx_override = "/nonexistent_compiler_need_not_run"; // Proves compiler is NOT invoked!
        opts.ai_json = true;
        std::ostringstream out_ss;
        std::ostringstream err_ss;
        CHECK(cai::run_test_command(opts, out_ss, err_ss) == 0);
        CHECK(out_ss.str().find("\"ok\":true") != std::string::npos);
        CHECK(out_ss.str().find("\"tests\":0,\"passed\":0,\"failed\":0") != std::string::npos);
    }

    // 3. >5 failing/throwing tests enforce 5-error cap + `"omitted"`
    {
        const std::filesystem::path f = base / "many_fails.cai";
        write_utf8_file(f,
                        "fn pos(x:int)int req x > 0 = x\n"
                        "test pos(5) == 5\n"
                        "test pos(1) == 9\n"
                        "test pos(0) == 0\n"
                        "test pos(2) == 9\n"
                        "test pos(3) == 9\n"
                        "test pos(4) == 9\n"
                        "test pos(6) == 9\n"
                        "test pos(7) == 9\n");
        cai::DriverOptions opts;
        opts.input_path = cai::path_to_utf8(f);
        opts.ai_json = true;
        std::ostringstream out_ss;
        std::ostringstream err_ss;
        CHECK(cai::run_test_command(opts, out_ss, err_ss) == EXIT_FAILURE);
        const std::string json = out_ss.str();
        CHECK(json.find("\"ok\":false") != std::string::npos);
        CHECK(json.find("\"tests\":8,\"passed\":1,\"failed\":7") != std::string::npos);
        CHECK(json.find("\"code\":\"E_TEST\"") != std::string::npos);
        CHECK(json.find("threw:") != std::string::npos);
        CHECK(json.find("\"omitted\":2") != std::string::npos);
    }

    // 4. Abnormal exit without `[FAIL]` lines (Safeguard #3)
    {
        const std::filesystem::path proj = base / "crash_proj";
        write_utf8_file(proj / "abort_shim.hpp",
                        "#pragma once\n"
                        "#include <cstdint>\n"
                        "#include <cstdlib>\n"
                        "#include <iostream>\n"
                        "inline std::int64_t sudden_stop(std::int64_t c) {\n"
                        "    std::cerr << \"fatal_shim_halt\\n\";\n"
                        "    std::exit(static_cast<int>(c));\n"
                        "}\n");
        write_utf8_file(proj / "crash.cai",
                        "extern \"abort_shim.hpp\" fn sudden_stop(c:int)int\n"
                        "test sudden_stop(3) == 0\n");
        cai::DriverOptions opts;
        opts.input_path = cai::path_to_utf8(proj / "crash.cai");
        opts.ai_json = true;
        std::ostringstream out_ss;
        std::ostringstream err_ss;
        CHECK(cai::run_test_command(opts, out_ss, err_ss) == EXIT_FAILURE);
        const std::string json = out_ss.str();
        CHECK(json.find("\"ok\":false") != std::string::npos);
        CHECK(json.find("\"failed\":1") != std::string::npos);
        CHECK(json.find("\"code\":\"E_TEST\"") != std::string::npos);
        CHECK(json.find("code 3") != std::string::npos);
        CHECK(json.find("fatal_shim_halt") != std::string::npos);
    }

    // 5. Bad `extern` C++ symbol -> E_CPP with temp-dir path scrubbed
    {
        const std::filesystem::path f = base / "bad_extern.cai";
        write_utf8_file(f,
                        "extern \"<cmath>\" fn ghost(x:float)float = \"std::no_such_symbol_cai_v06\"\n"
                        "test ghost(1.0) == 1.0\n");
        cai::DriverOptions opts;
        opts.input_path = cai::path_to_utf8(f);
        opts.ai_json = true;
        std::ostringstream out_ss;
        std::ostringstream err_ss;
        CHECK(cai::run_test_command(opts, out_ss, err_ss) == EXIT_FAILURE);
        const std::string json = out_ss.str();
        CHECK(json.find("\"code\":\"E_CPP\"") != std::string::npos);
        CHECK(json.find("cai_test_runner") == std::string::npos);
    }

    // 6. Missing `fn main` -> E_MAIN on `build` and `run`, plus `-o <directory>` -> E_IO
    {
        const std::filesystem::path lib_f = base / "lib_only.cai";
        write_utf8_file(lib_f, "fn sq(x:int)int = x * x\n");
        {
            cai::DriverOptions b_opts;
            b_opts.input_path = cai::path_to_utf8(lib_f);
            b_opts.ai_json = true;
            std::ostringstream out_ss, err_ss;
            CHECK(cai::run_build_command(b_opts, out_ss, err_ss) == EXIT_FAILURE);
            CHECK(out_ss.str().find("\"code\":\"E_MAIN\"") != std::string::npos);
        }
        {
            cai::DriverOptions r_opts;
            r_opts.input_path = cai::path_to_utf8(lib_f);
            std::ostringstream out_ss, err_ss;
            CHECK(cai::run_run_command(r_opts, out_ss, err_ss) == EXIT_FAILURE);
            CHECK(err_ss.str().find("E_MAIN") != std::string::npos);
        }

        const std::filesystem::path cli_f = base / "tiny_main.cai";
        write_utf8_file(cli_f, "fn main(args:[str])int = len(args)\n");
        {
            cai::DriverOptions dir_opts;
            dir_opts.input_path = cai::path_to_utf8(cli_f);
            dir_opts.output_path = cai::path_to_utf8(base); // Existing directory!
            dir_opts.ai_json = true;
            std::ostringstream out_ss, err_ss;
            CHECK(cai::run_build_command(dir_opts, out_ss, err_ss) == EXIT_FAILURE);
            CHECK(out_ss.str().find("\"code\":\"E_IO\"") != std::string::npos);
        }
    }

    // 7. Safeguard #6: `cai check --ai-json` and `--cxx` invalid CLI error
    if (!cai_cli.empty()) {
        const std::filesystem::path ok_f = base / "check_ok.cai";
        write_utf8_file(ok_f, "fn f(x:int)int = x + 1\n");
        cai::ProcessSpec chk;
        chk.executable = cai_cli;
        chk.args = {"check", "--ai-json", cai::path_to_utf8(ok_f)};
        const cai::ProcessResult chk_res = cai::run_process(chk);
        CHECK(chk_res.launched && chk_res.exit_code == 0);
        CHECK(chk_res.stdout_text.starts_with("{\"ok\":true,\"ms\":"));

        cai::DriverOptions bad_cxx;
        bad_cxx.input_path = cai::path_to_utf8(ok_f);
        bad_cxx.cxx_override = "/no_such_compiler/xyz";
        bad_cxx.ai_json = true;
        write_utf8_file(ok_f, "fn f(x:int)int = x + 1\ntest f(1) == 2\n");
        std::ostringstream out_ss, err_ss;
        CHECK(cai::run_test_command(bad_cxx, out_ss, err_ss) == EXIT_FAILURE);
        CHECK(out_ss.str().find("\"code\":\"E_TOOLCHAIN\"") != std::string::npos);
    }
}

// ============================================================================
// Dependency-Free Earley CFG Recognizer for GBNF and Lark Verification
// ============================================================================

struct Mask256 {
    std::array<std::uint64_t, 4> w{0, 0, 0, 0};

    void set(int bit) noexcept {
        if (bit >= 0 && bit < 256) {
            w[static_cast<std::size_t>(bit) >> 6] |= (1ULL << (bit & 63));
        }
    }
    void clear(int bit) noexcept {
        if (bit >= 0 && bit < 256) {
            w[static_cast<std::size_t>(bit) >> 6] &= ~(1ULL << (bit & 63));
        }
    }
    [[nodiscard]] bool test(int bit) const noexcept {
        if (bit < 0 || bit >= 256) {
            return false;
        }
        return (w[static_cast<std::size_t>(bit) >> 6] & (1ULL << (bit & 63))) != 0;
    }
    bool or_with(const Mask256& o) noexcept {
        bool changed = false;
        for (std::size_t i = 0; i < 4; ++i) {
            const std::uint64_t next = w[i] | o.w[i];
            if (next != w[i]) {
                w[i] = next;
                changed = true;
            }
        }
        return changed;
    }
};

struct CfgSym {
    bool is_term = false;
    int id = 0;
};

struct CfgProd {
    int lhs = 0;
    std::vector<CfgSym> rhs;
    int first_state = 0;
};

class EarleyCfg {
public:
    int start_nt = -1;
    std::unordered_map<std::string, int> nt_by_name;
    std::vector<std::string> nt_names;
    std::vector<bool> nt_is_user;
    std::vector<bool> nt_defined;
    std::vector<Mask256> terms;
    std::vector<CfgProd> prods;
    std::vector<std::vector<int>> prods_for_nt;
    std::vector<bool> nullable;
    std::vector<Mask256> first_mask;
    std::vector<int> state_prod;
    std::vector<int> state_dot;

    int get_or_add_nt(const std::string& name, bool is_user) {
        auto it = nt_by_name.find(name);
        if (it != nt_by_name.end()) {
            if (is_user) {
                nt_is_user[static_cast<std::size_t>(it->second)] = true;
            }
            return it->second;
        }
        const int id = static_cast<int>(nt_names.size());
        nt_by_name.emplace(name, id);
        nt_names.push_back(name);
        nt_is_user.push_back(is_user);
        nt_defined.push_back(false);
        return id;
    }

    int add_synth_nt() {
        const int id = static_cast<int>(nt_names.size());
        nt_names.push_back("$s" + std::to_string(id));
        nt_is_user.push_back(false);
        nt_defined.push_back(true);
        return id;
    }

    int add_term(const Mask256& m) {
        const int id = static_cast<int>(terms.size());
        terms.push_back(m);
        return id;
    }

    void add_prod(int lhs, std::vector<CfgSym> rhs) {
        prods.push_back(CfgProd{lhs, std::move(rhs), 0});
    }

    bool finalize_and_validate() {
        if (start_nt < 0 || static_cast<std::size_t>(start_nt) >= nt_names.size()) {
            return false;
        }
        for (std::size_t i = 0; i < nt_names.size(); ++i) {
            if (!nt_defined[i]) {
                std::cerr << "CFG error: undefined nonterminal '" << nt_names[i] << "'\n";
                return false;
            }
        }

        prods_for_nt.assign(nt_names.size(), {});
        state_prod.clear();
        state_dot.clear();
        for (std::size_t pi = 0; pi < prods.size(); ++pi) {
            prods[pi].first_state = static_cast<int>(state_prod.size());
            prods_for_nt[static_cast<std::size_t>(prods[pi].lhs)].push_back(static_cast<int>(pi));
            for (std::size_t d = 0; d <= prods[pi].rhs.size(); ++d) {
                state_prod.push_back(static_cast<int>(pi));
                state_dot.push_back(static_cast<int>(d));
            }
        }

        // Reachability check over all user-defined rules from start_nt
        std::vector<bool> reachable(nt_names.size(), false);
        std::vector<int> q{start_nt};
        reachable[static_cast<std::size_t>(start_nt)] = true;
        for (std::size_t qi = 0; qi < q.size(); ++qi) {
            const int u = q[qi];
            for (int pi : prods_for_nt[static_cast<std::size_t>(u)]) {
                for (const auto& sym : prods[static_cast<std::size_t>(pi)].rhs) {
                    if (!sym.is_term && !reachable[static_cast<std::size_t>(sym.id)]) {
                        reachable[static_cast<std::size_t>(sym.id)] = true;
                        q.push_back(sym.id);
                    }
                }
            }
        }
        for (std::size_t i = 0; i < nt_names.size(); ++i) {
            if (nt_is_user[i] && !reachable[i]) {
                std::cerr << "CFG error: unreachable user nonterminal '" << nt_names[i] << "'\n";
                return false;
            }
        }

        // Precompute nullable[] and first_mask[]
        nullable.assign(nt_names.size(), false);
        bool changed = true;
        while (changed) {
            changed = false;
            for (const auto& p : prods) {
                if (nullable[static_cast<std::size_t>(p.lhs)]) {
                    continue;
                }
                bool all_null = true;
                for (const auto& s : p.rhs) {
                    if (s.is_term || !nullable[static_cast<std::size_t>(s.id)]) {
                        all_null = false;
                        break;
                    }
                }
                if (all_null) {
                    nullable[static_cast<std::size_t>(p.lhs)] = true;
                    changed = true;
                }
            }
        }

        first_mask.assign(nt_names.size(), Mask256{});
        changed = true;
        while (changed) {
            changed = false;
            for (const auto& p : prods) {
                Mask256& dst = first_mask[static_cast<std::size_t>(p.lhs)];
                for (const auto& s : p.rhs) {
                    if (s.is_term) {
                        if (dst.or_with(terms[static_cast<std::size_t>(s.id)])) {
                            changed = true;
                        }
                        break;
                    }
                    if (dst.or_with(first_mask[static_cast<std::size_t>(s.id)])) {
                        changed = true;
                    }
                    if (!nullable[static_cast<std::size_t>(s.id)]) {
                        break;
                    }
                }
            }
        }
        return true;
    }

    [[nodiscard]] bool can_start_with(const CfgProd& p, int lookahead) const noexcept {
        for (const auto& s : p.rhs) {
            if (s.is_term) {
                return lookahead >= 0 && terms[static_cast<std::size_t>(s.id)].test(lookahead);
            }
            if (lookahead >= 0 && first_mask[static_cast<std::size_t>(s.id)].test(lookahead)) {
                return true;
            }
            if (!nullable[static_cast<std::size_t>(s.id)]) {
                return false;
            }
        }
        return true;
    }

    [[nodiscard]] bool accepts(const std::vector<int>& input) const {
        const std::size_t n = input.size();
        const std::size_t num_states = state_prod.size();
        const std::size_t num_nts = nt_names.size();
        const std::size_t stride = n + 1;

        struct Item {
            int state;
            int origin;
        };

        std::vector<std::vector<Item>> chart(n + 1);
        // waiters[col * num_nts + nt] holds items waiting on `nt` at `col`
        std::vector<std::vector<Item>> waiters((n + 1) * num_nts);
        std::vector<std::uint8_t> seen(num_states * stride, 0);
        std::vector<std::uint8_t> predicted(num_nts, 0);
        std::vector<int> touched_preds;
        touched_preds.reserve(num_nts);

        auto enqueue = [&](std::size_t col, int state, int origin) {
            const std::size_t key =
                static_cast<std::size_t>(state) * stride + static_cast<std::size_t>(origin);
            if (!seen[key]) {
                seen[key] = 1;
                chart[col].push_back(Item{state, origin});
            }
        };

        for (int pi : prods_for_nt[static_cast<std::size_t>(start_nt)]) {
            enqueue(0, prods[static_cast<std::size_t>(pi)].first_state, 0);
        }

        for (std::size_t col = 0; col <= n; ++col) {
            const int lookahead = (col < n) ? input[col] : -1;

            // Clear `seen` only for items inserted into previous column? Note `seen` key is
            // (state, origin); within a single column `col` keys are unique, so clearing `seen`
            // for `chart[col]` at the END of processing `col` keeps `seen` strictly zeroed for `col + 1`!
            for (std::size_t qi = 0; qi < chart[col].size(); ++qi) {
                const Item it = chart[col][qi];
                const CfgProd& p = prods[static_cast<std::size_t>(state_prod[static_cast<std::size_t>(it.state)])];
                const int dot = state_dot[static_cast<std::size_t>(it.state)];

                if (static_cast<std::size_t>(dot) == p.rhs.size()) {
                    // Complete
                    const auto& wlist =
                        waiters[static_cast<std::size_t>(it.origin) * num_nts + static_cast<std::size_t>(p.lhs)];
                    // Copy index bound safely because `waiters[col * num_nts + p.lhs]` could grow if origin == col
                    const std::size_t wcount = wlist.size();
                    for (std::size_t wi = 0; wi < wcount; ++wi) {
                        const Item w =
                            waiters[static_cast<std::size_t>(it.origin) * num_nts + static_cast<std::size_t>(p.lhs)][wi];
                        enqueue(col, w.state, w.origin);
                    }
                } else {
                    const CfgSym next_sym = p.rhs[static_cast<std::size_t>(dot)];
                    if (next_sym.is_term) {
                        // Scan (collected into next_col_items below after resetting `seen`)
                    } else {
                        // Predict + Aycock-Horspool nullable advance
                        const int b_nt = next_sym.id;
                        waiters[col * num_nts + static_cast<std::size_t>(b_nt)].push_back(
                            Item{it.state + 1, it.origin});
                        if (nullable[static_cast<std::size_t>(b_nt)]) {
                            enqueue(col, it.state + 1, it.origin);
                        }
                        if (!predicted[static_cast<std::size_t>(b_nt)]) {
                            predicted[static_cast<std::size_t>(b_nt)] = 1;
                            touched_preds.push_back(b_nt);
                            for (int b_pi : prods_for_nt[static_cast<std::size_t>(b_nt)]) {
                                const CfgProd& bp = prods[static_cast<std::size_t>(b_pi)];
                                if (can_start_with(bp, lookahead)) {
                                    enqueue(col, bp.first_state, static_cast<int>(col));
                                }
                            }
                        }
                    }
                }
            }

            // Reset per-column `seen` and `predicted` flags in O(|chart[col]| + |touched_preds|)
            for (const Item& it : chart[col]) {
                seen[static_cast<std::size_t>(it.state) * stride + static_cast<std::size_t>(it.origin)] = 0;
            }
            for (int b_nt : touched_preds) {
                predicted[static_cast<std::size_t>(b_nt)] = 0;
            }
            touched_preds.clear();

            // Perform Scan transitions into `col + 1`
            if (col < n) {
                const int sym_val = input[col];
                for (const Item& it : chart[col]) {
                    const CfgProd& p =
                        prods[static_cast<std::size_t>(state_prod[static_cast<std::size_t>(it.state)])];
                    const int dot = state_dot[static_cast<std::size_t>(it.state)];
                    if (static_cast<std::size_t>(dot) < p.rhs.size()) {
                        const CfgSym next_sym = p.rhs[static_cast<std::size_t>(dot)];
                        if (next_sym.is_term &&
                            terms[static_cast<std::size_t>(next_sym.id)].test(sym_val)) {
                            enqueue(col + 1, it.state + 1, it.origin);
                        }
                    }
                }
                // Clear `seen` marks temporarily used while deduplicating `chart[col + 1]`, THEN re-mark at start of col + 1!
                // Actually keeping `seen` marked for `col + 1` is exact because `col + 1` hasn't started yet!
            }
        }

        for (const Item& it : chart[n]) {
            if (it.origin == 0) {
                const CfgProd& p = prods[static_cast<std::size_t>(state_prod[static_cast<std::size_t>(it.state)])];
                const int dot = state_dot[static_cast<std::size_t>(it.state)];
                if (p.lhs == start_nt && static_cast<std::size_t>(dot) == p.rhs.size()) {
                    return true;
                }
            }
        }
        return false;
    }
};

class GbnfLoader {
public:
    static bool load(std::string_view src, EarleyCfg& cfg) {
        GbnfLoader loader(src, cfg);
        return loader.parse_all() && cfg.finalize_and_validate();
    }

private:
    std::string_view s_;
    std::size_t pos_ = 0;
    EarleyCfg& cfg_;

    GbnfLoader(std::string_view s, EarleyCfg& cfg) : s_(s), cfg_(cfg) {}

    void skip_ws_and_comments() {
        while (pos_ < s_.size()) {
            const char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else if (c == '#') {
                while (pos_ < s_.size() && s_[pos_] != '\n') {
                    ++pos_;
                }
            } else {
                break;
            }
        }
    }

    static bool is_rule_char(char c) noexcept {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '-' || c == '_';
    }

    std::string read_ident() {
        skip_ws_and_comments();
        const std::size_t start = pos_;
        while (pos_ < s_.size() && is_rule_char(s_[pos_])) {
            ++pos_;
        }
        return std::string(s_.substr(start, pos_ - start));
    }

    bool next_is_rule_def() {
        const std::size_t saved = pos_;
        const std::string id = read_ident();
        if (id.empty()) {
            pos_ = saved;
            return false;
        }
        skip_ws_and_comments();
        const bool is_def = (pos_ + 3 <= s_.size() && s_.substr(pos_, 3) == "::=");
        pos_ = saved;
        return is_def;
    }

    static int hex_val(char c) noexcept {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    }

    bool read_escaped_byte(char end_delim, int& out_byte) {
        if (pos_ >= s_.size()) {
            return false;
        }
        const char c = s_[pos_++];
        if (c != '\\') {
            out_byte = static_cast<unsigned char>(c);
            return c != end_delim;
        }
        if (pos_ >= s_.size()) {
            return false;
        }
        const char e = s_[pos_++];
        switch (e) {
            case 'n':  out_byte = '\n'; return true;
            case 'r':  out_byte = '\r'; return true;
            case 't':  out_byte = '\t'; return true;
            case '0':  out_byte = '\0'; return true;
            case '\\': out_byte = '\\'; return true;
            case '"':  out_byte = '"';  return true;
            case ']':  out_byte = ']';  return true;
            case '-':  out_byte = '-';  return true;
            case 'x': {
                if (pos_ + 2 > s_.size()) return false;
                const int hi = hex_val(s_[pos_]);
                const int lo = hex_val(s_[pos_ + 1]);
                if (hi < 0 || lo < 0) return false;
                pos_ += 2;
                out_byte = (hi << 4) | lo;
                return true;
            }
            default:
                return false;
        }
    }

    bool parse_atom(std::vector<CfgSym>& out_seq) {
        skip_ws_and_comments();
        if (pos_ >= s_.size()) {
            return false;
        }
        const char c = s_[pos_];
        if (c == '"') {
            ++pos_;
            while (pos_ < s_.size() && s_[pos_] != '"') {
                int b = 0;
                if (!read_escaped_byte('"', b)) {
                    return false;
                }
                Mask256 m;
                m.set(b);
                out_seq.push_back(CfgSym{true, cfg_.add_term(m)});
            }
            if (pos_ >= s_.size() || s_[pos_] != '"') {
                return false;
            }
            ++pos_;
            return true;
        }
        if (c == '[') {
            ++pos_;
            bool negate = false;
            if (pos_ < s_.size() && s_[pos_] == '^') {
                negate = true;
                ++pos_;
            }
            Mask256 m;
            if (negate) {
                for (int b = 0; b < 256; ++b) m.set(b);
            }
            if (pos_ >= s_.size() || s_[pos_] == ']') {
                return false;
            }
            while (pos_ < s_.size() && s_[pos_] != ']') {
                int b1 = 0;
                if (!read_escaped_byte(']', b1)) {
                    return false;
                }
                if (pos_ + 1 < s_.size() && s_[pos_] == '-' && s_[pos_ + 1] != ']') {
                    ++pos_;
                    int b2 = 0;
                    if (!read_escaped_byte(']', b2) || b2 < b1) {
                        return false;
                    }
                    for (int b = b1; b <= b2; ++b) {
                        if (negate) m.clear(b); else m.set(b);
                    }
                } else {
                    if (negate) m.clear(b1); else m.set(b1);
                }
            }
            if (pos_ >= s_.size() || s_[pos_] != ']') {
                return false;
            }
            ++pos_;
            out_seq.push_back(CfgSym{true, cfg_.add_term(m)});
            return true;
        }
        if (c == '(') {
            ++pos_;
            const int grp_nt = cfg_.add_synth_nt();
            if (!parse_alts_into(grp_nt)) {
                return false;
            }
            skip_ws_and_comments();
            if (pos_ >= s_.size() || s_[pos_] != ')') {
                return false;
            }
            ++pos_;
            out_seq.push_back(CfgSym{false, grp_nt});
            return true;
        }
        if (is_rule_char(c)) {
            const std::string id = read_ident();
            if (id.empty()) {
                return false;
            }
            out_seq.push_back(CfgSym{false, cfg_.get_or_add_nt(id, /*is_user=*/true)});
            return true;
        }
        return false;
    }

    bool parse_alts_into(int lhs_nt) {
        for (;;) {
            std::vector<CfgSym> seq;
            for (;;) {
                skip_ws_and_comments();
                if (pos_ >= s_.size() || s_[pos_] == '|' || s_[pos_] == ')' || next_is_rule_def()) {
                    break;
                }
                std::vector<CfgSym> atom_syms;
                if (!parse_atom(atom_syms)) {
                    return false;
                }
                CfgSym unit;
                if (atom_syms.size() == 1) {
                    unit = atom_syms[0];
                } else {
                    const int wrap = cfg_.add_synth_nt();
                    cfg_.add_prod(wrap, std::move(atom_syms));
                    unit = CfgSym{false, wrap};
                }

                // Quantifiers immediately follow the atom (no newline gap)
                if (pos_ < s_.size() && (s_[pos_] == '*' || s_[pos_] == '+' || s_[pos_] == '?')) {
                    const char q = s_[pos_++];
                    const int q_nt = cfg_.add_synth_nt();
                    if (q == '?') {
                        cfg_.add_prod(q_nt, {});
                        cfg_.add_prod(q_nt, {unit});
                    } else if (q == '*') {
                        cfg_.add_prod(q_nt, {});
                        cfg_.add_prod(q_nt, {CfgSym{false, q_nt}, unit});
                    } else {
                        cfg_.add_prod(q_nt, {unit});
                        cfg_.add_prod(q_nt, {CfgSym{false, q_nt}, unit});
                    }
                    seq.push_back(CfgSym{false, q_nt});
                } else {
                    seq.push_back(unit);
                }
            }
            cfg_.add_prod(lhs_nt, std::move(seq));
            skip_ws_and_comments();
            if (pos_ < s_.size() && s_[pos_] == '|') {
                ++pos_;
                continue;
            }
            break;
        }
        return true;
    }

    bool parse_all() {
        while (true) {
            skip_ws_and_comments();
            if (pos_ >= s_.size()) {
                break;
            }
            const std::string name = read_ident();
            if (name.empty()) {
                return false;
            }
            skip_ws_and_comments();
            if (pos_ + 3 > s_.size() || s_.substr(pos_, 3) != "::=") {
                return false;
            }
            pos_ += 3;
            const int nt = cfg_.get_or_add_nt(name, /*is_user=*/true);
            cfg_.nt_defined[static_cast<std::size_t>(nt)] = true;
            if (name == "root") {
                cfg_.start_nt = nt;
            }
            if (!parse_alts_into(nt)) {
                return false;
            }
        }
        return cfg_.start_nt >= 0;
    }
};

struct LarkModel {
    EarleyCfg cfg;
    std::unordered_map<std::string, int> literal_tok_ids;
    std::vector<std::pair<std::string, int>> sorted_literals;
    int tok_dot_index = -1;
    int tok_float_lit = -1;
    int tok_int_lit = -1;
    int tok_str_lit = -1;
    int tok_ident = -1;
    bool has_ws_ignore = false;
    bool has_comment_ignore = false;

    int get_or_add_tok(const std::string& key, bool is_literal) {
        auto it = literal_tok_ids.find(key);
        if (it != literal_tok_ids.end()) {
            return it->second;
        }
        const int tok_num = static_cast<int>(literal_tok_ids.size());
        Mask256 m;
        m.set(tok_num);
        const int term_id = cfg.add_term(m);
        (void)term_id;
        literal_tok_ids.emplace(key, tok_num);
        if (is_literal) {
            sorted_literals.emplace_back(key, tok_num);
        }
        return tok_num;
    }

    [[nodiscard]] bool accepts_source(std::string_view src) const {
        std::vector<int> toks;
        if (!tokenize(src, toks)) {
            return false;
        }
        return cfg.accepts(toks);
    }

private:
    [[nodiscard]] bool tokenize(std::string_view src, std::vector<int>& out) const {
        std::size_t i = 0;
        if (src.size() >= 3 &&
            static_cast<unsigned char>(src[0]) == 0xEF &&
            static_cast<unsigned char>(src[1]) == 0xBB &&
            static_cast<unsigned char>(src[2]) == 0xBF) {
            i = 3;
        }

        while (i < src.size()) {
            if (has_ws_ignore && (src[i] == ' ' || src[i] == '\t' || src[i] == '\r' || src[i] == '\n')) {
                ++i;
                continue;
            }
            if (has_comment_ignore && i + 1 < src.size() && src[i] == '/' && src[i + 1] == '/') {
                i += 2;
                while (i < src.size() && src[i] != '\n') {
                    ++i;
                }
                continue;
            }

            std::size_t best_len = 0;
            int best_tok = -1;

            // 1. Fixed string literals (wins ties against IDENT / regex terminals)
            for (const auto& lit : sorted_literals) {
                if (lit.first.size() > best_len && src.substr(i).starts_with(lit.first)) {
                    best_len = lit.first.size();
                    best_tok = lit.second;
                }
            }

            auto consider = [&](std::size_t len, int tok_id) {
                if (tok_id >= 0 && len > best_len) {
                    best_len = len;
                    best_tok = tok_id;
                }
            };

            // 2. DOT_INDEX: /\.[0-9]+/
            if (src[i] == '.' && i + 1 < src.size() && src[i + 1] >= '0' && src[i + 1] <= '9') {
                std::size_t k = i + 2;
                while (k < src.size() && src[k] >= '0' && src[k] <= '9') ++k;
                consider(k - i, tok_dot_index);
            }

            // 3. FLOAT_LIT & INT_LIT
            if (src[i] >= '0' && src[i] <= '9') {
                std::size_t k = i + 1;
                while (k < src.size() && src[k] >= '0' && src[k] <= '9') ++k;
                consider(k - i, tok_int_lit);
                if (k + 1 < src.size() && src[k] == '.' && src[k + 1] >= '0' && src[k + 1] <= '9') {
                    std::size_t f = k + 2;
                    while (f < src.size() && src[f] >= '0' && src[f] <= '9') ++f;
                    consider(f - i, tok_float_lit);
                }
            }

            // 4. STR_LIT: /"([^"\\\r\n]|\\["\\ntr0])*"/
            if (src[i] == '"') {
                std::size_t k = i + 1;
                bool ok_str = false;
                while (k < src.size()) {
                    const char ch = src[k];
                    if (ch == '"') {
                        ++k;
                        ok_str = true;
                        break;
                    }
                    if (ch == '\r' || ch == '\n') {
                        break;
                    }
                    if (ch == '\\') {
                        if (k + 1 >= src.size()) break;
                        const char esc = src[k + 1];
                        if (esc != '"' && esc != '\\' && esc != 'n' &&
                            esc != 't' && esc != 'r' && esc != '0') {
                            break;
                        }
                        k += 2;
                    } else {
                        ++k;
                    }
                }
                if (ok_str) {
                    consider(k - i, tok_str_lit);
                }
            }

            // 5. IDENT: /[A-Za-z][A-Za-z0-9_]*|_[A-Za-z0-9_]+/
            auto is_alnum_u = [](char c) noexcept {
                return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                       (c >= '0' && c <= '9') || c == '_';
            };
            if ((src[i] >= 'A' && src[i] <= 'Z') || (src[i] >= 'a' && src[i] <= 'z')) {
                std::size_t k = i + 1;
                while (k < src.size() && is_alnum_u(src[k])) ++k;
                consider(k - i, tok_ident);
            } else if (src[i] == '_' && i + 1 < src.size() && is_alnum_u(src[i + 1])) {
                std::size_t k = i + 2;
                while (k < src.size() && is_alnum_u(src[k])) ++k;
                consider(k - i, tok_ident);
            }

            if (best_len == 0 || best_tok < 0) {
                return false;
            }
            out.push_back(best_tok);
            i += best_len;
        }
        return true;
    }
};

class LarkLoader {
public:
    static bool load(std::string_view src, LarkModel& model) {
        LarkLoader loader(src, model);
        return loader.parse_all() &&
               model.has_ws_ignore && model.has_comment_ignore &&
               model.tok_dot_index >= 0 && model.tok_float_lit >= 0 &&
               model.tok_int_lit >= 0 && model.tok_str_lit >= 0 &&
               model.tok_ident >= 0 &&
               model.cfg.finalize_and_validate();
    }

private:
    std::string_view s_;
    std::size_t pos_ = 0;
    LarkModel& m_;

    LarkLoader(std::string_view s, LarkModel& m) : s_(s), m_(m) {}

    void skip_ws_and_comments() {
        while (pos_ < s_.size()) {
            const char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else if (pos_ + 1 < s_.size() && c == '/' && s_[pos_ + 1] == '/') {
                pos_ += 2;
                while (pos_ < s_.size() && s_[pos_] != '\n') ++pos_;
            } else {
                break;
            }
        }
    }

    static bool is_ident_ch(char c) noexcept {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_';
    }

    static bool is_all_upper_term(std::string_view id) noexcept {
        if (id.empty()) return false;
        for (char c : id) {
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) {
                return false;
            }
        }
        return id[0] >= 'A' && id[0] <= 'Z';
    }

    std::string read_ident() {
        skip_ws_and_comments();
        const std::size_t start = pos_;
        while (pos_ < s_.size() && is_ident_ch(s_[pos_])) ++pos_;
        return std::string(s_.substr(start, pos_ - start));
    }

    bool next_is_top_item() {
        const std::size_t saved = pos_;
        skip_ws_and_comments();
        if (pos_ < s_.size() && s_[pos_] == '%') {
            pos_ = saved;
            return true;
        }
        const std::string id = read_ident();
        if (id.empty()) {
            pos_ = saved;
            return false;
        }
        skip_ws_and_comments();
        const bool is_def = (pos_ < s_.size() && s_[pos_] == ':');
        pos_ = saved;
        return is_def;
    }

    bool read_regex_literal(std::string& out_pat) {
        skip_ws_and_comments();
        if (pos_ >= s_.size() || s_[pos_] != '/') return false;
        ++pos_;
        out_pat.clear();
        while (pos_ < s_.size() && s_[pos_] != '/') {
            if (s_[pos_] == '\\' && pos_ + 1 < s_.size()) {
                out_pat.push_back(s_[pos_]);
                out_pat.push_back(s_[pos_ + 1]);
                pos_ += 2;
            } else {
                out_pat.push_back(s_[pos_++]);
            }
        }
        if (pos_ >= s_.size() || s_[pos_] != '/') return false;
        ++pos_;
        return true;
    }

    bool parse_atom(CfgSym& out_sym) {
        skip_ws_and_comments();
        if (pos_ >= s_.size()) return false;
        const char c = s_[pos_];
        if (c == '"') {
            ++pos_;
            std::string lit;
            while (pos_ < s_.size() && s_[pos_] != '"') {
                if (s_[pos_] == '\\' && pos_ + 1 < s_.size()) {
                    ++pos_;
                }
                lit.push_back(s_[pos_++]);
            }
            if (pos_ >= s_.size() || s_[pos_] != '"') return false;
            ++pos_;
            if (lit.empty()) return false;
            out_sym = CfgSym{true, m_.get_or_add_tok("L:" + lit, /*is_literal=*/false)};
            // Register actual literal string for longest-match tokenizer
            bool seen_lit = false;
            for (const auto& p : m_.sorted_literals) {
                if (p.first == lit) { seen_lit = true; break; }
            }
            if (!seen_lit) {
                m_.sorted_literals.emplace_back(lit, out_sym.id);
            }
            return true;
        }
        if (c == '(') {
            ++pos_;
            const int grp = m_.cfg.add_synth_nt();
            if (!parse_alts_into(grp)) return false;
            skip_ws_and_comments();
            if (pos_ >= s_.size() || s_[pos_] != ')') return false;
            ++pos_;
            out_sym = CfgSym{false, grp};
            return true;
        }
        if (is_ident_ch(c)) {
            const std::string id = read_ident();
            if (id.empty()) return false;
            if (is_all_upper_term(id)) {
                out_sym = CfgSym{true, m_.get_or_add_tok("T:" + id, /*is_literal=*/false)};
            } else {
                out_sym = CfgSym{false, m_.cfg.get_or_add_nt(id, /*is_user=*/true)};
            }
            return true;
        }
        return false;
    }

    bool parse_alts_into(int lhs_nt) {
        for (;;) {
            std::vector<CfgSym> seq;
            for (;;) {
                skip_ws_and_comments();
                if (pos_ >= s_.size() || s_[pos_] == '|' || s_[pos_] == ')' || next_is_top_item()) {
                    break;
                }
                CfgSym unit{};
                if (!parse_atom(unit)) return false;
                if (pos_ < s_.size() && (s_[pos_] == '*' || s_[pos_] == '+' || s_[pos_] == '?')) {
                    const char q = s_[pos_++];
                    const int q_nt = m_.cfg.add_synth_nt();
                    if (q == '?') {
                        m_.cfg.add_prod(q_nt, {});
                        m_.cfg.add_prod(q_nt, {unit});
                    } else if (q == '*') {
                        m_.cfg.add_prod(q_nt, {});
                        m_.cfg.add_prod(q_nt, {CfgSym{false, q_nt}, unit});
                    } else {
                        m_.cfg.add_prod(q_nt, {unit});
                        m_.cfg.add_prod(q_nt, {CfgSym{false, q_nt}, unit});
                    }
                    seq.push_back(CfgSym{false, q_nt});
                } else {
                    seq.push_back(unit);
                }
            }
            m_.cfg.add_prod(lhs_nt, std::move(seq));
            skip_ws_and_comments();
            if (pos_ < s_.size() && s_[pos_] == '|') {
                ++pos_;
                continue;
            }
            break;
        }
        return true;
    }

    bool parse_all() {
        while (true) {
            skip_ws_and_comments();
            if (pos_ >= s_.size()) break;
            if (s_[pos_] == '%') {
                ++pos_;
                const std::string dir = read_ident();
                if (dir != "ignore") return false;
                std::string pat;
                if (!read_regex_literal(pat)) return false;
                if (pat == "[ \\t\\r\\n]+") m_.has_ws_ignore = true;
                else if (pat == "\\/\\/[^\\n]*") m_.has_comment_ignore = true;
                else return false;
                continue;
            }
            const std::string name = read_ident();
            if (name.empty()) return false;
            skip_ws_and_comments();
            if (pos_ >= s_.size() || s_[pos_] != ':') return false;
            ++pos_;

            if (is_all_upper_term(name)) {
                std::string pat;
                if (!read_regex_literal(pat)) return false;
                const int tid = m_.get_or_add_tok("T:" + name, /*is_literal=*/false);
                if (name == "DOT_INDEX" && pat == "\\.[0-9]+") m_.tok_dot_index = tid;
                else if (name == "FLOAT_LIT" && pat == "[0-9]+\\.[0-9]+") m_.tok_float_lit = tid;
                else if (name == "INT_LIT" && pat == "[0-9]+") m_.tok_int_lit = tid;
                else if (name == "STR_LIT" && pat == "\"([^\"\\\\\\r\\n]|\\\\[\"\\\\ntr0])*\"") m_.tok_str_lit = tid;
                else if (name == "IDENT" && pat == "[A-Za-z][A-Za-z0-9_]*|_[A-Za-z0-9_]+") m_.tok_ident = tid;
                else return false;
            } else {
                const int nt = m_.cfg.get_or_add_nt(name, /*is_user=*/true);
                m_.cfg.nt_defined[static_cast<std::size_t>(nt)] = true;
                if (name == "start") {
                    m_.cfg.start_nt = nt;
                }
                if (!parse_alts_into(nt)) return false;
            }
        }
        return m_.cfg.start_nt >= 0;
    }
};

bool gbnf_accepts(const EarleyCfg& gbnf_cfg, std::string_view src) {
    std::vector<int> bytes;
    bytes.reserve(src.size());
    for (unsigned char b : src) {
        bytes.push_back(static_cast<int>(b));
    }
    return gbnf_cfg.accepts(bytes);
}

void test_v06a_grammar_export() {
    const std::string_view gbnf_text = cai::export_cai_grammar(cai::GrammarFormat::Gbnf);
    const std::string_view lark_text = cai::export_cai_grammar(cai::GrammarFormat::Lark);

    // Fence-scoped TagDispatch safety header must be present in both exports
    CHECK(gbnf_text.find("TagDispatch") != std::string_view::npos);
    CHECK(gbnf_text.find("NEVER constrain") != std::string_view::npos);
    CHECK(lark_text.find("TagDispatch") != std::string_view::npos);
    CHECK(lark_text.find("NEVER constrain") != std::string_view::npos);

    EarleyCfg gbnf_cfg;
    CHECK(GbnfLoader::load(gbnf_text, gbnf_cfg));

    LarkModel lark_model;
    CHECK(LarkLoader::load(lark_text, lark_model));

    auto expect_both_accept = [&](std::string_view label, std::string_view code) {
        const bool ok_g = gbnf_accepts(gbnf_cfg, code);
        const bool ok_l = lark_model.accepts_source(code);
        if (!ok_g || !ok_l) {
            std::cerr << "Grammar unexpectedly rejected valid CAI (" << label
                      << "): gbnf=" << ok_g << ", lark=" << ok_l << "\n";
        }
        CHECK(ok_g);
        CHECK(ok_l);
    };

    auto expect_both_reject = [&](std::string_view label, std::string_view code) {
        const bool ok_g = gbnf_accepts(gbnf_cfg, code);
        const bool ok_l = lark_model.accepts_source(code);
        if (ok_g || ok_l) {
            std::cerr << "Grammar unexpectedly accepted invalid CAI (" << label
                      << "): gbnf=" << ok_g << ", lark=" << ok_l << "\n";
        }
        CHECK(!ok_g);
        CHECK(!ok_l);
    };

    // 1. Verify all v03 (10), v04 (10), and examples/first.cai files on disk
    const std::filesystem::path repo_root = locate_repo_root();
    CHECK(!repo_root.empty());
    if (!repo_root.empty()) {
        std::error_code ec;
        int v03_count = 0;
        for (const auto& entry : std::filesystem::directory_iterator(repo_root / "benchmarks" / "corpus", ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == ".cai") {
                ++v03_count;
                expect_both_accept(cai::path_to_utf8(entry.path().filename()), read_utf8_file(entry.path()));
            }
        }
        CHECK(v03_count == 10);

        int v04_count = 0;
        for (const auto& entry : std::filesystem::directory_iterator(repo_root / "benchmarks" / "corpus_v04", ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == ".cai") {
                ++v04_count;
                expect_both_accept(cai::path_to_utf8(entry.path().filename()), read_utf8_file(entry.path()));
            }
        }
        CHECK(v04_count == 10);

        int v05_count = 0;
        for (const auto& entry : std::filesystem::directory_iterator(repo_root / "benchmarks" / "corpus_v05", ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == ".cai") {
                ++v05_count;
                expect_both_accept(cai::path_to_utf8(entry.path().filename()), read_utf8_file(entry.path()));
            }
        }
        CHECK(v05_count == 10);

        const std::filesystem::path ex_first = repo_root / "examples" / "first.cai";
        CHECK(std::filesystem::is_regular_file(ex_first, ec));
        expect_both_accept("examples/first.cai", read_utf8_file(ex_first));
    }

    // 2. Comprehensive v0.5 positive fixture (Safeguard #5: Some(_), Pair(a, _), multi-arg & tuple grouped tests,
    //    extern with/without = "..." / req / ens, {:} / {k:v}, Option[T] / Result[T, E], (A, B), t.0.1, import, main)
    constexpr std::string_view kV05FixtureBody = R"CAI(// Full CAI v0.5 positive grammar & compiler fixture
type Rec = { x:int, label:str }
type Item = Pair(int, str) | Solo(int) | Empty

extern "<cmath>" fn ext_abs(v:float)float = "std::fabs" req v > -1000.0 ens _ >= 0.0
extern "<cstdlib>" fn labs(v:int)int

fn zero_fn()int = 0
fn add_two(a:int, b:int)int = a + b
fn add_pair(p:(int, int))int = p.0 + p.1
fn empty_map(){str:int} = {:}

fn inspect_opt(o:Option[int], it:Item)int =
  let base = match o {
    Some(_) => 10,
    None => 0
  };
  match it {
    Pair(a, _) => base + a,
    Solo(v) => base + v,
    Empty => base
  }

fn map_and_tuples(xs:[str])Result[int, str] =
  let nested = ((1, 5), Rec(7, "ok"));
  let span = nested.0.0..nested.0.1 | map -1 | map (-_) | sum;
  let m = empty_map();
  let m2 = put({"seed": 1}, "k", span + nested.1.x);
  match parse_int(xs[0]) {
    Some(n) =>
      let found = zip([1, 2, 3], ["b", "a", "c"]) | sort_by _.1 | find _.0 > 1;
      match found {
        Some(p) => Ok(bit_xor(n, p.0) + match get(m2, "k") { Some(v) => v, None => len(m) }),
        None => Err("missing")
      },
    None => Err("bad_int")
  }

fn try_chain(s:str)Option[int] =
  Some(parse_int(s)? + 1)

fn main(args:[str])int = len(args)

test zero_fn: () => 0
test add_two: 1, 2 => 3; 3, 4 => 7
test add_pair: (1, 2) => 3; (3, 4) => 7
test inspect_opt(Some(99), Pair(5, "ign")) == 15
test try_chain("41") == Some(42)
)CAI";

    // Confirm the v0.5 fixture body itself passes real CAI Lexer + Parser + SemanticAnalyzer!
    {
        cai::DiagBag diags;
        cai::Program prog = parse_source(kV05FixtureBody, diags);
        CHECK(!diags.has_errors());
        cai::SemanticAnalyzer sema(diags);
        CHECK(sema.analyze(prog));
        CHECK(!diags.has_errors());
    }

    const std::string full_v05_with_import =
        std::string("import \"pkg/helper.cai\"\n") + std::string(kV05FixtureBody);
    expect_both_accept("v0.5_full_fixture", full_v05_with_import);

    // 3. Negative syntax suite (must be rejected by BOTH --gbnf and --lark, Safeguard #5)
    expect_both_reject("glued_fnfoo", "fnfoo(x:int)int = x\n");
    expect_both_reject("glued_iftrue", "fn f()int = iftrue then 1 else 0\n");
    expect_both_reject("glued_letx", "fn f()int = letx = 1; 1\n");
    expect_both_reject("singleton_tuple_type", "fn f(x:(int))int = 0\n");
    expect_both_reject("trailing_semicolon", "fn f(x:int)int = x;\n");
    expect_both_reject("let_in_syntax", "fn f(x:int)int = let y = 1 in y\n");
    expect_both_reject("lambda_arrow", "fn f(xs:[int])[int] = xs | map (x) => x + 1\n");
    expect_both_reject("angle_bracket_generic", "fn f(x:Option<int>)int = 0\n");
    expect_both_reject("empty_braces_block", "fn f()int = len({})\n");
    expect_both_reject("match_trailing_comma", "fn f(o:Option[int])int = match o { Some(v) => v, None => 0, }\n");
    expect_both_reject("higher_order_call", "fn f(x:int)int = (g)(x)\n");
    expect_both_reject("bare_underscore_fn_name", "fn _(x:int)int = x\n");
    expect_both_reject("invalid_hex_string_escape", "fn f()str = \"\\x41\"\n");

    // 4. Subprocess CLI `cai grammar --gbnf` and `cai grammar --lark` check
    const std::filesystem::path cai_cli = locate_cai_cli_binary();
    if (!cai_cli.empty()) {
        cai::ProcessSpec g_spec;
        g_spec.executable = cai_cli;
        g_spec.args = {"grammar", "--gbnf"};
        const cai::ProcessResult g_res = cai::run_process(g_spec);
        CHECK(g_res.launched && g_res.exit_code == 0);
        CHECK(g_res.stdout_text == gbnf_text);

        cai::ProcessSpec l_spec;
        l_spec.executable = cai_cli;
        l_spec.args = {"grammar", "--lark"};
        const cai::ProcessResult l_res = cai::run_process(l_spec);
        CHECK(l_res.launched && l_res.exit_code == 0);
        CHECK(l_res.stdout_text == lark_text);

        cai::ProcessSpec bad_spec;
        bad_spec.executable = cai_cli;
        bad_spec.args = {"grammar"};
        const cai::ProcessResult bad_res = cai::run_process(bad_spec);
        CHECK(bad_res.launched && bad_res.exit_code != 0);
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
    test_parser_run4_ood_diagnostics();
    test_sema_valid_types_and_empty_lists();
    test_sema_error_diagnostics();
    test_codegen_loop_fusion_and_features();
    test_v02_ranges_str_pipes_and_grouped_tests();
    test_v03_fold();
    test_v03_indexing_and_slicing();
    test_v03_ens_postconditions();
    test_v031_diagnostics_and_hardening();
    test_v031_codegen_and_sema_fixes();
    test_v04a_lexer_and_parser_structs_tuples();
    test_v04a_ood_diagnostics();
    test_v04a_sema_structs_and_tuples();
    test_v04a_codegen_features_and_sanitization();
    test_v04b_string_builtins_sema_and_ood();
    test_v04b_extern_parser_and_sema();
    test_v04b_extern_validation();
    test_v04b_codegen_builtins_and_extern();
    test_v041_diagnostics_hardening();
    test_v05a_tco_codegen_and_contracts();
    test_v05a_sum_types_option_result_sema_and_codegen();
    test_v05a_exhaustive_match();
    test_v05a_try_operator();
    test_v05a_parse_int_and_parse_float();
    test_v05a_ood_diagnostics();
    test_v05a_compound_try_and_ai_json_ematch();
    test_v05b_maps_sema_and_codegen();
    test_v05b_find_zip_sort_by();
    test_v05b_bitwise_builtins();
    test_v05b_ood_and_unused_let();
    test_v05c_cli_main_entrypoint();
    test_v05c_multifile_imports_and_diagnostics();
    test_v06a_process_and_tempdir();
    test_v06a_toolchain_and_scrubbing();
    test_v06a_cli_driver_e2e();
    test_v06a_grammar_export();

    if (g_failures > 0) {
        std::cerr << g_failures << " test check(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All CAI compiler tests passed.\n";
    return EXIT_SUCCESS;
}
