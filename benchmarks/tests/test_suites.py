"""Run with python -m unittest discover -s benchmarks/tests after building cai."""

import hashlib
import io
import json
import re
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch

import tiktoken

from benchmarks import run_llm_benchmark as llm
from benchmarks import run_token_benchmark as static
from benchmarks import suites
from benchmarks.llm_eval_tasks_v04 import EVAL_TASKS
from benchmarks.llm_eval_tasks_v05 import EVAL_TASKS as SYSTEMS_TASKS

ROOT = suites.ROOT
DOCS = [ROOT / "SPEC.md", ROOT / "skills/cai/SKILL.md", ROOT / "README.md"]


class DocumentationTests(unittest.TestCase):
    def test_shared_section_and_budget(self):
        sections = []
        for doc in DOCS[:2]:
            source = doc.read_bytes()
            section = source[source.index(b"## 1."):source.index(b"## 2.")]
            section.decode("utf-8")
            self.assertNotIn(b"\r", section)
            sections.append(section)
        self.assertEqual(*sections)
        for suite, expected in (("v03", [295, 294]), ("v04", [397, 397])):
            body = llm.extract_cai_cheatsheet(suite)
            self.assertEqual(body, static.extract_system_prompt_cheatsheet(suite))
            counts = [len(tiktoken.get_encoding(enc).encode(body)) for enc in static.ENCODINGS]
            self.assertEqual(counts, expected)
            if suite == "v04":
                self.assertEqual(hashlib.sha256(body.encode()).hexdigest(),
                                 "9cf368a26f04a178eec3276e5ec3ac8e25e037511394fb2dc2fa093cca429b63")
                self.assertIn("(no destructuring)", body)
                self.assertIn("+ (int/float/str)", body)
            else:
                self.assertEqual(hashlib.sha256(body.encode()).hexdigest(),
                                 "11eca92c6921f5bc4581670f74641008df8518a4d36e08b1d93b36f013d168d6")
        v05_body = suites.cheatsheet("v05")
        v05_counts = [len(tiktoken.get_encoding(enc).encode(v05_body)) for enc in static.ENCODINGS]
        self.assertEqual(v05_counts, [520, 518])
        self.assertLessEqual(v05_counts[0], 520)
        self.assertLessEqual(v05_counts[1], 520)
        self.assertIn(v05_body.encode(), sections[0])
        self.assertIn("(no destructuring)", v05_body)
        self.assertIn("+ (int/float/str)", v05_body)

    def test_native_examples(self):
        cai = llm.find_cai_binary()
        self.assertEqual(subprocess.check_output([cai, "--version"], text=True).strip(), "cai 0.5.0")
        compiler = llm.CppToolchain()
        if compiler.kind == "msvc":
            compiler.env["CL"] = "/W4 /WX /permissive-"
        examples = []
        for doc in DOCS:
            blocks = re.findall(r"^```cai\n(.*?)^```", doc.read_text(encoding="utf-8"), re.S | re.M)
            self.assertTrue(blocks, doc)
            examples.extend((doc.name, body) for body in blocks)

        # Embed the actual executable lines of the prompt in a complete module.
        lines = suites.cheatsheet("v05").splitlines()
        prompt = [s for s in lines if s.startswith(("fn ", "extern ", "type ", "test "))]
        positive, fold = [s for s in lines if s.startswith("xs |")]
        prompt += ["fn positive(xs:[int])int = " + positive, "fn stats(xs:[int])(int,int) = " + fold,
                   "test positive([2,-1])==4", "test stats([1,2])==(3,2)", "test root(9.0)==3.0",
                   "test Point(1.0,2.0).x==1.0", "test match Num(3) { Num(n) => n, _ => 0 } == 3"]
        examples.append(("cheatsheet", "\n".join(prompt)))
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            for i, (name, body) in enumerate(examples):
                with self.subTest(doc=name, index=i):
                    source = Path(directory) / f"example{i}.cai"
                    source.write_text(body, encoding="utf-8")
                    cpp = source.with_suffix(".cpp")
                    exe = source.with_suffix(".exe")
                    check = subprocess.run([cai, "check", source, "--ai-json"], capture_output=True, text=True)
                    self.assertEqual(check.returncode, 0, check.stdout)
                    self.assertTrue(json.loads(check.stdout)["ok"])
                    subprocess.run([cai, "cpp", source, "--with-tests", "-o", cpp], check=True)
                    ok, diag = compiler.build_executable(cpp, exe)
                    self.assertTrue(ok, diag)
                    subprocess.run([exe], check=True, timeout=10)


class SuiteTests(unittest.TestCase):
    def test_frozen_bytes(self):
        # Four ignored, machine-local artifacts are absent on fresh clones.
        optional = {"llm_mock_results.json", "llm_results.json", "LLM_MOCK_RESULTS.md", "results.json"}
        manifest = suites.frozen_paths()
        tracked = {p: p.read_bytes() for p in manifest if p.name not in optional}
        # The snapshot has LF sources and CRLF reports. Git can also check out the
        # entire tracked set as LF or CRLF. Never excuse an individual file change.
        all_lf = all(b"\r" not in data for data in tracked.values())
        all_crlf = all(b"\n" not in data.replace(b"\r\n", b"") for data in tracked.values())
        for path, digest in manifest.items():
            if path.name in optional and not path.exists():
                continue
            with self.subTest(path=path):
                data = tracked[path] if path in tracked else path.read_bytes()
                if path in tracked and all_lf and path.suffix in {".md", ".json"}:
                    data = data.replace(b"\n", b"\r\n")
                elif path in tracked and all_crlf and path.suffix not in {".md", ".json"}:
                    data = data.replace(b"\r\n", b"\n")
                self.assertEqual(hashlib.sha256(data).hexdigest(), digest)

    def test_selection(self):
        for suite, numbers in (
            ("v03", range(1, 11)), ("v04", range(11, 21)), ("v05", range(21, 31)), ("all", range(1, 31))
        ):
            self.assertEqual([t.task_id[:3] for t in llm.select_tasks(suite)], [f"E{i:02}" for i in numbers])
        self.assertEqual([t.task_id[:3] for t in llm.select_tasks("all", "E02,E19,E28,E19")], ["E02", "E19", "E28"])
        for bad in ["E01", "E19,E10", ",", "E99"]:
            with self.assertRaises(ValueError):
                llm.select_tasks("v04", bad)
        for bad in ["E01", "E12", ",", "E99"]:
            with self.assertRaises(ValueError):
                llm.select_tasks("v05", bad)

    def test_static_counts(self):
        with redirect_stdout(io.StringIO()):
            results = static.run_benchmark(verify=False, suite="all")
        self.assertEqual(results["num_tasks"], 30)
        old, new, v05_enc = (results["suites"][k]["encodings"] for k in ("v03", "v04", "v05"))
        for enc, full, implementation in (
            ("o200k_base", [755, 1406, 853, 773], [418, 860, 468, 388]),
            ("cl100k_base", [753, 1394, 849, 769], [417, 848, 467, 387]),
        ):
            self.assertEqual(list(old[enc]["totals_full"].values()), full)
            self.assertEqual(list(old[enc]["totals_code_only"].values()), implementation)
        for suite_name, live_enc in (("v04", new), ("v05", v05_enc)):
            published = json.loads((suites.BENCH / f"{suite_name}/results.json").read_text(encoding="utf-8"))
            self.assertTrue(published["verified_semantics"])
            self.assertEqual(published["encodings"], live_enc)
            self.assertEqual((suites.BENCH / f"{suite_name}/RESULTS.md").read_text(encoding="utf-8"),
                             static.render_markdown_report(published))

    def test_shared_domain_requirements(self):
        checks = {
            "E15": ("length-based", "binary-safe", "embedded NUL"),
            "E16": ('3.0 -> "3"', '3.5 -> "3.5"', '-0.0 to "0"', 'lowercase "true"/"false"'),
            "E17": ("power >= 0.0", "std::invalid_argument", "0.0 <= result <= 1.0", "std::logic_error"),
            "E18": ("lo > hi", "std::invalid_argument even when xs is empty"),
            "E19": ("radius < 0.0", "std::invalid_argument", "overflow-safe std::hypot"),
            "E21": ("200000", "4294967295", "1..steps", "std::invalid_argument", "std::logic_error"),
            "E22": ("truncates toward zero", "-7 / 2 == -3", "None/nullopt"),
            "E23": ("ERR_FMT", "ERR_HOST", "ERR_PORT", "ERR_TIMEOUT", "strict priority order"),
            "E27": ("(i, excess)", "max_over >= 0", "std::invalid_argument"),
            "E28": ("2166136261", "16777619", "4294967295", "version == 11", "logical unsigned"),
            "E29": ("(n - 1) / 2", "first \"=\"", "std::invalid_argument", "std::logic_error"),
            "E30": ("bottleneck_task_id", "minimum task_id", "cycle", "std::invalid_argument"),
        }
        for item in (*EVAL_TASKS, *SYSTEMS_TASKS):
            self.assertFalse(item.mock_cai_turns or item.mock_cpp_turns)
            with patch.object(Path, "read_text", side_effect=AssertionError("unexpected source read")):
                for lang in ("cai", "cpp20"):
                    prompt = llm.build_task_prompt(item, lang)
                    self.assertIn(item.description, prompt)
                    self.assertNotIn(item.hidden_test_cpp_main, prompt)
                    for text in checks.get(item.task_id[:3], ()):
                        self.assertIn(text, prompt)

    def test_distinct_prompt_cost(self):
        rows = [dict(system_prompt_sha256=h, system_prompt_tokens=n, tokens_prompt_cached=n+7,
                     tokens_uncached_api_sum=0, output_tokens_total=0, code_tokens_total=0,
                     error_feedback_tokens_sent=0, attempts_used=1)
                for h, n in [("A", 10), ("A", 10), ("B", 15), ("B", 15)]]
        for group, expected in [(rows, 53), (rows[:2], 24), (rows[1:3], 39), ([], 0)]:
            self.assertEqual(llm.summarize_subset(group)["session_cached_sum"], expected)

    def test_strip(self):
        text = 'test f: 1 => 2;\n  2 => 3\ntype P = { x:int }\ntest true\nextern "p.hpp" fn g()P\nfn h()P=g()'
        self.assertEqual(suites.strip_tests_cai(text), 'type P = { x:int }\nextern "p.hpp" fn g()P\nfn h()P=g()')
        self.assertEqual(suites.strip_tests_py('def f():\n    assert True\nassert (\n    f()\n)'),
                         'def f():\n    assert True')
        self.assertEqual(suites.strip_tests_cpp('#include <cassert>\nint f();\nint main() {\n}'), 'int f();')

    def test_protected_reports(self):
        for path in suites.frozen_paths():
            with self.assertRaises(ValueError):
                suites.validate_outputs(path, ROOT / "build/temp.json")
        for path in (
            "v04/../RESULTS.md", "v04/RESULTS.md", "v04/results.json",
            "v05/RESULTS.md", "v05/results.json", "results.json",
        ):
            with self.assertRaises(ValueError):
                suites.validate_outputs(ROOT / "build/temp.md", suites.BENCH / path)
        with self.assertRaises(ValueError):
            suites.validate_outputs(Path("same"), Path("same"))
        with self.assertRaises(ValueError):
            suites.validate_outputs(suites.BENCH / "RESULTS.md", suites.BENCH / "results.json", static=True)

    def test_cli_rejects_protected_paths_before_execution(self):
        for runner, args in (
            (llm, ["--mock", "--output", str(suites.BENCH / "LLM_RESULTS.md")]),
            (llm, ["--output-json", str(suites.BENCH / "results.json")]),
            (static, ["--output-dir", str(suites.BENCH)]),
            (static, ["--suite", "v04", "--no-verify", "--output-dir", str(suites.BENCH / "v04")]),
            (static, ["--suite", "v05", "--no-verify", "--output-dir", str(suites.BENCH / "v05")]),
        ):
            with self.subTest(args=args), patch.object(sys, "argv", ["bench", *args]), \
                    redirect_stderr(io.StringIO()), patch.object(Path, "write_text", side_effect=AssertionError), \
                    patch.object(runner, "find_cai_binary", side_effect=AssertionError), \
                    self.assertRaises(SystemExit) as exc:
                runner.main()
            self.assertEqual(exc.exception.code, 2)

    def test_resume_and_filter(self):
        # Use the real native checker and an offline one-shot task, then verify no attempts are repeated.
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as work, redirect_stdout(io.StringIO()), \
                redirect_stderr(io.StringIO()):
            target = Path(work) / "report.md"
            argv = ["bench", "--mock", "--suite", "v04", "--tasks", "E12", "--output-md", str(target)]
            with patch.object(sys, "argv", argv):
                self.assertEqual(llm.main(), 0)
            trace = target.with_suffix(".json")
            before = json.loads(trace.read_text(encoding="utf-8"))
            self.assertEqual([row["task_id"] for row in before["tasks"]], ["E12_departures"])
            with patch.object(llm, "evaluate_task_for_language", side_effect=AssertionError("reran task")):
                with patch.object(sys, "argv", [*argv, "--resume"]):
                    self.assertEqual(llm.main(), 0)
                for flags in (["--temperature", "0.4"], ["--suite", "all"]):
                    with patch.object(sys, "argv", [*argv, "--resume", *flags]), self.assertRaises(SystemExit) as exc:
                        llm.main()
                    self.assertEqual(exc.exception.code, 2)
            self.assertEqual(before["tasks"], json.loads(trace.read_text(encoding="utf-8"))["tasks"])

    def test_cai_extern_compile_feedback_and_path_scrubbing(self):
        fake_dir = ROOT / "build" / "llm_bench_work" / "E15_error_text" / "cai" / "attempt_1"
        fake_src = fake_dir / "transpiled.cpp"
        lower_diag = f"{str(fake_src).lower()}(19,12): error C2664: 'int memcmp(const void *,const void *,size_t)'"
        scrubbed = llm.sanitize_cpp_diag(lower_diag, fake_src, fake_dir, 1500)
        self.assertIn("transpiled.cpp(19,12)", scrubbed)
        self.assertNotIn("llm_bench_work", scrubbed.lower())
        self.assertNotIn(str(ROOT).lower(), scrubbed.lower())

        cai = llm.find_cai_binary()
        compiler = llm.CppToolchain()
        e15 = next(t for t in EVAL_TASKS if t.task_id == "E15_error_text")
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as work:
            att_bad_ext = Path(work) / "bad_extern"
            bad_ext_code = (
                'extern "<cstring>" fn memcmp(a:str,b:str,n:int)int = "std::memcmp"\n'
                'fn error_text(s:str,needle:str)str = if memcmp(s,needle,0)==0 then s else ""'
            )
            ok, codes, feedback, _ = llm.verify_cai_attempt(
                bad_ext_code, e15, cai, compiler, att_bad_ext, 5.0, 1500
            )
            self.assertFalse(ok)
            self.assertEqual(codes, ["CPP_COMPILE_ERR"])
            self.assertIn("transpiled.cpp", feedback)
            self.assertIn("memcmp", feedback)
            self.assertFalse((att_bad_ext / "runner.cpp").exists())
            self.assertNotIn(str(att_bad_ext).lower(), feedback.lower())
            self.assertNotIn("RequiredSignature", feedback)
            self.assertNotIn("cai_hidden_test_body", feedback)

            att_bad_sig = Path(work) / "bad_sig"
            ok_sig, codes_sig, feedback_sig, _ = llm.verify_cai_attempt(
                "fn error_text(s:str)str = s", e15, cai, compiler, att_bad_sig, 5.0, 1500
            )
            self.assertFalse(ok_sig)
            self.assertEqual(codes_sig, ["SIGNATURE_MISMATCH"])
            self.assertNotIn("RequiredSignature", feedback_sig)
            self.assertNotIn("runner.cpp", feedback_sig.lower())


if __name__ == "__main__":
    unittest.main()
