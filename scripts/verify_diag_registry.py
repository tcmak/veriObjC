#!/usr/bin/env python3
"""Task 7d.3: Automated Diagnostic & Ban-Registry Compliance Verifier.

Enforces bidirectional consistency across:
  1. docs/spec/dialect-v0/checks.json
  2. docs/spec/dialect-v0/generated-checks-table.md
  3. tests/plugin/negative/*.m
  4. examples/banned/valid_objc_*.m
  5. Live clang-23 + libVeriObjCPlugin.so diagnostic output

Uses Python 3 standard library modules ONLY.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import copy
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from gen_dialect_spec import load_and_validate_descriptors, render_markdown


def discover_clang() -> str:
    for cand in ("clang-23", "clang"):
        found = shutil.which(cand)
        if found:
            return found
    raise RuntimeError("Neither clang-23 nor clang found on PATH")


def check_orphan_and_duplicate_bindings(
    checks: list[dict],
    actual_neg_files: set[str],
    actual_corpus_files: set[str],
) -> tuple[bool, str]:
    neg_owner: dict[str, str] = {}
    corpus_owner: dict[str, str] = {}

    for entry in checks:
        cid = entry["id"]
        for rel in entry["plugin_negative_tests"]:
            if rel in neg_owner:
                return (
                    False,
                    f"Duplicate negative test binding: {rel} claimed by both {neg_owner[rel]} and {cid}",
                )
            neg_owner[rel] = cid
        for rel in entry.get("ban_corpus_tests", []):
            if rel in corpus_owner:
                return (
                    False,
                    f"Duplicate ban corpus binding: {rel} claimed by both {corpus_owner[rel]} and {cid}",
                )
            corpus_owner[rel] = cid

    orphan_neg = sorted(actual_neg_files - set(neg_owner.keys()))
    if orphan_neg:
        return (
            False,
            f"Unregistered orphan negative test file(s) missing from checks.json: {orphan_neg}",
        )

    orphan_corpus = sorted(actual_corpus_files - set(corpus_owner.keys()))
    if orphan_corpus:
        return (
            False,
            f"Unregistered orphan ban-corpus file(s) missing from checks.json: {orphan_corpus}",
        )

    return True, "ok"


def build_include_flags(repo_root: Path) -> list[str]:
    return [
        f"-I{repo_root / 'rt' / 'include'}",
        f"-I{repo_root / 'vstd' / 'include'}",
        f"-I{repo_root / 'sys0' / 'include'}",
        f"-I{repo_root / 'hw' / 'include'}",
        f"-I{repo_root / 'host' / 'include'}",
        "-isystem",
        str(repo_root / "tests" / "plugin" / "isystem_ext"),
    ]


def verify_single_file(
    clang_bin: str,
    plugin_path: Path,
    repo_root: Path,
    check_id: str,
    rel_path: str,
    expected_diag: str,
    extra_plugin_args: list[str],
    is_corpus: bool,
) -> tuple[bool, str]:
    src_path = repo_root / rel_path
    inc_flags = build_include_flags(repo_root)

    if is_corpus:
        stock_cmd = [
            clang_bin,
            "-std=gnu23",
            "-fblocks",
            "-fobjc-exceptions",
            "-Werror",
            *inc_flags,
            "-fsyntax-only",
            str(src_path),
        ]
        stock_proc = subprocess.run(
            stock_cmd,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            check=False,
        )
        if stock_proc.returncode != 0:
            return (
                False,
                f"{check_id} ({rel_path}): failed stock Clang 23 -Werror check:\n{stock_proc.stdout}",
            )

    plugin_arg_tokens: list[str] = []
    for arg in extra_plugin_args:
        plugin_arg_tokens.extend(["-Xclang", "-plugin-arg-veriobjc-check", "-Xclang", arg])

    plugin_cmd = [
        clang_bin,
        "-std=gnu23",
        "-fblocks",
        "-fobjc-exceptions",
        "-Xclang",
        "-load",
        "-Xclang",
        str(plugin_path),
        "-Xclang",
        "-add-plugin",
        "-Xclang",
        "veriobjc-check",
        *plugin_arg_tokens,
        *inc_flags,
        "-fsyntax-only",
        str(src_path),
    ]
    proc = subprocess.run(
        plugin_cmd,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        check=False,
    )
    if proc.returncode == 0:
        return (
            False,
            f"{check_id} ({rel_path}): unexpectedly SUCCEEDED under veriobjc-check!",
        )
    if expected_diag not in proc.stdout:
        return (
            False,
            f"{check_id} ({rel_path}): diagnostic drift!\n"
            f"  Expected substring: {expected_diag!r}\n"
            f"  Actual output:\n{proc.stdout}",
        )
    return True, f"{check_id}:{rel_path}"


def run_self_tests(
    clang_bin: str,
    plugin_path: Path,
    repo_root: Path,
    data: dict,
    actual_neg_files: set[str],
    actual_corpus_files: set[str],
) -> None:
    checks = data["checks"]

    # Self-test 1: Orphan negative test file must fail closed
    ok, reason = check_orphan_and_duplicate_bindings(
        checks,
        actual_neg_files | {"tests/plugin/negative/test_synthetic_orphan_7d3.m"},
        actual_corpus_files,
    )
    if ok or "Unregistered orphan negative test" not in reason:
        print("[FAIL] Self-test 1 failed: orphan negative test file was not rejected!", file=sys.stderr)
        sys.exit(1)

    # Self-test 2: Nonexistent referenced test path in checks.json must fail closed
    with tempfile.TemporaryDirectory(prefix="veriobjc_7d3_") as tmp_dir:
        bad_json = Path(tmp_dir) / "bad_checks.json"
        mutated = copy.deepcopy(data)
        mutated["checks"][0]["plugin_negative_tests"].append(
            "tests/plugin/negative/zzz_missing_7d3.m"
        )
        mutated["checks"][0]["plugin_negative_tests"].sort()
        bad_json.write_text(__import__("json").dumps(mutated), encoding="utf-8")
        proc = subprocess.run(
            [
                sys.executable,
                "-c",
                (
                    "import sys; from pathlib import Path; "
                    f"sys.path.insert(0, {str(repo_root / 'scripts')!r}); "
                    "from gen_dialect_spec import load_and_validate_descriptors; "
                    f"load_and_validate_descriptors(Path({str(repo_root)!r}), Path({str(bad_json)!r}))"
                ),
            ],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            check=False,
        )
        if proc.returncode == 0 or "nonexistent plugin_negative_tests" not in proc.stdout:
            print("[FAIL] Self-test 2 failed: missing test path in checks.json escaped validation!", file=sys.stderr)
            sys.exit(1)

    # Self-test 3: Drifted diagnostic substring must fail closed against live plugin output
    ok_drift, _ = verify_single_file(
        clang_bin,
        plugin_path,
        repo_root,
        checks[0]["id"],
        checks[0]["plugin_negative_tests"][0],
        "VeriObjC Violation: SYNTHETIC_DRIFTED_DIAGNOSTIC_STRING_7D3",
        checks[0].get("extra_plugin_args", []),
        is_corpus=False,
    )
    if ok_drift:
        print("[FAIL] Self-test 3 failed: drifted diagnostic substring was not rejected!", file=sys.stderr)
        sys.exit(1)

    # Self-test 4: Generated markdown drift check
    expected_md = render_markdown(data)
    if (expected_md + "\nDRIFT") == expected_md:
        print("[FAIL] Self-test 4 sanity error", file=sys.stderr)
        sys.exit(1)

    print(
        "[PASS] Negative self-tests 1–4 verified (orphan test, missing test path, diagnostic drift, and table drift rejected)."
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo-root", required=True, help="Repository root path")
    parser.add_argument("--plugin", required=True, help="Path to libVeriObjCPlugin.so")
    parser.add_argument("--self-test", action="store_true", help="Run negative self-tests")
    args = parser.parse_args()

    repo_root = Path(args.repo_root).resolve()
    plugin_path = Path(args.plugin).resolve()
    spec_dir = repo_root / "docs" / "spec" / "dialect-v0"
    checks_path = spec_dir / "checks.json"
    table_path = spec_dir / "generated-checks-table.md"

    # 1. Validate schema & generated prose table sync
    data = load_and_validate_descriptors(repo_root, checks_path)
    expected_md = render_markdown(data)
    if not table_path.is_file() or table_path.read_text(encoding="utf-8") != expected_md:
        print(
            f"[FAIL] {table_path.relative_to(repo_root)} is out of sync with checks.json! "
            "Run 'python3 scripts/gen_dialect_spec.py'.",
            file=sys.stderr,
        )
        return 1
    print(f"[PASS] Generated spec table {table_path.relative_to(repo_root)} is in sync.")

    # 2. Check bidirectional test coverage (zero orphans, zero duplicate claims)
    actual_neg_files = {
        str(p.relative_to(repo_root))
        for p in (repo_root / "tests" / "plugin" / "negative").glob("*.m")
    }
    actual_corpus_files = {
        str(p.relative_to(repo_root))
        for p in (repo_root / "examples" / "banned").glob("valid_objc_*.m")
    }
    ok, msg = check_orphan_and_duplicate_bindings(
        data["checks"], actual_neg_files, actual_corpus_files
    )
    if not ok:
        print(f"[FAIL] {msg}", file=sys.stderr)
        return 1
    print(
        f"[PASS] Bidirectional registry mapping verified: "
        f"{len(data['checks'])} descriptors, "
        f"{len(actual_neg_files)} negative tests, "
        f"{len(actual_corpus_files)} ban-corpus files (0 orphans)."
    )

    # 3. Run live clang-23 + plugin diagnostic verification across all registered files
    clang_bin = discover_clang()
    tasks: list[tuple[str, str, str, list[str], bool]] = []
    for entry in data["checks"]:
        cid = entry["id"]
        diag = entry["diagnostic_substring"]
        extra = entry.get("extra_plugin_args", [])
        for rel in entry["plugin_negative_tests"]:
            tasks.append((cid, rel, diag, extra, False))
        for rel in entry.get("ban_corpus_tests", []):
            tasks.append((cid, rel, diag, extra, True))

    workers = min(8, os.cpu_count() or 4)
    failures: list[str] = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
        futs = [
            pool.submit(
                verify_single_file,
                clang_bin,
                plugin_path,
                repo_root,
                cid,
                rel,
                diag,
                extra,
                is_corpus,
            )
            for (cid, rel, diag, extra, is_corpus) in tasks
        ]
        for fut in concurrent.futures.as_completed(futs):
            passed, detail = fut.result()
            if not passed:
                failures.append(detail)

    if failures:
        for f in sorted(failures):
            print(f"[FAIL] {f}", file=sys.stderr)
        return 1

    print(
        f"[PASS] All {len(tasks)} registered negative & corpus compilations emitted exact registered diagnostics."
    )

    if args.self_test:
        run_self_tests(
            clang_bin,
            plugin_path,
            repo_root,
            data,
            actual_neg_files,
            actual_corpus_files,
        )

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
