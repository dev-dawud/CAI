"""Shared suite definitions, prompt snapshots, source scopes and report destinations."""

from __future__ import annotations

import ast
import hashlib
import re
from datetime import datetime, timezone
from pathlib import Path

BENCH = Path(__file__).resolve().parent
ROOT = BENCH.parent
REPORTS = ROOT / "build" / "benchmark_reports"
CORPORA = {"v03": BENCH / "corpus", "v04": BENCH / "corpus_v04", "v05": BENCH / "corpus_v05"}
SUITES = (*CORPORA, "all")
FROZEN = BENCH / "tests" / "frozen_v03.sha256"


def cheatsheet(suite: str) -> str:
    if suite == "v03":
        return (BENCH / "prompts" / "cai_v03.txt").read_text(encoding="utf-8").strip()
    if suite == "v04":
        return (BENCH / "prompts" / "cai_v04.txt").read_text(encoding="utf-8").strip()
    if suite != "v05":
        raise ValueError(f"Select a single prompt version, got {suite!r}")
    doc = (ROOT / "SPEC.md").read_text(encoding="utf-8")
    match = re.search(r"^## 1\. .*?\n\n```text\n(.*?)\n```", doc, re.M | re.S)
    if not match:
        raise ValueError("Missing Section 1 text block in SPEC.md")
    return match.group(1).strip()


def compiler_revision() -> str:
    """Identify local code even on a dirty checkout or without Git."""
    digest = hashlib.sha256()
    for path in [ROOT / "CMakeLists.txt", *sorted(ROOT.glob("include/*.h")), *sorted(ROOT.glob("src/*.cpp"))]:
        digest.update(path.name.encode() + b"\0" + path.read_bytes().replace(b"\r\n", b"\n") + b"\0")
    return digest.hexdigest()


def frozen_paths() -> dict[Path, str]:
    return {BENCH / line[66:]: line[:64] for line in FROZEN.read_text(encoding="utf-8").splitlines()}


def validate_outputs(md: Path, trace: Path, *, static: bool = False) -> None:
    def aliases(a: Path, b: Path) -> bool:
        return a == b or (a.is_file() and b.is_file() and a.samefile(b))

    md, trace = md.resolve(), trace.resolve()
    if aliases(md, trace):
        raise ValueError("Markdown and JSON outputs must be distinct")
    protected = set(frozen_paths()) | set(BENCH.glob("LLM_RESULTS*.md"))
    if not static:
        protected.update([
            BENCH / "v04/RESULTS.md", BENCH / "v04/results.json",
            BENCH / "v05/RESULTS.md", BENCH / "v05/results.json",
        ])
    for path in (md, trace):
        if (any(path.is_relative_to(folder) for folder in CORPORA.values())
                or any(aliases(path, file) for file in protected)):
            raise ValueError(f"Refusing to overwrite protected benchmark file {path}")


def report_dir(suite: str, mode: str, resume: bool = False) -> Path:
    parent = REPORTS / suite / mode
    if resume:
        reports = sorted(parent.glob("*/results.json"))
        if not reports:
            raise ValueError(f"No {mode} report to resume in {parent}")
        return reports[-1].parent
    return parent / datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%S.%fZ")


def normalize_source(text: str) -> str:
    text = text.replace("\r\n", "\n").replace("\r", "\n")
    return "\n".join(line.rstrip() for line in text.split("\n")).strip()


def strip_tests_cai(text: str) -> str:
    """Corpus convention: each top-level declaration starts on a fresh line."""
    kept = []
    in_test = False
    for line in normalize_source(text).splitlines():
        decl = re.match(r"\s*(test|fn|type|extern|import)\b", line)
        if decl:
            in_test = decl[1] == "test"
        if not in_test:
            kept.append(line)
    return "\n".join(kept).strip()


def strip_tests_py(text: str) -> str:
    """Remove module assertions and the test runner, including their continuation lines."""
    source = normalize_source(text)
    lines = source.splitlines()
    for node in reversed(ast.parse(source).body):
        if isinstance(node, ast.Assert) or (
            isinstance(node, ast.If) and ast.unparse(node.test) == "__name__ == '__main__'"
        ):
            del lines[node.lineno - 1:node.end_lineno]
    return "\n".join(lines).strip()


def strip_tests_cpp(text: str) -> str:
    """The corpus puts test-only declarations in main, after the implementation."""
    source = re.split(r"^\s*int\s+main\s*\(", normalize_source(text), maxsplit=1, flags=re.M)[0].strip()
    if not re.search(r"\bassert\s*\(", source):
        source = "\n".join(line for line in source.splitlines() if line.strip() != "#include <cassert>")
    return source.strip()
