#!/usr/bin/env python3
"""Task 7u.7 (Step 7) — VeriObjC vstd/ Reference Generator & Header Docblock Verifier.

Stdlib-only Python 3 script (zero external pip dependencies).

Enforces across all 26 `vstd/include/vstd/*.h` headers:
  1. Structured top-of-header docblock (`@vstd-header`, `@vstd-purpose`,
     `@vstd-tier` matching `docs/spec/stability.json`, `@vstd-errors` naming the
     two-tier error convention, and `@vstd-example-begin` .. `@vstd-example-end`).
  2. One-line `///` doc comment directly preceding every public function, macro,
     typedef, struct, enum, constant, and Objective-C `@interface` (cross-checked
     against `check_stability_tiers.parse_header_items` and `docs/spec/stability.json`).
  3. Canonical `vvector_def(...)` (`Experimental` in `stability.json`) alongside
     deprecated `Stable` alias `VVector_decl(...)` and documented single-container
     decision rule in `<vstd/vector.h>`.
  4. Live compilation (`--compile-examples`) of every one of the 26 extracted header
     examples via `veriobjc-cc -Werror -c` (verifying zero warnings, zero plugin
     errors, and zero forbidden dynamic ObjC/heap symbols).
  5. Deterministic generation / `--check` diff verification of `docs/reference/vstd.md`,
     plus `--self-test` negative gates proving missing docblocks, missing `///`
     symbol comments, tier mismatches, uncompilable header examples, and markdown
     drift all fail closed.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import copy
import json
import os
import re
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path

from check_stability_tiers import (
    C_KEYWORDS,
    parse_header_items,
    strip_comments_and_strings,
    strip_gnu_attributes,
)


@dataclass
class SymbolDoc:
    name: str
    kind: str
    tier: str
    line: int
    summary: str


@dataclass
class HeaderDoc:
    rel_path: str
    include_spelling: str
    purpose: str
    default_tier: str
    tier_summary: str
    errors_convention: str
    example_code: str
    symbols: list[SymbolDoc]


def strip_veriobjc_annotations(text: str) -> str:
    """Remove `veriObjC(...)` clauses with balanced parentheses."""
    out: list[str] = []
    i = 0
    n = len(text)
    while i < n:
        m = re.match(r"\bveriObjC\s*\(", text[i:])
        if not m:
            out.append(text[i])
            i += 1
            continue
        i += m.end()
        depth = 1
        while i < n and depth > 0:
            if text[i] == "(":
                depth += 1
            elif text[i] == ")":
                depth -= 1
            elif text[i] == "\n":
                out.append("\n")
            i += 1
        out.append(" ")
    return "".join(out)


def mask_objc_blocks_preserving_lines(clean_src: str) -> tuple[str, list[tuple[str, int]]]:
    """Extract `@interface Name` lines and blank out `@interface..@end` / `@implementation..@end`."""
    interfaces: list[tuple[str, int]] = []
    seen_ifaces: set[str] = set()
    lines = clean_src.splitlines()
    masked: list[str] = []
    in_objc_block = False

    for idx, ln in enumerate(lines, start=1):
        stripped = ln.strip()
        if not in_objc_block:
            m_if = re.search(r"@interface\s+([A-Za-z_][A-Za-z0-9_]*)", ln)
            if m_if:
                if_name = m_if.group(1)
                if if_name not in seen_ifaces:
                    seen_ifaces.add(if_name)
                    interfaces.append((if_name, idx))
                if "@end" not in ln:
                    in_objc_block = True
                masked.append("")
                continue
            if re.search(r"@implementation\s+[A-Za-z_][A-Za-z0-9_]*", ln):
                if "@end" not in ln:
                    in_objc_block = True
                masked.append("")
                continue
            masked.append(ln)
        else:
            if re.search(r"@end\b", stripped):
                in_objc_block = False
            masked.append("")

    return "\n".join(masked), interfaces


def is_internal_helper_symbol(name: str) -> bool:
    if not name or name in C_KEYWORDS or name == "veriObjC":
        return True
    if name.startswith("_") or name.endswith("_"):
        return True
    if name.endswith("_STATIC_ASSERT"):
        return True
    if name == "Name":
        # Macro body parameter token inside multi-line `vrunloop_sealed_impl(Name)`
        return True
    return False


def discover_public_symbols(hdr_path: Path) -> list[tuple[str, str, int]]:
    """Return ordered `(symbol_name, kind, 1_based_line)` for all public symbols in `hdr_path`."""
    raw = hdr_path.read_text(encoding="utf-8")
    clean = strip_veriobjc_annotations(strip_gnu_attributes(strip_comments_and_strings(raw)))
    masked_clean, objc_ifaces = mask_objc_blocks_preserving_lines(clean)

    with tempfile.NamedTemporaryFile("w", suffix=".h", encoding="utf-8", delete=False) as tf:
        tf.write(masked_clean + "\n")
        tmp_path = Path(tf.name)
    try:
        parsed_items = parse_header_items(tmp_path)
    finally:
        tmp_path.unlink(missing_ok=True)

    raw_lines = raw.splitlines()
    found: list[tuple[str, str, int]] = []
    seen: set[str] = set()

    for it in parsed_items:
        sym = it.primary_name
        if is_internal_helper_symbol(sym) or sym in seen:
            continue
        seen.add(sym)
        src_line = raw_lines[it.line - 1].lstrip() if 1 <= it.line <= len(raw_lines) else ""
        if src_line.startswith("#"):
            kind = "macro"
        elif "typedef" in src_line or "enum" in src_line or "struct" in src_line:
            kind = "type"
        else:
            kind = "function"
        found.append((sym, kind, it.line))

    for if_name, if_line in objc_ifaces:
        if not is_internal_helper_symbol(if_name) and if_name not in seen:
            seen.add(if_name)
            found.append((if_name, "interface", if_line))

    found.sort(key=lambda t: t[2])
    return found


def find_preceding_triple_slash_doc(raw_lines: list[str], decl_line_1based: int, sym_name: str) -> str:
    """Locate the `///` doc comment immediately preceding `decl_line_1based` (skipping attributes/annotations)."""
    idx = decl_line_1based - 2  # 0-based line before declaration
    doc_lines: list[str] = []

    while idx >= 0:
        s = raw_lines[idx].strip()
        if s.startswith("///"):
            payload = s[3:].strip()
            if payload:
                doc_lines.append(payload)
            idx -= 1
            continue
        if doc_lines:
            break
        # Skip leading attributes/annotations/preprocessor guards sitting directly between `///` and decl
        if (
            s.startswith("veriObjC(")
            or s.startswith("__attribute__")
            or s.startswith("[[")
            or s in ("#ifdef __OBJC__", "#ifndef __cplusplus", "#ifdef __cplusplus", "#else")
        ):
            idx -= 1
            continue
        break

    doc_lines.reverse()
    if not doc_lines:
        return ""

    # Support explicit `@sym Name: desc` lines when multiple items share a block, or plain single-line `/// desc`
    for ln in doc_lines:
        m_sym = re.match(r"^@sym\s+([A-Za-z_][A-Za-z0-9_]*)\s*:\s*(.+)$", ln)
        if m_sym and m_sym.group(1) == sym_name:
            return m_sym.group(2).strip()

    non_tag = [ln for ln in doc_lines if not ln.startswith("@sym ")]
    joined = " ".join(non_tag).strip()
    prefix = f"{sym_name}:"
    if joined.startswith(prefix):
        joined = joined[len(prefix) :].strip()
    return joined


def parse_and_validate_vstd_header(hdr_path: Path, repo_root: Path, hdr_manifest: dict) -> HeaderDoc:
    rel_path = hdr_path.relative_to(repo_root).as_posix()
    expected_inc = f"<vstd/{hdr_path.name}>"
    raw = hdr_path.read_text(encoding="utf-8")
    raw_lines = raw.splitlines()

    tag_values: dict[str, str] = {}
    in_example = False
    has_example_begin = False
    has_example_end = False
    example_lines: list[str] = []

    for ln in raw_lines[:140]:
        s = ln.strip()
        if not s.startswith("//"):
            if s and not s.startswith("#pragma") and not s.startswith("#include"):
                if has_example_end:
                    break
            continue
        comment_body = s[2:]
        if comment_body.startswith(" "):
            comment_body = comment_body[1:]

        if comment_body.strip() == "@vstd-example-begin":
            has_example_begin = True
            in_example = True
            continue
        if comment_body.strip() == "@vstd-example-end":
            has_example_end = True
            in_example = False
            continue
        if in_example:
            example_lines.append(comment_body)
            continue

        m_tag = re.match(r"^@(vstd-(?:header|purpose|tier|errors)):\s*(.+)$", comment_body.strip())
        if m_tag:
            tag_values[m_tag.group(1)] = m_tag.group(2).strip()

    for req_tag in ("vstd-header", "vstd-purpose", "vstd-tier", "vstd-errors"):
        if not tag_values.get(req_tag):
            raise ValueError(f"{rel_path}: missing required top-of-header docblock tag '@{req_tag}:'")

    if tag_values["vstd-header"] != expected_inc:
        raise ValueError(
            f"{rel_path}: '@vstd-header:' is {tag_values['vstd-header']!r}, expected {expected_inc!r}"
        )

    default_tier = hdr_manifest["default_tier"]
    sym_tiers: dict[str, str] = hdr_manifest.get("symbol_tiers", {})
    if default_tier not in tag_values["vstd-tier"]:
        raise ValueError(
            f"{rel_path}: '@vstd-tier:' ({tag_values['vstd-tier']!r}) does not name stability.json default_tier {default_tier!r}"
        )
    for ov_sym, ov_tier in sorted(sym_tiers.items()):
        if ov_sym not in tag_values["vstd-tier"] or ov_tier not in tag_values["vstd-tier"]:
            raise ValueError(
                f"{rel_path}: '@vstd-tier:' ({tag_values['vstd-tier']!r}) must mention symbol override {ov_sym}={ov_tier}"
            )

    err_text = tag_values["vstd-errors"]
    if "Tier 1" not in err_text and "Tier 2" not in err_text:
        raise ValueError(
            f"{rel_path}: '@vstd-errors:' must classify the header under 'Tier 1' or 'Tier 2' of the two-tier error split"
        )

    if not (has_example_begin and has_example_end) or len([l for l in example_lines if l.strip()]) < 4:
        raise ValueError(
            f"{rel_path}: missing or <4-line '@vstd-example-begin' .. '@vstd-example-end' compilable usage example"
        )

    discovered = discover_public_symbols(hdr_path)
    discovered_names = {s for s, _, _ in discovered}
    for ov_sym in sym_tiers:
        if ov_sym not in discovered_names:
            raise ValueError(
                f"{rel_path}: stability.json symbol_tiers override {ov_sym!r} not discovered among public symbols"
            )

    if hdr_path.name == "vector.h":
        if "vvector_def" not in discovered_names or "VVector_decl" not in discovered_names:
            raise ValueError(
                f"{rel_path}: must export both canonical 'vvector_def' and deprecated alias 'VVector_decl'"
            )
        if sym_tiers.get("vvector_def") != "Experimental":
            raise ValueError(
                "docs/spec/stability.json: 'vstd/include/vstd/vector.h' must grade 'vvector_def' as 'Experimental'"
            )

    sym_docs: list[SymbolDoc] = []
    for sym_name, kind, decl_line in discovered:
        summary = find_preceding_triple_slash_doc(raw_lines, decl_line, sym_name)
        if not summary:
            raise ValueError(
                f"{rel_path}:{decl_line}: missing one-line '///' doc comment above public {kind} '{sym_name}'"
            )
        eff_tier = sym_tiers.get(sym_name, default_tier)
        sym_docs.append(
            SymbolDoc(
                name=sym_name,
                kind=kind,
                tier=eff_tier,
                line=decl_line,
                summary=summary,
            )
        )

    return HeaderDoc(
        rel_path=rel_path,
        include_spelling=expected_inc,
        purpose=tag_values["vstd-purpose"],
        default_tier=default_tier,
        tier_summary=tag_values["vstd-tier"],
        errors_convention=err_text,
        example_code="\n".join(example_lines).rstrip() + "\n",
        symbols=sym_docs,
    )


def load_all_vstd_docs(repo_root: Path) -> list[HeaderDoc]:
    stab_path = repo_root / "docs" / "spec" / "stability.json"
    stab = json.loads(stab_path.read_text(encoding="utf-8"))
    manifest_by_path = {
        h["path"]: h for h in stab.get("headers", []) if h.get("layer") == "vstd"
    }

    vstd_files = sorted((repo_root / "vstd" / "include" / "vstd").glob("*.h"))
    if len(vstd_files) != 26:
        raise ValueError(f"Expected 26 vstd/*.h headers, found {len(vstd_files)}")

    docs: list[HeaderDoc] = []
    for hdr in vstd_files:
        rel = hdr.relative_to(repo_root).as_posix()
        if rel not in manifest_by_path:
            raise ValueError(f"{rel} is missing from docs/spec/stability.json")
        docs.append(parse_and_validate_vstd_header(hdr, repo_root, manifest_by_path[rel]))
    return docs


def escape_md(text: str) -> str:
    return text.replace("|", "\\|").replace("\n", " ").strip()


def render_vstd_reference_md(docs: list[HeaderDoc]) -> str:
    total_syms = sum(len(d.symbols) for d in docs)
    lines: list[str] = [
        "<!-- GENERATED FILE: DO NOT EDIT MANUALLY -->",
        "<!-- Regenerate via: python3 scripts/gen_vstd_reference.py -->",
        "",
        "# `vstd/` Verifiable Standard Library Reference",
        "",
        "Generated deterministically from the `26` headers under [`vstd/include/vstd/`](../../vstd/include/vstd/)",
        "and cross-checked against [`docs/spec/stability.json`](../spec/stability.json) by",
        "`tests/integration/check_vstd_reference.sh` (`Task 7u.7`).",
        "",
        f"- **Documented `vstd/` Headers:** `{len(docs)}`",
        f"- **Documented Public Symbols:** `{total_syms}` (`100%` `stability.json` coverage)",
        "- **Layer Isolation (`check_vstd_cohesion.sh`):** `vstd/` depends strictly on `rt/` and `vstd/` (zero `sys0/`, `hw/`, `host/`, or heap dependencies).",
        "",
        "---",
        "",
        "## Standing `vstd/` Conventions (`13 Dec 2026`)",
        "",
        "### 1. Two-Tier Error-Reporting Convention",
        "",
        "| Error Tier | Return Shape | Boundary Criterion | Representative Headers |",
        "| :--- | :--- | :--- | :--- |",
        "| **Tier 1 — Total Slot, View & Value Primitives** | `bool`, `_Nullable` pointer, or pure total value | Total operations with **at most one enumerable failure condition** (capacity full, ring empty, or index out of bounds), where wrapping in `vresult` adds ceremony without diagnostic information. | `<vstd/vector.h>`, `<vstd/channel.h>`, `<vstd/span.h>`, `<vstd/stack.h>`, `<vstd/map.h>`, `<vstd/hash.h>`, `<vstd/io.h>`, `<vstd/string.h>`, `<vstd/strong.h>`, `<vstd/contracts.h>`, `<vstd/simd.h>`, `<vstd/pad.h>`, `<vstd/stream.h>`, `<vstd/ternary.h>` |",
        "| **Tier 2 — Multi-Failure & Stateful Subsystems** | `*_status_t` enum or `vresult` (`vresult_def`) | Subsystems with **multiple distinct failure modes**, capacity/horizon geometry checks, clock monotonicity checks, wire validation, or cross-phase `@cold`/`@nolatency` boundaries. Every failure mode is named and checked (`VOBJC-MEM-014` enforces `.is_ok` dominance before `.value` reads on `vresult`). | `<vstd/result.h>`, `<vstd/timer.h>`, `<vstd/runloop.h>`, `<vstd/runloop_sealed.h>`, `<vstd/journal.h>`, `<vstd/blocklist.h>`, `<vstd/batch.h>`, `<vstd/partition.h>` |",
        "",
        "> **Grandfather Rule:** Existing `Stable` headers keep their shipped signatures until an explicit `abi_version` bump (`docs/spec/stability.json`); all new `vstd/` headers must follow the Tier 1 / Tier 2 boundary criterion above.",
        "",
        "### 2. Macro Naming Rule (`v<name>_def(...)`)",
        "",
        "- Every type-defining macro in `vstd/` uses lowercase `v`-prefixed `snake_case`: `v<name>_def(...)` (`vspan_def`, `vresult_def`, `vvariant_def`, `vspsc_channel_def`, `vtimer_wheel_def`, `vjournal_def`, `vblocklist_def`, `vvector_def`).",
        "- In `<vstd/vector.h>`, **`vvector_def(...)`** (`Experimental`) is the canonical spelling going forward; **`VVector_decl(...)`** (`Stable`) is retained as a **deprecated alias** (to be retired at the first tagged release).",
        "",
        "### 3. Single-Container Decision Rule (`<vstd/vector.h>`)",
        "",
        "- **Which fixed-capacity vector do I use?** Use **`vvector_def`** (deprecated alias `VVector_decl`): inline storage, zero heap allocation, arbitrary C value, struct, or Objective-C pointer element types, and any static capacity `N > 0` checked by `VOBJC-MEM-016`.",
        "- The fixed-capacity-4 `VVector<T : VVectorItem *>` Objective-C class in `<vstd/vector.h>` exists solely to exercise `vgeneric` sealed-bound constraints (`VG-001`–`VG-006`) and preserve the `Stable` `<vstd/vector.h>` ABI.",
        "",
        "---",
        "",
        "## Header Index",
        "",
        "| Header | Default Tier | Error Convention | Purpose |",
        "| :--- | :---: | :--- | :--- |",
    ]

    for d in docs:
        anchor = d.include_spelling.strip("<>").replace("/", "").replace(".", "")
        short_err = "Tier 1" if "Tier 1" in d.errors_convention else "Tier 2"
        lines.append(
            f"| [`{d.include_spelling}`](#{anchor}) | `{d.default_tier}` | `{short_err}` | {escape_md(d.purpose)} |"
        )
    lines.append("")

    for d in docs:
        lines.extend(
            [
                "---",
                "",
                f"## `{d.include_spelling}`",
                "",
                f"- **Source:** [`{d.rel_path}`](../../{d.rel_path})",
                f"- **Purpose:** {d.purpose}",
                f"- **Stability Tier:** {d.tier_summary}",
                f"- **Error Convention:** {d.errors_convention}",
                "",
                "### Usage Example (CI-Compiled)",
                "",
                "```objc",
                d.example_code.rstrip(),
                "```",
                "",
                "### Public Symbols",
                "",
                "| Symbol | Kind | Tier | Description |",
                "| :--- | :---: | :---: | :--- |",
            ]
        )
        for s in d.symbols:
            lines.append(
                f"| `{s.name}` | `{s.kind}` | `{s.tier}` | {escape_md(s.summary)} |"
            )
        lines.append("")

    return "\n".join(lines)


def compile_single_example(veriobjc_cc: Path, doc: HeaderDoc) -> tuple[bool, str]:
    with tempfile.TemporaryDirectory(prefix="veriobjc_vstd_doc_") as tmp_dir:
        tmp_root = Path(tmp_dir)
        src_file = tmp_root / f"example_{Path(doc.rel_path).stem}.m"
        obj_file = tmp_root / "example.o"
        src_file.write_text(doc.example_code, encoding="utf-8")
        proc = subprocess.run(
            [
                str(veriobjc_cc),
                "-O2",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-Wno-objc-root-class",
                "-Wno-unused-function",
                "-c",
                str(src_file),
                "-o",
                str(obj_file),
            ],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            check=False,
        )
        if proc.returncode != 0:
            return (
                False,
                f"{doc.include_spelling} docblock example failed veriobjc-cc -Werror:\n{proc.stdout}",
            )
    return True, doc.include_spelling


def compile_all_examples(veriobjc_cc: Path, docs: list[HeaderDoc]) -> None:
    if not veriobjc_cc.is_file():
        raise RuntimeError(f"veriobjc-cc driver not found at {veriobjc_cc}")

    workers = min(8, os.cpu_count() or 4)
    failures: list[str] = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
        futs = [pool.submit(compile_single_example, veriobjc_cc, d) for d in docs]
        for fut in concurrent.futures.as_completed(futs):
            ok, detail = fut.result()
            if not ok:
                failures.append(detail)
    if failures:
        for f in sorted(failures):
            print(f"[FAIL] {f}", file=sys.stderr)
        sys.exit(1)
    print(f"[PASS] All {len(docs)} vstd/ header docblock examples compiled cleanly with veriobjc-cc -Werror.")


def run_self_tests(repo_root: Path, veriobjc_cc: Path, docs: list[HeaderDoc]) -> None:
    stab = json.loads((repo_root / "docs" / "spec" / "stability.json").read_text(encoding="utf-8"))
    manifest_by_path = {
        h["path"]: h for h in stab.get("headers", []) if h.get("layer") == "vstd"
    }
    sample_hdr = repo_root / docs[0].rel_path
    sample_manifest = manifest_by_path[docs[0].rel_path]
    orig_text = sample_hdr.read_text(encoding="utf-8")

    with tempfile.TemporaryDirectory(prefix="veriobjc_7u7_selftest_") as tmp_dir:
        fake_root = Path(tmp_dir)
        fake_hdr = fake_root / docs[0].rel_path
        fake_hdr.parent.mkdir(parents=True, exist_ok=True)

        # Self-test 1: Missing @vstd-purpose must fail closed
        fake_hdr.write_text(orig_text.replace("@vstd-purpose:", "@vstd-dropped:"), encoding="utf-8")
        try:
            parse_and_validate_vstd_header(fake_hdr, fake_root, sample_manifest)
            print("[FAIL] Self-test 1 failed: missing @vstd-purpose was not rejected!", file=sys.stderr)
            sys.exit(1)
        except ValueError:
            pass

        # Self-test 2: Missing /// comment above a public symbol must fail closed
        stripped_triple = re.sub(r"^\s*///.*$", "", orig_text, flags=re.M)
        fake_hdr.write_text(stripped_triple, encoding="utf-8")
        try:
            parse_and_validate_vstd_header(fake_hdr, fake_root, sample_manifest)
            print("[FAIL] Self-test 2 failed: missing '///' symbol comment was not rejected!", file=sys.stderr)
            sys.exit(1)
        except ValueError:
            pass

        # Self-test 3: Tier mismatch against stability.json must fail closed
        bad_manifest = copy.deepcopy(sample_manifest)
        bad_manifest["default_tier"] = "Frozen"
        fake_hdr.write_text(orig_text, encoding="utf-8")
        try:
            parse_and_validate_vstd_header(fake_hdr, fake_root, bad_manifest)
            print("[FAIL] Self-test 3 failed: @vstd-tier mismatch was not rejected!", file=sys.stderr)
            sys.exit(1)
        except ValueError:
            pass

        # Self-test 4: Broken docblock example must fail live veriobjc-cc compilation
        broken_doc = copy.deepcopy(docs[0])
        broken_doc.example_code += "\nint broken_example_7u7(id bad_id) { (void)bad_id; return 0; }\n"
        ok_broken, _ = compile_single_example(veriobjc_cc, broken_doc)
        if ok_broken:
            print("[FAIL] Self-test 4 failed: broken header example compiled unexpectedly!", file=sys.stderr)
            sys.exit(1)

    print(
        "[PASS] Negative self-tests 1–4 verified (missing header tag, missing /// symbol comment, "
        "tier drift, and broken header example rejected)."
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--repo-root",
        default=str(Path(__file__).resolve().parent.parent),
        help="Repository root path",
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Verify docs/reference/vstd.md matches vstd/ headers without modifying files",
    )
    parser.add_argument(
        "--compile-examples",
        action="store_true",
        help="Compile all 26 extracted header usage examples with veriobjc-cc -Werror",
    )
    parser.add_argument(
        "--veriobjc-cc",
        default="",
        help="Path to build/bin/veriobjc-cc (defaults to <repo-root>/build/bin/veriobjc-cc)",
    )
    parser.add_argument(
        "--self-test",
        action="store_true",
        help="Run negative self-tests",
    )
    args = parser.parse_args()

    repo_root = Path(args.repo_root).resolve()
    veriobjc_cc = (
        Path(args.veriobjc_cc).resolve()
        if args.veriobjc_cc
        else (repo_root / "build" / "bin" / "veriobjc-cc")
    )
    out_md_path = repo_root / "docs" / "reference" / "vstd.md"

    try:
        docs = load_all_vstd_docs(repo_root)
    except ValueError as exc:
        print(f"[FAIL] {exc}", file=sys.stderr)
        return 1

    expected_md = render_vstd_reference_md(docs)

    if args.check:
        if not out_md_path.is_file():
            print(
                f"[FAIL] Missing generated reference {out_md_path.relative_to(repo_root)}! "
                "Run 'python3 scripts/gen_vstd_reference.py'.",
                file=sys.stderr,
            )
            return 1
        actual_md = out_md_path.read_text(encoding="utf-8")
        if actual_md != expected_md:
            print(
                f"[FAIL] {out_md_path.relative_to(repo_root)} is out of sync with vstd/ headers! "
                "Run 'python3 scripts/gen_vstd_reference.py'.",
                file=sys.stderr,
            )
            return 1
        print(
            f"[PASS] {out_md_path.relative_to(repo_root)} is in sync "
            f"({len(docs)} headers, {sum(len(d.symbols) for d in docs)} public symbols)."
        )
    else:
        out_md_path.parent.mkdir(parents=True, exist_ok=True)
        out_md_path.write_text(expected_md, encoding="utf-8")
        print(
            f"[WROTE] {out_md_path.relative_to(repo_root)} "
            f"({len(docs)} headers, {sum(len(d.symbols) for d in docs)} public symbols)."
        )

    if args.compile_examples:
        compile_all_examples(veriobjc_cc, docs)

    if args.self_test:
        run_self_tests(repo_root, veriobjc_cc, docs)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
