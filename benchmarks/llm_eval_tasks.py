#!/usr/bin/env python3
"""
10 Unseen Evaluation Tasks (E01-E10) for the CAI v0.2 vs. C++20 LLM Repair-Loop Benchmark.

Design guarantees:
  - Zero overlap with the static token corpus in benchmarks/corpus/ (01..10) or SPEC.md examples.
  - Covers float pipelines, recursion, string pipelines, half-open a..b ranges, edge-case empty
    containers, 64-bit integer overflow traps, multi-function helpers, and precondition contracts.
  - Both CAI (after `cai cpp` transpilation without LLM tests) and C++20 are verified against the
    EXACT SAME hidden C++20 `int main()` test suite, including runtime checks that violated
    preconditions throw `std::invalid_argument`.
"""

from __future__ import annotations

from dataclasses import dataclass


@dataclass(frozen=True)
class EvalTask:
    task_id: str
    title: str
    description: str
    precondition_note: str  # Empty string if the function has no precondition contract
    cai_signature: str
    cpp_signature: str
    hidden_test_cpp_main: str
    mock_cai_turns: tuple[str, ...]
    mock_cpp_turns: tuple[str, ...]


EVAL_TASKS: tuple[EvalTask, ...] = (
    # -------------------------------------------------------------------------
    # E01: Float pipeline + division + precondition contract
    # -------------------------------------------------------------------------
    EvalTask(
        task_id="E01_harmonic_threshold_count",
        title="Count Reciprocals Above Cutoff",
        description=(
            "Given a list of floating-point numbers `xs` and a threshold `cutoff`, ignore any "
            "element `x <= 0.0`, compute the reciprocal `1.0 / x` for each strictly positive "
            "element `x > 0.0`, and return how many of those reciprocals are `>= cutoff`."
        ),
        precondition_note=(
            "Precondition: `cutoff > 0.0`. "
            "(In CAI: enforce via `req cutoff > 0.0`. "
            "In C++20: throw `std::invalid_argument` if `cutoff <= 0.0`; do NOT use `assert`.)"
        ),
        cai_signature="fn count_recip_ge(xs:[float], cutoff:float)int",
        cpp_signature="std::int64_t count_recip_ge(const std::vector<double>& xs, double cutoff)",
        hidden_test_cpp_main=r"""
int main() {
    if (count_recip_ge(std::vector<double>{0.2, 0.5, 2.0, -1.0, 0.0, 0.25}, 2.0) != 3) {
        std::cerr << "[FAIL] E01: expected 3 reciprocals >= 2.0\n";
        return 1;
    }
    if (count_recip_ge(std::vector<double>{}, 1.5) != 0) {
        std::cerr << "[FAIL] E01: empty list expected 0\n";
        return 1;
    }
    if (count_recip_ge(std::vector<double>{-5.0, 0.0}, 0.1) != 0) {
        std::cerr << "[FAIL] E01: non-positive elements must be ignored\n";
        return 1;
    }
    bool threw = false;
    try {
        (void)count_recip_ge(std::vector<double>{1.0}, 0.0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    if (!threw) {
        std::cerr << "[FAIL] E01: cutoff <= 0.0 must throw std::invalid_argument\n";
        return 1;
    }
    return 0;
}
""",
        # Mock Turn 1: OOD 'flt' type keyword -> Turn 2: repaired 'float'
        mock_cai_turns=(
            "fn count_recip_ge(xs:[flt], cutoff:flt)int\n"
            "  req cutoff > 0.0\n"
            "  = xs | filter >0.0 | map 1.0 / _ | filter >=cutoff | count",
            "fn count_recip_ge(xs:[float], cutoff:float)int\n"
            "  req cutoff > 0.0\n"
            "  = xs | filter >0.0 | map 1.0 / _ | filter >=cutoff | count",
        ),
        # Mock Turn 1: missing #include <stdexcept> -> Turn 2: repaired headers
        mock_cpp_turns=(
            "#include <cstdint>\n#include <vector>\n\n"
            "std::int64_t count_recip_ge(const std::vector<double>& xs, double cutoff) {\n"
            "    if (cutoff <= 0.0) throw std::invalid_argument(\"cutoff\");\n"
            "    std::int64_t c = 0;\n"
            "    for (double x : xs) {\n"
            "        if (x > 0.0 && (1.0 / x) >= cutoff) ++c;\n"
            "    }\n"
            "    return c;\n"
            "}",
            "#include <cstdint>\n#include <stdexcept>\n#include <vector>\n\n"
            "std::int64_t count_recip_ge(const std::vector<double>& xs, double cutoff) {\n"
            "    if (cutoff <= 0.0) throw std::invalid_argument(\"cutoff\");\n"
            "    std::int64_t c = 0;\n"
            "    for (double x : xs) {\n"
            "        if (x > 0.0 && (1.0 / x) >= cutoff) ++c;\n"
            "    }\n"
            "    return c;\n"
            "}",
        ),
    ),
    # -------------------------------------------------------------------------
    # E02: Two-argument recursion + modulo + compound precondition
    # -------------------------------------------------------------------------
    EvalTask(
        task_id="E02_gcd_euclid",
        title="Greatest Common Divisor (Euclid)",
        description=(
            "Compute the greatest common divisor of two non-negative 64-bit integers `a` and `b` "
            "(not both zero). Note that `gcd(a, 0) == a` and `gcd(0, b) == b`."
        ),
        precondition_note=(
            "Precondition: `a >= 0 && b >= 0 && (a > 0 || b > 0)`. "
            "(In CAI: enforce via `req`. In C++20: throw `std::invalid_argument` if violated; do NOT use `assert`.)"
        ),
        cai_signature="fn gcd(a:int, b:int)int",
        cpp_signature="std::int64_t gcd(std::int64_t a, std::int64_t b)",
        hidden_test_cpp_main=r"""
int main() {
    if (gcd(48, 18) != 6) { std::cerr << "[FAIL] E02: gcd(48,18)\n"; return 1; }
    if (gcd(0, 7) != 7)   { std::cerr << "[FAIL] E02: gcd(0,7)\n"; return 1; }
    if (gcd(7, 0) != 7)   { std::cerr << "[FAIL] E02: gcd(7,0)\n"; return 1; }
    if (gcd(1000000007LL, 1000000009LL) != 1) { std::cerr << "[FAIL] E02: coprime large\n"; return 1; }
    for (auto [bad_a, bad_b] : std::vector<std::pair<std::int64_t, std::int64_t>>{{0, 0}, {-4, 2}, {4, -2}}) {
        bool threw = false;
        try { (void)gcd(bad_a, bad_b); } catch (const std::invalid_argument&) { threw = true; }
        if (!threw) { std::cerr << "[FAIL] E02: invalid input must throw std::invalid_argument\n"; return 1; }
    }
    return 0;
}
""",
        mock_cai_turns=(
            "fn gcd_step(a:int, b:int)int = if b == 0 then a else gcd_step(b, a % b)\n\n"
            "fn gcd(a:int, b:int)int\n"
            "  req a >= 0 && b >= 0 && (a > 0 || b > 0)\n"
            "  = gcd_step(a, b)",
        ),
        mock_cpp_turns=(
            "#include <cstdint>\n#include <stdexcept>\n\n"
            "std::int64_t gcd(std::int64_t a, std::int64_t b) {\n"
            "    if (a < 0 || b < 0 || (a == 0 && b == 0)) throw std::invalid_argument(\"gcd\");\n"
            "    while (b != 0) {\n"
            "        std::int64_t t = a % b;\n"
            "        a = b;\n"
            "        b = t;\n"
            "    }\n"
            "    return a;\n"
            "}",
        ),
    ),
    # -------------------------------------------------------------------------
    # E03: Direct str pipeline + compound boolean OR
    # -------------------------------------------------------------------------
    EvalTask(
        task_id="E03_vowel_count",
        title="Count Lowercase ASCII Vowels",
        description=(
            "Count how many lowercase ASCII vowels (`\"a\"`, `\"e\"`, `\"i\"`, `\"o\"`, `\"u\"`) "
            "appear in string `s`. Uppercase letters must NOT be counted."
        ),
        precondition_note="",
        cai_signature="fn count_vowels(s:str)int",
        cpp_signature="std::int64_t count_vowels(const std::string& s)",
        hidden_test_cpp_main=r"""
int main() {
    if (count_vowels("education") != 5) { std::cerr << "[FAIL] E03: education\n"; return 1; }
    if (count_vowels("rhythm") != 0)    { std::cerr << "[FAIL] E03: rhythm\n"; return 1; }
    if (count_vowels("") != 0)          { std::cerr << "[FAIL] E03: empty\n"; return 1; }
    if (count_vowels("aeiouAEIOU") != 5){ std::cerr << "[FAIL] E03: uppercase must not count\n"; return 1; }
    return 0;
}
""",
        # Mock Turn 1: OOD parenthesized stage filter(== "a") -> Turn 2: paren-free stage with _
        mock_cai_turns=(
            'fn count_vowels(s:str)int = s | filter(== "a") | count',
            'fn count_vowels(s:str)int\n'
            '  = s | filter _ == "a" || _ == "e" || _ == "i" || _ == "o" || _ == "u" | count',
        ),
        # Mock Turn 1: char == "a" pointer comparison error -> Turn 2: char literal 'a'
        mock_cpp_turns=(
            '#include <cstdint>\n#include <string>\n\n'
            'std::int64_t count_vowels(const std::string& s) {\n'
            '    std::int64_t cnt = 0;\n'
            '    for (char c : s) {\n'
            '        if (c == "a" || c == "e" || c == "i" || c == "o" || c == "u") ++cnt;\n'
            '    }\n'
            '    return cnt;\n'
            '}',
            "#include <cstdint>\n#include <string>\n\n"
            "std::int64_t count_vowels(const std::string& s) {\n"
            "    std::int64_t cnt = 0;\n"
            "    for (char c : s) {\n"
            "        if (c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u') ++cnt;\n"
            "    }\n"
            "    return cnt;\n"
            "}",
        ),
    ),
    # -------------------------------------------------------------------------
    # E04: Range 0..len(s)/2 + all quantifier + string indexing
    # -------------------------------------------------------------------------
    EvalTask(
        task_id="E04_is_palindrome_str",
        title="Case-Sensitive Palindrome Check",
        description=(
            "Return `true` if and only if string `s` reads identically forwards and backwards "
            "(case-sensitive). Empty and 1-character strings are palindromes."
        ),
        precondition_note="",
        cai_signature="fn is_palindrome(s:str)bool",
        cpp_signature="bool is_palindrome(const std::string& s)",
        hidden_test_cpp_main=r"""
int main() {
    if (!is_palindrome(""))        { std::cerr << "[FAIL] E04: empty\n"; return 1; }
    if (!is_palindrome("x"))       { std::cerr << "[FAIL] E04: single\n"; return 1; }
    if (!is_palindrome("abba"))    { std::cerr << "[FAIL] E04: abba\n"; return 1; }
    if (!is_palindrome("racecar")) { std::cerr << "[FAIL] E04: racecar\n"; return 1; }
    if (is_palindrome("abc"))      { std::cerr << "[FAIL] E04: abc\n"; return 1; }
    if (is_palindrome("Abba"))     { std::cerr << "[FAIL] E04: Abba case-sensitive\n"; return 1; }
    return 0;
}
""",
        mock_cai_turns=(
            "fn is_palindrome(s:str)bool\n"
            "  = let n = len(s); 0..n / 2 | all s[_] == s[n - 1 - _]",
        ),
        mock_cpp_turns=(
            "#include <cstddef>\n#include <string>\n\n"
            "bool is_palindrome(const std::string& s) {\n"
            "    for (std::size_t i = 0; i < s.size() / 2; ++i) {\n"
            "        if (s[i] != s[s.size() - 1 - i]) return false;\n"
            "    }\n"
            "    return true;\n"
            "}",
        ),
    ),
    # -------------------------------------------------------------------------
    # E05: Strictly increasing list (classic C++ unsigned size_t - 1 trap!)
    # -------------------------------------------------------------------------
    EvalTask(
        task_id="E05_strictly_increasing",
        title="Strictly Increasing Sequence",
        description=(
            "Return `true` if and only if every adjacent pair in `xs` satisfies "
            "`xs[i - 1] < xs[i]` (equal adjacent values return `false`). "
            "Lists with 0 or 1 elements return `true`."
        ),
        precondition_note="",
        cai_signature="fn is_strictly_inc(xs:[int])bool",
        cpp_signature="bool is_strictly_inc(const std::vector<std::int64_t>& xs)",
        hidden_test_cpp_main=r"""
int main() {
    if (!is_strictly_inc(std::vector<std::int64_t>{}))           { std::cerr << "[FAIL] E05: empty\n"; return 1; }
    if (!is_strictly_inc(std::vector<std::int64_t>{42}))         { std::cerr << "[FAIL] E05: singleton\n"; return 1; }
    if (!is_strictly_inc(std::vector<std::int64_t>{-5, 0, 3, 9})){ std::cerr << "[FAIL] E05: valid inc\n"; return 1; }
    if (is_strictly_inc(std::vector<std::int64_t>{1, 2, 2, 3}))  { std::cerr << "[FAIL] E05: duplicate not strict\n"; return 1; }
    if (is_strictly_inc(std::vector<std::int64_t>{5, 4}))        { std::cerr << "[FAIL] E05: decreasing\n"; return 1; }
    return 0;
}
""",
        # Mock Turn 1: legacy v0.1 range(1, len(xs)) -> Turn 2: 1..len(xs) via migration hint
        mock_cai_turns=(
            "fn is_strictly_inc(xs:[int])bool = range(1, len(xs)) | all xs[_ - 1] < xs[_]",
            "fn is_strictly_inc(xs:[int])bool = 1..len(xs) | all xs[_ - 1] < xs[_]",
        ),
        # Mock Turn 1: classic xs.size() - 1 unsigned underflow on empty {} -> Turn 2: i + 1 < xs.size()
        mock_cpp_turns=(
            "#include <cstddef>\n#include <cstdint>\n#include <vector>\n\n"
            "bool is_strictly_inc(const std::vector<std::int64_t>& xs) {\n"
            "    for (std::size_t i = 0; i < xs.size() - 1; ++i) {\n"
            "        if (xs[i] >= xs[i + 1]) return false;\n"
            "    }\n"
            "    return xs.empty() ? false : true;\n"
            "}",
            "#include <cstddef>\n#include <cstdint>\n#include <vector>\n\n"
            "bool is_strictly_inc(const std::vector<std::int64_t>& xs) {\n"
            "    for (std::size_t i = 1; i < xs.size(); ++i) {\n"
            "        if (xs[i - 1] >= xs[i]) return false;\n"
            "    }\n"
            "    return true;\n"
            "}",
        ),
    ),
    # -------------------------------------------------------------------------
    # E06: Piecewise progressive tax sum (nested if/then/else in map + contract)
    # -------------------------------------------------------------------------
    EvalTask(
        task_id="E06_piecewise_tax_sum",
        title="Piecewise Progressive Tax Sum",
        description=(
            "Given integer incomes `xs` and a tax-free allowance `exempt`, compute each item's "
            "tax using integer division: if `x <= exempt`, tax is `0`; else if `x <= exempt * 2`, "
            "tax is `(x - exempt) / 10`; otherwise tax is `(exempt / 10) + (x - exempt * 2) / 5`. "
            "Return the sum of taxes across `xs`."
        ),
        precondition_note=(
            "Precondition: `exempt >= 0`. "
            "(In CAI: enforce via `req exempt >= 0`. "
            "In C++20: throw `std::invalid_argument` if `exempt < 0`; do NOT use `assert`.)"
        ),
        cai_signature="fn total_tax(xs:[int], exempt:int)int",
        cpp_signature="std::int64_t total_tax(const std::vector<std::int64_t>& xs, std::int64_t exempt)",
        hidden_test_cpp_main=r"""
int main() {
    if (total_tax(std::vector<std::int64_t>{500, 1000, 1500, 3000}, 1000) != 350) {
        std::cerr << "[FAIL] E06: expected 350\n";
        return 1;
    }
    if (total_tax(std::vector<std::int64_t>{}, 1000) != 0) {
        std::cerr << "[FAIL] E06: empty expected 0\n";
        return 1;
    }
    if (total_tax(std::vector<std::int64_t>{100, 200}, 0) != 60) {
        std::cerr << "[FAIL] E06: exempt=0 expected 60\n";
        return 1;
    }
    bool threw = false;
    try { (void)total_tax(std::vector<std::int64_t>{100}, -1); }
    catch (const std::invalid_argument&) { threw = true; }
    if (!threw) {
        std::cerr << "[FAIL] E06: exempt < 0 must throw std::invalid_argument\n";
        return 1;
    }
    return 0;
}
""",
        mock_cai_turns=(
            "fn total_tax(xs:[int], exempt:int)int\n"
            "  req exempt >= 0\n"
            "  = xs | map if _ <= exempt then 0 else if _ <= exempt * 2 then (_ - exempt) / 10 "
            "else exempt / 10 + (_ - exempt * 2) / 5 | sum",
        ),
        mock_cpp_turns=(
            "#include <cstdint>\n#include <stdexcept>\n#include <vector>\n\n"
            "std::int64_t total_tax(const std::vector<std::int64_t>& xs, std::int64_t exempt) {\n"
            "    if (exempt < 0) throw std::invalid_argument(\"exempt\");\n"
            "    std::int64_t sum = 0;\n"
            "    for (std::int64_t x : xs) {\n"
            "        if (x <= exempt) continue;\n"
            "        if (x <= exempt * 2) sum += (x - exempt) / 10;\n"
            "        else sum += (exempt / 10) + (x - exempt * 2) / 5;\n"
            "    }\n"
            "    return sum;\n"
            "}",
        ),
    ),
    # -------------------------------------------------------------------------
    # E07: Shifted minimum positive with fallback (tests map -offset & empty min guard)
    # -------------------------------------------------------------------------
    EvalTask(
        task_id="E07_min_positive_or_default",
        title="Minimum Shifted Positive Value with Fallback",
        description=(
            "Subtract `offset` from each element in `xs` (`x - offset`), keep only shifted values "
            "strictly greater than `0`, and return the minimum among those positive shifted values. "
            "If no shifted value is `> 0` (including when `xs` is empty), return `fallback`."
        ),
        precondition_note="",
        cai_signature="fn min_shifted_pos(xs:[int], offset:int, fallback:int)int",
        cpp_signature="std::int64_t min_shifted_pos(const std::vector<std::int64_t>& xs, std::int64_t offset, std::int64_t fallback)",
        hidden_test_cpp_main=r"""
int main() {
    if (min_shifted_pos(std::vector<std::int64_t>{10, 4, 7, 2}, 5, -1) != 2) {
        std::cerr << "[FAIL] E07: expected 2\n";
        return 1;
    }
    if (min_shifted_pos(std::vector<std::int64_t>{1, 3, 5}, 5, -99) != -99) {
        std::cerr << "[FAIL] E07: none > 0 expected fallback -99\n";
        return 1;
    }
    if (min_shifted_pos(std::vector<std::int64_t>{}, 0, 42) != 42) {
        std::cerr << "[FAIL] E07: empty expected fallback 42\n";
        return 1;
    }
    return 0;
}
""",
        # Mock Turn 1: unguarded '| min' throws std::runtime_error on empty filtered list -> Turn 2: guarded with 'let'
        mock_cai_turns=(
            "fn min_shifted_pos(xs:[int], offset:int, fallback:int)int\n"
            "  = xs | map -offset | filter >0 | min",
            "fn min_shifted_pos(xs:[int], offset:int, fallback:int)int\n"
            "  = let pos = xs | map -offset | filter >0;\n"
            "    if len(pos) == 0 then fallback else (pos | min)",
        ),
        # Mock Turn 1: uses std::min without #include <algorithm> -> Turn 2: includes <algorithm>
        mock_cpp_turns=(
            "#include <cstdint>\n#include <vector>\n\n"
            "std::int64_t min_shifted_pos(const std::vector<std::int64_t>& xs, std::int64_t offset, std::int64_t fallback) {\n"
            "    bool found = false;\n"
            "    std::int64_t best = 0;\n"
            "    for (std::int64_t x : xs) {\n"
            "        std::int64_t s = x - offset;\n"
            "        if (s > 0) {\n"
            "            best = found ? std::min(best, s) : s;\n"
            "            found = true;\n"
            "        }\n"
            "    }\n"
            "    return found ? best : fallback;\n"
            "}",
            "#include <algorithm>\n#include <cstdint>\n#include <vector>\n\n"
            "std::int64_t min_shifted_pos(const std::vector<std::int64_t>& xs, std::int64_t offset, std::int64_t fallback) {\n"
            "    bool found = false;\n"
            "    std::int64_t best = 0;\n"
            "    for (std::int64_t x : xs) {\n"
            "        std::int64_t s = x - offset;\n"
            "        if (s > 0) {\n"
            "            best = found ? std::min(best, s) : s;\n"
            "            found = true;\n"
            "        }\n"
            "    }\n"
            "    return found ? best : fallback;\n"
            "}",
        ),
    ),
    # -------------------------------------------------------------------------
    # E08: Polynomial evaluation (Horner's rule / multi-function helper in CAI)
    # -------------------------------------------------------------------------
    EvalTask(
        task_id="E08_polynomial_horner",
        title="Polynomial Evaluation (Descending Coefficients)",
        description=(
            "Evaluate a polynomial with integer coefficients `coeffs` at integer `x`, where "
            "`coeffs[0]` is the highest-degree term and `coeffs[len(coeffs) - 1]` is the constant "
            "term (e.g. `[2, -3, 1]` at `x = 4` evaluates `2*4^2 - 3*4 + 1 = 21`). "
            "An empty `coeffs` list evaluates to `0`."
        ),
        precondition_note="",
        cai_signature="fn eval_poly(coeffs:[int], x:int)int",
        cpp_signature="std::int64_t eval_poly(const std::vector<std::int64_t>& coeffs, std::int64_t x)",
        hidden_test_cpp_main=r"""
int main() {
    if (eval_poly(std::vector<std::int64_t>{2, -3, 1}, 4) != 21) { std::cerr << "[FAIL] E08: [2,-3,1]@4\n"; return 1; }
    if (eval_poly(std::vector<std::int64_t>{}, 5) != 0)          { std::cerr << "[FAIL] E08: empty\n"; return 1; }
    if (eval_poly(std::vector<std::int64_t>{7}, 99) != 7)        { std::cerr << "[FAIL] E08: constant\n"; return 1; }
    if (eval_poly(std::vector<std::int64_t>{1, 0, 0, -1}, -2) != -9) { std::cerr << "[FAIL] E08: negative x\n"; return 1; }
    return 0;
}
""",
        mock_cai_turns=(
            "fn horner_step(cs:[int], x:int, i:int, acc:int)int\n"
            "  = if i >= len(cs) then acc else horner_step(cs, x, i + 1, acc * x + cs[i])\n\n"
            "fn eval_poly(coeffs:[int], x:int)int = horner_step(coeffs, x, 0, 0)",
        ),
        mock_cpp_turns=(
            "#include <cstdint>\n#include <vector>\n\n"
            "std::int64_t eval_poly(const std::vector<std::int64_t>& coeffs, std::int64_t x) {\n"
            "    std::int64_t acc = 0;\n"
            "    for (std::int64_t c : coeffs) {\n"
            "        acc = acc * x + c;\n"
            "    }\n"
            "    return acc;\n"
            "}",
        ),
    ),
    # -------------------------------------------------------------------------
    # E09: Extract digit characters as [str] list (str -> [str] filter pipeline)
    # -------------------------------------------------------------------------
    EvalTask(
        task_id="E09_extract_digits",
        title="Extract ASCII Digit Characters",
        description=(
            "Given a string `s`, return a list of 1-character strings containing only the ASCII "
            "digit characters (`\"0\"` through `\"9\"`) from `s` in their original order."
        ),
        precondition_note="",
        cai_signature="fn extract_digits(s:str)[str]",
        cpp_signature="std::vector<std::string> extract_digits(const std::string& s)",
        hidden_test_cpp_main=r"""
int main() {
    const std::vector<std::string> got = extract_digits("a1b20c9!");
    const std::vector<std::string> want{"1", "2", "0", "9"};
    if (got != want) { std::cerr << "[FAIL] E09: a1b20c9!\n"; return 1; }
    if (!extract_digits("hello").empty()) { std::cerr << "[FAIL] E09: no digits\n"; return 1; }
    if (!extract_digits("").empty())      { std::cerr << "[FAIL] E09: empty\n"; return 1; }
    return 0;
}
""",
        mock_cai_turns=(
            'fn extract_digits(s:str)[str] = s | filter _ >= "0" && _ <= "9"',
        ),
        mock_cpp_turns=(
            "#include <string>\n#include <vector>\n\n"
            "std::vector<std::string> extract_digits(const std::string& s) {\n"
            "    std::vector<std::string> out;\n"
            "    for (char c : s) {\n"
            "        if (c >= '0' && c <= '9') out.emplace_back(1, c);\n"
            "    }\n"
            "    return out;\n"
            "}",
        ),
    ),
    # -------------------------------------------------------------------------
    # E10: FizzBuzz weighted score (1..n+1 + divisibility precedence + 64-bit sum)
    # -------------------------------------------------------------------------
    EvalTask(
        task_id="E10_fizzbuzz_score",
        title="Weighted FizzBuzz Sum (64-Bit)",
        description=(
            "For every integer `k` from `1` to `n` inclusive (`0` total if `n == 0`): "
            "if `k` is divisible by `15`, its score is `0`; else if divisible by `3`, its score "
            "is `k * 3`; else if divisible by `5`, its score is `k * 5`; otherwise its score is `k`. "
            "Return the 64-bit sum of scores over `1..n`."
        ),
        precondition_note=(
            "Precondition: `n >= 0`. "
            "(In CAI: enforce via `req n >= 0`. "
            "In C++20: throw `std::invalid_argument` if `n < 0`; do NOT use `assert`.)"
        ),
        cai_signature="fn fb_score(n:int)int",
        cpp_signature="std::int64_t fb_score(std::int64_t n)",
        hidden_test_cpp_main=r"""
int main() {
    if (fb_score(0) != 0)   { std::cerr << "[FAIL] E10: n=0\n"; return 1; }
    if (fb_score(5) != 41)  { std::cerr << "[FAIL] E10: n=5 expected 41\n"; return 1; }
    if (fb_score(15) != 225){ std::cerr << "[FAIL] E10: n=15 expected 225\n"; return 1; }
    if (fb_score(100000) != 10000400011LL) {
        std::cerr << "[FAIL] E10: n=100000 64-bit expected 10000400011\n";
        return 1;
    }
    bool threw = false;
    try { (void)fb_score(-1); } catch (const std::invalid_argument&) { threw = true; }
    if (!threw) { std::cerr << "[FAIL] E10: n < 0 must throw std::invalid_argument\n"; return 1; }
    return 0;
}
""",
        mock_cai_turns=(
            "fn fb_score(n:int)int\n"
            "  req n >= 0\n"
            "  = 1..n + 1 | map if _ % 15 == 0 then 0 else if _ % 3 == 0 then _ * 3 "
            "else if _ % 5 == 0 then _ * 5 else _ | sum",
        ),
        mock_cpp_turns=(
            "#include <cstdint>\n#include <stdexcept>\n\n"
            "std::int64_t fb_score(std::int64_t n) {\n"
            "    if (n < 0) throw std::invalid_argument(\"n\");\n"
            "    std::int64_t total = 0;\n"
            "    for (std::int64_t k = 1; k <= n; ++k) {\n"
            "        if (k % 15 == 0) continue;\n"
            "        else if (k % 3 == 0) total += k * 3;\n"
            "        else if (k % 5 == 0) total += k * 5;\n"
            "        else total += k;\n"
            "    }\n"
            "    return total;\n"
            "}",
        ),
    ),
)
