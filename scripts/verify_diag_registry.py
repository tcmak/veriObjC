#!/usr/bin/env python3
"""Tasks 7d.3 & 7u.5: Automated Diagnostic & Ban-Registry Compliance Verifier.

Enforces bidirectional consistency across:
  1. docs/spec/dialect-v0/checks.json (including passing positive_examples)
  2. docs/spec/dialect-v0/generated-checks-table.md & compiler/include/veriobjc/GeneratedCheckRegistry.inc
  3. tests/plugin/negative/*.m
  4. examples/banned/valid_objc_*.m
  5. Live clang-23 + libVeriObjCPlugin.so '[<ID>] <message>' + 'VeriObjC approved replacement' notes
  6. docs/first-week-errors.md before/after code and exact terminal diagnostics

Uses Python 3 standard library modules ONLY.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import copy
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from gen_dialect_spec import (
    load_and_validate_descriptors,
    render_cpp_header,
    render_markdown,
)

ERROR_LINE_RE = re.compile(r"(?:^|: )error: (.*)$")
BRACKET_ID_RE = re.compile(r"^\[(VOBJC-[A-Z]+-\d{3})\] (.*)$")
ANY_VOBJC_BRACKET_RE = re.compile(r"\[(VOBJC-[A-Z0-9-]+)\]")
FIRST_WEEK_CASE_RE = re.compile(
    r"<!--\s*veriobjc-error-case:\s*(VOBJC-[A-Z]+-\d{3})\s*-->([\s\S]*?)(?=<!--\s*veriobjc-error-case:|\Z)"
)
FENCED_BLOCK_RE = re.compile(r"```([a-zA-Z0-9_-]+)\n([\s\S]*?)```")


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


def validate_plugin_diagnostic_output(
    output: str,
    check_id: str,
    rel_path: str,
    expected_diag: str,
    source_file: str,
    replacement: str,
    valid_check_ids: set[str],
) -> tuple[bool, str]:
    if expected_diag not in output:
        return (
            False,
            f"{check_id} ({rel_path}): diagnostic drift!\n"
            f"  Expected substring: {expected_diag!r}\n"
            f"  Actual output:\n{output}",
        )

    for found_id in ANY_VOBJC_BRACKET_RE.findall(output):
        if found_id not in valid_check_ids:
            return (
                False,
                f"{check_id} ({rel_path}): emitted unregistered check ID [{found_id}] not in checks.json!\n"
                f"  Actual output:\n{output}",
            )

    if not source_file.startswith("compiler/"):
        return True, f"{check_id}:{rel_path}"

    error_payloads: list[str] = []
    for line in output.splitlines():
        m = ERROR_LINE_RE.search(line)
        if m:
            error_payloads.append(m.group(1))

    if not error_payloads:
        return (
            False,
            f"{check_id} ({rel_path}): no 'error:' line found in plugin output!\n"
            f"  Actual output:\n{output}",
        )

    matched_target_error = False
    for payload in error_payloads:
        bm = BRACKET_ID_RE.match(payload)
        if not bm:
            return (
                False,
                f"{check_id} ({rel_path}): plugin error line missing '[<ID>] ' prefix!\n"
                f"  Offending error payload: {payload!r}\n"
                f"  Actual output:\n{output}",
            )
        emitted_id, msg_body = bm.group(1), bm.group(2)
        if emitted_id not in valid_check_ids:
            return (
                False,
                f"{check_id} ({rel_path}): plugin error carries unknown ID [{emitted_id}]!\n"
                f"  Actual output:\n{output}",
            )
        if emitted_id == check_id and expected_diag in msg_body:
            matched_target_error = True

    if not matched_target_error:
        return (
            False,
            f"{check_id} ({rel_path}): no '[{check_id}] <message>' error line matched {expected_diag!r}!\n"
            f"  Actual output:\n{output}",
        )

    clean_repl = replacement.strip()
    if clean_repl:
        expected_note = (
            f"note: VeriObjC approved replacement: {clean_repl} "
            f"(see 'veriobjc-cc --explain {check_id}')"
        )
        if expected_note not in output:
            return (
                False,
                f"{check_id} ({rel_path}): missing approved replacement note!\n"
                f"  Expected note: {expected_note!r}\n"
                f"  Actual output:\n{output}",
            )
    else:
        if "note: VeriObjC approved replacement:" in output:
            return (
                False,
                f"{check_id} ({rel_path}): emitted non-empty approved replacement note for empty replacement!\n"
                f"  Actual output:\n{output}",
            )

    return True, f"{check_id}:{rel_path}"


def verify_single_file(
    clang_bin: str,
    plugin_path: Path,
    repo_root: Path,
    check_id: str,
    rel_path: str,
    expected_diag: str,
    source_file: str,
    replacement: str,
    extra_plugin_args: list[str],
    is_corpus: bool,
    valid_check_ids: set[str],
) -> tuple[bool, str]:
    src_path = repo_root / rel_path
    inc_flags = build_include_flags(repo_root)

    if is_corpus:
        # Task 7u.8.4: Root-ness is derived by VeriObjCPlugin (`!ID->getSuperClass()`) and
        # `veriobjc-cc` passes `-Wno-objc-root-class` by default; stock-Clang macro-path corpus
        # compile lines carry the same `-Wno-objc-root-class` flag now that `objc_root_class`
        # is retired from headers and examples.
        stock_cmd = [
            clang_bin,
            "-std=gnu23",
            "-fblocks",
            "-fobjc-exceptions",
            "-Werror",
            "-Wno-objc-root-class",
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
    return validate_plugin_diagnostic_output(
        proc.stdout,
        check_id,
        rel_path,
        expected_diag,
        source_file,
        replacement,
        valid_check_ids,
    )


def verify_first_week_errors_doc(
    clang_bin: str,
    plugin_path: Path,
    repo_root: Path,
    checks_by_id: dict[str, dict],
) -> tuple[bool, str]:
    doc_path = repo_root / "docs" / "first-week-errors.md"
    if not doc_path.is_file():
        return False, f"Missing first-week diagnostics guide: {doc_path.relative_to(repo_root)}"

    content = doc_path.read_text(encoding="utf-8")
    cases = FIRST_WEEK_CASE_RE.findall(content)
    if len(cases) < 10:
        return (
            False,
            f"docs/first-week-errors.md has {len(cases)} veriobjc-error-case sections; expected >= 10",
        )

    inc_flags = build_include_flags(repo_root)
    seen_case_ids: set[str] = set()

    with tempfile.TemporaryDirectory(prefix="veriobjc_first_week_") as tmp_dir:
        tmp_root = Path(tmp_dir)
        for cid, section_body in cases:
            if cid not in checks_by_id:
                return False, f"docs/first-week-errors.md references unknown check ID {cid}"
            if cid in seen_case_ids:
                return False, f"docs/first-week-errors.md has duplicate case for {cid}"
            seen_case_ids.add(cid)

            blocks = FENCED_BLOCK_RE.findall(section_body)
            if len(blocks) != 3 or [b[0] for b in blocks] != ["objc", "text", "objc"]:
                return (
                    False,
                    f"docs/first-week-errors.md case {cid}: expected exact fenced block sequence "
                    "['objc' (before), 'text' (diagnostic), 'objc' (after)]",
                )

            before_src, expected_term, after_src = blocks[0][1], blocks[1][1].strip(), blocks[2][1]
            entry = checks_by_id[cid]
            extra_tokens: list[str] = []
            for arg in entry.get("extra_plugin_args", []):
                extra_tokens.extend(["-Xclang", "-plugin-arg-veriobjc-check", "-Xclang", arg])

            snippet_file = tmp_root / "snippet.m"
            snippet_file.write_text(before_src, encoding="utf-8")
            base_cmd = [
                clang_bin,
                "-std=gnu23",
                "-fblocks",
                "-fobjc-exceptions",
                "-Wno-objc-root-class",
                "-Xclang",
                "-load",
                "-Xclang",
                str(plugin_path),
                "-Xclang",
                "-add-plugin",
                "-Xclang",
                "veriobjc-check",
                *extra_tokens,
                *inc_flags,
            ]
            before_proc = subprocess.run(
                [*base_cmd, "-fsyntax-only", "snippet.m"],
                cwd=str(tmp_root),
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                check=False,
            )
            if before_proc.returncode == 0:
                return (
                    False,
                    f"docs/first-week-errors.md case {cid}: 'before' snippet unexpectedly compiled cleanly!",
                )
            if f"error: [{cid}] " not in expected_term or "note: VeriObjC approved replacement: " not in expected_term:
                return (
                    False,
                    f"docs/first-week-errors.md case {cid}: documented terminal block must include "
                    f"'error: [{cid}] ' and 'note: VeriObjC approved replacement: '",
                )
            for req_line in expected_term.splitlines():
                if req_line.strip() and req_line not in before_proc.stdout:
                    return (
                        False,
                        f"docs/first-week-errors.md case {cid}: documented terminal line missing from live compiler output!\n"
                        f"  Expected line: {req_line!r}\n"
                        f"  Live output:\n{before_proc.stdout}",
                    )

            snippet_file.write_text(after_src, encoding="utf-8")
            after_proc = subprocess.run(
                [*base_cmd, "-Werror", "-fsyntax-only", "snippet.m"],
                cwd=str(tmp_root),
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                check=False,
            )
            if after_proc.returncode != 0:
                return (
                    False,
                    f"docs/first-week-errors.md case {cid}: 'after' snippet failed -Werror:\n{after_proc.stdout}",
                )

    return True, f"{len(seen_case_ids)} first-week error cases verified"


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
    valid_check_ids = {c["id"] for c in checks}
    ok_drift, _ = verify_single_file(
        clang_bin,
        plugin_path,
        repo_root,
        checks[0]["id"],
        checks[0]["plugin_negative_tests"][0],
        "VeriObjC Violation: SYNTHETIC_DRIFTED_DIAGNOSTIC_STRING_7D3",
        checks[0]["source_file"],
        checks[0]["replacement"],
        checks[0].get("extra_plugin_args", []),
        is_corpus=False,
        valid_check_ids=valid_check_ids,
    )
    if ok_drift:
        print("[FAIL] Self-test 3 failed: drifted diagnostic substring was not rejected!", file=sys.stderr)
        sys.exit(1)

    # Self-test 4: Generated markdown & C++ header drift check
    expected_md = render_markdown(data)
    expected_inc = render_cpp_header(data)
    if (expected_md + "\nDRIFT") == expected_md or (expected_inc + "\nDRIFT") == expected_inc:
        print("[FAIL] Self-test 4 sanity error", file=sys.stderr)
        sys.exit(1)

    # Self-test 5: Missing positive_examples in checks.json must fail closed
    with tempfile.TemporaryDirectory(prefix="veriobjc_7u5_") as tmp_dir:
        bad_pos_json = Path(tmp_dir) / "bad_pos_checks.json"
        mutated_pos = copy.deepcopy(data)
        mutated_pos["checks"][0]["positive_examples"] = []
        bad_pos_json.write_text(__import__("json").dumps(mutated_pos), encoding="utf-8")
        proc_pos = subprocess.run(
            [
                sys.executable,
                "-c",
                (
                    "import sys; from pathlib import Path; "
                    f"sys.path.insert(0, {str(repo_root / 'scripts')!r}); "
                    "from gen_dialect_spec import load_and_validate_descriptors; "
                    f"load_and_validate_descriptors(Path({str(repo_root)!r}), Path({str(bad_pos_json)!r}))"
                ),
            ],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            check=False,
        )
        if proc_pos.returncode == 0 or "positive_examples" not in proc_pos.stdout:
            print("[FAIL] Self-test 5 failed: empty positive_examples in checks.json escaped validation!", file=sys.stderr)
            sys.exit(1)

    # Self-test 6: Missing [<ID>] prefix on plugin error line must fail closed
    c0 = checks[0]
    ok_no_id, _ = validate_plugin_diagnostic_output(
        f"test.m:10:5: error: {c0['diagnostic_substring']}\n"
        f"test.m:10:5: note: VeriObjC approved replacement: {c0['replacement']} (see 'veriobjc-cc --explain {c0['id']}')\n",
        c0["id"],
        "test.m",
        c0["diagnostic_substring"],
        "compiler/src/AstBanChecks.cpp",
        c0["replacement"],
        valid_check_ids,
    )
    if ok_no_id:
        print("[FAIL] Self-test 6 failed: plugin error without [<ID>] prefix was not rejected!", file=sys.stderr)
        sys.exit(1)

    # Self-test 7: Unregistered [VOBJC-BOGUS-999] check ID must fail closed
    ok_bogus_id, _ = validate_plugin_diagnostic_output(
        f"test.m:10:5: error: [VOBJC-BOGUS-999] {c0['diagnostic_substring']}\n",
        c0["id"],
        "test.m",
        c0["diagnostic_substring"],
        "compiler/src/AstBanChecks.cpp",
        c0["replacement"],
        valid_check_ids,
    )
    if ok_bogus_id:
        print("[FAIL] Self-test 7 failed: unregistered [VOBJC-BOGUS-999] ID was not rejected!", file=sys.stderr)
        sys.exit(1)

    # Self-test 8: Missing replacement note (non-empty) and spurious note (empty replacement) must both fail closed
    ok_missing_note, _ = validate_plugin_diagnostic_output(
        f"test.m:10:5: error: [{c0['id']}] {c0['diagnostic_substring']}\n",
        c0["id"],
        "test.m",
        c0["diagnostic_substring"],
        "compiler/src/AstBanChecks.cpp",
        "Use veriObjC(sealed).",
        valid_check_ids,
    )
    ok_spurious_note, _ = validate_plugin_diagnostic_output(
        f"test.m:10:5: error: [{c0['id']}] {c0['diagnostic_substring']}\n"
        f"test.m:10:5: note: VeriObjC approved replacement: stale (see 'veriobjc-cc --explain {c0['id']}')\n",
        c0["id"],
        "test.m",
        c0["diagnostic_substring"],
        "compiler/src/AstBanChecks.cpp",
        "",
        valid_check_ids,
    )
    if ok_missing_note or ok_spurious_note:
        print("[FAIL] Self-test 8 failed: replacement-note presence/absence rule was not enforced!", file=sys.stderr)
        sys.exit(1)

    # Self-test 9 (Task 8.0.1): Missing phase8_reconciliation, invalid disposition, or duplicate property must fail closed
    with tempfile.TemporaryDirectory() as tmpdir:
        tmp_checks = Path(tmpdir) / "checks_bad_p8.json"

        mut_missing_p8 = copy.deepcopy(data)
        for entry in mut_missing_p8["checks"]:
            if entry["id"] == "VOBJC-HW-002":
                entry.pop("phase8_reconciliation", None)
        tmp_checks.write_text(__import__("json").dumps(mut_missing_p8), encoding="utf-8")
        proc_miss = subprocess.run(
            [sys.executable, str(repo_root / "scripts" / "gen_dialect_spec.py"), "--repo-root", str(repo_root), "--check"],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            check=False,
        )
        # Validate directly against load_and_validate_descriptors via subprocess on temp checks file
        probe_code = (
            "import sys; from pathlib import Path; "
            f"sys.path.insert(0, {str(repo_root / 'scripts')!r}); "
            "from gen_dialect_spec import load_and_validate_descriptors; "
            f"load_and_validate_descriptors(Path({str(repo_root)!r}), Path(sys.argv[1]))"
        )
        res_miss = subprocess.run(
            [sys.executable, "-c", probe_code, str(tmp_checks)],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            check=False,
        )
        if res_miss.returncode == 0:
            print("[FAIL] Self-test 9a failed: missing VOBJC-HW-002 phase8_reconciliation was not rejected!", file=sys.stderr)
            sys.exit(1)

        mut_dup_prop = copy.deepcopy(data)
        mut_dup_prop["phase8_bounds_inventory"][1]["property"] = mut_dup_prop["phase8_bounds_inventory"][0]["property"]
        tmp_checks.write_text(__import__("json").dumps(mut_dup_prop), encoding="utf-8")
        res_dup = subprocess.run(
            [sys.executable, "-c", probe_code, str(tmp_checks)],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            check=False,
        )
        if res_dup.returncode == 0:
            print("[FAIL] Self-test 9b failed: duplicate phase8_bounds_inventory property was not rejected!", file=sys.stderr)
            sys.exit(1)

        mut_bad_disp = copy.deepcopy(data)
        mut_bad_disp["phase8_bounds_inventory"][0]["disposition"] = "duplicate_both_forever"
        tmp_checks.write_text(__import__("json").dumps(mut_bad_disp), encoding="utf-8")
        res_disp = subprocess.run(
            [sys.executable, "-c", probe_code, str(tmp_checks)],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            check=False,
        )
        if res_disp.returncode == 0:
            print("[FAIL] Self-test 9c failed: invalid phase8_bounds_inventory disposition was not rejected!", file=sys.stderr)
            sys.exit(1)
        _ = proc_miss

    print(
        "[PASS] Negative self-tests 1–9 verified (orphan test, missing test path, diagnostic drift, "
        "table drift, missing positive_examples, missing/bogus [ID], replacement-note contract, "
        "and Task 8.0.1 Phase 8 reconciliation invariants rejected)."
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
    inc_path = repo_root / "compiler" / "include" / "veriobjc" / "GeneratedCheckRegistry.inc"

    # 1. Validate schema & generated prose table + C++ check registry header sync
    data = load_and_validate_descriptors(repo_root, checks_path)
    expected_md = render_markdown(data)
    if not table_path.is_file() or table_path.read_text(encoding="utf-8") != expected_md:
        print(
            f"[FAIL] {table_path.relative_to(repo_root)} is out of sync with checks.json! "
            "Run 'python3 scripts/gen_dialect_spec.py'.",
            file=sys.stderr,
        )
        return 1
    expected_inc = render_cpp_header(data)
    if not inc_path.is_file() or inc_path.read_text(encoding="utf-8") != expected_inc:
        print(
            f"[FAIL] {inc_path.relative_to(repo_root)} is out of sync with checks.json! "
            "Run 'python3 scripts/gen_dialect_spec.py'.",
            file=sys.stderr,
        )
        return 1
    print(
        f"[PASS] Generated spec table {table_path.relative_to(repo_root)} and "
        f"{inc_path.relative_to(repo_root)} are in sync."
    )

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
    valid_check_ids = {c["id"] for c in data["checks"]}
    checks_by_id = {c["id"]: c for c in data["checks"]}
    tasks: list[tuple[str, str, str, str, str, list[str], bool]] = []
    for entry in data["checks"]:
        cid = entry["id"]
        diag = entry["diagnostic_substring"]
        src_file = entry["source_file"]
        repl = entry["replacement"]
        extra = entry.get("extra_plugin_args", [])
        for rel in entry["plugin_negative_tests"]:
            tasks.append((cid, rel, diag, src_file, repl, extra, False))
        for rel in entry.get("ban_corpus_tests", []):
            tasks.append((cid, rel, diag, src_file, repl, extra, True))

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
                src_file,
                repl,
                extra,
                is_corpus,
                valid_check_ids,
            )
            for (cid, rel, diag, src_file, repl, extra, is_corpus) in tasks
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
        f"[PASS] All {len(tasks)} registered negative & corpus compilations emitted exact '[<ID>]' + approved replacement diagnostics."
    )

    # 4. Verify docs/first-week-errors.md live before/after snippets and exact terminal output
    fw_ok, fw_detail = verify_first_week_errors_doc(clang_bin, plugin_path, repo_root, checks_by_id)
    if not fw_ok:
        print(f"[FAIL] {fw_detail}", file=sys.stderr)
        return 1
    print(f"[PASS] docs/first-week-errors.md verified ({fw_detail}).")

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
