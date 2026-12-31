#!/usr/bin/env python3
"""
Live & Mock Zero-Shot + Multi-Turn Compiler-Repair Benchmark: CAI vs. C++20.

Evaluates v03 (E01-E10), v04 (E11-E20) or both suites through a fair
multi-turn repair loop (default max 3 attempts) against any OpenAI-compatible endpoint
(LM Studio at http://localhost:1234/v1, Ollama, vLLM, OpenAI, OpenRouter, etc.) or
offline via `--mock` (realistic 1-shot + 2-turn compiler/runtime repair self-test).

Key scientific fairness guarantees:
  1. Identical hidden C++20 test suites (including std::invalid_argument contract checks)
     executed for both CAI (after `cai cpp`) and C++20, with a strict per-binary timeout.
  2. Explicit C++20 prompt instructions requiring standard #includes and std::invalid_argument
     on precondition violations (preventing unfair C++ losses from cassert).
  3. Direct `cl.exe /nologo /std:c++20 /EHsc /c` object check on C++20 attempts (via cached
     vcvars64.bat env on Windows, or g++/clang++ on Unix) so C++ diagnostics contain zero
     MSBuild noise and never leak hidden test code.
  4. Three-way Tokens-to-Green reporting: All Tasks Total, Mean per Solved Task, and
     Matched Solved Intersection (both Uncached API Sum and Prompt-Cached Conversation Total).
"""

from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import http.client
import json
import os
import random
import re
import shutil
import subprocess
import sys
import time
import tempfile
import urllib.error
import urllib.parse
import urllib.request
from collections import Counter
from email.utils import parsedate_to_datetime
from pathlib import Path
from typing import Any

import tiktoken

REPO_ROOT = Path(__file__).resolve().parent.parent
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from benchmarks.llm_eval_tasks import EVAL_TASKS, EvalTask  # noqa: E402

from benchmarks import llm_eval_tasks_v04 as domain  # noqa: E402
from benchmarks import llm_eval_tasks_v05 as systems  # noqa: E402
from benchmarks.suites import SUITES, cheatsheet, compiler_revision, report_dir, validate_outputs  # noqa: E402

CATALOG = {"v03": EVAL_TASKS, "v04": domain.EVAL_TASKS, "v05": systems.EVAL_TASKS}
TASK_SUITE = {t.task_id: suite for suite, tasks in CATALOG.items() for t in tasks}
if len(TASK_SUITE) != sum(map(len, CATALOG.values())):
    raise ValueError("Duplicate benchmark task ID")

WORK_DIR = REPO_ROOT / "build" / "llm_bench_work"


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
        "Compiled 'cai' binary not found under build/. Run 'cmake --build build --config Release' first."
    )


def extract_cai_cheatsheet(suite: str = "v04") -> str:
    return cheatsheet(suite)


def select_tasks(suite: str, filters: str = "") -> list[EvalTask]:
    tasks = [t for key, items in CATALOG.items() if suite in ("all", key) for t in items]
    if not filters.strip():
        return tasks
    prefixes = tuple(p.strip() for p in filters.split(",") if p.strip())
    if not prefixes or any(not any(t.task_id.startswith(p) for t in tasks) for p in prefixes):
        raise ValueError(f"Unknown task in --tasks={filters!r} for {suite}")
    return [t for t in tasks if t.task_id.startswith(prefixes)]


def output_paths(args: argparse.Namespace) -> tuple[Path, Path]:
    if args.output_md or args.output_json:
        md = Path(args.output_md) if args.output_md else Path(args.output_json).with_suffix(".md")
        trace = Path(args.output_json) if args.output_json else md.with_suffix(".json")
    else:
        folder = report_dir(args.suite, "mock" if args.mock else "live", args.resume)
        md, trace = folder / "report.md", folder / "results.json"
    validate_outputs(md, trace)
    return md, trace


class CppToolchain:
    """Direct single-file C++20 compiler driver (MSVC cl.exe on Windows, g++/clang++ fallback)."""

    def __init__(self) -> None:
        self.kind = ""
        self.compiler = ""
        self.env = os.environ.copy()
        self._discover()

    def _discover(self) -> None:
        if os.name == "nt":
            if shutil.which("cl.exe", path=self.env.get("PATH")) and self.env.get("INCLUDE"):
                self.kind = "msvc"
                self.compiler = "cl.exe"
                return

            vcvars = self._find_vcvars64()
            if vcvars is not None:
                proc = subprocess.run(
                    f'call "{vcvars}" >nul && set',
                    shell=True,
                    capture_output=True,
                    text=True,
                    check=True,
                )
                env_map: dict[str, str] = {}
                for line in proc.stdout.splitlines():
                    if "=" in line:
                        k, v = line.split("=", 1)
                        env_map[k] = v
                path_val = env_map.get("Path") or env_map.get("PATH") or ""
                cl_full = shutil.which("cl.exe", path=path_val)
                if not cl_full:
                    raise RuntimeError("vcvars64.bat succeeded, but cl.exe was not found in resulting PATH.")
                self.env = env_map
                self.kind = "msvc"
                self.compiler = cl_full
                return

        for cand in ("g++", "clang++"):
            found = shutil.which(cand)
            if found:
                self.kind = "gcc"
                self.compiler = found
                return

        raise RuntimeError("No C++20 compiler found (tried MSVC vcvars64/cl.exe, g++, clang++).")

    @staticmethod
    def _find_vcvars64() -> Path | None:
        pf86 = os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")
        vswhere = Path(pf86) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
        if vswhere.is_file():
            proc = subprocess.run(
                [
                    str(vswhere),
                    "-latest",
                    "-products",
                    "*",
                    "-requires",
                    "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                    "-property",
                    "installationPath",
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            install_dir = proc.stdout.strip()
            if install_dir:
                cand = Path(install_dir) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat"
                if cand.is_file():
                    return cand

        fallback = Path(r"C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat")
        return fallback if fallback.is_file() else None

    def _run_compiler(self, args_fn: Any, cwd: Path) -> subprocess.CompletedProcess[str]:
        last_exc: Exception | None = None
        for retry in range(4):
            if self.compiler != "cl.exe" and not Path(self.compiler).is_file():
                self.env = os.environ.copy()
                self._discover()
            try:
                proc = subprocess.run(
                    args_fn(self.compiler),
                    cwd=str(cwd),
                    env=self.env,
                    capture_output=True,
                    text=True,
                    # Redirected cl diagnostics can use the OEM code page even in Python UTF-8 mode.
                    encoding="oem" if self.kind == "msvc" else "utf-8",
                    errors="replace",
                    check=False,
                )
                combined = (proc.stdout or "") + "\n" + (proc.stderr or "")
                # If VS Installer rotated Windows SDK / VC paths mid-run, re-discover once and retry
                if proc.returncode != 0 and retry < 3 and (
                    "C1083:" in combined or "LNK1104:" in combined or "D8027" in combined or "D8050" in combined
                ):
                    time.sleep(2.0)
                    self.env = os.environ.copy()
                    self._discover()
                    continue
                return proc
            except FileNotFoundError as exc:
                last_exc = exc
                time.sleep(2.0)
                self.env = os.environ.copy()
                self._discover()
        assert last_exc is not None
        raise last_exc

    def compile_syntax_only(self, src_path: Path, obj_path: Path) -> tuple[bool, str]:
        src_path = src_path.resolve()
        obj_path = obj_path.resolve()
        if self.kind == "msvc":
            proc = self._run_compiler(
                lambda comp: [
                    comp,
                    "/nologo",
                    "/diagnostics:caret",
                    "/std:c++20",
                    "/EHsc",
                    "/c",
                    str(src_path),
                    f"/Fo:{obj_path}",
                ],
                src_path.parent,
            )
            raw = (proc.stdout + "\n" + proc.stderr).replace("\r\n", "\n").strip()
            # cl.exe echoes the source filename on the first line even with /nologo
            lines = [
                ln for ln in raw.split("\n")
                if ln.strip() and ln.strip() != src_path.name
            ]
            return proc.returncode == 0, "\n".join(lines).strip()

        proc = self._run_compiler(
            lambda comp: [comp, "-std=c++20", "-c", str(src_path), "-o", str(obj_path)],
            src_path.parent,
        )
        return proc.returncode == 0, (proc.stdout + "\n" + proc.stderr).strip()

    def build_executable(self, runner_path: Path, exe_path: Path) -> tuple[bool, str]:
        runner_path = runner_path.resolve()
        exe_path = exe_path.resolve()
        if self.kind == "msvc":
            obj_path = runner_path.with_suffix(".obj")
            proc = self._run_compiler(
                lambda comp: [
                    comp,
                    "/nologo",
                    "/diagnostics:caret",
                    "/std:c++20",
                    "/EHsc",
                    str(runner_path),
                    f"/Fo:{obj_path}",
                    f"/Fe:{exe_path}",
                ],
                runner_path.parent,
            )
            raw = (proc.stdout + "\n" + proc.stderr).replace("\r\n", "\n").strip()
            lines = [
                ln for ln in raw.split("\n")
                if ln.strip() and ln.strip() != runner_path.name
            ]
            return proc.returncode == 0, "\n".join(lines).strip()

        proc = self._run_compiler(
            lambda comp: [comp, "-std=c++20", str(runner_path), "-o", str(exe_path)],
            runner_path.parent,
        )
        return proc.returncode == 0, (proc.stdout + "\n" + proc.stderr).strip()


def build_system_prompt(lang: str, cai_cheatsheet: str, suite: str = "v03") -> str:
    if suite in ("v04", "v05"):
        ver = "v0.5" if suite == "v05" else "v0.4"
        contract = ("Enforce preconditions with req and postconditions with ens." if lang == "cai" else
                    "Throw std::invalid_argument for failed preconditions and std::logic_error for failed "
                    "postconditions. Do not use assert for contracts.")
        output = (f"{cai_cheatsheet}\n\nOutput only a CAI {ver} module with the required type, extern "
                  "and fn declarations. Do not include tests." if lang == "cai" else
                  "Output only C++20 code with the required standard headers, aggregates and functions. "
                  "Do not include tests or main().")
        return f"{output} {contract} Include all required definitions. No prose."
    if lang == "cai":
        return (
            f"{cai_cheatsheet}\n\n"
            "Output ONLY valid CAI v0.3 function definition(s). "
            "Do NOT include prose, explanations, or `test` declarations."
        )
    return (
        "You are an expert C++20 programmer.\n"
        "Output ONLY valid C++20 source code: include all required standard headers "
        "(<cstdint>, <vector>, <string>, <stdexcept>, <algorithm>, etc.) and define the "
        "requested function(s).\n"
        "When a precondition is specified, throw std::invalid_argument if it is violated "
        "(never use assert for preconditions). Do NOT define main() and do NOT output prose."
    )


def build_task_prompt(task: EvalTask, lang: str) -> str:
    sig = task.cai_signature if lang == "cai" else task.cpp_signature
    suite_key = TASK_SUITE[task.task_id]
    version = "v0.5" if suite_key == "v05" else ("v0.4" if suite_key == "v04" else "v0.3")
    lang_label = f"CAI {version}" if lang == "cai" else "C++20"
    parts = [
        f"Task ({task.task_id} — {task.title}):",
        task.description,
    ]
    if task.precondition_note:
        parts.append(task.precondition_note)
    if lang == "cpp20":
        parts.append(
            "Include all necessary C++20 standard library headers and do NOT write main()."
        )
    parts.append(f"Required {lang_label} signature:\n{sig}")
    return "\n\n".join(parts)


def extract_code_from_response(raw_text: str) -> str:
    # Strip <think>...</think> and <thought>...</thought> reasoning blocks emitted by reasoning models
    cleaned = re.sub(r"<(think|thought)>.*?</\1>", "", raw_text, flags=re.DOTALL).strip()
    unclosed = re.search(r"<(?:think|thought)>", cleaned)
    if unclosed:
        if "```" in cleaned:
            cleaned = cleaned[cleaned.find("```"):].strip()
        else:
            # Unclosed reasoning block truncated by max_tokens before any code was emitted
            cleaned = cleaned[:unclosed.start()].strip()

    fences = re.findall(r"```(?:[a-zA-Z0-9_+.-]*)\s*\n(.*?)```", cleaned, flags=re.DOTALL)
    if fences:
        return fences[-1].strip()
    return cleaned.strip()


def resolve_auto_model(base_url: str, api_key: str, timeout: float) -> str:
    url = base_url.rstrip("/") + "/models"
    req = urllib.request.Request(
        url,
        headers={"Authorization": f"Bearer {api_key}"},
        method="GET",
    )
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            data = json.loads(resp.read().decode("utf-8"))
        models = data.get("data", [])
        if not models:
            raise RuntimeError(f"GET {url} returned an empty model list.")
        chat_models = [m for m in models if "embed" not in str(m.get("id", "")).lower()]
        chosen = chat_models[0] if chat_models else models[0]
        return str(chosen["id"])
    except Exception as exc:
        raise RuntimeError(
            f"Could not auto-detect model from {url} ({exc}). Pass --model <name> explicitly."
        ) from exc


def is_local_endpoint(base_url: str) -> bool:
    host = (urllib.parse.urlparse(base_url).hostname or "").lower()
    return host in ("localhost", "127.0.0.1", "::1")


def resolve_api_key(cli_api_key: str) -> str:
    """Resolve Bearer token: --api-key -> GEMINI_API_KEY -> OPENAI_API_KEY -> local default."""
    if cli_api_key and cli_api_key.strip():
        return cli_api_key.strip()
    for env_name in ("GEMINI_API_KEY", "OPENAI_API_KEY"):
        val = os.environ.get(env_name, "").strip()
        if val:
            return val
    return "lm-studio"


RETRYABLE_HTTP_CODES = {429, 500, 502, 503, 504}
DEFAULT_MAX_RETRIES = 6


class RequestThrottler:
    """Enforces a minimum delay between consecutive live LLM API requests."""

    def __init__(self, delay_sec: float) -> None:
        self.delay_sec = max(0.0, float(delay_sec))
        self._last_request_end: float | None = None

    def wait_if_needed(self) -> None:
        if self.delay_sec <= 0.0 or self._last_request_end is None:
            return
        elapsed = time.monotonic() - self._last_request_end
        remaining = self.delay_sec - elapsed
        if remaining > 0.0:
            time.sleep(remaining)

    def mark_complete(self) -> None:
        self._last_request_end = time.monotonic()


class _HttpStatusError(Exception):
    """Internal wrapper carrying an HTTP status code and pre-read response body."""

    def __init__(self, code: int, body: str) -> None:
        super().__init__(f"HTTP {code}: {body}")
        self.code = code
        self.body = body


def parse_retry_after_seconds(headers: Any) -> float | None:
    """Parse HTTP Retry-After header (delta-seconds or HTTP-date) into non-negative seconds."""
    if headers is None:
        return None
    raw = headers.get("Retry-After")
    if not raw:
        return None
    val = str(raw).strip()
    try:
        return max(0.0, float(val))
    except ValueError:
        pass
    try:
        target = parsedate_to_datetime(val)
        if target.tzinfo is None:
            target = target.replace(tzinfo=dt.timezone.utc)
        return max(0.0, (target - dt.datetime.now(dt.timezone.utc)).total_seconds())
    except Exception:
        return None


def parse_body_retry_hint_seconds(err_body: str) -> float | None:
    """Extract retry delay hint from Google/OpenAI 429 error bodies when present."""
    if not err_body:
        return None
    for pattern in (
        r'"retryDelay"\s*:\s*"(\d+(?:\.\d+)?)s"',
        r"retry\s+in\s+(\d+(?:\.\d+)?)\s*s",
    ):
        m = re.search(pattern, err_body, flags=re.IGNORECASE)
        if m:
            try:
                secs = float(m.group(1))
                if 0.0 < secs <= 180.0:
                    return secs
            except ValueError:
                pass
    return None


def is_daily_quota_exhausted(err_body: str) -> bool:
    """Return True if an HTTP 429 body indicates exhausted daily quota (RPD) or zero quota."""
    if not err_body:
        return False
    low = err_body.lower()
    if re.search(r"per[\s_-]?day|\bdaily\b|\brpd\b|requestsperday|tokensperday", low):
        return True
    if re.search(r"limit:\s*0\b|\"quotavalue\"\s*:\s*\"0\"|insufficient_quota", low):
        return True
    return False


def compute_retry_wait(
    retry_idx: int,
    retry_after: float | None = None,
    body_hint: float | None = None,
) -> float:
    """Compute retry backoff: Retry-After if present, else 5->10->20->40->60s with small jitter."""
    if retry_after is not None:
        return retry_after + random.uniform(0.1, 0.5)
    backoff = min(60.0, 5.0 * (2**retry_idx))
    base = max(backoff, body_hint) if body_hint is not None else backoff
    return base + random.uniform(0.25, 1.25)


def parse_usage_payload(usage_raw: dict[str, Any]) -> dict[str, int]:
    """Normalize OpenAI/Gemini usage dicts, reconciling hidden thinking/reasoning tokens."""
    details = usage_raw.get("prompt_tokens_details") or {}
    comp_details = usage_raw.get("completion_tokens_details") or {}
    prompt_toks = int(usage_raw.get("prompt_tokens") or 0)
    raw_comp_toks = int(usage_raw.get("completion_tokens") or 0)
    total_toks = int(usage_raw.get("total_tokens") or 0)
    raw_reasoning_toks = (
        int(comp_details.get("reasoning_tokens") or 0) if isinstance(comp_details, dict) else 0
    )
    cached_toks = (
        int(details.get("cached_tokens") or 0) if isinstance(details, dict) else 0
    )

    # Reconcile Gemini/OpenAI-compat token accounting:
    # - Standard OpenAI: total_tokens == prompt_tokens + completion_tokens (completion includes reasoning).
    # - Some Gemini endpoints: completion_tokens counts visible output only, while total_tokens includes thoughts.
    hidden_extra = max(0, total_toks - (prompt_toks + raw_comp_toks)) if total_toks > 0 else 0
    if hidden_extra > 0:
        effective_comp_toks = raw_comp_toks + hidden_extra
        effective_reasoning_toks = max(raw_reasoning_toks, hidden_extra)
        visible_comp_toks = raw_comp_toks
    else:
        effective_comp_toks = raw_comp_toks
        effective_reasoning_toks = raw_reasoning_toks
        visible_comp_toks = max(0, raw_comp_toks - raw_reasoning_toks)

    return {
        "prompt_tokens": prompt_toks,
        "completion_tokens": effective_comp_toks,
        "visible_completion_tokens": visible_comp_toks,
        "total_tokens": total_toks if total_toks > 0 else (prompt_toks + effective_comp_toks),
        "cached_tokens": cached_toks,
        "reasoning_tokens": effective_reasoning_toks,
    }


def call_openai_chat(
    base_url: str,
    api_key: str,
    model: str,
    messages: list[dict[str, str]],
    temperature: float,
    max_tokens: int,
    timeout: float,
    reasoning_effort: str = "default",
    disable_thinking_template: bool = False,
    throttler: RequestThrottler | None = None,
    max_retries: int = DEFAULT_MAX_RETRIES,
) -> tuple[str, dict[str, int] | None]:
    """Streams SSE chunks from /chat/completions with 429/5xx retry backoff and optional rate throttling."""
    url = base_url.rstrip("/") + "/chat/completions"
    host = urllib.parse.urlparse(url).netloc or url
    send_disable_thinking = bool(disable_thinking_template) or (
        reasoning_effort == "none" and is_local_endpoint(base_url)
    )

    def send_stream_once(
        include_stream_opts: bool,
        include_template_kwargs: bool,
    ) -> tuple[str, dict[str, int] | None]:
        payload: dict[str, Any] = {
            "model": model,
            "messages": messages,
            "temperature": temperature,
            "max_tokens": max_tokens,
            "stream": True,
        }
        if include_stream_opts:
            payload["stream_options"] = {"include_usage": True}
        if reasoning_effort and reasoning_effort != "default":
            payload["reasoning_effort"] = reasoning_effort
        if include_template_kwargs:
            payload["chat_template_kwargs"] = {"enable_thinking": False}

        body = json.dumps(payload).encode("utf-8")
        req = urllib.request.Request(
            url,
            data=body,
            headers={
                "Content-Type": "application/json",
                "Authorization": f"Bearer {api_key}",
            },
            method="POST",
        )

        content_parts: list[str] = []
        reasoning_parts: list[str] = []
        usage: dict[str, int] | None = None

        with urllib.request.urlopen(req, timeout=timeout) as resp:
            for raw_line in resp:
                line = raw_line.decode("utf-8", errors="replace").strip()
                if not line or not line.startswith("data:"):
                    continue
                data_str = line[5:].strip()
                if data_str == "[DONE]":
                    break
                chunk = json.loads(data_str)
                choices = chunk.get("choices") or []
                if choices:
                    delta = choices[0].get("delta") or {}
                    reasoning_piece = delta.get("reasoning_content") or delta.get("reasoning")
                    if reasoning_piece:
                        reasoning_parts.append(str(reasoning_piece))
                    if delta.get("content"):
                        content_parts.append(str(delta["content"]))
                usage_raw = chunk.get("usage")
                if isinstance(usage_raw, dict) and (
                    usage_raw.get("completion_tokens") is not None
                    or usage_raw.get("total_tokens") is not None
                ):
                    usage = parse_usage_payload(usage_raw)

        content = "".join(content_parts)
        reasoning = "".join(reasoning_parts)
        full_text = f"<think>{reasoning}</think>\n{content}" if reasoning else content
        return full_text, usage

    def send_stream(
        include_stream_opts: bool,
        include_template_kwargs: bool,
    ) -> tuple[str, dict[str, int] | None]:
        for retry_idx in range(max_retries + 1):
            try:
                return send_stream_once(
                    include_stream_opts=include_stream_opts,
                    include_template_kwargs=include_template_kwargs,
                )
            except urllib.error.HTTPError as exc:
                err_body = exc.read().decode("utf-8", errors="replace")
                if exc.code == 429 and is_daily_quota_exhausted(err_body):
                    snippet = err_body.strip()[:1000]
                    print(
                        f"\n  [API ERROR] HTTP 429 indicates exhausted daily quota (RPD) or zero quota; aborting retries.\n  {snippet}",
                        file=sys.stderr,
                        flush=True,
                    )
                    raise RuntimeError(
                        f"HTTP 429 (daily/hard quota exhausted) from {url}: {snippet}"
                    ) from exc

                if exc.code in RETRYABLE_HTTP_CODES:
                    if retry_idx < max_retries:
                        retry_after = parse_retry_after_seconds(exc.headers)
                        body_hint = parse_body_retry_hint_seconds(err_body) if exc.code == 429 else None
                        wait_s = compute_retry_wait(retry_idx, retry_after, body_hint)
                        print(
                            f"\n    [RETRY {retry_idx + 1}/{max_retries}] HTTP {exc.code} from {host}; waiting {wait_s:.1f}s ...",
                            file=sys.stderr,
                            flush=True,
                        )
                        time.sleep(wait_s)
                        continue
                    raise RuntimeError(
                        f"HTTP {exc.code} from {url} after {max_retries} retries: {err_body.strip()[:1000]}"
                    ) from exc

                raise _HttpStatusError(exc.code, err_body) from exc
            except (urllib.error.URLError, TimeoutError, ConnectionError, http.client.HTTPException) as exc:
                if retry_idx < max_retries:
                    wait_s = compute_retry_wait(retry_idx)
                    print(
                        f"\n    [RETRY {retry_idx + 1}/{max_retries}] {type(exc).__name__} calling {host}; waiting {wait_s:.1f}s ...",
                        file=sys.stderr,
                        flush=True,
                    )
                    time.sleep(wait_s)
                    continue
                raise RuntimeError(
                    f"Connection/stream error calling {url} after {max_retries} retries: {exc}"
                ) from exc

        raise RuntimeError(f"Exhausted {max_retries} retries calling {url}")

    if throttler is not None:
        throttler.wait_if_needed()

    try:
        return send_stream(
            include_stream_opts=True,
            include_template_kwargs=send_disable_thinking,
        )
    except _HttpStatusError as exc:
        if exc.code == 400:
            try:
                return send_stream(
                    include_stream_opts=False,
                    include_template_kwargs=send_disable_thinking,
                )
            except _HttpStatusError as exc2:
                if exc2.code == 400 and send_disable_thinking and not disable_thinking_template:
                    try:
                        return send_stream(
                            include_stream_opts=False,
                            include_template_kwargs=False,
                        )
                    except _HttpStatusError as exc3:
                        raise RuntimeError(f"HTTP {exc3.code} from {url}: {exc3.body}") from exc3
                raise RuntimeError(f"HTTP {exc2.code} from {url}: {exc2.body}") from exc2
        raise RuntimeError(f"HTTP {exc.code} from {url}: {exc.body}") from exc
    finally:
        if throttler is not None:
            throttler.mark_complete()


def run_hidden_test_binary(
    toolchain: CppToolchain,
    included_cpp_path: Path,
    task: EvalTask,
    work_subdir: Path,
    exec_timeout: float,
) -> tuple[bool, str, str]:
    """
    Compiles & executes the shared hidden C++20 test suite against `included_cpp_path`.
    Returns (passed, error_category, feedback_message).
    """
    runner_path = work_subdir / "runner.cpp"
    exe_ext = ".exe" if os.name == "nt" else ""
    exe_path = work_subdir / f"runner{exe_ext}"

    # Rename task's `int main()` to `int cai_hidden_test_body()` so we can wrap execution
    # with Windows WER/CRT popup suppression and top-level std::exception reporting.
    test_body = re.sub(r"\bint\s+main\s*\(\s*\)", "int cai_hidden_test_body()", task.hidden_test_cpp_main.strip(), count=1)

    runner_src = (
        f'#include "{included_cpp_path.name}"\n'
        "#include <cmath>\n"
        "#include <cstdint>\n"
        "#include <exception>\n"
        "#include <iostream>\n"
        "#include <stdexcept>\n"
        "#include <string>\n"
        "#include <utility>\n"
        "#include <vector>\n"
        "#ifdef _WIN32\n"
        "#include <crtdbg.h>\n"
        "extern \"C\" __declspec(dllimport) unsigned int __stdcall SetErrorMode(unsigned int);\n"
        "#endif\n\n"
        f"{test_body}\n\n"
        "int main() {\n"
        "#ifdef _WIN32\n"
        "    SetErrorMode(0x0001u | 0x0002u | 0x8000u);\n"
        "    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);\n"
        "    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);\n"
        "    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);\n"
        "    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);\n"
        "#endif\n"
        "    try {\n"
        "        return cai_hidden_test_body();\n"
        "    } catch (const std::exception& e) {\n"
        "        std::cerr << \"[FAIL] Unhandled std::exception: \" << e.what() << \"\\n\";\n"
        "        return 2;\n"
        "    } catch (...) {\n"
        "        std::cerr << \"[FAIL] Unhandled unknown exception\\n\";\n"
        "        return 2;\n"
        "    }\n"
        "}\n"
    )
    runner_path.write_text(runner_src, encoding="utf-8")

    ok_link, link_diag = toolchain.build_executable(runner_path, exe_path)
    if not ok_link:
        return (
            False,
            "SIGNATURE_MISMATCH",
            ("Check the required data layouts, function signature, headers and external symbols."
             if TASK_SUITE[task.task_id] in ("v04", "v05") else
             f"Function signature failed to compile against test harness:\n{link_diag[:800]}"),
        )

    try:
        proc = subprocess.run(
            [str(exe_path)],
            cwd=str(work_subdir),
            capture_output=True,
            text=True,
            errors="replace",
            timeout=exec_timeout,
            check=False,
        )
    except subprocess.TimeoutExpired:
        return (
            False,
            "RUNTIME_TIMEOUT",
            f"Hidden test execution timed out after {exec_timeout:.1f}s "
            "(check for infinite loops or missing recursion base case).",
        )

    if proc.returncode == 0:
        return True, "OK", ""

    if TASK_SUITE[task.task_id] == "v04":
        return False, "HIDDEN_TEST_FAIL", "Hidden check failed. Review boundary cases and contract behavior."

    err_msg = (proc.stderr + "\n" + proc.stdout).strip()
    if not err_msg:
        err_msg = f"Process crashed or threw an unhandled exception (exit code {proc.returncode})."
    return False, "HIDDEN_TEST_FAIL", f"Hidden test failed:\n{err_msg[:600]}"


def sanitize_cpp_diag(diag: str, src_path: Path, attempt_dir: Path, max_error_chars: int) -> str:
    cleaned = diag
    file_variants = {
        str(src_path.resolve()),
        str(src_path),
        src_path.resolve().as_posix(),
        src_path.as_posix(),
    }
    for cand in sorted(file_variants, key=len, reverse=True):
        if cand:
            cleaned = re.sub(re.escape(cand), src_path.name, cleaned, flags=re.IGNORECASE)

    dir_variants = {
        str(attempt_dir.resolve()),
        str(attempt_dir),
        attempt_dir.resolve().as_posix(),
        attempt_dir.as_posix(),
        str(WORK_DIR.resolve()),
        str(WORK_DIR),
        WORK_DIR.resolve().as_posix(),
        WORK_DIR.as_posix(),
        str(REPO_ROOT.resolve()),
        str(REPO_ROOT),
        REPO_ROOT.resolve().as_posix(),
        REPO_ROOT.as_posix(),
    }
    for d_cand in sorted(dir_variants, key=len, reverse=True):
        if d_cand:
            cleaned = re.sub(re.escape(d_cand) + r"[/\\]?", "", cleaned, flags=re.IGNORECASE)

    cleaned = re.sub(
        r"(?:[A-Za-z]:[/\\]|\.{1,2}[/\\]|[/\\])[^\r\n:()\"']*?[/\\]" + re.escape(src_path.name),
        src_path.name,
        cleaned,
        flags=re.IGNORECASE,
    )

    if len(cleaned) > max_error_chars:
        omitted = len(cleaned) - max_error_chars
        cleaned = cleaned[:max_error_chars] + f"\n[...truncated {omitted} chars of compiler output]"
    return cleaned


def verify_cai_attempt(
    code: str,
    task: EvalTask,
    cai_bin: Path,
    toolchain: CppToolchain,
    attempt_dir: Path,
    exec_timeout: float,
    max_error_chars: int = 1500,
) -> tuple[bool, list[str], str, float]:
    """Returns (passed, error_codes, feedback_text, cai_check_ms)."""
    attempt_dir.mkdir(parents=True, exist_ok=True)
    target = "CAI v0.4 module" if TASK_SUITE[task.task_id] == "v04" else "CAI v0.3 function(s)"
    if not code.strip():
        return (
            False,
            ["EMPTY_CODE"],
            "No CAI code was emitted (response ended during reasoning before producing code). "
            f"Keep reasoning brief and output ONLY the requested {target}.",
            0.0,
        )
    cai_path = attempt_dir / "attempt.cai"
    cai_path.write_text(code + "\n", encoding="utf-8")

    chk = subprocess.run(
        [str(cai_bin), "check", str(cai_path), "--ai-json"],
        capture_output=True,
        text=True,
        check=False,
    )
    json_line = chk.stdout.strip()
    check_ms = 0.0
    try:
        payload = json.loads(json_line)
        check_ms = float(payload.get("ms", 0.0))
    except json.JSONDecodeError:
        payload = {"ok": False, "err": [{"code": "E_INTERNAL", "hint": chk.stderr.strip()}]}
        json_line = json.dumps(payload)

    if chk.returncode != 0 or not payload.get("ok"):
        errs = payload.get("err", [])
        codes = [str(e.get("code", "E_UNKNOWN")) for e in errs] or ["E_UNKNOWN"]
        caret_snippet = ""
        code_lines = code.splitlines()
        if errs and isinstance(errs[0], dict):
            err_line = int(errs[0].get("line", 0))
            err_col = int(errs[0].get("col", 1))
            if 1 <= err_line <= len(code_lines):
                src_line = code_lines[err_line - 1]
                caret_pad = " " * max(0, min(err_col - 1, len(src_line)))
                caret_snippet = f"Line {err_line}, Col {err_col}:\n{src_line}\n{caret_pad}^\n"
        feedback = (
            f"cai check --ai-json failed:\n{json_line}\n"
            f"{caret_snippet}"
            f"Fix the {target} and output only the corrected CAI code."
        )
        return False, codes, feedback, check_ms

    gen_cpp = attempt_dir / "transpiled.cpp"
    tr = subprocess.run(
        [str(cai_bin), "cpp", str(cai_path), "-o", str(gen_cpp)],
        capture_output=True,
        text=True,
        check=False,
    )
    if tr.returncode != 0:
        return False, ["E_CODEGEN"], f"cai cpp transpilation failed:\n{tr.stderr.strip()}", check_ms

    # Compile transpiled.cpp in complete isolation BEFORE runner.cpp (hidden tests) is written to disk.
    gen_obj = attempt_dir / "transpiled.obj"
    ok_obj, cpp_diag = toolchain.compile_syntax_only(gen_cpp, gen_obj)
    if not ok_obj:
        clipped = sanitize_cpp_diag(cpp_diag, gen_cpp, attempt_dir, max_error_chars)
        feedback = (
            f"C++20 compilation of transpiled CAI module failed:\n{clipped}\n"
            f"Fix the {target} and output only the corrected CAI code."
        )
        return False, ["CPP_COMPILE_ERR"], feedback, check_ms

    ok_run, cat, run_feedback = run_hidden_test_binary(
        toolchain, gen_cpp, task, attempt_dir, exec_timeout
    )
    if not ok_run:
        feedback = (
            f"{run_feedback}\n"
            f"Fix the {target} and output only the corrected CAI code."
        )
        return False, [cat], feedback, check_ms

    return True, [], "", check_ms


def verify_cpp_attempt(
    code: str,
    task: EvalTask,
    toolchain: CppToolchain,
    attempt_dir: Path,
    max_error_chars: int,
    exec_timeout: float,
) -> tuple[bool, list[str], str, int]:
    """Returns (passed, error_codes, feedback_text, raw_compiler_diag_chars)."""
    attempt_dir.mkdir(parents=True, exist_ok=True)
    if not code.strip():
        return (
            False,
            ["EMPTY_CODE"],
            "No C++20 code was emitted (response ended during reasoning before producing code). "
            "Keep reasoning brief and output ONLY the requested C++20 code without main().",
            0,
        )

    if re.search(r"\bint\s+main\s*\(", code):
        return (
            False,
            ["FORBIDDEN_MAIN"],
            "Do NOT define main(); output only required #include headers and the requested function(s).",
            0,
        )

    src_path = attempt_dir / "attempt.cpp"
    obj_path = attempt_dir / "attempt.obj"
    src_path.write_text(code + "\n", encoding="utf-8")

    # Step 1: Isolated compile check so compiler diagnostics never leak hidden tests
    ok_obj, diag = toolchain.compile_syntax_only(src_path, obj_path)
    raw_len = len(diag)
    if not ok_obj:
        clipped = diag
        if len(clipped) > max_error_chars:
            omitted = len(clipped) - max_error_chars
            clipped = clipped[:max_error_chars] + f"\n[...truncated {omitted} chars of compiler output]"
        feedback = (
            f"C++20 compilation failed:\n{clipped}\n"
            "Fix the C++20 code (including required headers) and output only the corrected code without main()."
        )
        return False, ["CPP_COMPILE_ERR"], feedback, raw_len

    # Step 2: Link/include with shared hidden test harness and run with timeout
    ok_run, cat, run_feedback = run_hidden_test_binary(
        toolchain, src_path, task, attempt_dir, exec_timeout
    )
    if not ok_run:
        feedback = (
            f"{run_feedback}\n"
            "Fix the C++20 code and output only the corrected code without main()."
        )
        return False, [cat], feedback, raw_len

    return True, [], "", raw_len


def evaluate_task_for_language(
    task: EvalTask,
    lang: str,
    args: argparse.Namespace,
    api_key: str,
    model_name: str,
    cai_cheatsheet: str,
    cai_bin: Path,
    toolchain: CppToolchain,
    enc: tiktoken.Encoding,
    throttler: RequestThrottler | None = None,
) -> dict[str, Any]:
    suite = TASK_SUITE[task.task_id]
    sys_prompt = build_system_prompt(lang, cai_cheatsheet, suite)
    user_prompt = build_task_prompt(task, lang)

    sys_tokens = len(enc.encode(sys_prompt))
    task_tokens = len(enc.encode(user_prompt))

    messages: list[dict[str, str]] = [
        {"role": "system", "content": sys_prompt},
        {"role": "user", "content": user_prompt},
    ]

    mock_turns = task.mock_cai_turns if lang == "cai" else task.mock_cpp_turns
    lang_tag = "CAI" if lang == "cai" else "C++20"
    short_task_id = task.task_id.split("_", 1)[0]

    attempts_log: list[dict[str, Any]] = []
    error_codes_all: list[str] = []
    output_tokens_total = 0
    visible_output_tokens_total = 0
    reasoning_tokens_total = 0
    code_tokens_total = 0
    feedback_tokens_total = 0
    uncached_api_tokens_total = 0
    solved = False

    for attempt_idx in range(1, args.max_attempts + 1):
        print(
            f"  [{lang_tag}] {short_task_id} attempt {attempt_idx}/{args.max_attempts} ...",
            end="",
            flush=True,
        )
        if args.mock:
            raw_reply = mock_turns[min(attempt_idx - 1, len(mock_turns) - 1)]
            api_usage = None
        else:
            raw_reply, api_usage = call_openai_chat(
                base_url=args.base_url,
                api_key=api_key,
                model=model_name,
                messages=messages,
                temperature=args.temperature,
                max_tokens=args.max_tokens,
                timeout=args.timeout,
                reasoning_effort=args.reasoning_effort,
                disable_thinking_template=args.disable_thinking_template,
                throttler=throttler,
                max_retries=args.max_retries,
            )

        extracted_code = extract_code_from_response(raw_reply)
        code_toks = len(enc.encode(extracted_code))
        think_matches = [
            m[1]
            for m in re.findall(r"<(think|thought)>(.*?)(?:</\1>|$)", raw_reply, flags=re.DOTALL)
        ]
        est_think_toks = sum(len(enc.encode(tm)) for tm in think_matches)
        est_prompt_toks = sum(len(enc.encode(m["content"])) + 4 for m in messages)
        est_comp_toks = len(enc.encode(raw_reply))

        prompt_toks = api_usage["prompt_tokens"] if api_usage else est_prompt_toks
        comp_toks = api_usage["completion_tokens"] if api_usage else est_comp_toks
        if api_usage and api_usage.get("reasoning_tokens", 0) > 0:
            think_toks = api_usage["reasoning_tokens"]
            visible_comp_toks = api_usage.get(
                "visible_completion_tokens", max(0, comp_toks - think_toks)
            )
        else:
            think_toks = est_think_toks
            visible_comp_toks = max(0, comp_toks - think_toks)

        output_tokens_total += comp_toks
        visible_output_tokens_total += visible_comp_toks
        reasoning_tokens_total += think_toks
        code_tokens_total += code_toks
        uncached_api_tokens_total += prompt_toks + comp_toks

        attempt_dir = args.work_dir / task.task_id / lang / f"attempt_{attempt_idx}"

        if lang == "cai":
            passed, codes, feedback, check_ms = verify_cai_attempt(
                extracted_code,
                task,
                cai_bin,
                toolchain,
                attempt_dir,
                args.exec_timeout,
                args.max_error_chars,
            )
            raw_diag_chars = len(feedback)
        else:
            passed, codes, feedback, raw_diag_chars = verify_cpp_attempt(
                extracted_code,
                task,
                toolchain,
                attempt_dir,
                args.max_error_chars,
                args.exec_timeout,
            )
            check_ms = 0.0

        fb_toks = len(enc.encode(feedback)) if (not passed and attempt_idx < args.max_attempts) else 0
        raw_fb_toks = len(enc.encode(feedback)) if not passed else 0
        feedback_tokens_total += fb_toks
        error_codes_all.extend(codes)

        think_note = f", think={think_toks}" if think_toks > 0 else ""
        if passed:
            print(f" PASS ({comp_toks} out{think_note}, {code_toks} code)", flush=True)
        else:
            err_tag = ",".join(codes[:3]) if codes else "ERR"
            print(f" FAIL [{err_tag}] ({comp_toks} out{think_note})", flush=True)

        attempts_log.append(
            {
                "attempt": attempt_idx,
                "passed": passed,
                "prompt_tokens": prompt_toks,
                "completion_tokens": comp_toks,
                "visible_completion_tokens": visible_comp_toks,
                "reasoning_tokens": think_toks,
                "code_only_tokens": code_toks,
                "error_codes": codes,
                "error_feedback_tokens": raw_fb_toks,
                "raw_diag_chars": raw_diag_chars,
                "cai_check_ms": round(check_ms, 3),
                "extracted_code": extracted_code,
                "feedback_sent": feedback if (not passed and attempt_idx < args.max_attempts) else "",
            }
        )

        if passed:
            solved = True
            break

        if attempt_idx < args.max_attempts:
            messages.append({"role": "assistant", "content": raw_reply})
            messages.append({"role": "user", "content": feedback})

    # Prompt-cached total counts each unique message in the multi-turn trajectory once
    cached_conversation_tokens = (
        sys_tokens + task_tokens + output_tokens_total + feedback_tokens_total
    )

    return {
        "task_id": task.task_id,
        "language": lang,
        "solved": solved,
        "pass_at_1": bool(attempts_log and attempts_log[0]["passed"]),
        "attempts_used": len(attempts_log),
        "system_prompt_sha256": hashlib.sha256(sys_prompt.encode()).hexdigest(),
        "system_prompt_tokens": sys_tokens,
        "task_prompt_tokens": task_tokens,
        "output_tokens_total": output_tokens_total,
        "visible_output_tokens_total": visible_output_tokens_total,
        "reasoning_tokens_total": reasoning_tokens_total,
        "code_tokens_total": code_tokens_total,
        "error_feedback_tokens_sent": feedback_tokens_total,
        "tokens_prompt_cached": cached_conversation_tokens,
        "tokens_uncached_api_sum": uncached_api_tokens_total,
        "error_codes": error_codes_all,
        "attempts": attempts_log,
    }


def unique_prompt_cost(records: list[dict[str, Any]]) -> int:
    return sum({r["system_prompt_sha256"]: r["system_prompt_tokens"] for r in records}.values())


def summarize_subset(records: list[dict[str, Any]]) -> dict[str, float]:
    n = len(records)
    if n == 0:
        return {
            "count": 0,
            "uncached_sum": 0.0,
            "uncached_mean": 0.0,
            "cached_sum": 0.0,
            "session_cached_sum": 0,
            "cached_mean": 0.0,
            "output_sum": 0.0,
            "visible_output_sum": 0.0,
            "reasoning_sum": 0.0,
            "code_sum": 0.0,
            "feedback_sum": 0.0,
            "mean_attempts": 0.0,
        }
    uncached_sum = sum(r["tokens_uncached_api_sum"] for r in records)
    cached_sum = sum(r["tokens_prompt_cached"] for r in records)
    output_sum = sum(r["output_tokens_total"] for r in records)
    reasoning_sum = sum(r.get("reasoning_tokens_total", 0) for r in records)
    visible_output_sum = sum(
        r.get(
            "visible_output_tokens_total",
            max(0, r["output_tokens_total"] - r.get("reasoning_tokens_total", 0)),
        )
        for r in records
    )
    code_sum = sum(r["code_tokens_total"] for r in records)
    feedback_sum = sum(r["error_feedback_tokens_sent"] for r in records)
    att_mean = sum(r["attempts_used"] for r in records) / n
    return {
        "count": n,
        "uncached_sum": float(uncached_sum),
        "uncached_mean": round(uncached_sum / n, 1),
        "cached_sum": float(cached_sum),
        "session_cached_sum": cached_sum - sum(r["system_prompt_tokens"] for r in records) + unique_prompt_cost(records),
        "cached_mean": round(cached_sum / n, 1),
        "output_sum": float(output_sum),
        "visible_output_sum": float(visible_output_sum),
        "reasoning_sum": float(reasoning_sum),
        "code_sum": float(code_sum),
        "feedback_sum": float(feedback_sum),
        "mean_attempts": round(att_mean, 2),
    }


def pct_diff_str(cai_val: float, cpp_val: float) -> str:
    if cpp_val <= 0:
        return "N/A"
    pct = (1.0 - (cai_val / cpp_val)) * 100.0
    if pct >= 0:
        return f"**-{pct:.1f}%**"
    return f"+{abs(pct):.1f}%"


def fmt_diag_delta(cai_mean: float, cpp_mean: float, cai_fails: int, cpp_fails: int) -> str:
    if cai_fails == 0 or cpp_fails == 0 or cpp_mean <= 0:
        return "N/A"
    pct = (1.0 - (cai_mean / cpp_mean)) * 100.0
    if pct >= 0:
        return f"**-{pct:.1f}%** smaller diagnostics"
    return f"+{abs(pct):.1f}% larger diagnostics"


def fmt_solved_pair(cai_val: float, cpp_val: float, cai_n: int, cpp_n: int) -> tuple[str, str, str]:
    c_str = f"**{cai_val:.1f}**" if cai_n > 0 else "**N/A**"
    p_str = f"{cpp_val:.1f}" if cpp_n > 0 else "N/A"
    d_str = pct_diff_str(cai_val, cpp_val) if (cai_n > 0 and cpp_n > 0) else "N/A"
    return c_str, p_str, d_str


def render_markdown(report: dict[str, Any]) -> str:
    mode_banner = (
        "> [!WARNING]\n> **OFFLINE `--mock` SELF-TEST REPORT:** Generated using deterministic 1-shot "
        "and 2-turn repair fixtures through the real `cai` and C++20 compilers to verify the harness. "
        "Run without `--mock` against a live LLM for empirical model evaluation.\n"
        if report["mock_mode"]
        else ""
    )

    label = {"v03": "CAI v0.3", "v04": "CAI v0.4", "all": "CAI v0.3 + v0.4"}[report["suite"]]
    n_tasks = report["num_tasks"]
    k = report["max_attempts"]
    cai_s = report["summary"]["cai"]
    cpp_s = report["summary"]["cpp20"]
    inter = report["summary"]["matched_intersection"]

    lines: list[str] = [
        f"# {label} vs. C++20 — LLM Zero-Shot & Repair-Loop Benchmark ({'MOCK SELF-TEST' if report['mock_mode'] else report['model']})",
        "",
    ]
    if mode_banner:
        lines.extend([mode_banner, ""])

    cai_session_cached = cai_s["all_stats"]["session_cached_sum"]
    cpp_session_cached = cpp_s["all_stats"]["session_cached_sum"]
    inter_n = int(inter["count"])
    inter_cai_session = inter["cai"]["session_cached_sum"]
    inter_cpp_session = inter["cpp20"]["session_cached_sum"]

    cai_solved_n = int(cai_s["solved_stats"]["count"])
    cpp_solved_n = int(cpp_s["solved_stats"]["count"])
    cai_fails_n = int(cai_s.get("failed_turns_count", 0))
    cpp_fails_n = int(cpp_s.get("failed_turns_count", 0))

    cai_att_str = f"**{cai_s['solved_stats']['mean_attempts']:.2f}**" if cai_solved_n > 0 else "**N/A**"
    cpp_att_str = f"{cpp_s['solved_stats']['mean_attempts']:.2f}" if cpp_solved_n > 0 else "N/A"

    cai_err_mean_str = f"**{cai_s['mean_error_feedback_tokens']:.1f}**" if cai_fails_n > 0 else "**N/A**"
    cpp_err_mean_str = f"{cpp_s['mean_error_feedback_tokens']:.1f}" if cpp_fails_n > 0 else "N/A"
    diag_note = fmt_diag_delta(
        cai_s["mean_error_feedback_tokens"],
        cpp_s["mean_error_feedback_tokens"],
        cai_fails_n,
        cpp_fails_n,
    )

    cai_out_mean = cai_s["solved_stats"]["output_sum"] / cai_solved_n if cai_solved_n > 0 else 0.0
    cpp_out_mean = cpp_s["solved_stats"]["output_sum"] / cpp_solved_n if cpp_solved_n > 0 else 0.0
    b_out_c, b_out_p, b_out_d = fmt_solved_pair(cai_out_mean, cpp_out_mean, cai_solved_n, cpp_solved_n)
    b_cac_c, b_cac_p, b_cac_d = fmt_solved_pair(
        cai_s["solved_stats"]["cached_mean"], cpp_s["solved_stats"]["cached_mean"], cai_solved_n, cpp_solved_n
    )
    b_unc_c, b_unc_p, b_unc_d = fmt_solved_pair(
        cai_s["solved_stats"]["uncached_mean"], cpp_s["solved_stats"]["uncached_mean"], cai_solved_n, cpp_solved_n
    )

    if inter_n > 0:
        c_out_row = (
            f"**{int(inter['cai']['output_sum'])}**",
            f"{int(inter['cpp20']['output_sum'])}",
            pct_diff_str(inter["cai"]["output_sum"], inter["cpp20"]["output_sum"]),
        )
        c_code_row = (
            f"**{int(inter['cai']['code_sum'])}**",
            f"{int(inter['cpp20']['code_sum'])}",
            pct_diff_str(inter["cai"]["code_sum"], inter["cpp20"]["code_sum"]),
        )
        c_ses_row = (
            f"**{int(inter_cai_session)}**",
            f"{int(inter_cpp_session)}",
            pct_diff_str(inter_cai_session, inter_cpp_session),
        )
        c_unc_row = (
            f"**{int(inter['cai']['uncached_sum'])}**",
            f"{int(inter['cpp20']['uncached_sum'])}",
            pct_diff_str(inter["cai"]["uncached_sum"], inter["cpp20"]["uncached_sum"]),
        )
    else:
        c_out_row = ("**N/A**", "N/A", "N/A")
        c_code_row = ("**N/A**", "N/A", "N/A")
        c_ses_row = ("**N/A**", "N/A", "N/A")
        c_unc_row = ("**N/A**", "N/A", "N/A")

    reasoning_desc = str(report.get("reasoning_effort", "default"))
    if report.get("disable_thinking_template"):
        reasoning_desc += " (enable_thinking=false)"

    lines.extend(
        [
            f"- **Timestamp (UTC):** `{report['timestamp_utc']}`",
            f"- **Model:** `{report['model']}` (`{'mock offline fixtures' if report['mock_mode'] else report['base_url']}`)",
            f"- **Temperature / Max Tokens / Reasoning / Attempts:** `{report['temperature']}` / `{report.get('max_tokens', 1024)}` / `{reasoning_desc}` / `k = {k}` (`exec_timeout = {report['exec_timeout_sec']}s`)",
            f"- **C++20 Compiler Driver:** `{report['cpp_compiler']}` (isolated `/c /diagnostics:caret` + shared C++20 hidden tests)",
            f"- **Tokenizer Accounting:** API `usage` with `tiktoken` (`o200k_base`) breakdown",
            "",
            "---",
            "",
            f"## 1. Accuracy & Repair Efficiency ({n_tasks} Tasks)",
            "",
            f"| Metric | **{label}** | **C++20** | Delta / Note |",
            "| :--- | ---: | ---: | :--- |",
            f"| **`Pass@1` (Zero-Shot)** | **{cai_s['pass_at_1']}/{n_tasks} ({cai_s['pass_at_1_pct']:.1f}%)** | {cpp_s['pass_at_1']}/{n_tasks} ({cpp_s['pass_at_1_pct']:.1f}%) | `{cai_s['pass_at_1'] - cpp_s['pass_at_1']:+d}` tasks |",
            f"| **`Pass@{k}` (With Compiler Repair)** | **{cai_s['pass_at_k']}/{n_tasks} ({cai_s['pass_at_k_pct']:.1f}%)** | {cpp_s['pass_at_k']}/{n_tasks} ({cpp_s['pass_at_k_pct']:.1f}%) | `{cai_s['pass_at_k'] - cpp_s['pass_at_k']:+d}` tasks |",
            f"| **Mean Attempts (Solved Tasks)** | {cai_att_str} | {cpp_att_str} | Lower means fewer repair loops |",
            f"| **System-Prompt Cost** | `{cai_s['system_prompt_tokens']}` | `{cpp_s['system_prompt_tokens']}` | Each distinct prompt counted once |",
            f"| **Mean Error-Feedback Tokens / Failed Turn** | {cai_err_mean_str} | {cpp_err_mean_str} | {diag_note} |",
            "",
            "---",
            "",
            "## 2. Three-Way Tokens-to-Green Accounting",
            "",
            f"| Aggregation Scope | Metric | **{label}** | **C++20** | CAI vs. C++20 |",
            "| :--- | :--- | ---: | ---: | ---: |",
            f"| **A. All {n_tasks} Tasks Total** *(incl. failed retries)* | **Generated Output Tokens** | **{int(cai_s['all_stats']['output_sum'])}** *(visible: {int(cai_s['all_stats'].get('visible_output_sum', 0))}, think: {int(cai_s['all_stats'].get('reasoning_sum', 0))}, code: {int(cai_s['all_stats']['code_sum'])})* | {int(cpp_s['all_stats']['output_sum'])} *(visible: {int(cpp_s['all_stats'].get('visible_output_sum', 0))}, think: {int(cpp_s['all_stats'].get('reasoning_sum', 0))}, code: {int(cpp_s['all_stats']['code_sum'])})* | {pct_diff_str(cai_s['all_stats']['output_sum'], cpp_s['all_stats']['output_sum'])} |",
            f"| **A. All {n_tasks} Tasks Total** | **Pure Extracted Code Tokens** | **{int(cai_s['all_stats']['code_sum'])}** | {int(cpp_s['all_stats']['code_sum'])} | {pct_diff_str(cai_s['all_stats']['code_sum'], cpp_s['all_stats']['code_sum'])} |",
            f"| **A. All {n_tasks} Tasks Total** | Error-Feedback Tokens Sent | **{int(cai_s['all_stats']['feedback_sum'])}** | {int(cpp_s['all_stats']['feedback_sum'])} | {pct_diff_str(cai_s['all_stats']['feedback_sum'], cpp_s['all_stats']['feedback_sum'])} |",
            f"| **A. All {n_tasks} Tasks Total** | **Total Tokens (Session Prompt-Cached)** | **{int(cai_session_cached)}** | {int(cpp_session_cached)} | {pct_diff_str(cai_session_cached, cpp_session_cached)} |",
            f"| **A. All {n_tasks} Tasks Total** | Total Tokens (Per-Task Cached) | **{int(cai_s['all_stats']['cached_sum'])}** | {int(cpp_s['all_stats']['cached_sum'])} | {pct_diff_str(cai_s['all_stats']['cached_sum'], cpp_s['all_stats']['cached_sum'])} |",
            f"| **A. All {n_tasks} Tasks Total** | Total Tokens (Uncached Raw API Sum) | **{int(cai_s['all_stats']['uncached_sum'])}** | {int(cpp_s['all_stats']['uncached_sum'])} | {pct_diff_str(cai_s['all_stats']['uncached_sum'], cpp_s['all_stats']['uncached_sum'])} |",
            f"| **B. Mean per Solved Task** *(CAI n={cai_solved_n}, C++ n={cpp_solved_n})* | Mean Output Tokens-to-Green | {b_out_c} | {b_out_p} | {b_out_d} |",
            f"| **B. Mean per Solved Task** | Mean Total (Per-Task Cached) | {b_cac_c} | {b_cac_p} | {b_cac_d} |",
            f"| **B. Mean per Solved Task** | Mean Total (Uncached Raw API) | {b_unc_c} | {b_unc_p} | {b_unc_d} |",
            f"| **C. Matched Intersection** *(Both Solved: n={inter_n})* | **Matched Output Tokens** | {c_out_row[0]} | {c_out_row[1]} | {c_out_row[2]} |",
            f"| **C. Matched Intersection** *(n={inter_n})* | **Matched Pure Code Tokens** | {c_code_row[0]} | {c_code_row[1]} | {c_code_row[2]} |",
            f"| **C. Matched Intersection** *(n={inter_n})* | **Matched Total (Session Prompt-Cached)** | {c_ses_row[0]} | {c_ses_row[1]} | {c_ses_row[2]} |",
            f"| **C. Matched Intersection** *(n={inter_n})* | Matched Total (Uncached Raw API) | {c_unc_row[0]} | {c_unc_row[1]} | {c_unc_row[2]} |",
            "",
            "---",
            "",
            "## 3. Per-Task Trajectory Breakdown",
            "",
            "| Task | CAI Status (Turns) | C++20 Status (Turns) | CAI Out / Err Tok | C++20 Out / Err Tok | CAI Cached / Uncached | C++20 Cached / Uncached |",
            "| :--- | :---: | :---: | ---: | ---: | ---: | ---: |",
        ]
    )

    for row in report["tasks"]:
        c = row["cai"]
        p = row["cpp20"]
        c_st = f"{'PASS' if c['solved'] else 'FAIL'} ({c['attempts_used']})"
        p_st = f"{'PASS' if p['solved'] else 'FAIL'} ({p['attempts_used']})"
        lines.append(
            f"| `{row['task_id']}` | {c_st} | {p_st} | "
            f"**{c['output_tokens_total']}** / {c['error_feedback_tokens_sent']} | "
            f"{p['output_tokens_total']} / {p['error_feedback_tokens_sent']} | "
            f"**{c['tokens_prompt_cached']}** / {c['tokens_uncached_api_sum']} | "
            f"{p['tokens_prompt_cached']} / {p['tokens_uncached_api_sum']} |"
        )

    lines.extend(
        [
            "",
            "---",
            "",
            "## 4. Error Category Histogram Across Failed Turns",
            "",
            f"- **CAI Error Codes:** `{json.dumps(cai_s['error_histogram'])}`",
            f"- **C++20 Error Codes:** `{json.dumps(cpp_s['error_histogram'])}`",
            "",
        ]
    )
    if "v04" in report["suite_summaries"]:
        lines += ["E11-E20 share specifications with the static corpus. Live prompts exclude reference "
                  "implementations, mock answers and hidden cases.", ""]
    if "v05" in report["suite_summaries"]:
        lines += ["E21-E30 share specifications with the static corpus. Live prompts exclude reference "
                  "implementations, mock answers and hidden cases.", ""]
    if report["suite"] == "all":
        lines += ["## Results by suite", "", "| Suite | Tasks | CAI Pass@1 | C++20 Pass@1 | "
                  f"CAI Pass@{k} | C++20 Pass@{k} | Matched |",
                  "| --- | ---: | ---: | ---: | ---: | ---: | ---: |"]
        for suite, group in report["suite_summaries"].items():
            c, p = group["cai"], group["cpp20"]
            lines.append(f"| {suite} | {c['all_stats']['count']} | {c['pass_at_1']} | {p['pass_at_1']} | "
                         f"{c['pass_at_k']} | {p['pass_at_k']} | {group['matched_intersection']['count']} |")
        lines.append("")
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Run live or --mock Zero-Shot & Repair-Loop LLM Benchmark (CAI vs. C++20)."
    )
    parser.add_argument("--suite", choices=SUITES, default="v03", help="v03 (default), v04, v05 or all")
    parser.add_argument(
        "--base-url",
        default=os.environ.get("OPENAI_BASE_URL", "http://localhost:1234/v1"),
        help="OpenAI-compatible API base URL (default: http://localhost:1234/v1 for LM Studio).",
    )
    parser.add_argument(
        "--model",
        default=os.environ.get("OPENAI_MODEL", "auto"),
        help="Model identifier (default: 'auto', querying GET /v1/models).",
    )
    parser.add_argument(
        "--api-key",
        default="",
        help="Bearer API key (default: GEMINI_API_KEY, then OPENAI_API_KEY, then 'lm-studio').",
    )
    parser.add_argument("--temperature", type=float, default=0.0)
    parser.add_argument("--max-tokens", type=int, default=1024)
    parser.add_argument(
        "--reasoning-effort",
        choices=["default", "none", "low", "medium", "high"],
        default="default",
        help=(
            "Optional reasoning_effort parameter for hybrid thinking models "
            "(when set to 'none' on localhost/127.0.0.1, also sets chat_template_kwargs.enable_thinking=false)."
        ),
    )
    parser.add_argument(
        "--disable-thinking-template",
        action="store_true",
        help=(
            "Explicitly send chat_template_kwargs={'enable_thinking': False} for local Jinja-templated "
            "hybrid reasoning models (e.g. Qwen3/Qwen3.5 in llama.cpp, LM Studio, or vLLM)."
        ),
    )
    parser.add_argument("--max-attempts", type=int, default=3)
    parser.add_argument("--timeout", type=float, default=180.0, help="HTTP request timeout in seconds.")
    parser.add_argument(
        "--request-delay",
        type=float,
        default=0.0,
        help="Minimum seconds to sleep between consecutive live LLM API requests (default: 0.0).",
    )
    parser.add_argument(
        "--max-retries",
        type=int,
        default=DEFAULT_MAX_RETRIES,
        help=f"Max retry attempts on HTTP 429/5xx or transient network errors (default: {DEFAULT_MAX_RETRIES}).",
    )
    parser.add_argument(
        "--exec-timeout",
        type=float,
        default=5.0,
        help="Per-binary execution timeout in seconds to catch infinite loops (default: 5.0).",
    )
    parser.add_argument(
        "--max-error-chars",
        type=int,
        default=1500,
        help="Max C++20 compiler diagnostic characters fed back per failed turn (default: 1500).",
    )
    parser.add_argument(
        "--tasks",
        default="",
        help="Optional comma-separated task ID prefix filter (e.g. 'E01,E05').",
    )
    parser.add_argument(
        "--mock",
        action="store_true",
        help="Run deterministic offline 1-shot + 2-turn repair self-test through real cai & C++20 compilers.",
    )
    parser.add_argument(
        "--resume",
        action="store_true",
        help="Resume from existing JSON report file (derived from --output or --output-json), skipping completed tasks.",
    )
    parser.add_argument(
        "--output",
        "--output-md",
        dest="output_md",
        default="",
        help="Markdown report output path (default: a new directory under build/benchmark_reports).",
    )
    parser.add_argument(
        "--output-json",
        default="",
        help="Raw JSON trace output path (default: derived from --output with .json suffix, or a new run directory).",
    )
    args = parser.parse_args()

    if args.max_attempts < 1:
        parser.error("--max-attempts must be positive")
    try:
        selected_tasks = select_tasks(args.suite, args.tasks)
        out_md, out_json = output_paths(args)
    except ValueError as exc:
        parser.error(str(exc))
    if args.resume and not out_json.is_file():
        parser.error(f"No report to resume at {out_json}")
    if args.mock:
        selected_tasks = [
            domain.with_mock_turns(t) if TASK_SUITE[t.task_id] == "v04"
            else (systems.with_mock_turns(t) if TASK_SUITE[t.task_id] == "v05" else t)
            for t in selected_tasks
        ]

    api_key = resolve_api_key(args.api_key) if not args.mock else ""
    throttler = RequestThrottler(args.request_delay) if (not args.mock and args.request_delay > 0.0) else None
    cai_bin = find_cai_binary()
    toolchain = CppToolchain()
    prompts = {key: extract_cai_cheatsheet(key) for key in CATALOG if args.suite in ("all", key)}
    enc = tiktoken.get_encoding("o200k_base")

    if args.mock:
        model_name = "mock-2turn-self-test"
    elif args.model == "auto":
        model_name = resolve_auto_model(args.base_url, api_key, args.timeout)
    else:
        model_name = args.model

    # Fingerprint the entire suite so an E01/E11 smoke run can expand on resume.
    # No key or reference source is serialized into this metadata.
    catalog = select_tasks(args.suite)
    fingerprint = {
        "suite": args.suite, "model": model_name, "base_url": args.base_url, "mock": args.mock,
        "max_tokens": args.max_tokens, "temperature": args.temperature, "attempts": args.max_attempts,
        "reasoning": args.reasoning_effort, "disable_thinking": args.disable_thinking_template,
        "exec_timeout": args.exec_timeout, "max_error_chars": args.max_error_chars,
        "compiler": toolchain.compiler, "compiler_revision": compiler_revision(),
        "binary_sha256": hashlib.sha256(cai_bin.read_bytes()).hexdigest(),
        "tiktoken": tiktoken.__version__,
        "prompt_sha256": {
            f"{key}_{lang}": hashlib.sha256(build_system_prompt(lang, prompt, key).encode()).hexdigest()
            for key, prompt in prompts.items() for lang in ("cai", "cpp20")
        },
        "tasks_sha256": hashlib.sha256(repr(catalog).encode()).hexdigest(),
        "runner_sha256": hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
    }
    delay_note = f" | delay={args.request_delay:.1f}s" if (not args.mock and args.request_delay > 0.0) else ""
    print(
        f"Running CAI {args.suite} vs. C++20 LLM Repair Benchmark | mode={'MOCK' if args.mock else 'LIVE'} | "
        f"model={model_name} | compiler={toolchain.compiler} | tasks={len(selected_tasks)} | k={args.max_attempts}{delay_note}"
    )

    task_results: list[dict[str, Any]] = []

    def build_lang_summary(records: list[dict[str, Any]]) -> dict[str, Any]:
        n = len(records)
        p1 = sum(1 for r in records if r["pass_at_1"])
        pk = sum(1 for r in records if r["solved"])
        solved_recs = [r for r in records if r["solved"]]
        failed_attempts = [
            att
            for r in records
            for att in r["attempts"]
            if not att["passed"]
        ]
        mean_err_toks = (
            round(sum(a["error_feedback_tokens"] for a in failed_attempts) / len(failed_attempts), 1)
            if failed_attempts
            else 0.0
        )
        hist = dict(Counter(code for r in records for code in r["error_codes"]))
        return {
            "pass_at_1": p1,
            "pass_at_1_pct": round(100.0 * p1 / n, 1) if n else 0.0,
            "pass_at_k": pk,
            "pass_at_k_pct": round(100.0 * pk / n, 1) if n else 0.0,
            "system_prompt_tokens": unique_prompt_cost(records),
            "failed_turns_count": len(failed_attempts),
            "mean_error_feedback_tokens": mean_err_toks,
            "error_histogram": hist,
            "all_stats": summarize_subset(records),
            "solved_stats": summarize_subset(solved_recs),
        }

    def summarize(completed_results: list[dict[str, Any]]) -> dict[str, Any]:
        c_recs = [r["cai"] for r in completed_results]
        p_recs = [r["cpp20"] for r in completed_results]
        m_cai = [r["cai"] for r in completed_results if r["cai"]["solved"] and r["cpp20"]["solved"]]
        m_cpp = [r["cpp20"] for r in completed_results if r["cai"]["solved"] and r["cpp20"]["solved"]]
        return {
            "cai": build_lang_summary(c_recs),
            "cpp20": build_lang_summary(p_recs),
            "matched_intersection": {
                "count": len(m_cai), "cai": summarize_subset(m_cai), "cpp20": summarize_subset(m_cpp)
            },
        }

    def save_current_report(completed_results: list[dict[str, Any]]) -> dict[str, Any]:
        groups = {key: [r for r in completed_results if TASK_SUITE[r["task_id"]] == key] for key in prompts}
        rep: dict[str, Any] = {
            "suite": args.suite,
            "resume_metadata": fingerprint,
            "timestamp_utc": dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
            "mock_mode": bool(args.mock),
            "base_url": args.base_url,
            "model": model_name,
            "temperature": args.temperature,
            "max_tokens": args.max_tokens,
            "reasoning_effort": args.reasoning_effort,
            "disable_thinking_template": bool(
                args.disable_thinking_template
                or (args.reasoning_effort == "none" and not args.mock and is_local_endpoint(args.base_url))
            ),
            "max_attempts": args.max_attempts,
            "request_delay_sec": args.request_delay,
            "exec_timeout_sec": args.exec_timeout,
            "cpp_compiler": f"{toolchain.kind}:{Path(toolchain.compiler).name}",
            "num_tasks": len(completed_results),
            "summary": summarize(completed_results),
            "suite_summaries": {key: summarize(rows) for key, rows in groups.items() if rows},
            "tasks": completed_results,
        }
        out_json.parent.mkdir(parents=True, exist_ok=True)
        out_md.parent.mkdir(parents=True, exist_ok=True)
        out_json.write_text(json.dumps(rep, indent=2) + "\n", encoding="utf-8")
        out_md.write_text(render_markdown(rep), encoding="utf-8")
        return rep

    resumed_by_id: dict[str, dict[str, Any]] = {}
    if args.resume:
        existing = json.loads(out_json.read_text(encoding="utf-8"))
        if existing.get("resume_metadata") != fingerprint:
            parser.error("Cannot resume with different suites, prompts, tasks, compilers or settings")
        selected_ids = {t.task_id for t in selected_tasks}
        for entry in existing["tasks"]:
            tid = entry["task_id"]
            if tid not in selected_ids or tid in resumed_by_id:
                parser.error("Resume requires all previous task IDs exactly once")
            resumed_by_id[tid] = entry

    work_parent = WORK_DIR / args.suite
    work_parent.mkdir(parents=True, exist_ok=True)
    for idx, task in enumerate(selected_tasks, 1):
        if task.task_id in resumed_by_id:
            prev = resumed_by_id[task.task_id]
            cai_res = prev["cai"]
            cpp_res = prev["cpp20"]
            task_results.append({"task_id": task.task_id, "cai": cai_res, "cpp20": cpp_res})
            c_tag = f"CAI:{'OK' if cai_res['solved'] else 'FAIL'}@{cai_res['attempts_used']}({cai_res['output_tokens_total']}t)"
            p_tag = f"C++:{'OK' if cpp_res['solved'] else 'FAIL'}@{cpp_res['attempts_used']}({cpp_res['output_tokens_total']}t)"
            print(f"[{idx:02d}/{len(selected_tasks):02d}] {task.task_id} [RESUMED] {c_tag} | {p_tag}", flush=True)
            continue

        print(f"[{idx:02d}/{len(selected_tasks):02d}] {task.task_id}", flush=True)
        prompt = prompts[TASK_SUITE[task.task_id]]
        with tempfile.TemporaryDirectory(dir=work_parent, prefix=task.task_id + "_") as work:
            args.work_dir = Path(work)
            cai_res = evaluate_task_for_language(
                task, "cai", args, api_key, model_name, prompt, cai_bin, toolchain, enc, throttler
            )
            cpp_res = evaluate_task_for_language(
                task, "cpp20", args, api_key, model_name, prompt, cai_bin, toolchain, enc, throttler
            )
        task_results.append({"task_id": task.task_id, "cai": cai_res, "cpp20": cpp_res})

        c_tag = f"CAI:{'OK' if cai_res['solved'] else 'FAIL'}@{cai_res['attempts_used']}({cai_res['output_tokens_total']}t)"
        p_tag = f"C++:{'OK' if cpp_res['solved'] else 'FAIL'}@{cpp_res['attempts_used']}({cpp_res['output_tokens_total']}t)"
        print(f"  => {c_tag} | {p_tag}", flush=True)
        remaining = [resumed_by_id[t.task_id] for t in selected_tasks[idx:] if t.task_id in resumed_by_id]
        save_current_report(task_results + remaining)

    report = save_current_report(task_results)

    cai_s = report["summary"]["cai"]
    cpp_s = report["summary"]["cpp20"]
    print(
        f"\nDone! Pass@1: CAI={cai_s['pass_at_1']}/{len(selected_tasks)} vs C++20={cpp_s['pass_at_1']}/{len(selected_tasks)} | "
        f"Pass@{args.max_attempts}: CAI={cai_s['pass_at_k']}/{len(selected_tasks)} vs C++20={cpp_s['pass_at_k']}/{len(selected_tasks)}"
    )
    print(f"Report written to: {out_md}")
    print(f"JSON trace written to: {out_json}")

    if args.mock and (
        cai_s["pass_at_k"] != len(selected_tasks) or cpp_s["pass_at_k"] != len(selected_tasks)
    ):
        print("ERROR: --mock self-test expected 100% Pass@k after Turn-2 repairs!", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
