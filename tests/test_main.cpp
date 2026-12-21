#include "ast.h"
#include "codegen.h"
#include "diag.h"
#include "lexer.h"
#include "parser.h"
#include "sema.h"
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
        CHECK(cpp.find("// Generated by CAI v0.3 C++20 transpiler") != std::string::npos);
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

    if (g_failures > 0) {
        std::cerr << g_failures << " test check(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All CAI compiler tests passed.\n";
    return EXIT_SUCCESS;
}
