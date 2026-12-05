#!/usr/bin/env python3
"""Generate or verify docs/spec/dialect-v0/generated-checks-table.md from checks.json.

Single-source-of-truth generator for Task 7d.1 (VeriObjC Dialect Specification v0).
Uses Python 3 standard library modules ONLY (zero external package dependencies).
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

VALID_CATEGORIES = (
    "dynamic_dispatch",
    "memory_ownership",
    "metaprogramming_contracts",
    "hardware_streams",
)

CATEGORY_TITLES = {
    "dynamic_dispatch": "A. Dynamic Runtime & Closed-World Dispatch (`VOBJC-DYN-*`)",
    "memory_ownership": "B. Memory, Linear Ownership, Effects & Containers (`VOBJC-MEM-*`)",
    "metaprogramming_contracts": "C. Metaprogramming, Inference & SMT Contracts (`VOBJC-META-*`)",
    "hardware_streams": "D. Hardware Streams & Zero-DSP Kernels (`VOBJC-HW-*`)",
}

VALID_STAGES = ("SEMA", "AST", "CFG", "IR", "SMT")


def fail(msg: str) -> None:
    print(f"[FAIL] {msg}", file=sys.stderr)
    sys.exit(1)


def load_and_validate_descriptors(repo_root: Path, checks_path: Path) -> dict:
    if not checks_path.is_file():
        fail(f"Missing descriptor catalog: {checks_path}")

    try:
        data = json.loads(checks_path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        fail(f"Invalid JSON in {checks_path}: {exc}")

    if data.get("spec_version") != "dialect-v0":
        fail(f"Unexpected spec_version in {checks_path}: {data.get('spec_version')!r}")
    if data.get("schema_version") != 1:
        fail(f"Unexpected schema_version in {checks_path}: {data.get('schema_version')!r}")

    checks = data.get("checks")
    if not isinstance(checks, list) or not checks:
        fail(f"'checks' in {checks_path} must be a non-empty list")

    seen_ids: set[str] = set()
    for idx, entry in enumerate(checks):
        if not isinstance(entry, dict):
            fail(f"Descriptor #{idx} must be a JSON object")
        cid = entry.get("id", "")
        if not isinstance(cid, str) or not cid.startswith("VOBJC-"):
            fail(f"Descriptor #{idx} has invalid id: {cid!r}")
        if cid in seen_ids:
            fail(f"Duplicate check descriptor id: {cid}")
        seen_ids.add(cid)

        cat = entry.get("category")
        if cat not in VALID_CATEGORIES:
            fail(f"{cid}: invalid category {cat!r}; expected one of {VALID_CATEGORIES}")

        stage = entry.get("stage")
        if stage not in VALID_STAGES:
            fail(f"{cid}: invalid stage {stage!r}; expected one of {VALID_STAGES}")

        src = entry.get("source_file", "")
        if not isinstance(src, str) or not src or not (repo_root / src).is_file():
            fail(f"{cid}: missing or nonexistent source_file {src!r}")

        for str_key in ("summary", "diagnostic_substring", "replacement"):
            val = entry.get(str_key, "")
            if not isinstance(val, str) or not val.strip():
                fail(f"{cid}: field {str_key!r} must be a non-empty string")

        neg_tests = entry.get("plugin_negative_tests")
        if not isinstance(neg_tests, list) or not neg_tests:
            fail(f"{cid}: 'plugin_negative_tests' must be a non-empty list")
        if neg_tests != sorted(set(neg_tests)):
            fail(f"{cid}: 'plugin_negative_tests' must be unique and sorted")
        for rel in neg_tests:
            if not (repo_root / rel).is_file():
                fail(f"{cid}: nonexistent plugin_negative_tests path {rel!r}")

        corpus_tests = entry.get("ban_corpus_tests", [])
        if not isinstance(corpus_tests, list):
            fail(f"{cid}: 'ban_corpus_tests' must be a list")
        if corpus_tests != sorted(set(corpus_tests)):
            fail(f"{cid}: 'ban_corpus_tests' must be unique and sorted")
        for rel in corpus_tests:
            if not (repo_root / rel).is_file():
                fail(f"{cid}: nonexistent ban_corpus_tests path {rel!r}")

        extra_args = entry.get("extra_plugin_args", [])
        if not isinstance(extra_args, list) or not all(isinstance(a, str) for a in extra_args):
            fail(f"{cid}: 'extra_plugin_args' must be a list of strings")

    return data


def escape_md_cell(text: str) -> str:
    return text.replace("|", "\\|").replace("\n", " ").strip()


def format_test_basenames(paths: list[str]) -> str:
    if not paths:
        return "—"
    return ", ".join(f"`{Path(p).name}`" for p in paths)


def render_markdown(data: dict) -> str:
    checks: list[dict] = data["checks"]
    total_checks = len(checks)
    all_neg = {p for c in checks for p in c["plugin_negative_tests"]}
    all_corpus = {p for c in checks for p in c.get("ban_corpus_tests", [])}

    stage_counts = {s: sum(1 for c in checks if c["stage"] == s) for s in VALID_STAGES}

    lines: list[str] = [
        "<!-- GENERATED FILE: DO NOT EDIT MANUALLY -->",
        "<!-- Regenerate via: python3 scripts/gen_dialect_spec.py -->",
        "",
        "# 📋 VeriObjC Dialect v0 — Normative Check & Diagnostic Catalog",
        "",
        "Generated deterministically from [`checks.json`](./checks.json) (single source of truth, Task `7d.1`).",
        "Enforced in CI by `tests/integration/check_diag_registry.sh` (Task `7d.3`).",
        "",
        "## Summary Metrics",
        "",
        f"- **Registered Check Descriptors:** `{total_checks}`",
        f"- **Bound Negative Plugin Tests (`tests/plugin/negative/*.m`):** `{len(all_neg)}`",
        f"- **Bound Dual-Direction Corpus Files (`examples/banned/valid_objc_*.m`):** `{len(all_corpus)}`",
        "- **Checks by Enforcement Stage:** "
        + ", ".join(f"`{s}`: {stage_counts[s]}" for s in VALID_STAGES if stage_counts[s] > 0),
        "",
    ]

    for cat in VALID_CATEGORIES:
        cat_checks = [c for c in checks if c["category"] == cat]
        lines.append("---")
        lines.append("")
        lines.append(f"## {CATEGORY_TITLES[cat]} ({len(cat_checks)} checks)")
        lines.append("")
        lines.append(
            "| Check ID | Stage | Source | Normative Rule Summary | Diagnostic Substring | Negative Tests | Corpus Tests | Approved Replacement |"
        )
        lines.append("| :--- | :---: | :--- | :--- | :--- | :--- | :--- | :--- |")
        for c in cat_checks:
            extra = (
                f" *(flags: `{' '.join(c['extra_plugin_args'])}`)*"
                if c.get("extra_plugin_args")
                else ""
            )
            lines.append(
                f"| `{c['id']}` | `{c['stage']}` | `{Path(c['source_file']).name}` | "
                f"{escape_md_cell(c['summary'])}{extra} | "
                f"`\"{escape_md_cell(c['diagnostic_substring'])}\"` | "
                f"{format_test_basenames(c['plugin_negative_tests'])} | "
                f"{format_test_basenames(c.get('ban_corpus_tests', []))} | "
                f"{escape_md_cell(c['replacement'])} |"
            )
        lines.append("")

    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--repo-root",
        default=str(Path(__file__).resolve().parent.parent),
        help="Path to repository root",
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Verify generated-checks-table.md matches checks.json without modifying files",
    )
    args = parser.parse_args()

    repo_root = Path(args.repo_root).resolve()
    spec_dir = repo_root / "docs" / "spec" / "dialect-v0"
    checks_path = spec_dir / "checks.json"
    out_md_path = spec_dir / "generated-checks-table.md"

    data = load_and_validate_descriptors(repo_root, checks_path)
    expected_md = render_markdown(data)

    if args.check:
        if not out_md_path.is_file():
            fail(f"Missing generated markdown table: {out_md_path}")
        actual_md = out_md_path.read_text(encoding="utf-8")
        if actual_md != expected_md:
            fail(
                f"{out_md_path} is out of date with {checks_path}; "
                "re-run 'python3 scripts/gen_dialect_spec.py'"
            )
        print(
            f"[PASS] {out_md_path.relative_to(repo_root)} matches "
            f"{checks_path.relative_to(repo_root)} ({len(data['checks'])} descriptors)."
        )
        return 0

    spec_dir.mkdir(parents=True, exist_ok=True)
    out_md_path.write_text(expected_md, encoding="utf-8")
    print(
        f"[WROTE] {out_md_path.relative_to(repo_root)} ({len(data['checks'])} descriptors)."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
