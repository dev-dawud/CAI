---
name: cai
description: Write and verify statically typed CAI v0.4 modules and transpile them to C++20 with fused pipelines and header interop.
---

# CAI v0.4 agent guide

Use this guide to write, repair and transpile `.cai` modules. The first section is shared with the language specification.

---

## 1. Agent cheatsheet

```text
CAI v0.4 (// comments, expressions only, no blocks, return, lambdas or trailing ';')
Types int float bool str [T] (A,B). No coercions. [] needs context.
Ops + (int/float/str) - * / % == != < <= > >= && || !
fn sq(x:int)int = x*x
fn inc(a:int)int req a>0 ens _>0 = a+1
Optional bool req then ens (_ = result).
let x = e; body
if c then a else b
type Point = { x:float, y:float }
Point(1.0,2.0).x (positional, no cycles)
Tuples (a,b) (no destructuring), t.0, t.0.1, t.0.x. Value equality == !=
extern "<cmath>" fn root(x:float)float = "std::sqrt" req x>=0.0
Or "util.hpp". Optional symbol before contracts, no body.
a..b excludes b. len(x). Checked 0-based xs[i], s[i] (one-byte str).
sub(s,start,end) excludes end (bytes). split(s,sep) keeps empty fields, sep nonempty.
join(xs,sep), contains(s,needle), to_str(x) for int/float/bool/str
Pipes on [T], a..b or str. _ = element.
xs | filter >0 | map *2 | sum
xs | fold((0,0)) (acc.0+_,acc.1+1)
Stages filter P, map E. Terminals any P, all P, sum, count, min, max, fold(init) expr
map -1 subtracts 1. map (-_) negates.
test inc: 1 => 2; 2 => 3
test sq(2)==4
```

---

## 2. Verify, repair and run

1. Run `cai check file.cai --ai-json`. This checks syntax, types and contracts statically without invoking C++. Success returns `"ok":true` and elapsed `ms`.
2. On failure, read each `code`, `line`, `col`, `got`, `want` and `hint`. Fix the earliest cause and check again. Up to five diagnostics appear per pass, with `omitted` for the rest.
3. Run `cai cpp file.cai -o out.cpp` for library code. Add `--with-tests` to generate a test runner. Compile and execute it to check runtime contracts, native headers and the embedded tests.

```powershell
cai cpp file.cai --with-tests -o out.cpp
cl /nologo /std:c++20 /EHsc /W4 /WX /permissive- out.cpp /Fe:run_tests.exe
.\run_tests.exe
```

With GCC or Clang, use `g++ -std=c++20 out.cpp -o run_tests && ./run_tests` or the equivalent `clang++` command.

---

## 3. Syntax and repair rules

- An ordinary `fn` ends in `= expr`. No statement blocks, `return`, assignment or trailing semicolon. Use `;` between a `let` initializer and its body, or between grouped test cases.
- Optional `req` precedes optional `ens`. Use `==` for equality. `req` throws `std::invalid_argument` and `ens` throws `std::logic_error`. In `ens`, `_` is the result until a nested pipeline binds its element.
- Only a `type` declaration uses braces. Supply all fields positionally in declaration order. Structs cannot form cycles, even through tuples and lists. No named arguments or methods.
- Bind tuples to one name with `let t = ...;` and read `t.0`, `t.1.x` or `t.0.1`. No destructuring, singleton tuples or trailing commas. An empty list needs context from a declaration, argument, branch or comparison.
- Use `&&`, `||` and `!`. Keep `int` and `float` separate. Concatenate strings with `+`. Convert scalars explicitly with `to_str`. It renders `3.0` as `"3"`, both signs of zero as `"0"` and booleans in lowercase.
- Use `sub(s,a,b)` for a checked substring. Indexing uses zero-based byte offsets on `str`. A range mapped through `s[_]` produces `[str]`. `split` keeps empty fields and requires a nonempty separator. `join([],sep)` is `""` and `contains(s,"")` is true.
- Use `a..b`, pipelines or named recursive helpers instead of loops and lambdas. Parenthesize pipelines inside binary expressions, as in `(xs | sum) + 1`. Use `filter _ > n+1` for a compound right-hand side.
- `fold(init) expr` is terminal. Put only the initializer inside the first parentheses. In the body, `acc` has the initializer type and `_` is the element. `sum`, `count`, `min` and `max` take no arguments. Guard empty sequences before `min` or `max`.
- An `extern` accepts an optional `= "namespace::symbol"` before contracts and has no body. Use system headers such as `"<algorithm>"` or clean relative paths such as `"sub/helper.hpp"`. Omit template arguments, parentheses and C++ keywords from symbols. A symbol defaults to the declared name. Use only trusted headers available to the native compiler.

## 4. Example

```cai
type Frame = { name:str, seconds:int }
extern "<algorithm>" fn cap(x:int,lo:int,hi:int)int = "std::clamp"
  req lo<=hi ens _>=lo && _<=hi

fn preview(f:Frame)(str,int) = (f.name,cap(f.seconds,1,30))
fn caption(f:Frame)str = let p = preview(f); p.0+" "+to_str(p.1)+"s"

test caption(Frame("intro",45)) == "intro 30s"
test preview(Frame("credits",0)).1 == 1
```
