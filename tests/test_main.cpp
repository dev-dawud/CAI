#include "diag.h"
#include "lexer.h"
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
        cai::TokenKind::Ident,      // spd
        cai::TokenKind::LParen,
        cai::TokenKind::Ident,      // xs
        cai::TokenKind::Colon,
        cai::TokenKind::LBracket,
        cai::TokenKind::KwInt,
        cai::TokenKind::RBracket,
        cai::TokenKind::RParen,
        cai::TokenKind::KwInt,
        cai::TokenKind::KwReq,
        cai::TokenKind::Ident,      // len
        cai::TokenKind::LParen,
        cai::TokenKind::Ident,      // xs
        cai::TokenKind::RParen,
        cai::TokenKind::Gt,
        cai::TokenKind::IntLit,     // 0
        cai::TokenKind::Assign,
        cai::TokenKind::Ident,      // xs
        cai::TokenKind::Pipe,
        cai::TokenKind::KwFilter,
        cai::TokenKind::Gt,
        cai::TokenKind::IntLit,     // 0
        cai::TokenKind::Pipe,
        cai::TokenKind::KwMap,
        cai::TokenKind::Underscore,
        cai::TokenKind::Star,
        cai::TokenKind::IntLit,     // 2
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
        CHECK(diags.size() == 3); // '{', '&', '}'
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

} // namespace

int main() {
    test_diag_formatting();
    test_lexer_keywords_and_pipelines();
    test_lexer_literals_and_operators();
    test_lexer_error_diagnostics();

    if (g_failures > 0) {
        std::cerr << g_failures << " test check(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All CAI compiler tests passed.\n";
    return EXIT_SUCCESS;
}
