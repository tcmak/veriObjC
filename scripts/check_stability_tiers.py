#!/usr/bin/env python3
"""Task 7d.2 & 7d.6 — VeriObjC Stability Matrix & Per-Symbol Tier Inversion Verifier.

Stdlib-only Python 3 script (zero external pip dependencies). Note that valid JSON
is a strict subset of YAML 1.2, so `docs/spec/stability.json` serves as a valid
JSON + YAML-1.2 machine-readable stability manifest.

Enforces:
  1. `docs/spec/stability.json` and `docs/stability.md` exist and agree on all four
     governance tiers (`Frozen > Stable > Experimental > Provisional`).
  2. Every public `.h` file across `rt/include`, `vstd/include`, `sys0/include`,
     `hw/include`, and `host/include` is explicitly graded (zero ungraded headers),
     and every `symbol_tiers` override names a real top-level symbol in that header.
  3. Every check descriptor ID in `docs/spec/dialect-v0/checks.json` is graded.
  4. Every `veriobjc-cc` flag in `tools/veriobjc-cc.in` is graded.
  5. Every wire format entry points to an existing, non-empty fixture directory.
  6. Header-level dependency check (`clang -H`): no header exporting `Frozen` or
     `Stable` symbols may `#include` a repo header whose *highest* exported symbol
     tier is `< Stable` (purely `Experimental` or `Provisional`).
  7. Per-symbol dependency check ("no upward vegetables"): no top-level declaration
     or macro at tier `T` may reference any repo-defined top-level symbol at tier
     `T_dep < T` (e.g., `Frozen` consuming `Stable`/`Experimental`, or `Stable`
     consuming `Experimental`/`Provisional`), even within or across mixed-tier headers.
  8. Optional `--diff <baseline.json> <candidate.json>` tier-regression report (tying
     into Task 6.3 report archival): demoting a `Frozen` or `Stable` item without
     bumping `abi_version` fails closed with a named tier-diff diagnostic.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Dict, List, Optional, Set, Tuple

TIER_RANK: Dict[str, int] = {
    "Provisional": 0,
    "Experimental": 1,
    "Stable": 2,
    "Frozen": 3,
}

VALID_LAYERS: Set[str] = {"rt", "vstd", "sys0", "hw", "host"}

C_KEYWORDS: Set[str] = {
    "auto", "break", "case", "char", "const", "continue", "default", "do",
    "double", "else", "enum", "extern", "float", "for", "goto", "if",
    "inline", "int", "long", "register", "restrict", "return", "short",
    "signed", "sizeof", "static", "struct", "switch", "typedef", "union",
    "unsigned", "void", "volatile", "while", "bool", "true", "false",
    "_Bool", "_Static_assert", "static_assert", "alignas", "alignof",
    "nullptr", "typeof", "__typeof__", "__attribute__", "__asm__",
    "__volatile__", "NULL", "size_t", "ptrdiff_t", "uintptr_t", "intptr_t",
    "uint8_t", "uint16_t", "uint32_t", "uint64_t", "int8_t", "int16_t",
    "int32_t", "int64_t", "UINT8_MAX", "UINT16_MAX", "UINT32_MAX",
    "UINT64_MAX", "INT8_MIN", "INT8_MAX", "INT16_MIN", "INT16_MAX",
    "INT32_MIN", "INT32_MAX", "INT64_MIN", "INT64_MAX", "SIZE_MAX",
    "offsetof",
}


def find_clang() -> str:
    env_clang = os.environ.get("VERIOBJC_CLANG") or os.environ.get("CLANG")
    if env_clang and shutil.which(env_clang):
        return env_clang
    for cand in ("clang-23", "clang"):
        resolved = shutil.which(cand)
        if resolved:
            return resolved
    raise RuntimeError("clang-23 / clang executable not found in PATH")


def strip_comments_and_strings(src: str) -> str:
    pattern = re.compile(
        r'//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'',
        re.MULTILINE,
    )

    def _repl(match: re.Match[str]) -> str:
        text = match.group(0)
        return "".join("\n" if ch == "\n" else " " for ch in text)

    return pattern.sub(_repl, src)


def extract_referenced_idents(code_fragment: str) -> Set[str]:
    # Strip member-access `.field` and `->field` so struct member names never
    # masquerade as top-level global symbol references.
    cleaned = re.sub(r"(?:\.|->)\s*[A-Za-z_][A-Za-z0-9_]*", " ", code_fragment)
    tokens = set(re.findall(r"\b[A-Za-z_][A-Za-z0-9_]*\b", cleaned))
    return tokens - C_KEYWORDS


class TopLevelItem:
    def __init__(
        self,
        primary_name: str,
        declared_names: List[str],
        line: int,
        refs: Set[str],
    ) -> None:
        self.primary_name = primary_name
        self.declared_names = declared_names
        self.line = line
        self.refs = refs - set(declared_names)


def parse_header_items(hdr_path: Path) -> List[TopLevelItem]:
    raw = hdr_path.read_text(encoding="utf-8")
    clean = strip_comments_and_strings(raw)
    lines = clean.splitlines()

    items: List[TopLevelItem] = []
    non_pp_lines: List[str] = []

    i = 0
    n = len(lines)
    while i < n:
        line_str = lines[i]
        stripped = line_str.lstrip()
        if stripped.startswith("#"):
            start_line = i + 1
            logical = [line_str]
            non_pp_lines.append("")
            while logical[-1].rstrip().endswith("\\") and (i + 1) < n:
                i += 1
                logical.append(lines[i])
                non_pp_lines.append("")
            joined = "\n".join(logical)
            m = re.match(
                r"^[ \t]*#[ \t]*define[ \t]+([A-Za-z_][A-Za-z0-9_]*)(\(([^)]*)\))?(.*)$",
                joined,
                re.DOTALL,
            )
            if m:
                macro_name = m.group(1)
                # Skip conventional include-guard macros (*_H / *_H_)
                if not (macro_name.endswith("_H") and joined[m.end(1) :].strip() == ""):
                    params_raw = m.group(3) or ""
                    macro_params = {
                        p.strip()
                        for p in params_raw.split(",")
                        if p.strip() and p.strip() != "..."
                    }
                    macro_params.add("__VA_ARGS__")
                    body_text = m.group(4) or ""
                    refs = extract_referenced_idents(body_text) - macro_params
                    items.append(
                        TopLevelItem(
                            primary_name=macro_name,
                            declared_names=[macro_name],
                            line=start_line,
                            refs=refs,
                        )
                    )
        else:
            non_pp_lines.append(line_str)
        i += 1

    # Walk non-preprocessor text at brace depth 0 to segment top-level C/ObjC declarations
    code = "\n".join(non_pp_lines)
    depth = 0
    seg_start = 0
    line_num = 1
    seg_start_line = 1
    in_extern_c = False

    idx = 0
    code_len = len(code)
    while idx < code_len:
        ch = code[idx]
        if ch == "\n":
            line_num += 1
            idx += 1
            continue

        # Handle `extern "C" {` wrapper (already stripped to `extern     {` because `"C"` became spaces)
        if depth == 0 and ch == "{":
            prefix = code[seg_start:idx].strip()
            if prefix == "extern":
                in_extern_c = True
                seg_start = idx + 1
                seg_start_line = line_num
                idx += 1
                continue

        if depth == 0 and in_extern_c and ch == "}":
            in_extern_c = False
            seg_start = idx + 1
            seg_start_line = line_num
            idx += 1
            continue

        if ch == "{":
            if depth == 0 and code[seg_start:idx].strip():
                pass
            depth += 1
        elif ch == "}":
            if depth > 0:
                depth -= 1
                if depth == 0:
                    # Check if this `}` ends a function definition (not followed by typedef/var `;`)
                    rest = code[idx + 1 :]
                    m_semi = re.match(r"^[ \t\r\n]*;", rest)
                    head = code[seg_start:idx]
                    is_type_decl = bool(
                        re.search(r"\b(?:typedef|struct|union|enum)\b", head)
                        and not re.search(r"\bstatic\s+inline\b", head)
                    )
                    if not is_type_decl and not m_semi:
                        decl_text = code[seg_start : idx + 1]
                        parsed = _classify_c_decl(decl_text, seg_start_line)
                        if parsed is not None:
                            items.append(parsed)
                        seg_start = idx + 1
                        seg_start_line = line_num
        elif ch == ";" and depth == 0:
            decl_text = code[seg_start : idx + 1]
            # Check for Objective-C `@interface ... @end` inside decl_text
            parsed = _classify_c_decl(decl_text, seg_start_line)
            if parsed is not None:
                items.append(parsed)
            seg_start = idx + 1
            seg_start_line = line_num

        idx += 1

    return items


def strip_gnu_attributes(text: str) -> str:
    """Remove `__attribute__((...))` clauses with balanced parentheses."""
    out: List[str] = []
    i = 0
    n = len(text)
    while i < n:
        m = re.match(r"__attribute__\s*\(\(", text[i:])
        if not m:
            out.append(text[i])
            i += 1
            continue
        i += m.end()
        depth = 2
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


def _classify_c_decl(decl_text: str, approx_line: int) -> Optional[TopLevelItem]:
    first_non_ws_idx = len(decl_text) - len(decl_text.lstrip())
    decl_line = approx_line + decl_text[:first_non_ws_idx].count("\n")

    raw_stripped = decl_text.strip()
    if not raw_stripped or raw_stripped == ";":
        return None
    s = strip_gnu_attributes(raw_stripped).strip()
    if not s or s == ";":
        return None
    if re.match(r"^_Static_assert\s*\(|^static_assert\s*\(", s):
        return None

    declared: List[str] = []

    # 0. Top-level type-generator macro invocation: e.g. `vstrong_def(vticks, uint64_t);`
    m_macro_td = re.match(
        r"^([A-Za-z_][A-Za-z0-9_]*)\s*\(\s*([A-Za-z_][A-Za-z0-9_]*)\s*,[\s\S]*\)\s*;$",
        s,
    )
    if m_macro_td and m_macro_td.group(1).endswith("_def"):
        gen_name = m_macro_td.group(2)
        return TopLevelItem(
            primary_name=gen_name,
            declared_names=[gen_name],
            line=decl_line,
            refs=extract_referenced_idents(s),
        )

    # 1. Function definition or prototype (`static inline ... name(...) { ... }`)
    m_fn = re.search(
        r"\b(?:static\s+inline|inline|extern)?[^{;()]*?\b([A-Za-z_][A-Za-z0-9_]*)\s*\(",
        s,
    )
    if (
        m_fn
        and not s.startswith("typedef")
        and m_fn.group(1) not in C_KEYWORDS
        and not s.startswith("struct ")
        and not s.startswith("enum ")
        and not s.startswith("@")
    ):
        fn_name = m_fn.group(1)
        declared.append(fn_name)
        return TopLevelItem(
            primary_name=fn_name,
            declared_names=declared,
            line=decl_line,
            refs=extract_referenced_idents(s),
        )

    # 2. `typedef ... (*fn_ptr_name)(...);`
    m_fn_td = re.match(
        r"^typedef\b[\s\S]*?\(\s*\*\s*([A-Za-z_][A-Za-z0-9_]*)\s*\)\s*\([\s\S]*\)\s*;$",
        s,
    )
    if m_fn_td:
        name = m_fn_td.group(1)
        return TopLevelItem(
            primary_name=name,
            declared_names=[name],
            line=decl_line,
            refs=extract_referenced_idents(s),
        )

    # 3. `typedef enum ... { ... } Name;` or `enum Tag { ... };`
    if re.search(r"\benum\b", s) and "{" in s and "}" in s:
        m_tag = re.search(r"\benum\s+([A-Za-z_][A-Za-z0-9_]*)", s)
        if m_tag and m_tag.group(1) not in C_KEYWORDS:
            declared.append(m_tag.group(1))
        m_tail = re.search(r"\}\s*([A-Za-z_][A-Za-z0-9_]*)\s*;$", s)
        if m_tail and m_tail.group(1) not in C_KEYWORDS:
            declared.append(m_tail.group(1))
        body = s[s.index("{") + 1 : s.rindex("}")]
        for entry in body.split(","):
            m_ec = re.match(r"^\s*([A-Za-z_][A-Za-z0-9_]*)", entry)
            if m_ec and m_ec.group(1) not in C_KEYWORDS:
                declared.append(m_ec.group(1))
        if declared:
            return TopLevelItem(
                primary_name=declared[0],
                declared_names=declared,
                line=decl_line,
                refs=extract_referenced_idents(s),
            )

    # 4. `typedef struct ... { ... } Name;` or `struct Tag { ... };` or forward `struct Tag;`
    if s.startswith("typedef"):
        m_struct_tag = re.search(r"\b(?:struct|union)\s+([A-Za-z_][A-Za-z0-9_]*)", s)
        if m_struct_tag and "{" in s and m_struct_tag.group(1) not in C_KEYWORDS:
            declared.append(m_struct_tag.group(1))
        m_td_name = re.search(r"([A-Za-z_][A-Za-z0-9_]*)\s*;$", s)
        if m_td_name and m_td_name.group(1) not in C_KEYWORDS:
            declared.append(m_td_name.group(1))
        if declared:
            return TopLevelItem(
                primary_name=declared[-1],
                declared_names=declared,
                line=decl_line,
                refs=extract_referenced_idents(s),
            )

    m_struct = re.search(r"\b(?:struct|union)\s+([A-Za-z_][A-Za-z0-9_]*)", s)
    if m_struct and m_struct.group(1) not in C_KEYWORDS and "=" not in s.split("{")[0]:
        tag = m_struct.group(1)
        # Distinguish `struct Foo { ... };` or `struct Foo;` from `static const struct Foo Bar = ...;`
        after_tag = s[m_struct.end() :].lstrip()
        if after_tag.startswith("{") or after_tag == ";":
            return TopLevelItem(
                primary_name=tag,
                declared_names=[tag],
                line=decl_line,
                refs=extract_referenced_idents(s),
            )

    # 5. Global/extern variable declaration (`extern const uint32_t veriobjc_rt_abi_version;`)
    m_var = re.search(r"\b([A-Za-z_][A-Za-z0-9_]*)\s*(?:\[[^\]]*\])?\s*(?:=[\s\S]*)?;$", s)
    if m_var and m_var.group(1) not in C_KEYWORDS:
        var_name = m_var.group(1)
        return TopLevelItem(
            primary_name=var_name,
            declared_names=[var_name],
            line=decl_line,
            refs=extract_referenced_idents(s),
        )

    return None


def layer_include_flags(repo_root: Path, layer: str) -> List[str]:
    rt = f"-I{repo_root / 'rt/include'}"
    if layer == "rt":
        return ["-ffreestanding", "-mno-sse", rt]
    if layer == "vstd":
        return [rt, f"-I{repo_root / 'vstd/include'}"]
    if layer == "sys0":
        return [rt, f"-I{repo_root / 'sys0/include'}"]
    if layer == "hw":
        return [rt, f"-I{repo_root / 'sys0/include'}", f"-I{repo_root / 'hw/include'}"]
    if layer == "host":
        return [rt, f"-I{repo_root / 'host/include'}"]
    raise ValueError(f"Unknown layer '{layer}'")


def trace_repo_includes(
    clang_bin: str, repo_root: Path, rel_hdr: str, layer: str
) -> Tuple[str, Optional[str], Set[str]]:
    hdr_abs = (repo_root / rel_hdr).resolve()
    flags = layer_include_flags(repo_root, layer)
    cmd = [
        clang_bin,
        "-std=gnu23",
        "-H",
        "-fsyntax-only",
        *flags,
        "-x",
        "objective-c-header",
        str(hdr_abs),
    ]
    proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
    if proc.returncode != 0:
        return (
            rel_hdr,
            f"clang -H failed for '{rel_hdr}':\n{proc.stderr.strip()}",
            set(),
        )

    included_rel: Set[str] = set()
    repo_root_resolved = repo_root.resolve()
    for line in proc.stderr.splitlines():
        m = re.match(r"^\.+\s+(.+)$", line)
        if not m:
            continue
        inc_path = Path(m.group(1).strip()).resolve()
        try:
            rel = inc_path.relative_to(repo_root_resolved).as_posix()
        except ValueError:
            continue
        if rel != rel_hdr:
            included_rel.add(rel)

    return (rel_hdr, None, included_rel)


def load_json(path: Path) -> dict:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except Exception as exc:
        raise RuntimeError(f"Failed to parse JSON manifest '{path}': {exc}") from exc


def collect_flat_grades(manifest: dict) -> Dict[str, Tuple[str, int]]:
    """Flatten graded entities into `key -> (tier_name, rank)` for `--diff`."""
    grades: Dict[str, Tuple[str, int]] = {}
    for h in manifest.get("headers", []):
        p = h["path"]
        dt = h["default_tier"]
        grades[f"header:{p} (default)"] = (dt, TIER_RANK[dt])
        for sym, st in h.get("symbol_tiers", {}).items():
            grades[f"symbol:{p}::{sym}"] = (st, TIER_RANK[st])
    for cid, ct in manifest.get("plugin_checks", {}).items():
        grades[f"check:{cid}"] = (ct, TIER_RANK[ct])
    for flg, ft in manifest.get("cli_flags", {}).items():
        grades[f"cli_flag:{flg}"] = (ft, TIER_RANK[ft])
    for wf in manifest.get("wire_formats", []):
        wt = wf["tier"]
        grades[f"wire_format:{wf['name']}"] = (wt, TIER_RANK[wt])
    ds = manifest.get("dialect_surface", {})
    for ann in ds.get("annotations", []):
        aid = ann.get("id", "<unnamed>")
        at = ann["tier"]
        grades[f"dialect_surface:{aid}"] = (at, TIER_RANK[at])
    for ctag in ds.get("internal_container_tags", []):
        tid = ctag.get("plugin_tag", "<unnamed>")
        tt = ctag["tier"]
        grades[f"dialect_container_tag:{tid}"] = (tt, TIER_RANK[tt])
    for fq in ds.get("fn_effect_type_qualifiers", []):
        fid = fq.get("id", "<unnamed>")
        ft = fq["tier"]
        grades[f"dialect_fn_effect:{fid}"] = (ft, TIER_RANK[ft])
    return grades


def run_tier_diff(base_path: Path, cand_path: Path) -> int:
    if not base_path.is_file():
        print(f"[FAIL] Baseline manifest not found: {base_path}", file=sys.stderr)
        return 1
    if not cand_path.is_file():
        print(f"[FAIL] Candidate manifest not found: {cand_path}", file=sys.stderr)
        return 1

    base = load_json(base_path)
    cand = load_json(cand_path)
    base_abi = int(base.get("abi_version", 1))
    cand_abi = int(cand.get("abi_version", 1))

    base_grades = collect_flat_grades(base)
    cand_grades = collect_flat_grades(cand)

    regressions: List[str] = []
    promotions: List[str] = []

    for key, (b_tier, b_rank) in sorted(base_grades.items()):
        if key not in cand_grades:
            if b_rank >= TIER_RANK["Stable"] and cand_abi <= base_abi:
                regressions.append(
                    f"Removed {b_tier} item '{key}' without bumping abi_version "
                    f"(baseline={base_abi}, candidate={cand_abi})"
                )
            continue
        c_tier, c_rank = cand_grades[key]
        if c_rank < b_rank and b_rank >= TIER_RANK["Stable"] and cand_abi <= base_abi:
            regressions.append(
                f"Demoted '{key}' from {b_tier} -> {c_tier} without bumping abi_version "
                f"(baseline={base_abi}, candidate={cand_abi})"
            )
        elif c_rank > b_rank:
            promotions.append(f"Promoted '{key}': {b_tier} -> {c_tier}")

    for msg in promotions:
        print(f"[TIER-DIFF PROMOTE] {msg}")

    if regressions:
        for msg in regressions:
            print(f"[FAIL] Tier regression: {msg}", file=sys.stderr)
        return 1

    print(
        f"[PASS] Stability tier diff clean ({len(promotions)} promotions, 0 unbumped regressions)."
    )
    return 0


def verify_repo(repo_root: Path, manifest_path: Path, prose_path: Path) -> int:
    errors: List[str] = []

    if not manifest_path.is_file():
        print(
            f"[FAIL] Missing machine-readable stability manifest: {manifest_path}",
            file=sys.stderr,
        )
        return 1
    if not prose_path.is_file():
        print(
            f"[FAIL] Missing stability & release policy document: {prose_path}",
            file=sys.stderr,
        )
        return 1

    try:
        manifest = load_json(manifest_path)
    except RuntimeError as exc:
        print(f"[FAIL] {exc}", file=sys.stderr)
        return 1

    prose_text = prose_path.read_text(encoding="utf-8")
    for tier_name in ("Frozen", "Stable", "Experimental", "Provisional"):
        if tier_name not in prose_text:
            errors.append(
                f"Prose policy '{prose_path.relative_to(repo_root)}' does not document tier '{tier_name}'"
            )

    declared_tiers = manifest.get("tiers")
    if declared_tiers != ["Frozen", "Stable", "Experimental", "Provisional"]:
        errors.append(
            "stability.json 'tiers' must equal ['Frozen', 'Stable', 'Experimental', 'Provisional']"
        )

    # 1. Discover all public headers on disk
    disk_headers: Set[str] = set()
    for sub in ("rt/include", "vstd/include", "sys0/include", "hw/include", "host/include"):
        base_dir = repo_root / sub
        if base_dir.is_dir():
            for p in base_dir.rglob("*.h"):
                disk_headers.add(p.relative_to(repo_root).as_posix())

    manifest_headers: Dict[str, dict] = {}
    for entry in manifest.get("headers", []):
        rel_path = entry.get("path", "")
        if rel_path in manifest_headers:
            errors.append(f"Duplicate header entry '{rel_path}' in stability.json")
        manifest_headers[rel_path] = entry

        layer = entry.get("layer", "")
        if layer not in VALID_LAYERS:
            errors.append(f"Header '{rel_path}' has invalid layer '{layer}'")
        dt = entry.get("default_tier", "")
        if dt not in TIER_RANK:
            errors.append(f"Header '{rel_path}' has invalid default_tier '{dt}'")
        for sym, st in entry.get("symbol_tiers", {}).items():
            if st not in TIER_RANK:
                errors.append(
                    f"Header '{rel_path}' symbol '{sym}' has invalid tier '{st}'"
                )

    ungraded_headers = sorted(disk_headers - set(manifest_headers.keys()))
    missing_headers = sorted(set(manifest_headers.keys()) - disk_headers)
    for uh in ungraded_headers:
        errors.append(f"Ungraded public header '{uh}' missing from {manifest_path.name}")
    for mh in missing_headers:
        errors.append(
            f"Manifest entry '{mh}' in {manifest_path.name} does not exist on disk"
        )

    # 2. Cross-check plugin checks in docs/spec/dialect-v0/checks.json
    checks_json_path = repo_root / "docs/spec/dialect-v0/checks.json"
    if not checks_json_path.is_file():
        errors.append(f"Missing dialect spec catalog: {checks_json_path}")
    else:
        checks_data = load_json(checks_json_path)
        spec_ids = {c["id"] for c in checks_data.get("checks", [])}
        graded_checks: Dict[str, str] = manifest.get("plugin_checks", {})
        for cid, ct in graded_checks.items():
            if ct not in TIER_RANK:
                errors.append(f"Plugin check '{cid}' has invalid tier '{ct}'")
        for orphan_id in sorted(spec_ids - set(graded_checks.keys())):
            errors.append(
                f"Dialect check '{orphan_id}' in checks.json has no stability grade in {manifest_path.name}"
            )
        for ghost_id in sorted(set(graded_checks.keys()) - spec_ids):
            errors.append(
                f"Graded plugin check '{ghost_id}' in {manifest_path.name} does not exist in checks.json"
            )

    # 3. Cross-check veriobjc-cc CLI flags against tools/veriobjc-cc.in
    driver_in = repo_root / "tools/veriobjc-cc.in"
    if driver_in.is_file():
        driver_txt = driver_in.read_text(encoding="utf-8")
        # Extract long flags documented in print_help()
        help_flags = set(re.findall(r"^\s+(?:-[a-zA-Z],\s+)?(--[a-z0-9-]+)", driver_txt, re.M))
        graded_flags: Dict[str, str] = manifest.get("cli_flags", {})
        for flg, ft in graded_flags.items():
            if ft not in TIER_RANK:
                errors.append(f"CLI flag '{flg}' has invalid tier '{ft}'")
        for missing_flg in sorted(help_flags - set(graded_flags.keys())):
            errors.append(
                f"veriobjc-cc flag '{missing_flg}' in tools/veriobjc-cc.in is missing from {manifest_path.name}"
            )
        for ghost_flg in sorted(set(graded_flags.keys()) - help_flags):
            errors.append(
                f"CLI flag '{ghost_flg}' in {manifest_path.name} is not in tools/veriobjc-cc.in help table"
            )

    # 4. Cross-check wire formats & fixture corpora
    for wf in manifest.get("wire_formats", []):
        wname = wf.get("name", "<unnamed>")
        wtier = wf.get("tier", "")
        if wtier not in TIER_RANK:
            errors.append(f"Wire format '{wname}' has invalid tier '{wtier}'")
        corpus_rel = wf.get("fixture_corpus", "")
        corpus_dir = repo_root / corpus_rel
        if not corpus_rel or not corpus_dir.is_dir() or not any(corpus_dir.rglob("*")):
            errors.append(
                f"Wire format '{wname}' fixture corpus '{corpus_rel}' is missing or empty"
            )

    # 4b. Cross-check dialect_surface annotation spellings against PluginMain.cpp & AstBanChecks.cpp (Task 7f.3)
    ds = manifest.get("dialect_surface")
    if not isinstance(ds, dict) or not ds.get("annotations"):
        errors.append(
            f"Missing or empty 'dialect_surface.annotations' section in {manifest_path.name}"
        )
    else:
        spec_check_ids: Set[str] = set()
        if checks_json_path.is_file():
            spec_check_ids = {c["id"] for c in load_json(checks_json_path).get("checks", [])}

        seen_surface_tags: Set[str] = set()
        seen_surface_ids: Set[str] = set()
        for ann in ds.get("annotations", []):
            aid = ann.get("id", "")
            atier = ann.get("tier", "")
            ptag = ann.get("plugin_tag", "")
            if not aid or aid in seen_surface_ids:
                errors.append(f"Duplicate or empty dialect_surface annotation id '{aid}'")
            seen_surface_ids.add(aid)
            if atier not in TIER_RANK:
                errors.append(
                    f"dialect_surface annotation '{aid}' has invalid tier '{atier}'"
                )
            if not ptag:
                errors.append(f"dialect_surface annotation '{aid}' is missing 'plugin_tag'")
            else:
                seen_surface_tags.add(ptag)
            for cref in ann.get("checks_json_refs", []):
                if spec_check_ids and cref not in spec_check_ids:
                    errors.append(
                        f"dialect_surface annotation '{aid}' references unknown check '{cref}'"
                    )

        for ctag in ds.get("internal_container_tags", []):
            ptag = ctag.get("plugin_tag", "")
            ctier = ctag.get("tier", "")
            if not ptag or ptag in seen_surface_tags:
                errors.append(
                    f"Duplicate or empty dialect_surface internal_container_tag '{ptag}'"
                )
            seen_surface_tags.add(ptag)
            if ctier not in TIER_RANK:
                errors.append(
                    f"dialect_surface internal_container_tag '{ptag}' has invalid tier '{ctier}'"
                )

        plugin_main = repo_root / "compiler/src/PluginMain.cpp"
        if plugin_main.is_file():
            pm_txt = plugin_main.read_text(encoding="utf-8")
            registered_attrs = set(
                re.findall(r'inline\s+constexpr\s+char\s+kAttr\w+\[\]\s*=\s*"([^"]+)"', pm_txt)
            )
            for missing_attr in sorted(registered_attrs - seen_surface_tags):
                errors.append(
                    f"PluginMain.cpp registered attribute '{missing_attr}' is missing from "
                    f"dialect_surface in {manifest_path.name}"
                )

        ast_bans = repo_root / "compiler/src/AstBanChecks.cpp"
        if ast_bans.is_file():
            ab_txt = ast_bans.read_text(encoding="utf-8")
            m_fn = re.search(
                r"bool\s+isKnownVeriObjCAnnotation\(.*?\n\}\n", ab_txt, re.DOTALL
            )
            if m_fn:
                known_tags = set(re.findall(r'"((?:objc|veriobjc)_[A-Za-z0-9_:]+)"', m_fn.group(0)))
                for ungraded_tag in sorted(known_tags - seen_surface_tags):
                    errors.append(
                        f"AstBanChecks.cpp allowlisted annotation '{ungraded_tag}' is missing from "
                        f"dialect_surface in {manifest_path.name}"
                    )
                for ghost_tag in sorted(seen_surface_tags - known_tags):
                    errors.append(
                        f"dialect_surface plugin_tag '{ghost_tag}' in {manifest_path.name} is not in "
                        f"AstBanChecks.cpp isKnownVeriObjCAnnotation()"
                    )

    if errors:
        for err in errors:
            print(f"[FAIL] {err}", file=sys.stderr)
        return 1

    # 5. Parse all headers into top-level items & build global symbol->(hdr, tier) map
    header_items: Dict[str, List[TopLevelItem]] = {}
    header_max_rank: Dict[str, int] = {}
    global_symbols: Dict[str, List[Tuple[str, str, int]]] = {}

    for rel_hdr in sorted(disk_headers):
        h_entry = manifest_headers[rel_hdr]
        default_tier = h_entry["default_tier"]
        sym_overrides: Dict[str, str] = h_entry.get("symbol_tiers", {})

        items = parse_header_items(repo_root / rel_hdr)
        header_items[rel_hdr] = items

        seen_in_hdr: Set[str] = set()
        max_r = TIER_RANK[default_tier]

        for item in items:
            for sym in item.declared_names:
                seen_in_hdr.add(sym)
                st = sym_overrides.get(sym, default_tier)
                sr = TIER_RANK[st]
                if sr > max_r:
                    max_r = sr
                global_symbols.setdefault(sym, []).append((rel_hdr, st, sr))

        header_max_rank[rel_hdr] = max_r

        # Verify every symbol_tiers override actually matched a parsed symbol in this header
        for override_sym in sorted(set(sym_overrides.keys()) - seen_in_hdr):
            errors.append(
                f"Stale or unknown symbol_tiers key '{override_sym}' in '{rel_hdr}' "
                f"(not found among parsed top-level declarations)"
            )

    if errors:
        for err in errors:
            print(f"[FAIL] {err}", file=sys.stderr)
        return 1

    # 6. Header-level upward dependency check via `clang -H`
    clang_bin = find_clang()
    with concurrent.futures.ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 4)) as pool:
        futures = [
            pool.submit(
                trace_repo_includes,
                clang_bin,
                repo_root,
                rel_hdr,
                manifest_headers[rel_hdr]["layer"],
            )
            for rel_hdr in sorted(disk_headers)
        ]
        include_graph: Dict[str, Set[str]] = {}
        for fut in concurrent.futures.as_completed(futures):
            rel_hdr, err_msg, incs = fut.result()
            if err_msg:
                errors.append(err_msg)
            else:
                include_graph[rel_hdr] = incs

    if errors:
        for err in errors:
            print(f"[FAIL] {err}", file=sys.stderr)
        return 1

    for rel_hdr, incs in sorted(include_graph.items()):
        src_max = header_max_rank[rel_hdr]
        if src_max >= TIER_RANK["Stable"]:
            for dep_hdr in sorted(incs):
                dep_max = header_max_rank.get(dep_hdr, -1)
                if dep_max < TIER_RANK["Stable"]:
                    dep_tier = manifest_headers[dep_hdr]["default_tier"]
                    errors.append(
                        f"Header tier inversion (no upward vegetables): '{rel_hdr}' "
                        f"(exports >= Stable symbols) #includes purely {dep_tier} header '{dep_hdr}'"
                    )

    # 7. Per-symbol upward dependency check ("no upward vegetables" at symbol granularity)
    for rel_hdr in sorted(disk_headers):
        h_entry = manifest_headers[rel_hdr]
        default_tier = h_entry["default_tier"]
        sym_overrides = h_entry.get("symbol_tiers", {})
        visible_headers = {rel_hdr} | include_graph.get(rel_hdr, set())

        for item in header_items[rel_hdr]:
            item_tiers = {sym_overrides.get(s, default_tier) for s in item.declared_names}
            if len(item_tiers) > 1:
                errors.append(
                    f"Inconsistent symbol tiers within single declaration at {rel_hdr}:{item.line}: "
                    f"{item.declared_names} -> {sorted(item_tiers)}"
                )
                continue
            consumer_tier = next(iter(item_tiers))
            consumer_rank = TIER_RANK[consumer_tier]

            for ref_sym in sorted(item.refs):
                if ref_sym not in global_symbols:
                    continue
                # Filter definitions to headers visible from `rel_hdr`
                visible_defs = [
                    (def_hdr, def_tier, def_rank)
                    for (def_hdr, def_tier, def_rank) in global_symbols[ref_sym]
                    if def_hdr in visible_headers
                ]
                if not visible_defs:
                    continue
                # If all visible definitions of `ref_sym` have lower rank than consumer, fail closed!
                best_rank = max(r for (_, _, r) in visible_defs)
                if best_rank < consumer_rank:
                    def_hdr, def_tier, _ = visible_defs[0]
                    errors.append(
                        f"Symbol tier inversion (no upward vegetables) at {rel_hdr}:{item.line}: "
                        f"{consumer_tier} symbol '{item.primary_name}' consumes {def_tier} symbol "
                        f"'{ref_sym}' (defined in {def_hdr})"
                    )

    if errors:
        for err in errors:
            print(f"[FAIL] {err}", file=sys.stderr)
        return 1

    total_syms = sum(len(v) for v in global_symbols.values())
    print(
        f"[PASS] Stability matrix & per-symbol tier guard verified: "
        f"{len(disk_headers)} headers, {total_syms} top-level symbols, "
        f"{len(manifest.get('plugin_checks', {}))} plugin checks, "
        f"{len(manifest.get('cli_flags', {}))} CLI flags, "
        f"{len(manifest.get('wire_formats', []))} wire formats (0 upward tier inversions)."
    )
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="VeriObjC Stability Tier Verifier")
    parser.add_argument(
        "--repo-root",
        type=Path,
        default=Path(__file__).resolve().parent.parent,
        help="Repository root directory",
    )
    parser.add_argument(
        "--manifest",
        type=Path,
        default=None,
        help="Override path to stability.json",
    )
    parser.add_argument(
        "--prose",
        type=Path,
        default=None,
        help="Override path to docs/stability.md",
    )
    parser.add_argument(
        "--diff",
        nargs=2,
        metavar=("BASELINE_JSON", "CANDIDATE_JSON"),
        type=Path,
        help="Compare baseline vs candidate stability manifests for silent tier regressions",
    )
    args = parser.parse_args()

    if args.diff:
        return run_tier_diff(args.diff[0], args.diff[1])

    repo_root = args.repo_root.resolve()
    manifest_path = (args.manifest or (repo_root / "docs/spec/stability.json")).resolve()
    prose_path = (args.prose or (repo_root / "docs/stability.md")).resolve()
    return verify_repo(repo_root, manifest_path, prose_path)


if __name__ == "__main__":
    sys.exit(main())
