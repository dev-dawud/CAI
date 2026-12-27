#include "grammar_export.h"

namespace cai {

namespace {

constexpr std::string_view kCaiV05Gbnf = R"GBNF(# CAI v0.5 context-free grammar (GBNF)
# IMPORTANT: Activate ONLY inside ```cai ... ``` code fences (TagDispatch).
# NEVER constrain <think>/<thought> reasoning tokens.

root         ::= ("\xEF\xBB\xBF")? ws decl*

decl         ::= import-decl | type-decl | extern-decl | fn-decl | test-decl

import-decl  ::= "import" ws1 str-lit

type-decl    ::= "type" ws1 ident "=" ws type-rhs
type-rhs     ::= "{" ws field ("," ws field)* "}" ws
               | variant ("|" ws variant)*
field        ::= ident ":" ws type
variant      ::= ident ("(" ws type ("," ws type)* ")" ws)?

signature    ::= "fn" ws1 ident "(" ws param-list? ")" ws type
contracts    ::= ("req" ws1 expr)? ("ens" ws1 expr)?
fn-decl      ::= signature contracts "=" ws expr
extern-decl  ::= "extern" ws1 str-lit signature ("=" ws str-lit)? contracts

param-list   ::= param ("," ws param)*
param        ::= ident ":" ws type

type         ::= "int" ws
               | "float" ws
               | "bool" ws
               | "str" ws
               | "Option" ws "[" ws type "]" ws
               | "Result" ws "[" ws type "," ws type "]" ws
               | "[" ws type "]" ws
               | "{" ws type ":" ws type "}" ws
               | "(" ws type "," ws type ("," ws type)* ")" ws
               | ident

test-decl    ::= "test" ws1 ident ":" ws test-case (";" ws test-case)*
               | "test" ws1 expr
test-case    ::= "(" ws ")" ws "=>" ws test-expr
               | test-expr ("," ws test-expr)* "=>" ws test-expr
test-expr    ::= if-test-expr | pipe-expr
if-test-expr ::= "if" ws1 test-expr "then" ws1 test-expr "else" ws1 test-expr

expr         ::= let-expr | if-expr | pipe-expr
let-expr     ::= "let" ws1 ident "=" ws expr ";" ws expr
if-expr      ::= "if" ws1 expr "then" ws1 expr "else" ws1 expr

pipe-expr    ::= or-expr ("|" ws pipe-stage)*
pipe-stage   ::= ("filter" | "map" | "sort_by" | "any" | "all" | "find") ws1 stage-arg
               | "fold" ws "(" ws expr ")" ws stage-expr
               | ("sum" | "count" | "min" | "max") ws

stage-arg    ::= op-section | stage-expr
stage-expr   ::= "let" ws1 ident "=" ws stage-expr ";" ws stage-expr
               | "if" ws1 stage-expr "then" ws1 stage-expr "else" ws1 stage-expr
               | or-expr
op-section   ::= section-op unary-expr
section-op   ::= ("==" | "!=" | "<=" | ">=" | "<" | ">" | "+" | "-" | "*" | "/" | "%") ws

or-expr      ::= and-expr ("||" ws and-expr)*
and-expr     ::= eq-expr ("&&" ws eq-expr)*
eq-expr      ::= rel-expr (("==" | "!=") ws rel-expr)*
rel-expr     ::= range-expr (("<=" | ">=" | "<" | ">") ws range-expr)*
range-expr   ::= add-expr (".." ws add-expr)?
add-expr     ::= mul-expr (("+" | "-") ws mul-expr)*
mul-expr     ::= unary-expr (("*" | "/" | "%") ws unary-expr)*
unary-expr   ::= ("!" | "-") ws unary-expr | postfix-expr
postfix-expr ::= primary-expr postfix-op*
postfix-op   ::= "[" ws expr "]" ws
               | "." ws ident
               | "." ws int-lit
               | "?" ws

arg-list     ::= expr ("," ws expr)*
map-entry    ::= expr ":" ws expr
match-arm    ::= match-pat "=>" ws expr
match-pat    ::= "_" ws
               | ident ("(" ws pat-bind ("," ws pat-bind)* ")" ws)?
pat-bind     ::= "_" ws | ident

primary-expr ::= float-lit
               | int-lit
               | "true" ws
               | "false" ws
               | str-lit
               | "_" ws
               | "match" ws1 expr "{" ws match-arm ("," ws match-arm)* "}" ws
               | ident ("(" ws arg-list? ")" ws)?
               | "[" ws arg-list? "]" ws
               | "{" ws ":" ws "}" ws
               | "{" ws map-entry ("," ws map-entry)* "}" ws
               | "(" ws expr ")" ws
               | "(" ws expr "," ws expr ("," ws expr)* ")" ws

ident        ::= ([A-Za-z] [A-Za-z0-9_]* | "_" [A-Za-z0-9_]+) ws
float-lit    ::= [0-9]+ "." [0-9]+ ws
int-lit      ::= [0-9]+ ws
str-lit      ::= "\"" ([^"\\\r\n] | "\\" ["\\ntr0])* "\"" ws

ws           ::= ([ \t\r\n] | "//" [^\n]*)*
ws1          ::= ([ \t\r\n] | "//" [^\n]*)+
)GBNF";

constexpr std::string_view kCaiV05Lark = R"LARK(// CAI v0.5 context-free grammar (Lark EBNF)
// IMPORTANT: Activate ONLY inside ```cai ... ``` code fences (TagDispatch).
// NEVER constrain <think>/<thought> reasoning tokens.

start: decl*

decl: import_decl
    | type_decl
    | extern_decl
    | fn_decl
    | test_decl

import_decl: "import" STR_LIT

type_decl: "type" IDENT "=" "{" field ("," field)* "}"
         | "type" IDENT "=" variant ("|" variant)*
field: IDENT ":" type_expr
variant: IDENT ("(" type_expr ("," type_expr)* ")")?

signature: "fn" IDENT "(" param_list? ")" type_expr
contracts: ("req" expr)? ("ens" expr)?
fn_decl: signature contracts "=" expr
extern_decl: "extern" STR_LIT signature ("=" STR_LIT)? contracts

param_list: param ("," param)*
param: IDENT ":" type_expr

type_expr: "int"
         | "float"
         | "bool"
         | "str"
         | "Option" "[" type_expr "]"
         | "Result" "[" type_expr "," type_expr "]"
         | "[" type_expr "]"
         | "{" type_expr ":" type_expr "}"
         | "(" type_expr "," type_expr ("," type_expr)* ")"
         | IDENT

test_decl: "test" IDENT ":" test_case (";" test_case)*
         | "test" expr
test_case: "(" ")" "=>" test_expr
         | test_expr ("," test_expr)* "=>" test_expr
test_expr: if_test_expr | pipe_expr
if_test_expr: "if" test_expr "then" test_expr "else" test_expr

expr: let_expr | if_expr | pipe_expr
let_expr: "let" IDENT "=" expr ";" expr
if_expr: "if" expr "then" expr "else" expr

pipe_expr: or_expr ("|" pipe_stage)*
pipe_stage: ("filter" | "map" | "sort_by" | "any" | "all" | "find") stage_arg
          | "fold" "(" expr ")" stage_expr
          | "sum" | "count" | "min" | "max"

stage_arg: op_section | stage_expr
stage_expr: "let" IDENT "=" stage_expr ";" stage_expr
          | "if" stage_expr "then" stage_expr "else" stage_expr
          | or_expr
op_section: section_op unary_expr
section_op: "==" | "!=" | "<=" | ">=" | "<" | ">" | "+" | "-" | "*" | "/" | "%"

or_expr: and_expr ("||" and_expr)*
and_expr: eq_expr ("&&" eq_expr)*
eq_expr: rel_expr (("==" | "!=") rel_expr)*
rel_expr: range_expr (("<=" | ">=" | "<" | ">") range_expr)*
range_expr: add_expr (".." add_expr)?
add_expr: mul_expr (("+" | "-") mul_expr)*
mul_expr: unary_expr (("*" | "/" | "%") unary_expr)*
unary_expr: ("!" | "-") unary_expr | postfix_expr
postfix_expr: primary_expr postfix_op*
postfix_op: "[" expr "]"
          | "." IDENT
          | DOT_INDEX
          | "." INT_LIT
          | "?"

arg_list: expr ("," expr)*
map_entry: expr ":" expr
match_arm: match_pat "=>" expr
match_pat: "_"
         | IDENT ("(" pat_bind ("," pat_bind)* ")")?
pat_bind: "_" | IDENT

primary_expr: FLOAT_LIT
            | INT_LIT
            | "true"
            | "false"
            | STR_LIT
            | "_"
            | "match" expr "{" match_arm ("," match_arm)* "}"
            | IDENT ("(" arg_list? ")")?
            | "[" arg_list? "]"
            | "{" ":" "}"
            | "{" map_entry ("," map_entry)* "}"
            | "(" expr ")"
            | "(" expr "," expr ("," expr)* ")"

DOT_INDEX: /\.[0-9]+/
FLOAT_LIT: /[0-9]+\.[0-9]+/
INT_LIT: /[0-9]+/
STR_LIT: /"([^"\\\r\n]|\\["\\ntr0])*"/
IDENT: /[A-Za-z][A-Za-z0-9_]*|_[A-Za-z0-9_]+/

%ignore /[ \t\r\n]+/
%ignore /\/\/[^\n]*/
)LARK";

} // namespace

std::string_view export_cai_grammar(GrammarFormat fmt) noexcept {
    return (fmt == GrammarFormat::Gbnf) ? kCaiV05Gbnf : kCaiV05Lark;
}

} // namespace cai
