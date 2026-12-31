#!/usr/bin/env python3
"""Count and verify the frozen v03 and domain v04 corpora without editing historical reports."""

from __future__ import annotations

import argparse
import json
import math
import runpy
import statistics
import subprocess
import sys
from pathlib import Path
from typing import Any

import tiktoken

REPO_ROOT = Path(__file__).resolve().parent.parent
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from benchmarks import llm_eval_tasks_v04 as domain  # noqa: E402
from benchmarks import llm_eval_tasks_v05 as systems  # noqa: E402
from benchmarks import systems_cases  # noqa: E402
from benchmarks.domain_cases import HIDDEN, SAMPLES, SEED, Case, cpp_tests, static_cases  # noqa: E402
from benchmarks.suites import (  # noqa: E402
    BENCH, CORPORA, SUITES, cheatsheet, compiler_revision, normalize_source, report_dir,
    strip_tests_cai, strip_tests_cpp, strip_tests_py, validate_outputs,
)

ENCODINGS = ["o200k_base", "cl100k_base"]

# Frozen verified CAI v0.1 baseline numbers (commit 16d15b9) for transparent v0.1 -> v0.2 delta reporting
V01_BASELINE: dict[str, Any] = {
    "o200k_base": {
        "system_prompt_tokens": 184,
        "totals_full_cai": 822,
        "totals_code_cai": 430,
        "tasks_full_cai": {
            "01_sum_pos_double": (70, 31),
            "02_even_squares_sum": (76, 43),
            "03_factorial": (70, 33),
            "04_clamp_and_count": (92, 48),
            "05_count_in_window": (97, 46),
            "06_max_abs_delta": (88, 53),
            "07_all_bounded_positive": (91, 36),
            "08_collatz_steps": (90, 61),
            "09_dot_product": (73, 41),
            "10_count_char": (75, 38),
        },
    },
    "cl100k_base": {
        "system_prompt_tokens": 184,
        "totals_full_cai": 818,
        "totals_code_cai": 429,
    },
}


def find_cai_binary() -> Path:
    candidates = [
        REPO_ROOT / "build" / "Release" / "cai.exe",
        REPO_ROOT / "build" / "Debug" / "cai.exe",
        REPO_ROOT / "build" / "cai.exe",
        REPO_ROOT / "build" / "cai",
    ]
    for c in candidates:
        if c.is_file():
            return c
    raise FileNotFoundError(
        "Could not locate compiled 'cai' binary under build/. Run 'cmake --build build --config Release' first."
    )


def extract_system_prompt_cheatsheet(suite: str = "v04") -> str:
    return normalize_source(cheatsheet(suite))


def discover_tasks(suite: str = "v03") -> list[str]:
    corpus = CORPORA[suite]
    cai_files = sorted(corpus.glob("*.cai"))
    if not cai_files:
        raise RuntimeError(f"No .cai files found in {corpus}")
    tasks: list[str] = []
    for f in cai_files:
        stem = f.stem
        for ext in (".typed.py", ".untyped.py", ".cpp"):
            peer = corpus / f"{stem}{ext}"
            if not peer.is_file():
                raise FileNotFoundError(f"Missing benchmark peer file: {peer}")
        tasks.append(stem)
    expected_set = HIDDEN if suite == "v04" else (systems_cases.HIDDEN if suite == "v05" else None)
    if len(tasks) != 10 or (expected_set is not None and set(tasks) != set(expected_set)):
        raise ValueError(f"Unexpected {suite} task set: {tasks}")
    return tasks


def verify_python(path: Path, stem: str, cases: list[Case]) -> None:
    # Execute the file's own tests, then run each common vector against its public function.
    scope = runpy.run_path(str(path), run_name="__main__")
    fn = scope[stem.split("_", 1)[1]]

    def materialize(x: Any) -> Any:
        if hasattr(x, "_fields"):
            return scope[type(x).__name__](*(materialize(v) for v in x))
        if isinstance(x, (list, tuple)):
            return type(x)(materialize(v) for v in x)
        return x

    for index, (args, expected) in enumerate(cases, 1):
        try:
            actual = fn(*materialize(args))
        except (ValueError, RuntimeError) as err:
            if type(err) is expected:
                continue
            raise
        if isinstance(expected, float):
            matches = isinstance(actual, float) and math.isclose(actual, expected, rel_tol=0, abs_tol=1e-12)
        else:
            matches = type(actual) is type(expected) and actual == expected
        if not matches:
            raise ValueError(f"{path.name} failed shared case {index}: {actual!r} != {expected!r}")


def native_driver(source: Path, driver: Path, harness: str) -> Path:
    # Keep both the embedded tests and the independent checks active in the same executable.
    code = source.read_text(encoding="utf-8")
    if code.count("int main()") != 1:
        raise ValueError(f"Expected one test entry point in {source}")
    code = code.replace("int main()", "int embedded_tests()")
    harness = harness.replace("int main() {", "int main() {\n    if (embedded_tests() != 0) return 1;")
    driver.write_text(code + "\n" + harness + "\n", encoding="utf-8")
    return driver


def verify_all_semantics(tasks: list[str], cai_bin: Path, suite: str = "v03") -> dict[str, float]:
    if not __debug__:
        raise RuntimeError("Python assertions must be enabled for verification")
    corpus = CORPORA[suite]
    if suite == "v04":
        vectors = static_cases()
        signatures = {t.task_id: t.cpp_signature.splitlines()[-1] for t in domain.EVAL_TASKS}
        harness_builder = cpp_tests
    elif suite == "v05":
        vectors = systems_cases.static_cases()
        signatures = {t.task_id: t.cpp_signature.splitlines()[-1] for t in systems.EVAL_TASKS}
        harness_builder = systems_cases.cpp_tests
    else:
        vectors = {}
        signatures = {}
        harness_builder = cpp_tests
    verify_dir = REPO_ROOT / "build" / "bench_verify" / suite
    verify_dir.mkdir(parents=True, exist_ok=True)

    check_ms_by_task: dict[str, float] = {}
    cmake_lines = [
        "cmake_minimum_required(VERSION 3.20)",
        "project(CAIBenchVerify LANGUAGES CXX)",
        "set(CMAKE_CXX_STANDARD 20)",
        "set(CMAKE_CXX_STANDARD_REQUIRED ON)",
        "set(CMAKE_CXX_EXTENSIONS OFF)",
        "if(NOT CMAKE_CONFIGURATION_TYPES)",
        "  set(CMAKE_BUILD_TYPE Debug)",
        "endif()",
    ]

    if suite in ("v04", "v05"):
        cmake_lines += ["if(MSVC)", "  add_compile_options(/W4 /WX /permissive-)", "else()",
                        "  add_compile_options(-Wall -Wextra -Wpedantic -Werror)", "endif()"]
    cpp_targets: list[str] = []

    for stem in tasks:
        cai_file = corpus / f"{stem}.cai"
        py_typed = corpus / f"{stem}.typed.py"
        py_untyped = corpus / f"{stem}.untyped.py"
        cpp_ref = corpus / f"{stem}.cpp"

        # 1. Verify cai check --ai-json
        chk = subprocess.run(
            [str(cai_bin), "check", str(cai_file), "--ai-json"],
            capture_output=True,
            text=True,
            check=False,
        )
        if chk.returncode != 0:
            raise RuntimeError(f"cai check failed on {cai_file.name}: {chk.stdout} {chk.stderr}")
        payload = json.loads(chk.stdout.strip())
        if not payload.get("ok"):
            raise RuntimeError(f"cai check reported ok=false on {cai_file.name}: {payload}")
        check_ms_by_task[stem] = float(payload.get("ms", 0.0))

        # 2. Transpile CAI -> C++20 with embedded tests
        gen_cpp = verify_dir / f"gen_{stem}.cpp"
        tr = subprocess.run(
            [str(cai_bin), "cpp", str(cai_file), "--with-tests", "-o", str(gen_cpp)],
            capture_output=True,
            text=True,
            check=False,
        )
        if tr.returncode != 0:
            raise RuntimeError(f"cai cpp failed on {cai_file.name}: {tr.stdout} {tr.stderr}")

        # 3. Execute both Python baselines
        for py_file in (py_typed, py_untyped):
            if vectors:
                verify_python(py_file, stem, vectors[stem])
                continue
            pr = subprocess.run(
                [sys.executable, str(py_file)],
                capture_output=True,
                text=True,
                check=False,
            )
            if pr.returncode != 0:
                raise RuntimeError(f"Python test failed for {py_file.name}:\n{pr.stderr}")

        if vectors:
            harness = harness_builder(stem, signatures[stem], vectors[stem])
            gen_cpp = native_driver(gen_cpp, verify_dir / f"test_cai_{stem}.cpp", harness)
            cpp_ref = native_driver(cpp_ref, verify_dir / f"test_cpp_{stem}.cpp", harness)
        t_cai = f"verify_cai_{stem}"
        t_cpp = f"verify_cpp_{stem}"
        gen_path_cmake = gen_cpp.as_posix()
        ref_path_cmake = cpp_ref.as_posix()
        cmake_lines.append(f'add_executable({t_cai} "{gen_path_cmake}")')
        cmake_lines.append(f'add_executable({t_cpp} "{ref_path_cmake}")')
        cpp_targets.extend([t_cai, t_cpp])

    (verify_dir / "CMakeLists.txt").write_text("\n".join(cmake_lines) + "\n", encoding="utf-8")

    # Configure & build in Debug so <cassert> assertions in reference C++20 are active!
    subprocess.run(
        ["cmake", "-S", str(verify_dir), "-B", str(verify_dir / "build")],
        check=True,
    )
    subprocess.run(
        ["cmake", "--build", str(verify_dir / "build"), "--config", "Debug", "--parallel", "1"],
        check=True,
    )

    for target in cpp_targets:
        exe_candidates = [
            verify_dir / "build" / "Debug" / f"{target}.exe",
            verify_dir / "build" / f"{target}.exe",
            verify_dir / "build" / target,
        ]
        exe = next((p for p in exe_candidates if p.is_file()), None)
        if exe is None:
            raise FileNotFoundError(f"Compiled verification binary not found for {target}")
        er = subprocess.run([str(exe)], capture_output=True, text=True, check=False)
        if er.returncode != 0:
            raise RuntimeError(f"Execution failed for {target}:\n{er.stdout}\n{er.stderr}")

    return check_ms_by_task


def pct_savings(cai_tokens: int, baseline_tokens: int) -> float:
    if baseline_tokens == 0:
        return 0.0
    return (1.0 - (cai_tokens / baseline_tokens)) * 100.0


def fmt_pct(val: float) -> str:
    if val >= 0:
        return f"**-{val:.1f}%**"
    return f"+{abs(val):.1f}%"


def run_benchmark(verify: bool, suite: str = "v03") -> dict[str, Any]:
    if suite == "all":
        groups = {name: run_benchmark(verify, name) for name in CORPORA}
        return {"suite": "all", "num_tasks": sum(r["num_tasks"] for r in groups.values()),
                "verified_semantics": all(r["verified_semantics"] for r in groups.values()), "suites": groups}
    tasks = discover_tasks(suite)
    corpus = CORPORA[suite]
    check_ms_by_task: dict[str, float] = {}
    if verify:
        cai_bin = find_cai_binary()
        print(f"[1/3] Verifying semantics across {len(tasks)} tasks (CAI {suite} + C++20 + Typed Py + Untyped Py)...")
        check_ms_by_task = verify_all_semantics(tasks, cai_bin, suite)
        avg_ms = sum(check_ms_by_task.values()) / len(check_ms_by_task)
        print(f"      All {len(tasks) * 4} programs passed! Mean 'cai check --ai-json' latency: {avg_ms:.3f} ms.")

    print("[2/3] Counting exact BPE tokens with tiktoken (o200k_base & cl100k_base)...")
    cheatsheet = extract_system_prompt_cheatsheet(suite)

    results: dict[str, Any] = {
        "suite": suite,
        "cai_version": "0.3.0" if suite == "v03" else ("0.4.0" if suite == "v04" else "0.5.0"),
        "verifier": subprocess.check_output([cai_bin, "--version"], text=True).strip() if verify else None,
        "compiler_source_sha256": compiler_revision(),
        "tiktoken_version": tiktoken.__version__,
        "num_tasks": len(tasks),
        "verified_semantics": verify,
        "cai_check_ms": check_ms_by_task,
        **({"v01_baseline": V01_BASELINE} if suite == "v03" else {}),
        "encodings": {},
    }

    if suite == "v04":
        results["methodology"] = (
            "corpus_v04 contains reference implementations for E11-E20. The live LLM prompts share "
            "their specifications but never include these implementations, mock answers or hidden cases."
        )
        if verify:
            results["shared_cases"] = {"fixed": sum(map(len, HIDDEN.values())), "seed": SEED,
                                       "random_per_task": SAMPLES}
    elif suite == "v05":
        results["methodology"] = (
            "corpus_v05 contains reference implementations for E21-E30. The live LLM prompts share "
            "their specifications but never include these implementations, mock answers or hidden cases."
        )
        if verify:
            results["shared_cases"] = {
                "fixed": sum(map(len, systems_cases.HIDDEN.values())),
                "seed": systems_cases.SEED,
                "random_per_task": systems_cases.SAMPLES,
            }
    if verify:
        timings = list(check_ms_by_task.values())
        results["latency_ms"] = {"mean": statistics.mean(timings), "median": statistics.median(timings),
                                 "min": min(timings), "max": max(timings)}

    for enc_name in ENCODINGS:
        enc = tiktoken.get_encoding(enc_name)
        prompt_tokens = len(enc.encode(cheatsheet))

        task_rows: list[dict[str, Any]] = []
        totals_full = {"cai": 0, "cpp20": 0, "py_typed": 0, "py_untyped": 0}
        totals_code = {"cai": 0, "cpp20": 0, "py_typed": 0, "py_untyped": 0}

        for stem in tasks:
            cai_raw = (corpus / f"{stem}.cai").read_text(encoding="utf-8")
            cpp_raw = (corpus / f"{stem}.cpp").read_text(encoding="utf-8")
            pyt_raw = (corpus / f"{stem}.typed.py").read_text(encoding="utf-8")
            pyu_raw = (corpus / f"{stem}.untyped.py").read_text(encoding="utf-8")

            full_counts = {
                "cai": len(enc.encode(normalize_source(cai_raw))),
                "cpp20": len(enc.encode(normalize_source(cpp_raw))),
                "py_typed": len(enc.encode(normalize_source(pyt_raw))),
                "py_untyped": len(enc.encode(normalize_source(pyu_raw))),
            }
            code_counts = {
                "cai": len(enc.encode(strip_tests_cai(cai_raw))),
                "cpp20": len(enc.encode(strip_tests_cpp(cpp_raw))),
                "py_typed": len(enc.encode(strip_tests_py(pyt_raw))),
                "py_untyped": len(enc.encode(strip_tests_py(pyu_raw))),
            }

            for k in totals_full:
                totals_full[k] += full_counts[k]
                totals_code[k] += code_counts[k]

            task_rows.append(
                {
                    "task": stem,
                    "full": full_counts,
                    "code_only": code_counts,
                }
            )

        saved_per_task_vs_cpp = (totals_full["cpp20"] - totals_full["cai"]) / len(tasks)
        saved_per_task_vs_pyt = (totals_full["py_typed"] - totals_full["cai"]) / len(tasks)
        saved_per_task_vs_pyu = (totals_full["py_untyped"] - totals_full["cai"]) / len(tasks)

        breakeven_vs_cpp = (
            math.ceil(prompt_tokens / saved_per_task_vs_cpp) if saved_per_task_vs_cpp > 0 else None
        )
        breakeven_vs_pyt = (
            math.ceil(prompt_tokens / saved_per_task_vs_pyt) if saved_per_task_vs_pyt > 0 else None
        )
        breakeven_vs_pyu = (
            math.ceil(prompt_tokens / saved_per_task_vs_pyu) if saved_per_task_vs_pyu > 0 else None
        )

        results["encodings"][enc_name] = {
            "system_prompt_tokens": prompt_tokens,
            "totals_full": totals_full,
            "totals_code_only": totals_code,
            "savings_full_pct": {
                "vs_cpp20": round(pct_savings(totals_full["cai"], totals_full["cpp20"]), 2),
                "vs_py_typed": round(pct_savings(totals_full["cai"], totals_full["py_typed"]), 2),
                "vs_py_untyped": round(pct_savings(totals_full["cai"], totals_full["py_untyped"]), 2),
            },
            "savings_code_only_pct": {
                "vs_cpp20": round(pct_savings(totals_code["cai"], totals_code["cpp20"]), 2),
                "vs_py_typed": round(pct_savings(totals_code["cai"], totals_code["py_typed"]), 2),
                "vs_py_untyped": round(pct_savings(totals_code["cai"], totals_code["py_untyped"]), 2),
            },
            "breakeven_tasks_with_uncached_prompt": {
                "vs_cpp20": breakeven_vs_cpp,
                "vs_py_typed": breakeven_vs_pyt,
                "vs_py_untyped": breakeven_vs_pyu,
            },
            "tasks": task_rows,
            "wins": {key: {lang: sum(row[key]["cai"] < row[key][lang] for row in task_rows)
                           for lang in ("cpp20", "py_typed", "py_untyped")} for key in ("full", "code_only")},
        }
        if suite == "v03":
            v01_enc = V01_BASELINE[enc_name]
            results["encodings"][enc_name]["delta_vs_v01"] = {
                "full_tokens": totals_full["cai"] - v01_enc["totals_full_cai"],
                "full_pct": round(pct_savings(totals_full["cai"], v01_enc["totals_full_cai"]), 2),
                "code_tokens": totals_code["cai"] - v01_enc["totals_code_cai"],
                "code_pct": round(pct_savings(totals_code["cai"], v01_enc["totals_code_cai"]), 2),
            }

    return results


def render_markdown_report(results: dict[str, Any]) -> str:
    if results["suite"] == "all":
        return "\n\n---\n\n".join(render_markdown_report(r) for r in results["suites"].values())
    domain_suite = results["suite"] == "v04"
    systems_suite = results["suite"] == "v05"
    if domain_suite:
        version = "v0.4 domain suite (E11–E20)"
    elif systems_suite:
        version = "v0.5 systems & algebraic suite (E21–E30)"
    else:
        version = "v0.3 algorithmic suite"
    lines = [
        f"# CAI {version} — static BPE benchmark", "",
        results.get("methodology", "This rerun uses the frozen v0.3 corpus and prompt."), "",
        f"Measured with `tiktoken` {results['tiktoken_version']} across {results['num_tasks']} tasks "
        "in CAI, C++20, typed Python and untyped Python.",
        "Full modules include embedded tests. Implementation counts retain imports, data definitions, "
        "contracts and external declarations, excluding the tests and test-only headers. "
        "Counts normalize line endings and trim trailing whitespace.", "",
    ]
    if results["verified_semantics"]:
        n = results["num_tasks"] * 4
        stats = results["latency_ms"]
        lines += [
            f"All **{n}/{n}** programs passed. Each CAI module passed static verification and was "
            "transpiled with `--with-tests`. Both native variants were compiled in Debug with assertions "
            "enabled. Both Python variants ran with assertions enabled.", "",
            f"One `{results['verifier']}` `check --ai-json` measurement per CAI module gave "
            f"a mean of {stats['mean']:.3f} ms, median {stats['median']:.3f} ms and range "
            f"{stats['min']:.3f}–{stats['max']:.3f} ms. Timing excludes process startup and file I/O.",
            "", f"Compiler source SHA-256 `{results['compiler_source_sha256']}`.", "",
        ]
        if domain_suite:
            cases = results["shared_cases"]
            lines += [
                f"Each language also ran {cases['fixed']} shared boundary cases and "
                f"{cases['random_per_task']} seeded cases per task (seed {cases['seed']}). "
                "These checks are excluded from token counts. E15 uses bytes in Python. E16 uses "
                "quarter steps from -100 to 100. E17 uses absolute tolerance 1e-12 and exact "
                "exception classes, mapping precondition and postcondition failures to Python "
                "`ValueError` and `RuntimeError` respectively.", "",
            ]
        elif systems_suite:
            cases = results["shared_cases"]
            lines += [
                f"Each language also ran {cases['fixed']} shared boundary cases and "
                f"{cases['random_per_task']} seeded cases per task (seed {cases['seed']}). "
                "These checks are excluded from token counts. E21 runs 200,000 steps in Debug to "
                "verify tail-call optimization. Precondition and postcondition failures map to "
                "`std::invalid_argument` / `ValueError` and `std::logic_error` / `RuntimeError`.", "",
            ]
    else:
        lines += ["**Semantic verification skipped.**", ""]
    lines += ["## Totals", "",
              "| Encoding | Scope | CAI | C++20 | Typed Python | Untyped Python | CAI vs C++20 | vs typed | vs untyped |",
              "| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |"]
    for enc, data in results["encodings"].items():
        for key, label in (("full", "Full"), ("code_only", "Implementation")):
            totals = data["totals_" + key]
            counts = " | ".join(str(x) for x in totals.values())
            changes = " | ".join(fmt_pct(pct_savings(totals["cai"], totals[x]))
                                 for x in ("cpp20", "py_typed", "py_untyped"))
            lines.append(f"| `{enc}` | {label} | {counts} | {changes} |")
    lines += ["", "Negative values indicate fewer CAI tokens. Each file is encoded independently.", ""]
    for enc, data in results["encodings"].items():
        lines += [f"## Per-task counts for `{enc}`", "", "Each entry gives full / implementation tokens.", "",
                  "| Task | CAI | C++20 | Typed Python | Untyped Python |",
                  "| --- | ---: | ---: | ---: | ---: |"]
        for row in data["tasks"]:
            counts = " | ".join(f"{n} / {row['code_only'][lang]}" for lang, n in row["full"].items())
            lines.append(f"| `{row['task']}` | {counts} |")
        lines += ["", "CAI wins count strictly shorter files. Break-even divides the one-time "
                  f"{data['system_prompt_tokens']}-token cheatsheet cost by mean full-module savings, "
                  "rounded up to whole tasks. A dash means no positive mean savings.", "",
                  "| Compared with | Full wins | Implementation wins | Break-even tasks |",
                  "| --- | ---: | ---: | ---: |"]
        for key, label in (("cpp20", "C++20"), ("py_typed", "Typed Python"), ("py_untyped", "Untyped Python")):
            wins = data["wins"]
            limit = data["breakeven_tasks_with_uncached_prompt"]["vs_" + key]
            lines.append(f"| {label} | {wins['full'][key]} | {wins['code_only'][key]} | {limit or '—'} |")
        if not domain_suite and not systems_suite:
            delta = data["delta_vs_v01"]
            lines += ["", f"CAI change from v0.1 in the same corpus: {delta['full_tokens']:+d} full "
                      f"tokens and {delta['code_tokens']:+d} implementation tokens."]
        lines.append("")
    lines += ["## Reproduce", "", "Build the Release compiler, then run from the project root.", "",
              "```powershell", f"benchmarks\\.venv\\Scripts\\python.exe benchmarks\\run_token_benchmark.py --suite {results['suite']}",
              "```", ""]
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(description="Verify and measure CAI static benchmark suites.")
    parser.add_argument("--suite", choices=SUITES, default="v03")
    parser.add_argument("--no-verify", action="store_true", help="Count without semantic verification.")
    parser.add_argument("--output-dir", type=Path, help="Defaults to a new run under build/benchmark_reports.")
    args = parser.parse_args()
    folder = (args.output_dir or report_dir(args.suite, "static")).resolve()
    md, trace = folder / "RESULTS.md", folder / "results.json"
    try:
        validate_outputs(md, trace, static=True)
    except ValueError as exc:
        parser.error(str(exc))
    if folder == BENCH / "v04" and (args.suite != "v04" or args.no_verify):
        parser.error("Only a verified v04 run can publish the v04 report")
    if folder == BENCH / "v05" and (args.suite != "v05" or args.no_verify):
        parser.error("Only a verified v05 run can publish the v05 report")
    results = run_benchmark(verify=not args.no_verify, suite=args.suite)
    report = render_markdown_report(results)
    folder.mkdir(parents=True, exist_ok=True)
    md.write_text(report, encoding="utf-8", newline="\n")
    trace.write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(f"[3/3] Wrote {md} and {trace}")
    print(f"Verified programs: {results['num_tasks'] * 4 if results['verified_semantics'] else 0}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
