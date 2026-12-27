# CAI language specification (v0.5)

CAI is a statically typed, expression-only language for generating C++20. A module contains top-level declarations and may import relative `.cai` modules in an acyclic graph. The verifier checks the closed module graph without running user code or invoking a C++ compiler.

---

## 1. Agent cheatsheet

```text
CAI v0.5 (// comments, expressions only, no blocks, return, lambdas or trailing ';')
Types int float bool str [T] {K:V} (A,B) Option[T] Result[T,E]. No coercions; [] {:} None Ok Err need context.
Ops + (int/float/str) - * / % == != < <= > >= && || ! ?
fn sq(x:int)int = x*x
fn inc(a:int)int req a>0 ens _>0 = a+1
Optional bool req then ens (_=return).
let x = e; body
if c then a else b
type Point = { x:float, y:float }
type Tok = Num(int) | Eof
Point(1.0,2.0).x (positional, acyclic). Some None Ok Err, e? propagates.
match t { Num(n) => n, _ => 0 }
Tuples (a,b) (no destructuring), t.0, t.0.1, t.0.x. == !=
Maps {:} {k:v} (K int str bool tuple): get has put del keys.
import "sub/mod.cai". fn main(args:[str])int
extern "<cmath>" fn root(x:float)float = "std::sqrt" req x>=0.0
Or "util.hpp", optional symbol.
a..b excludes b. len(x), 0-based xs[i], NUL-safe byte s[i], zip(xs,ys).
sub(s,start,end) excludes end. split(s,sep) keeps empty, sep nonempty.
join(xs,sep), contains(s,pat), to_str(x) (3.0->"3", -0.0->"0", lowercase bool)
parse_int parse_float. Bits: bit_and bit_or bit_xor bit_not shl logical shr 0..64.
Pipes on [T], a..b, str, zip (_=elem).
xs | filter >0 | map *2 | sum
xs | fold((0,0)) (acc.0+_,acc.1+1)
Stages filter P, map E, sort_by K. Terminals any P, all P, find P, sum, count, min, max, fold(init) expr
map -1 subtracts 1, map (-_) negates.
test inc: 1 => 2; 2 => 3
test sq(2)==4
```

---

## 2. Constructs and types

The Section 1 text block costs **520 tokens** in `o200k_base` and **518 tokens** in `cl100k_base` with `tiktoken` 0.14.0. The count excludes Markdown fences and surrounding whitespace. The agent guide uses the same section byte for byte.

| Construct | Example | Rule |
| --- | --- | --- |
| Import | `import "sub/mod.cai"` | Relative `.cai` path inside the root directory. Acyclic DAG; flat namespace with transitive visibility. |
| Function | `fn twice(x:int)int = x+x` | A single expression follows `=`. Parameters and result have explicit types. Direct self-tail calls optimize to loops (TCO). |
| CLI entry | `fn main(args:[str])int = 0` | Root-module-only entrypoint receiving `argv[1..argc]` and returning the process exit code. |
| Contracts | `req x>=0 ens _>=0` | Optional boolean checks, in this order. The outer `_` in `ens` is the result. |
| Binding | `let y = twice(x); y+1` | Immutable. The initializer sees the previous scope. Shadowing is local. |
| Conditional | `if ok then a else b` | The condition is boolean and the branches have identical types. |
| Match | `match t { Num(n) => n, _ => 0 }` | Expression-oriented, exhaustive 1-level variant match on sum types, `Option[T]` and `Result[T, E]`. |
| Propagation | `parse_int(s)? + 1` | Postfix `?` unwraps `Some`/`Ok` or early-returns `None`/`Err` in `Option`/`Result`-returning functions. |
| List | `[1,2]`, `[]` | Homogeneous `[T]`. Empty lists require a type context. |
| Map | `{"a":1}`, `{:}` | Ordered value map `{K:V}` (`std::map`). `K` is `int`, `str`, `bool` or tuples thereof. |
| Range | `0..len(xs)` | Half-open, empty for reversed or equal bounds. |
| Struct | `type Point = { x:float, y:float }` | Immutable named aggregate. `Point(1.0,2.0).x` selects a field. |
| Sum type | `type Tok = Num(int) \| Eof` | Tagged union with globally unique positional or nullary variant constructors. |
| Option / Result | `Some(1)`, `None`, `Ok(1)`, `Err("e")` | Built-in `Option[T]` (`std::optional<T>`) and `Result[T, E]` (supports `Result[T, T]`). |
| Tuple | `(Point(1.0,2.0),true)` | An anonymous product of type `(Point,bool)`. Select with `t.0.x` or `t.1`. |
| External function | `extern "lib.hpp" fn origin()Point` | Header declaration with optional C++ name and contracts. |
| Grouped test | `test twice: 1 => 2; 2 => 4` | Separate arguments with commas and cases with semicolons. Use `()` for zero arguments. |
| Expression test | `test twice(3)==6` | Must be boolean. `cpp --with-tests` emits a runner over root-module tests. |

### Value semantics & Tail-Call Optimization

`int`, `float`, `bool` and `str` map to `std::int64_t`, `double`, `bool` and `std::string`. There are no implicit numeric or string conversions. `[T]` maps to `std::vector<T>`, `{K:V}` maps to `std::map<K, V>`, `Option[T]` maps to `std::optional<T>`, and `Result[T, E]` maps to `std::variant<cai_ok<T>, cai_err<E>>`. The C++ backend passes scalars by value, other parameters by const reference and returns results by value.

A struct has 1 to 128 distinct fields. A sum type has 1 to 128 variants whose constructor names are globally unique across the module graph and cannot be shadowed by parameters, `let` bindings, or `match` bindings. Type declarations may refer forward across declarations. The dependency graph must remain strictly acyclic across structs, sum types, lists, maps, tuples, `Option` and `Result`. For trees or recursive structures, use a flat `[Node]` arena with `int` indices.

Map keys `K` must be `int`, `str`, `bool`, or tuples thereof (`float` is forbidden as a map key because IEEE-754 `NaN` breaks strict weak ordering). Non-empty map literals insert entries left to right (`insert_or_assign`, last dynamic key wins) and reject duplicate constant literal keys at compile time.

Tuples contain 2 to 128 elements. `(x)` groups an expression. There is no unit type, singleton tuple, trailing comma or destructuring. Lists, maps, structs, sum types, `Option`, `Result` and tuples support componentwise `==` and `!=` on matching concrete types only.

Direct self-recursion in tail position (`let` body, `if/then/else` branches, and `match` arm bodies) automatically lowers to a C++20 `while (true)` loop with simultaneous temporary parameter updates and zero-copy loop-invariant `const T&` parameters. `req` runs at the top of every iteration; `ens` evaluates once on the final return value against the original entry parameters.

Names for types, variants, ordinary functions and external functions must be distinct and cannot replace builtins. The backend sanitizes C++ keywords, reserved identifiers and user names beginning with `cai_`. Generated names use disjoint prefixes for user identifiers (`cai_id_`), conflicting fields (`cai_f_`), variant structs (`cai_v_`) and contract wrappers (`cai_ext_`).

---

## 3. Operators (Precedence High $\rightarrow$ Low) & Built-ins

### A. Operator Precedence Table

| Prec. | Category | Operators / Form | Assoc. | Meaning & Types |
| :---: | :--- | :--- | :---: | :--- |
| **1** | Primary / Grouping | `(e)`, `(e1,e2)`, `[e1,e2]`, `{:}`, `{k:v}`, `match`, literals, `id`, `_` | — | Grouping, literals, exhaustive `match`, identifiers, pipeline placeholder `_` |
| **2** | Postfix | `f(a, b)`, `xs[i]`, `p.x`, `t.0`, `e?` | Left | Call/constructor, field or tuple selection, 0-based `[T]`/`str` indexing, `?` error propagation |
| **3** | Unary Prefix | `-x`, `!x` | Right | Numeric negation (`int`/`float`), logical NOT (`bool`) |
| **4** | Multiplicative | `*`, `/`, `%` | Left | Multiply, divide (`int`/`float`), modulo (`%` on `int`) |
| **5** | Additive | `+`, `-` | Left | Add/subtract (`int`/`float`), string concatenation (`str + str`) |
| **6** | Half-Open Range | `a..b` | None | Half-open integer sequence `[a, b)` (`int .. int -> [int]`; empty if `a >= b`; fuses to `for` loop in pipelines) |
| **7** | Relational | `<`, `<=`, `>`, `>=` | Left | Ordering comparisons (`int`, `float`, `str` $\rightarrow$ `bool`) |
| **8** | Equality | `==`, `!=` | Left | Value equality on matching concrete types (`T == T` $\rightarrow$ `bool`) |
| **9** | Logical AND | `&&` | Left | Short-circuit boolean AND (`bool && bool` $\rightarrow$ `bool`) |
| **10** | Logical OR | `\|\|` | Left | Short-circuit boolean OR (`bool \|\| bool` $\rightarrow$ `bool`) |
| **11** | Pipeline | `\|` | Left | Left-to-right stream fusion (`[T]`, `a..b`, `str`, `zip(a,b)` $\rightarrow$ stages) |
| **12** | Binding / Branch | `let x = e1; e2`, `if c then a else b` | Right | Scoped immutable binding and conditional expression |

### B. Builtins

All string operations use byte lengths, including embedded NUL bytes. An index or substring boundary may split a UTF-8 sequence. String `+` concatenates two `str` values.

| Call | Argument types and result | Semantics |
| --- | --- | --- |
| `len(x)` | `[T]`, `{K:V}` or `str` to `int` | Element count, map entry count, or byte length. |
| `sub(s,start,end)` | `(str,int,int)` to `str` | Copy bytes in `[start,end)`. Require `0 <= start <= end <= len(s)` or throw `std::out_of_range`. |
| `split(s,sep)` | `(str,str)` to `[str]` | Match left to right without overlap. Keep leading, adjacent and trailing empty fields. Empty separator throws `std::invalid_argument`. |
| `join(xs,sep)` | `([str],str)` to `str` | Insert the separator only between elements. Empty list returns `""`. Empty separator is valid. |
| `contains(s,needle)` | `(str,str)` to `bool` | Case-sensitive byte search. Empty needle always matches. |
| `to_str(x)` | `int`, `float`, `bool` or `str` to `str` | Decimal integers, shortest round-trip floating-point output from `std::to_chars`, lowercase booleans and string identity. Both signs of zero format as `"0"`. |
| `parse_int(s)` | `str` to `Option[int]` | Locale-independent base-10 `std::from_chars`. Rejects empty, whitespace, leading `+`, trailing garbage, embedded NUL, and 64-bit overflow. |
| `parse_float(s)` | `str` to `Option[float]` | Locale-independent `std::from_chars`. Rejects empty, whitespace, leading `+`, trailing garbage, underflow, and non-finite `NaN`/`Inf`. Normalizes `-0.0` to `0.0`. |
| `get(m,k)` | `({K:V},K)` to `Option[V]` | Returns `Some(v)` if `k` is present, else `None`. Maps do not support `m[k]`. |
| `has(m,k)` | `({K:V},K)` to `bool` | Returns `true` iff key `k` exists in `m`. |
| `put(m,k,v)` | `({K:V},K,V)` to `{K:V}` | Returns a map with `k` mapped to `v` (`insert_or_assign`). Uses rvalue moves and linear in-place `fold` mutation. |
| `del(m,k)` | `({K:V},K)` to `{K:V}` | Returns a map without key `k` (`erase`). Uses rvalue moves and linear in-place `fold` mutation. |
| `keys(m)` | `{K:V}` to `[K]` | Returns all keys in deterministic ascending order. |
| `zip(xs,ys)` | `([A],[B])` to `[(A,B)]` | Pairs elements up to `min(len(xs), len(ys))`. Fuses to an index loop when used directly as a pipeline source. |
| `bit_and`, `bit_or`, `bit_xor` | `(int,int)` to `int` | 64-bit unsigned bitwise AND, OR, XOR (`std::uint64_t` bit pattern, UB-free). |
| `bit_not(a)` | `int` to `int` | 64-bit bitwise NOT (`~uint64_t`). |
| `shl(a,n)`, `shr(a,n)` | `(int,int)` to `int` | 64-bit left shift and **logical (zero-fill)** right shift. Require `0 <= n < 64` or throw `std::invalid_argument`. |

```cai
test sub("abc",1,1) == ""
test sub("a\0b",1,3) == "\0b"
test split(",a,,",",") == ["","a","",""]
test join([],",") == ""
test contains("a\0b","\0b")
test to_str(-0.0) == "0"
test parse_int("42") == Some(42)
test parse_int("+42") == None
test parse_float("-0.0") == Some(0.0)
test parse_float("nan") == None
test get(put({:},"k",9),"k") == Some(9)
test keys({"b":2,"a":1}) == ["a","b"]
test zip([1,2],["x"]) == [(1,"x")]
test shr(shl(1,63),63) == 1
```

### C. Canonical Pipeline Stages (Strictly Paren-Free)

Pipeline sources may be any `[T]` expression (including `a..b` and `zip(xs, ys)`, both fused with zero intermediate allocation) or a `str` expression (streaming one-byte `str` elements directly). Maps cannot be piped directly; pipe `keys(m) | ...`.

| Stage | Input $\rightarrow$ Output | Example | Semantics |
| :--- | :--- | :--- | :--- |
| `filter <Arg>` | `[T] -> [T]` or `str -> [str]` | `s \| filter == ch` | Keeps elements where `<Arg>` evaluates to `true`. |
| `map <Arg>` | `[T] -> [U]` or `str -> [U]` | `xs \| map _ * 2 + 1` | Transforms each element using `<Arg>`. |
| `sort_by <Arg>` | `[T] -> [T]` or `str -> [str]` | `rs \| sort_by (_.k, _.name)` | Schwartzian `std::stable_sort` barrier. Key `<Arg>` must be `int`, `float`, `str`, `bool`, or tuples thereof (`NaN`s compare equivalent and sort last; `-0.0` equals `+0.0`). |
| `any <Arg>` | `[T] / str -> bool` | `xs \| any <0` | Short-circuits to `true` on first matching element (`false` if empty). |
| `all <Arg>` | `[T] / str -> bool` | `xs \| all >=0` | Short-circuits to `false` on first non-matching element (`true` if empty). |
| `find <Arg>` | `[T] / str -> Option[T]` | `xs \| find >5` | Terminal early-exit search returning `Some(elem)` for the first match or `None`. |
| `sum` | `[int]->int` / `[float]->float` | `1..n + 1 \| sum` | Sum of numeric elements (`0` or `0.0` if empty). |
| `count` | `[T] / str -> int` | `s \| filter == "a" \| count` | Counts elements passing preceding stages (`0` if empty). |
| `min` | `[int]->int` / `[float]->float` | `xs \| min` | Minimum element; throws `std::runtime_error` on empty sequence. |
| `max` | `[int]->int` / `[float]->float` | `xs \| max` | Maximum element; throws `std::runtime_error` on empty sequence. |
| `fold(Init) <Expr>` | `[T] / str -> A` | `xs \| fold({:}) put(acc,_,1)` | Terminal reduction (`acc : A`, `_ : T`). Linear tail `put(acc, k, v)` / `del(acc, k)` on map accumulators lower to alias-safe in-place mutation. |

### D. Multi-file `import`, CLI `fn main`, and C++20 `extern` interop

#### Multi-file `import`
- `import "sub/mod.cai"` loads a relative `.cai` file resolved against the importing file's directory. Paths must end with `.cai`, use `/` separators with `[A-Za-z0-9_./+-]` only, and forbid leading `/`, drive prefixes, `.`, `..`, and escapes outside the entry file's canonical directory (`E_IMPORT`).
- The loader performs a 3-color DFS (max 64 modules, depth 32), rejects import cycles with the cycle chain (`E_IMPORT`), and deduplicates diamond and repeated imports by canonical path.
- Modules share a flat top-level namespace with global name uniqueness (`E_NAME`) and transitive-import-closure visibility. Identical contract-free `extern` declarations across distinct modules deduplicate automatically.
- `cai check` and `cai cpp` statically verify `test` declarations in every imported module under that module's own visibility. `cai cpp --with-tests` emits and runs only the root module's `test` declarations. Diagnostics originating in imported modules include `"file":"rel/path.cai"` in `--ai-json` while preserving the global 5-error cap.

#### CLI entrypoint `fn main(args:[str])int`
- The root module may optionally define `fn main(args:[str])int` (forbidden in imported modules and `extern`).
- `cai cpp app.cai` lowers CAI `main` to `cai_id_main` and emits C++20 `int main(int argc, char* argv[])` passing `argv[1..argc]` (excluding `argv[0]`) as `args` and returning the `int` exit code.
- `cai cpp app.cai --with-tests` suppresses the CLI `argc/argv` wrapper and emits the test runner, allowing inline `test main(["..."]) == 0` unit tests.

#### C++20 header interop (`extern`)

```cai
extern "<cmath>" fn root(x:float)float = "std::sqrt" req x>=0.0 ens _>=0.0
extern "<algorithm>" fn limit(x:int,lo:int,hi:int)int = "std::clamp"
  req lo<=hi ens _>=lo && _<=hi
test root: 9.0 => 3.0
test limit(7,0,4)==4
```

An `extern` has no CAI body. Its optional `= "symbol"` comes before the contracts. Omitting it uses the declared name. Both strings are validated over their full decoded lengths (no embedded NUL).
- `"<cmath>"` selects a system header; `"sub/helper.hpp"` selects a quoted local header (normalized relative to the root directory when declared inside an imported subdirectory). Only `[A-Za-z0-9_./+-]` is allowed; leading `/`, `..` and `//` are forbidden.
- A symbol is an optional leading `::` followed by `::`-separated identifiers matching `[A-Za-z_][A-Za-z0-9_]*`, excluding C++20 keywords, parentheses and template argument lists.
- The backend emits required standard headers and system extern headers first, then `cai_result` helpers, topologically ordered structs and sum types, deduplicated local headers, conditional runtime helpers, CAI forward declarations, `extern` contract wrappers (`cai_ext_<name>`), CAI function definitions, and the optional test runner or CLI `main`.

---

## 4. Deliberately omitted features

- Use expressions instead of statement blocks, `return`, assignment or loops. Braces occur only in `type` structs, `match` arms, and `{K:V}` map types/literals.
- Use `let` bindings, named helpers, tail recursion and pipeline stages. There are no lambdas, methods, `if let`, or local function definitions.
- Use `sub(s,a,b)` for a substring and `get(m,k)` for map lookup. Slice syntax and `m[k]` map indexing are rejected.
- Use `bit_and`, `bit_or`, `bit_xor`, `bit_not`, `shl`, `shr` instead of `&`, `^`, `~`, `<<`, `>>` (`|` is reserved exclusively for pipelines).
- There is no `char`, `null`, user-defined generic type, recursive inline/container value cycle, or implicit coercion.

---

## 5. Formal Grammar & Disambiguation Rules

```ebnf
Program      := Decl* EOF
Decl         := ImportDecl | TypeDecl | FnDecl | ExternDecl | TestDecl
ImportDecl   := "import" STR_LIT
TypeDecl     := "type" IDENT "=" "{" Field ("," Field)* "}"
              | "type" IDENT "=" Variant ("|" Variant)*
Field        := IDENT ":" Type
Variant      := IDENT ("(" Type ("," Type)* ")")?
Signature    := "fn" IDENT "(" ParamList? ")" Type
Contracts    := ("req" Expr)? ("ens" Expr)?
FnDecl       := Signature Contracts "=" Expr
ExternDecl   := "extern" STR_LIT Signature ("=" STR_LIT)? Contracts
ParamList    := Param ("," Param)*
Param        := IDENT ":" Type
Type         := "int" | "float" | "bool" | "str" | IDENT
              | "[" Type "]" | "{" Type ":" Type "}"
              | "Option" "[" Type "]" | "Result" "[" Type "," Type "]"
              | "(" Type "," Type ("," Type)* ")"

TestDecl     := "test" IDENT ":" TestCase (";" TestCase)*
              | "test" Expr
TestCase     := "(" ")" "=>" TestExpr
              | TestExpr ("," TestExpr)* "=>" TestExpr
TestExpr     := IfTestExpr | PipeExpr
IfTestExpr   := "if" TestExpr "then" TestExpr "else" TestExpr

Expr         := LetExpr | IfExpr | PipeExpr
LetExpr      := "let" IDENT "=" Expr ";" Expr
IfExpr       := "if" Expr "then" Expr "else" Expr

PipeExpr     := OrExpr ("|" PipeStage)*
PipeStage    := ("filter" | "map" | "sort_by" | "any" | "all" | "find") StageArg
              | "fold" "(" Expr ")" StageExpr
              | "sum" | "count" | "min" | "max"

StageArg     := OpSection | StageExpr
StageExpr    := "let" IDENT "=" StageExpr ";" StageExpr
              | "if" StageExpr "then" StageExpr "else" StageExpr
              | OrExpr
OpSection    := SectionOp UnaryExpr
SectionOp    := "==" | "!=" | "<" | "<=" | ">" | ">=" | "+" | "-" | "*" | "/" | "%"

OrExpr       := AndExpr ("||" AndExpr)*
AndExpr      := EqExpr ("&&" EqExpr)*
EqExpr       := RelExpr (("==" | "!=") RelExpr)*
RelExpr      := RangeExpr (("<" | "<=" | ">" | ">=") RangeExpr)*
RangeExpr    := AddExpr (".." AddExpr)?
AddExpr      := MulExpr (("+" | "-") MulExpr)*
MulExpr      := UnaryExpr (("*" | "/" | "%") UnaryExpr)*
UnaryExpr    := ("!" | "-") UnaryExpr | PostfixExpr
PostfixExpr  := PrimaryExpr ("[" Expr "]" | "." IDENT | "." INT_LIT | "?")*
ArgList      := Expr ("," Expr)*
MapEntry     := Expr ":" Expr
MatchArm     := MatchPattern "=>" Expr
MatchPattern := "_" | IDENT ("(" (IDENT | "_") ("," (IDENT | "_"))* ")")?
PrimaryExpr  := INT_LIT | FLOAT_LIT | "true" | "false" | STR_LIT
              | "_" | IDENT ("(" ArgList? ")")? | "[" ArgList? "]"
              | "{" ":" "}" | "{" MapEntry ("," MapEntry)* "}"
              | "match" Expr "{" MatchArm ("," MatchArm)* "}"
              | "(" Expr ")" | "(" Expr "," Expr ("," Expr)* ")"
```

### Disambiguation Rules

1. **Lexer Number vs. `..` Disambiguation:** After a postfix dot, digits are always an integer tuple selector. Otherwise, `.` starts a `FLOAT_LIT` only if followed immediately by an ASCII digit (`0–9`).
2. **Grouped `test` vs. Expression `test`:** After `test`, `IDENT ":"` selects a grouped function test. Within `TestCase`, top-level unparenthesized `let` is disallowed so `;` unambiguously separates cases.
3. **Stage Argument Disambiguation (`map -1`, `fold`, `sort_by`, `find`):**
   - Leading `SectionOp` constructs `(_ <SectionOp> <UnaryExpr>)`: `map -1` means `_ - 1`; `map (-_)` negates elements.
   - `fold(init) expr` and `find P` are terminal stages. `sort_by K` is a non-terminal barrier stage.
4. **Postfix `?` & Postconditions (`ens`):** `?` binds at postfix precedence level 2 (`parse_cfg(s)?.host`), evaluates short-circuiting `&&`/`||`/`if` lazily, and triggers `ens` on early `None`/`Err` returns via a single-call IIFE. `?` is forbidden inside `req`/`ens` contracts.
5. **Exhaustive `match` & Placeholder `_`:** Match arms are comma-separated without trailing commas. Wildcard `_` in a match pattern does not bind a variable and preserves any enclosing pipeline or `ens` placeholder `_`.
6. **Contextual Inference:** Empty lists `[]`, empty maps `{:}`, `None`, `Ok(v)` and `Err(e)` infer missing type parameters from declarations, calls, sibling branches, `fold`, or `==`/`!=` peers; ambiguous `let` initializers (`let x = None;`, `let m = {:};`) and ambiguous comparisons (`None == None`, `{:} == {:}`) are rejected with `E_TYPE`.
7. **Declaration boundaries & limits:** Top-level `import`, `type`, `extern`, `fn` or `test` starts the next declaration (no trailing `;`). Nesting depth is capped at 64, chains/fields/tuples/arms at 128, imported modules at 64, and import depth at 32.

---

## 6. Complete example program

```cai
type Token = Num(int) | Word(str) | Eof

fn classify(s:str)Token
  = match parse_int(s) {
      Some(n) => Num(n),
      None => if len(s) == 0 then Eof else Word(s)
    }

fn word_counts(xs:[str]){str:int}
  = xs
    | map classify(_)
    | fold({:}) match _ {
        Word(w) => match get(acc, w) {
          Some(c) => put(acc, w, c + 1),
          None => put(acc, w, 1)
        },
        _ => acc
      }

fn sum_nums(xs:[str])Option[int]
  = Some(xs | map parse_int(_)? | sum)

test word_counts(["a", "42", "b", "a", ""]) == {"a": 2, "b": 1}
test sum_nums(["10", "20"]) == Some(30)
test sum_nums(["10", "bad"]) == None
```
