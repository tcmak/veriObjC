#!/usr/bin/env python3
"""Generate or verify docs/spec/dialect-v0/generated-checks-table.md and
compiler/include/veriobjc/GeneratedCheckRegistry.inc from checks.json.

Single-source-of-truth generator for Tasks 7d.1 & 7u.5 (VeriObjC Dialect Specification v0).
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

VALID_STAGES = ("SEMA", "AST", "CFG", "SMT")

VALID_PHASE8_DISPOSITIONS = (
    "demote_to_refinement",
    "complement_refinement",
    "keep_separate",
)

REQUIRED_PHASE8_CHECK_IDS = (
    "VOBJC-DYN-005",
    "VOBJC-MEM-014",
    "VOBJC-MEM-015",
    "VOBJC-MEM-016",
    "VOBJC-MEM-018",
    "VOBJC-MEM-021",
    "VOBJC-MEM-024",
    "VOBJC-MEM-027",
    "VOBJC-MEM-028",
    "VOBJC-MEM-029",
    "VOBJC-MEM-030",
    "VOBJC-MEM-036",
    "VOBJC-META-005",
    "VOBJC-META-008",
    "VOBJC-META-010",
    "VOBJC-META-011",
    "VOBJC-HW-001",
    "VOBJC-HW-002",
)

REQUIRED_PHASE8_INVENTORY_IDS = (
    "P8-REC-001",
    "P8-REC-002",
    "P8-REC-003",
    "P8-REC-004",
    "P8-REC-005",
    "P8-REC-006",
)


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

        for str_key in ("summary", "diagnostic_substring"):
            val = entry.get(str_key, "")
            if not isinstance(val, str) or not val.strip():
                fail(f"{cid}: field {str_key!r} must be a non-empty string")
        if not isinstance(entry.get("replacement"), str):
            fail(f"{cid}: field 'replacement' must be a string")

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

        pos_examples = entry.get("positive_examples")
        if not isinstance(pos_examples, list) or not pos_examples:
            fail(f"{cid}: 'positive_examples' must be a non-empty list of passing examples/* paths")
        if pos_examples != sorted(set(pos_examples)):
            fail(f"{cid}: 'positive_examples' must be unique and sorted")
        for rel in pos_examples:
            if not isinstance(rel, str) or not rel.startswith("examples/"):
                fail(f"{cid}: 'positive_examples' path {rel!r} must live under 'examples/'")
            if not (repo_root / rel).is_file():
                fail(f"{cid}: nonexistent positive_examples path {rel!r}")

        p8_rec = entry.get("phase8_reconciliation")
        if p8_rec is not None:
            if not isinstance(p8_rec, dict):
                fail(f"{cid}: 'phase8_reconciliation' must be a JSON object")
            disp = p8_rec.get("disposition")
            if disp not in VALID_PHASE8_DISPOSITIONS:
                fail(
                    f"{cid}: invalid phase8_reconciliation.disposition {disp!r}; "
                    f"expected one of {VALID_PHASE8_DISPOSITIONS}"
                )
            for req_key in ("survivor", "target_phase8_task", "rationale"):
                val = p8_rec.get(req_key, "")
                if not isinstance(val, str) or not val.strip():
                    fail(f"{cid}: phase8_reconciliation.{req_key} must be a non-empty string")
        elif cid in REQUIRED_PHASE8_CHECK_IDS:
            fail(
                f"{cid}: bounds/capacity/invariant check missing required "
                "'phase8_reconciliation' entry (Task 8.0.1)"
            )

    p8_inventory = data.get("phase8_bounds_inventory")
    if not isinstance(p8_inventory, list) or not p8_inventory:
        fail(f"{checks_path}: missing non-empty 'phase8_bounds_inventory' list (Task 8.0.1)")

    seen_inv_ids: set[str] = set()
    seen_properties: set[str] = set()
    for idx, item in enumerate(p8_inventory):
        if not isinstance(item, dict):
            fail(f"phase8_bounds_inventory[#{idx}] must be a JSON object")
        iid = item.get("id", "")
        if not isinstance(iid, str) or not iid.startswith("P8-REC-"):
            fail(f"phase8_bounds_inventory[#{idx}] has invalid id: {iid!r}")
        if iid in seen_inv_ids:
            fail(f"Duplicate phase8_bounds_inventory id: {iid}")
        seen_inv_ids.add(iid)

        disp = item.get("disposition")
        if disp not in VALID_PHASE8_DISPOSITIONS:
            fail(
                f"{iid}: invalid disposition {disp!r}; expected one of {VALID_PHASE8_DISPOSITIONS}"
            )
        for req_key in ("mechanism", "property", "current_enforcement", "survivor", "target_phase8_task", "rationale"):
            val = item.get(req_key, "")
            if not isinstance(val, str) or not val.strip():
                fail(f"{iid}: field {req_key!r} must be a non-empty string")
        prop_norm = item["property"].strip().lower()
        if prop_norm in seen_properties:
            fail(f"{iid}: duplicate enforcement property {item['property']!r} in phase8_bounds_inventory")
        seen_properties.add(prop_norm)

        rel_checks = item.get("related_check_ids", [])
        if not isinstance(rel_checks, list) or not all(isinstance(x, str) for x in rel_checks):
            fail(f"{iid}: 'related_check_ids' must be a list of check ID strings")
        for rcid in rel_checks:
            if rcid not in seen_ids:
                fail(f"{iid}: related_check_ids references unknown check ID {rcid!r}")

        src_paths = item.get("source_paths", [])
        if not isinstance(src_paths, list) or not src_paths:
            fail(f"{iid}: 'source_paths' must be a non-empty list of repository paths")
        for sp in src_paths:
            if not isinstance(sp, str) or not (repo_root / sp).is_file():
                fail(f"{iid}: nonexistent source_paths entry {sp!r}")

    missing_inv = [req_id for req_id in REQUIRED_PHASE8_INVENTORY_IDS if req_id not in seen_inv_ids]
    if missing_inv:
        fail(f"{checks_path}: phase8_bounds_inventory missing required Task 8.0.1 entries: {missing_inv}")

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
    all_pos = {p for c in checks for p in c["positive_examples"]}

    stage_counts = {s: sum(1 for c in checks if c["stage"] == s) for s in VALID_STAGES}

    lines: list[str] = [
        "<!-- GENERATED FILE: DO NOT EDIT MANUALLY -->",
        "<!-- Regenerate via: python3 scripts/gen_dialect_spec.py -->",
        "",
        "# 📋 VeriObjC Dialect v0 — Normative Check & Diagnostic Catalog",
        "",
        "Generated deterministically from [`checks.json`](./checks.json) (single source of truth, Tasks `7d.1` & `7u.5`).",
        "Enforced in CI by `tests/integration/check_diag_registry.sh` (Tasks `7d.3` & `7u.5`).",
        "",
        "## Summary Metrics",
        "",
        f"- **Registered Check Descriptors:** `{total_checks}`",
        f"- **Bound Negative Plugin Tests (`tests/plugin/negative/*.m`):** `{len(all_neg)}`",
        f"- **Bound Dual-Direction Corpus Files (`examples/banned/valid_objc_*.m`):** `{len(all_corpus)}`",
        f"- **Bound Passing Examples (`examples/*`):** `{len(all_pos)}`",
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
            "| Check ID | Stage | Source | Normative Rule Summary | Diagnostic Substring | Negative Tests | Corpus Tests | Passing Examples | Approved Replacement |"
        )
        lines.append("| :--- | :---: | :--- | :--- | :--- | :--- | :--- | :--- | :--- |")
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
                f"{format_test_basenames(c['positive_examples'])} | "
                f"{escape_md_cell(c['replacement'])} |"
            )
        lines.append("")

    p8_inventory: list[dict] = data.get("phase8_bounds_inventory", [])
    reconciled_checks: list[dict] = [c for c in checks if "phase8_reconciliation" in c]
    lines.append("---")
    lines.append("")
    lines.append(
        f"## E. Phase 8 Bounds & Invariant Reconciliation Ledger — Task `8.0.1` "
        f"({len(p8_inventory)} mechanism families, {len(reconciled_checks)} bound checks)"
    )
    lines.append("")
    lines.append(
        "Single-survivor reconciliation inventory ensuring existing bounds, capacity, and invariant checks "
        "either demote cleanly onto Phase 8 `QF_BV` refinements (`Blocks 8.1`–`8.3`) or remain knowingly "
        "separate non-`QF_BV` checks without duplicated enforcement paths (see [`docs/phase-8-bounds-reconciliation-inventory.md`](../../phase-8-bounds-reconciliation-inventory.md))."
    )
    lines.append("")
    lines.append("### E.1 Mechanism-Family Reconciliation (`phase8_bounds_inventory`)")
    lines.append("")
    lines.append(
        "| Inventory ID | Mechanism | Enforced Property | Disposition | Named Survivor | Target Phase 8 Task | Related Check IDs | Rationale |"
    )
    lines.append("| :--- | :--- | :--- | :---: | :--- | :---: | :--- | :--- |")
    for item in p8_inventory:
        rel_ids = ", ".join(f"`{cid}`" for cid in item.get("related_check_ids", [])) or "—"
        lines.append(
            f"| `{item['id']}` | {escape_md_cell(item['mechanism'])} | "
            f"{escape_md_cell(item['property'])} | `{item['disposition']}` | "
            f"{escape_md_cell(item['survivor'])} | `{escape_md_cell(item['target_phase8_task'])}` | "
            f"{rel_ids} | {escape_md_cell(item['rationale'])} |"
        )
    lines.append("")
    lines.append("### E.2 Per-Check Bounds & Invariant Dispositions (`phase8_reconciliation`)")
    lines.append("")
    lines.append(
        "| Check ID | Stage | Disposition | Named Survivor | Target Phase 8 Task | Rationale |"
    )
    lines.append("| :--- | :---: | :---: | :--- | :---: | :--- |")
    for c in reconciled_checks:
        p8 = c["phase8_reconciliation"]
        lines.append(
            f"| `{c['id']}` | `{c['stage']}` | `{p8['disposition']}` | "
            f"{escape_md_cell(p8['survivor'])} | `{escape_md_cell(p8['target_phase8_task'])}` | "
            f"{escape_md_cell(p8['rationale'])} |"
        )
    lines.append("")

    return "\n".join(lines)


def escape_cpp_string(text: str) -> str:
    return (
        text.replace("\\", "\\\\")
        .replace('"', '\\"')
        .replace("\n", "\\n")
        .replace("\r", "\\r")
        .replace("\t", "\\t")
    )


def render_cpp_header(data: dict) -> str:
    checks: list[dict] = sorted(data["checks"], key=lambda c: c["id"])
    lines: list[str] = [
        "// GENERATED FILE: DO NOT EDIT MANUALLY.",
        "// Regenerate via: python3 scripts/gen_dialect_spec.py",
        "#pragma once",
        "",
        "#include <cstddef>",
        "#include <string_view>",
        "",
        "namespace veriobjc {",
        "",
        "struct RegisteredCheckEntry {",
        "    std::string_view Id;",
        "    std::string_view Replacement;",
        "};",
        "",
        f"inline constexpr RegisteredCheckEntry kRegisteredChecks[{len(checks)}] = {{",
    ]
    for c in checks:
        cid = escape_cpp_string(c["id"])
        repl = escape_cpp_string(c["replacement"].strip())
        lines.append(f'    {{"{cid}", "{repl}"}},')
    lines.extend(
        [
            "};",
            "",
            "constexpr const RegisteredCheckEntry *lookupRegisteredCheck(std::string_view Id) {",
            "    for (const auto &Entry : kRegisteredChecks) {",
            "        if (Entry.Id == Id) {",
            "            return &Entry;",
            "        }",
            "    }",
            "    return nullptr;",
            "}",
            "",
            "constexpr bool isRegisteredCheckId(std::string_view Id) {",
            "    return lookupRegisteredCheck(Id) != nullptr;",
            "}",
            "",
            "} // namespace veriobjc",
            "",
        ]
    )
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
    out_inc_path = repo_root / "compiler" / "include" / "veriobjc" / "GeneratedCheckRegistry.inc"

    data = load_and_validate_descriptors(repo_root, checks_path)
    expected_md = render_markdown(data)
    expected_inc = render_cpp_header(data)

    if args.check:
        if not out_md_path.is_file():
            fail(f"Missing generated markdown table: {out_md_path}")
        actual_md = out_md_path.read_text(encoding="utf-8")
        if actual_md != expected_md:
            fail(
                f"{out_md_path} is out of date with {checks_path}; "
                "re-run 'python3 scripts/gen_dialect_spec.py'"
            )
        if not out_inc_path.is_file():
            fail(f"Missing generated C++ check registry header: {out_inc_path}")
        actual_inc = out_inc_path.read_text(encoding="utf-8")
        if actual_inc != expected_inc:
            fail(
                f"{out_inc_path} is out of date with {checks_path}; "
                "re-run 'python3 scripts/gen_dialect_spec.py'"
            )
        print(
            f"[PASS] {out_md_path.relative_to(repo_root)} and "
            f"{out_inc_path.relative_to(repo_root)} match "
            f"{checks_path.relative_to(repo_root)} ({len(data['checks'])} descriptors)."
        )
        return 0

    spec_dir.mkdir(parents=True, exist_ok=True)
    out_inc_path.parent.mkdir(parents=True, exist_ok=True)
    out_md_path.write_text(expected_md, encoding="utf-8")
    out_inc_path.write_text(expected_inc, encoding="utf-8")
    print(
        f"[WROTE] {out_md_path.relative_to(repo_root)} and "
        f"{out_inc_path.relative_to(repo_root)} ({len(data['checks'])} descriptors)."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
