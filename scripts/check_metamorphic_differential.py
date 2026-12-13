#!/usr/bin/env python3
"""Task 9.1.2: Metamorphic Plugin Testing & Semantics-Preservation Differential Gate.

Validates two meta-properties of the VeriObjC compiler plugin & driver:

  Half A — Metamorphic Verdict Invariance (Positive + Negative + Ban Corpus):
    1. Top-level C function definition order reversal (with clean C forward
       prototypes) across multi-function TUs in tests/plugin/positive/*.m,
       examples/{.,lowlatency}/*.{m,c}, tests/plugin/negative/*.m, and
       examples/banned/valid_objc_*.m MUST NOT flip accept/reject verdicts or
       lose registered checks.json diagnostic substrings.
    2. Objective-C @implementation method definition order reversal across all
       multi-method @implementation blocks MUST NOT flip accept/reject verdicts.
    3. Behavior-preserving refactoring (dead branch + unused helper) on all
       examples/banned/valid_objc_*.m files MUST preserve dual-direction
       validity (accepted by stock clang-23 -Werror; rejected by veriobjc-check
       with the exact registered diagnostic substring).

  Half B — Semantics-Preservation Runtime Differential Execution:
    1. Stock Clang vs veriobjc-cc Family (28 runnable C / vstd / vconstexpr /
       vcontracts / lowlatency programs without @sealed prefix-header ObjC
       dispatch or plugin-synthesized DFA/WCET tables): compiled and executed
       under BOTH `veriobjc-cc -O2` AND stock `clang-23 -std=gnu23 -O2 -fblocks`
       (zero plugin, zero -lobjc), asserting identical exit code AND byte-for-byte
       identical stdout digest.
    2. @sealed / Plugin-Lowered Executable Family (14 standalone executables
       using 0-offset-ivar @sealed/@final prefix type_tag headers or task-DAG
       lowering): compiled and executed 3 ways (`veriobjc-cc -O0`, `veriobjc-cc -O2`,
       and metamorphically transformed source under `veriobjc-cc -O2`), asserting
       identical exit codes and stdout.

Includes --self-test proving both a simulated order-dependent verdict flip and
a simulated runtime output/exit-code divergence fail closed.

Uses Python 3 standard library modules ONLY.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path

from check_valid_mutants import (
    Token,
    discover_tool,
    mutate_inject_dead_code,
    significant_next,
    tokenize_c_objc,
)
from gen_dialect_spec import load_and_validate_descriptors


# ---------------------------------------------------------------------------
# Metamorphic Source Transformers (Order Reversal)
# ---------------------------------------------------------------------------
@dataclass(frozen=True)
class CFuncDef:
    start_char: int
    end_char: int
    proto_text: str
    full_text: str
    name: str


def _strip_veriobjc_and_gnu_attrs(text: str) -> str:
    """Strip veriObjC(...) and __attribute__((...)) balanced calls for clean forward prototypes."""
    out: list[str] = []
    i = 0
    n = len(text)
    while i < n:
        matched_kw = None
        for kw in ("veriObjC", "__attribute__", "vconstexpr", "vtrait"):
            if text.startswith(kw, i):
                before_ok = (i == 0) or not (text[i - 1].isalnum() or text[i - 1] == "_")
                after_pos = i + len(kw)
                after_ok = (after_pos == n) or not (text[after_pos].isalnum() or text[after_pos] == "_")
                if before_ok and after_ok:
                    matched_kw = kw
                    break
        if matched_kw in ("vconstexpr", "vtrait"):
            out.append("static inline")
            i += len(matched_kw)
            continue
        if matched_kw in ("veriObjC", "__attribute__"):
            j = i + len(matched_kw)
            while j < n and text[j].isspace():
                j += 1
            if j < n and text[j] == "(":
                depth = 1
                j += 1
                while j < n and depth > 0:
                    if text[j] == '"':
                        j += 1
                        while j < n:
                            if text[j] == "\\":
                                j += 2
                                continue
                            if text[j] == '"':
                                j += 1
                                break
                            j += 1
                        continue
                    if text[j] == "(":
                        depth += 1
                    elif text[j] == ")":
                        depth -= 1
                    j += 1
                i = j
                continue
        out.append(text[i])
        i += 1
    cleaned = " ".join("".join(out).split())
    return cleaned


def extract_top_level_c_functions_outside_pp_conditionals(src: str) -> list[CFuncDef]:
    """Extract top-level C function definitions outside #if/#ifdef/#ifndef conditionals
    and outside ObjC @interface/@implementation/@protocol blocks."""
    tokens = tokenize_c_objc(src)
    n = len(tokens)
    brace_depth = 0
    pp_cond_depth = 0
    in_objc_container = False
    last_boundary_idx = 0
    funcs: list[CFuncDef] = []

    i = 0
    while i < n:
        tok = tokens[i]
        if tok.kind == "pp":
            stripped = tok.text.lstrip()
            if re.match(r"^#\s*(if|ifdef|ifndef)\b", stripped):
                pp_cond_depth += 1
            elif re.match(r"^#\s*endif\b", stripped):
                pp_cond_depth = max(0, pp_cond_depth - 1)
            if brace_depth == 0:
                last_boundary_idx = i + 1
            i += 1
            continue

        if tok.kind in ("ws", "comment"):
            i += 1
            continue

        if brace_depth == 0:
            if tok.kind == "ident" and tok.text in ("@interface", "@implementation", "@protocol"):
                in_objc_container = True
            elif tok.kind == "ident" and tok.text == "@end":
                in_objc_container = False
                last_boundary_idx = i + 1
                i += 1
                continue

        if tok.kind == "punct" and tok.text == "{":
            if brace_depth == 0 and not in_objc_container:
                depth = 1
                j = i + 1
                while j < n and depth > 0:
                    if tokens[j].kind == "punct":
                        if tokens[j].text == "{":
                            depth += 1
                        elif tokens[j].text == "}":
                            depth -= 1
                    j += 1
                close_idx = j - 1
                if depth == 0 and pp_cond_depth == 0:
                    sig_toks = [
                        t for t in tokens[last_boundary_idx:i]
                        if t.kind not in ("ws", "comment", "pp")
                    ]
                    sig_words = [t.text for t in sig_toks]
                    after_close = significant_next(tokens, close_idx)
                    followed_by_semi_or_ident = (
                        after_close < n
                        and (
                            (tokens[after_close].kind == "punct" and tokens[after_close].text == ";")
                            or (
                                tokens[after_close].kind == "ident"
                                and any(w in ("struct", "union", "enum") for w in sig_words)
                            )
                        )
                    )
                    is_agg_or_init = (
                        "=" in sig_words
                        or "typedef" in sig_words
                        or (
                            any(w in ("struct", "union", "enum") for w in sig_words)
                            and "(" not in sig_words
                        )
                    )
                    if (
                        sig_toks
                        and "(" in sig_words
                        and ")" in sig_words
                        and not is_agg_or_init
                        and not followed_by_semi_or_ident
                    ):
                        first_sig_tok = sig_toks[0]
                        raw_sig = src[first_sig_tok.start : tok.start].strip()
                        proto_base = _strip_veriobjc_and_gnu_attrs(raw_sig)
                        # Extract function name before '('
                        m_name = re.search(r"([A-Za-z_][A-Za-z0-9_]*)\s*\(", proto_base)
                        fn_name = m_name.group(1) if m_name else ""
                        # Skip C23 `auto` deduced return types or macro-generated signatures without valid C prototype
                        has_auto_ret = bool(re.match(r"^(?:static\s+|inline\s+)*auto\b", proto_base))
                        if (
                            fn_name
                            and fn_name != "main"
                            and not has_auto_ret
                            and proto_base.endswith(")")
                        ):
                            funcs.append(
                                CFuncDef(
                                    start_char=first_sig_tok.start,
                                    end_char=tokens[close_idx].end,
                                    proto_text=proto_base + ";",
                                    full_text=src[first_sig_tok.start : tokens[close_idx].end],
                                    name=fn_name,
                                )
                            )
                last_boundary_idx = close_idx + 1
                i = close_idx + 1
                continue
            brace_depth += 1
        elif tok.kind == "punct" and tok.text == "}":
            brace_depth = max(0, brace_depth - 1)
            if brace_depth == 0:
                last_boundary_idx = i + 1
        elif brace_depth == 0 and tok.kind == "punct" and tok.text == ";":
            last_boundary_idx = i + 1

        i += 1

    return funcs


def transform_reverse_c_functions(src: str) -> str | None:
    """Replace each top-level non-main C function with a clean forward prototype in-place
    and emit reversed function definitions within each contiguous steady-region epoch
    (never moving a function across a veriObjC(steady_begin) / veriObjC(steady_end) boundary)."""
    funcs = extract_top_level_c_functions_outside_pp_conditionals(src)
    if len(funcs) < 2:
        return None
    # Guard against duplicate function names (e.g. intentional redefinition negative tests)
    names = [f.name for f in funcs]
    if len(set(names)) != len(names):
        return None

    steady_markers = [
        m.start()
        for m in re.finditer(r"\bveriObjC\s*\(\s*steady_(?:begin|end)\s*\)", src)
    ]

    def epoch_of(pos: int) -> int:
        ep = 0
        for mk in steady_markers:
            if mk < pos:
                ep += 1
            else:
                break
        return ep

    groups: list[list[CFuncDef]] = []
    for fn in funcs:
        ep = epoch_of(fn.start_char)
        if not groups or epoch_of(groups[-1][0].start_char) != ep:
            groups.append([fn])
        else:
            groups[-1].append(fn)

    if not any(len(g) >= 2 for g in groups):
        return None

    pieces: list[str] = []
    cursor = 0
    for grp in groups:
        if len(grp) < 2:
            continue
        for idx, fn in enumerate(grp):
            pieces.append(src[cursor : fn.start_char])
            pieces.append(fn.proto_text)
            if idx == len(grp) - 1:
                pieces.append("\n\n")
                pieces.append("\n\n".join(f.full_text for f in reversed(grp)))
            cursor = fn.end_char
    pieces.append(src[cursor:])
    out = "".join(pieces)
    return out if out != src else None


def transform_reverse_objc_methods(src: str) -> str | None:
    """Reverse method definition order inside every multi-method @implementation block
    that contains only method definitions (no interleaved helper C functions/typedefs)."""
    tokens = tokenize_c_objc(src)
    n = len(tokens)
    edits: list[tuple[int, int, str]] = []

    i = 0
    while i < n:
        t = tokens[i]
        if t.kind == "ident" and t.text == "@implementation":
            # Scan header `@implementation Cls` or `@implementation Cls (Cat)`
            j = significant_next(tokens, i)
            if j >= n or tokens[j].kind != "ident":
                i += 1
                continue
            k = significant_next(tokens, j)
            if k < n and tokens[k].kind == "punct" and tokens[k].text == "(":
                # Category header `(...)`
                depth = 1
                k += 1
                while k < n and depth > 0:
                    if tokens[k].kind == "punct":
                        if tokens[k].text == "(":
                            depth += 1
                        elif tokens[k].text == ")":
                            depth -= 1
                    k += 1
                body_start_tok = k
            else:
                body_start_tok = j + 1

            # Find matching @end at brace depth 0, collecting method definitions
            methods: list[tuple[int, int]] = []
            pure_methods_only = True
            cur = body_start_tok
            end_tok_idx = -1
            while cur < n:
                ct = tokens[cur]
                if ct.kind in ("ws", "comment"):
                    cur += 1
                    continue
                if ct.kind == "pp":
                    pure_methods_only = False
                    break
                if ct.kind == "ident" and ct.text == "@end":
                    end_tok_idx = cur
                    break
                if ct.kind == "punct" and ct.text in ("-", "+"):
                    m_start_char = ct.start
                    # Find method's opening '{'
                    b_open = cur + 1
                    while b_open < n and not (tokens[b_open].kind == "punct" and tokens[b_open].text == "{"):
                        b_open += 1
                    if b_open >= n:
                        pure_methods_only = False
                        break
                    depth = 1
                    b_cur = b_open + 1
                    while b_cur < n and depth > 0:
                        if tokens[b_cur].kind == "punct":
                            if tokens[b_cur].text == "{":
                                depth += 1
                            elif tokens[b_cur].text == "}":
                                depth -= 1
                        b_cur += 1
                    if depth != 0:
                        pure_methods_only = False
                        break
                    m_end_char = tokens[b_cur - 1].end
                    methods.append((m_start_char, m_end_char))
                    cur = b_cur
                    continue
                # Any non-method token at @implementation top level (e.g. static helper C function) -> skip block
                pure_methods_only = False
                break

            if pure_methods_only and end_tok_idx > 0 and len(methods) >= 2:
                span_start = methods[0][0]
                span_end = methods[-1][1]
                reversed_methods_text = "\n\n".join(src[s:e] for s, e in reversed(methods))
                edits.append((span_start, span_end, reversed_methods_text))
                i = end_tok_idx + 1
                continue
        i += 1

    if not edits:
        return None
    chars = list(src)
    for s, e, rep in reversed(edits):
        chars[s:e] = list(rep)
    out = "".join(chars)
    return out if out != src else None


# ---------------------------------------------------------------------------
# Half A: Verdict-Invariance Checkers
# ---------------------------------------------------------------------------
def build_common_includes(repo_root: Path, orig_dir: Path) -> list[str]:
    return [
        f"-I{orig_dir}",
        f"-I{repo_root / 'rt' / 'include'}",
        f"-I{repo_root / 'vstd' / 'include'}",
        f"-I{repo_root / 'sys0' / 'include'}",
        f"-I{repo_root / 'hw' / 'include'}",
        f"-I{repo_root / 'host' / 'include'}",
        "-isystem",
        str(repo_root / "tests" / "plugin" / "isystem_ext"),
    ]


def check_positive_variant(
    clang_bin: str,
    plugin_path: Path,
    repo_root: Path,
    rel_path: str,
    variant_label: str,
    variant_src: str,
) -> tuple[bool, str]:
    orig_dir = (repo_root / rel_path).parent
    suffix = ".c" if rel_path.endswith(".c") else ".m"
    with tempfile.TemporaryDirectory(prefix="veriobjc_meta_pos_") as td:
        src_p = Path(td) / f"variant{suffix}"
        obj_p = Path(td) / "variant.o"
        src_p.write_text(variant_src, encoding="utf-8")

        if rel_path.endswith(".c"):
            cmd = [
                clang_bin,
                "-O2",
                "-ffreestanding",
                "-nostdlib",
                "-Werror",
                "-Xclang", "-load", "-Xclang", str(plugin_path),
                "-Xclang", "-add-plugin", "-Xclang", "veriobjc-check",
                "-fpass-plugin=" + str(plugin_path),
                f"-I{orig_dir}",
                f"-I{repo_root / 'rt' / 'include'}",
                f"-I{repo_root / 'sys0' / 'include'}",
                "-c", str(src_p), "-o", str(obj_p),
            ]
        else:
            extra_args: list[str] = []
            if rel_path in (
                "examples/vcontracts_bounds_proof.m",
                "examples/canonical_veriobjc_annotations.m",
                "tests/plugin/positive/test_valid_smt_z3_prove.m",
            ):
                extra_args.extend([
                    "-Xclang", "-plugin-arg-veriobjc-check", "-Xclang", "--smt-verify",
                ])
            werror_flags = ["-Werror", "-Wno-objc-root-class"] if rel_path.startswith("examples/") else []
            cmd = [
                clang_bin,
                "-std=gnu23",
                "-O2",
                *werror_flags,
                "-fblocks",
                "-Xclang", "-load", "-Xclang", str(plugin_path),
                "-Xclang", "-add-plugin", "-Xclang", "veriobjc-check",
                "-fpass-plugin=" + str(plugin_path),
                *extra_args,
                *build_common_includes(repo_root, orig_dir),
                "-c", str(src_p), "-o", str(obj_p),
            ]

        proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False)
        if proc.returncode != 0:
            return (
                False,
                f"[FAIL] Verdict flip on POSITIVE {rel_path} [{variant_label}] (expected accept, got rc={proc.returncode}):\n{proc.stdout}",
            )
    return True, f"[PASS] {rel_path} [{variant_label}]"


def check_negative_variant(
    clang_bin: str,
    plugin_path: Path,
    repo_root: Path,
    rel_path: str,
    expected_diag: str,
    extra_plugin_args: list[str],
    is_corpus: bool,
    variant_label: str,
    variant_src: str,
) -> tuple[bool, str]:
    orig_dir = (repo_root / rel_path).parent
    inc_flags = build_common_includes(repo_root, orig_dir)
    with tempfile.TemporaryDirectory(prefix="veriobjc_meta_neg_") as td:
        src_p = Path(td) / "variant.m"
        src_p.write_text(variant_src, encoding="utf-8")

        if is_corpus:
            # -Wno-objc-root-class mirrors veriobjc-cc's compiler-derived root-class rule (Task 7u.8.4)
            stock_cmd = [
                clang_bin,
                "-std=gnu23",
                "-fblocks",
                "-fobjc-exceptions",
                "-Werror",
                "-Wno-objc-root-class",
                *inc_flags,
                "-fsyntax-only",
                str(src_p),
            ]
            s_proc = subprocess.run(
                stock_cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False
            )
            if s_proc.returncode != 0:
                return (
                    False,
                    f"[FAIL] Ban-corpus Direction-1 stock Clang broke on {rel_path} [{variant_label}]:\n{s_proc.stdout}",
                )

        plugin_arg_tokens: list[str] = []
        for arg in extra_plugin_args:
            plugin_arg_tokens.extend(["-Xclang", "-plugin-arg-veriobjc-check", "-Xclang", arg])

        p_cmd = [
            clang_bin,
            "-std=gnu23",
            "-fblocks",
            "-fobjc-exceptions",
            "-Xclang", "-load", "-Xclang", str(plugin_path),
            "-Xclang", "-add-plugin", "-Xclang", "veriobjc-check",
            *plugin_arg_tokens,
            *inc_flags,
            "-fsyntax-only",
            str(src_p),
        ]
        p_proc = subprocess.run(p_cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False)
        if p_proc.returncode == 0:
            return (
                False,
                f"[FAIL] Verdict flip on NEGATIVE {rel_path} [{variant_label}]: unexpectedly ACCEPTED!",
            )
        if expected_diag not in p_proc.stdout:
            return (
                False,
                f"[FAIL] Diagnostic drift on NEGATIVE {rel_path} [{variant_label}]:\n"
                f"  Expected: {expected_diag!r}\n"
                f"  Actual:\n{p_proc.stdout}",
            )

    return True, f"[PASS] {rel_path} [{variant_label}]"


# ---------------------------------------------------------------------------
# Half B: Semantics-Preservation Differential Execution Families
# ---------------------------------------------------------------------------
@dataclass(frozen=True)
class StockDiffCase:
    rel_path: str
    harness_tail: str | None = None  # If None, compile with -DVERIOBJC_EXAMPLE_MAIN=1


STOCK_CLANG_DIFF_FAMILY: list[StockDiffCase] = [
    # 20 standalone runnable examples (-DVERIOBJC_EXAMPLE_MAIN=1)
    StockDiffCase("examples/blocklist_mark_rewind.m"),
    StockDiffCase("examples/cfg_branch_move_router.m"),
    StockDiffCase("examples/fn_effect_kit_callbacks.m"),
    StockDiffCase("examples/hello_uart.m"),
    StockDiffCase("examples/indirect_call_escape_quarantine.m"),
    StockDiffCase("examples/hello_world.m"),
    StockDiffCase("examples/journal_checkpoint_replay.m"),
    StockDiffCase("examples/journal_ring_replay.m"),
    StockDiffCase("examples/lowlatency/arena_trace_sweep.m"),
    StockDiffCase("examples/lowlatency/blocklist_orderbook.m"),
    StockDiffCase("examples/lowlatency/false_sharing_bench.m"),
    StockDiffCase("examples/lowlatency/parallel_partitioned_determinism.m"),
    StockDiffCase("examples/lowlatency/pipeline.m"),
    StockDiffCase("examples/pad_partitioned_counters.m"),
    StockDiffCase("examples/partitioned_parallel_determinism.m"),
    StockDiffCase("examples/vchannel_atomic_telemetry.m"),
    StockDiffCase("examples/vcontracts_bounds_proof.m"),
    StockDiffCase("examples/vflat_and_hash_lookup.m"),
    StockDiffCase("examples/vio_loopback_ring.m"),
    StockDiffCase("examples/vsimd_packet_checksum.m"),
    StockDiffCase("examples/vternary_stream_block.m"),
    StockDiffCase("examples/vvariant_order_events.m"),
    # 8 library examples wrapped with deterministic stdout digest harnesses
    StockDiffCase(
        "examples/vconstexpr_tick_table.m",
        harness_tail=(
            "\nint printf(const char *, ...);\n"
            "int main(void) {\n"
            "    uint32_t mask = 0u;\n"
            "    uint32_t fee = configure_venue_ring_and_fee(&mask);\n"
            "    uint32_t p2 = next_power_of_two(257u);\n"
            "    printf(\"mask=%u fee=%u p2=%u\\n\", mask, fee, p2);\n"
            "    return (mask == 1023u && fee == 9u && p2 == 512u) ? 0 : 1;\n"
            "}\n"
        ),
    ),
    StockDiffCase(
        "examples/vresult_checked_parse.m",
        harness_tail=(
            "\nint printf(const char *, ...);\n"
            "int main(void) {\n"
            "    uint32_t ok_len = process_validated_frame(0x564F424Au, 512u);\n"
            "    uint32_t bad_magic = process_validated_frame(0x11111111u, 512u);\n"
            "    uint32_t bad_len = process_validated_frame(0x564F424Au, 2000u);\n"
            "    printf(\"ok=%u bm=%u bl=%u\\n\", ok_len, bad_magic, bad_len);\n"
            "    return (ok_len == 536u && bad_magic == 0u && bad_len == 0u) ? 0 : 1;\n"
            "}\n"
        ),
    ),
    StockDiffCase(
        "examples/vstack_array_growth.m",
        harness_tail=(
            "\nint printf(const char *, ...);\n"
            "int main(void) {\n"
            "    static uint8_t buf[4096] __attribute__((aligned(64)));\n"
            "    struct veriobjc_stack st;\n"
            "    veriobjc_stack_init(&st, buf, sizeof(buf));\n"
            "    int64_t r = accumulate_scoped_ticks(&st);\n"
            "    size_t used = (size_t)(st.top - st.base);\n"
            "    printf(\"ticks=%lld used=%zu\\n\", (long long)r, used);\n"
            "    return (r == 167 && used == 0u) ? 0 : 1;\n"
            "}\n"
        ),
    ),
    StockDiffCase(
        "examples/vstring_view_intro.m",
        harness_tail=(
            "\nint printf(const char *, ...);\n"
            "int main(void) {\n"
            "    uint32_t v = inspect_dma_packet();\n"
            "    printf(\"dma=%u\\n\", v);\n"
            "    return (v == 106u) ? 0 : 1;\n"
            "}\n"
        ),
    ),
    StockDiffCase(
        "examples/vstrong_order_types.m",
        harness_tail=(
            "\nint printf(const char *, ...);\n"
            "int main(void) {\n"
            "    int64_t a = evaluate_limit_order(10025, 4, 1ULL);\n"
            "    int64_t b = evaluate_limit_order(10060, 4, 1ULL);\n"
            "    int64_t c = evaluate_limit_order(10025, 4, 0ULL);\n"
            "    printf(\"a=%lld b=%lld c=%lld\\n\", (long long)a, (long long)b, (long long)c);\n"
            "    return (a == 40100 && b == 0 && c == 0) ? 0 : 1;\n"
            "}\n"
        ),
    ),
    StockDiffCase(
        "examples/multiframe_packet_parser.m",
        harness_tail=(
            "\nint printf(const char *, ...);\n"
            "int main(void) {\n"
            "    WirePacketHeader ok = { 0x564Fu, 64u, 1u, 0xABCDu };\n"
            "    WirePacketHeader bad_crc = { 0x564Fu, 64u, 2u, 0u };\n"
            "    WirePacketHeader bad_len = { 0x564Fu, 1900u, 3u, 9u };\n"
            "    int32_t r1 = parse_wire_packet(&ok);\n"
            "    int32_t r2 = parse_wire_packet(&bad_crc);\n"
            "    int32_t r3 = parse_wire_packet(&bad_len);\n"
            "    printf(\"r1=%d r2=%d r3=%d\\n\", r1, r2, r3);\n"
            "    return (r1 == 64 && r2 == -101 && r3 == -102) ? 0 : 1;\n"
            "}\n"
        ),
    ),
    StockDiffCase(
        "examples/kernel_dma_batch.c",
        harness_tail=(
            "\nint printf(const char *, ...);\n"
            "int main(void) {\n"
            "    static uint8_t dma_buf[8192] __attribute__((aligned(64)));\n"
            "    int rc1 = kernel_process_dma_batch(dma_buf, sizeof(dma_buf));\n"
            "    int rc2 = kernel_process_dma_batch(dma_buf, 128u);\n"
            "    printf(\"rc1=%d rc2=%d\\n\", rc1, rc2);\n"
            "    return (rc1 == 0 && rc2 == -1) ? 0 : 1;\n"
            "}\n"
        ),
    ),
    StockDiffCase(
        "examples/order_book_snapshot.c",
        harness_tail=(
            "\nint printf(const char *, ...);\n"
            "int main(void) {\n"
            "    static uint8_t scratch[4096] __attribute__((aligned(64)));\n"
            "    int rc1 = checkpoint_and_verify_order_book(scratch, sizeof(scratch));\n"
            "    int rc2 = checkpoint_and_verify_order_book(scratch, 64u);\n"
            "    printf(\"rc1=%d rc2=%d\\n\", rc1, rc2);\n"
            "    return (rc1 == 0 && rc2 == -1) ? 0 : 1;\n"
            "}\n"
        ),
    ),
]

# @sealed / @final ObjC prefix-header (0-offset ivars, type_tag at self - 8, no libobjc isa)
# and plugin-lowered WCET executables: verified 3-way across `veriobjc-cc -O0`,
# `veriobjc-cc -O2`, and metamorphically transformed source under `veriobjc-cc -O2`.
SEALED_AND_LOWERED_DIFF_FAMILY: list[str] = [
    "examples/batch_cold_drain.m",
    "examples/abstract_sealed_dispatch.m",
    "examples/capability_boot_to_steady.m",
    "examples/clock_domain_calibration.m",
    "examples/collaborator_wiring_invariant.m",
    "examples/lowlatency/model_product_static_dispatch.m",
    "examples/lowlatency/pipeline_batch_drain.m",
    "examples/lowlatency/pipeline_checkpoint_replay.m",
    "examples/lowlatency/pipeline_oo.m",
    "examples/lowlatency/hft_pipeline_bench.m",
    "examples/multi_tu_sealed_dispatch.m",
    "examples/private_class_extension_methods.m",
    "examples/runloop_step_pollables.m",
    "examples/sealed_mixed_scope.m",
    "examples/sealed_pollable_effect_dispatch.m",
    "examples/sealed_synth_hierarchy.m",
    "examples/timer_wheel_deadlines.m",
    "examples/vexecution_irq_pipeline.m",
]

HFT_OO_CLASS_REL_PATHS: list[str] = [
    "examples/lowlatency/classes/HftOrderBook.m",
    "examples/lowlatency/classes/HftLedger.m",
    "examples/lowlatency/classes/HftAuditChannel.m",
    "examples/lowlatency/classes/HftQuoteTimerPollable.m",
    "examples/lowlatency/classes/HftMarketDataRxPollable.m",
    "examples/lowlatency/classes/HftBatchAckPollable.m",
    "examples/lowlatency/classes/HftPollableRunloop.m",
    "examples/lowlatency/classes/HftFeedPipeline.m",
    "examples/lowlatency/classes/HftReplayer.m",
]

MULTI_TU_COMPANIONS: dict[str, list[str]] = {
    "examples/lowlatency/pipeline_batch_drain.m": HFT_OO_CLASS_REL_PATHS,
    "examples/lowlatency/pipeline_checkpoint_replay.m": HFT_OO_CLASS_REL_PATHS,
    "examples/lowlatency/pipeline_oo.m": HFT_OO_CLASS_REL_PATHS,
    "examples/lowlatency/hft_pipeline_bench.m": HFT_OO_CLASS_REL_PATHS,
    "examples/multi_tu_sealed_dispatch.m": ["examples/multi_tu/multi_tu_sealed_impl.m"],
    "examples/abstract_sealed_dispatch.m": ["examples/multi_tu/abstract_sealed_leaves.m"],
}


def run_stock_vs_veriobjc_case(
    clang_bin: str,
    veriobjc_cc: Path,
    rt_archive: Path,
    repo_root: Path,
    case: StockDiffCase,
    override_src: str | None = None,
) -> tuple[bool, str]:
    orig_path = repo_root / case.rel_path
    orig_dir = orig_path.parent
    base_text = override_src if override_src is not None else orig_path.read_text(encoding="utf-8")
    full_text = base_text + (case.harness_tail or "")
    suffix = ".c" if case.rel_path.endswith(".c") else ".m"
    inc_flags = build_common_includes(repo_root, orig_dir)

    with tempfile.TemporaryDirectory(prefix="veriobjc_diff_stock_") as td:
        td_p = Path(td)
        src_p = td_p / f"prog{suffix}"
        v_bin = td_p / "prog_veriobjc"
        s_bin = td_p / "prog_stock"
        src_p.write_text(full_text, encoding="utf-8")

        defs = ["-DVERIOBJC_EXAMPLE_MAIN=1"] if case.harness_tail is None else []

        v_cmd = [
            str(veriobjc_cc),
            "-O2",
            *defs,
            *inc_flags,
            str(src_p),
            "-lpthread",
            "-o",
            str(v_bin),
        ]
        s_cmd = [
            clang_bin,
            "-std=gnu23",
            "-O2",
            "-fblocks",
            *defs,
            *inc_flags,
            str(src_p),
            str(rt_archive),
            "-lpthread",
            "-o",
            str(s_bin),
        ]

        vp = subprocess.run(v_cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False)
        if vp.returncode != 0:
            return False, f"[FAIL] veriobjc-cc build failed on {case.rel_path}:\n{vp.stdout}"

        sp = subprocess.run(s_cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False)
        if sp.returncode != 0:
            return False, f"[FAIL] stock clang build failed on {case.rel_path}:\n{sp.stdout}"

        vr = subprocess.run([str(v_bin)], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, check=False)
        sr = subprocess.run([str(s_bin)], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, check=False)

        if vr.returncode != sr.returncode or vr.returncode != 0:
            return (
                False,
                f"[FAIL] Exit-code divergence on {case.rel_path}: "
                f"veriobjc-cc={vr.returncode}, stock-clang={sr.returncode}",
            )
        if vr.stdout != sr.stdout:
            return (
                False,
                f"[FAIL] Stdout semantics divergence on {case.rel_path}:\n"
                f"  veriobjc-cc stdout: {vr.stdout!r}\n"
                f"  stock-clang stdout: {sr.stdout!r}",
            )

    return True, f"[PASS] {case.rel_path} (veriobjc-cc == stock clang)"


def run_sealed_three_way_case(
    veriobjc_cc: Path,
    repo_root: Path,
    rel_path: str,
    companion_objs: list[str] | None = None,
) -> tuple[bool, str]:
    orig_path = repo_root / rel_path
    orig_dir = orig_path.parent
    orig_src = orig_path.read_text(encoding="utf-8")
    inc_flags = build_common_includes(repo_root, orig_dir)
    extra_objs = companion_objs or []

    meta_src = (
        transform_reverse_objc_methods(orig_src)
        or transform_reverse_c_functions(orig_src)
        or mutate_inject_dead_code(orig_src, rel_path)
    )
    if meta_src is None or meta_src == orig_src:
        return False, f"[FAIL] Could not synthesize metamorphic twin for {rel_path}"

    with tempfile.TemporaryDirectory(prefix="veriobjc_diff_sealed_") as td:
        td_p = Path(td)
        orig_p = td_p / "orig.m"
        meta_p = td_p / "meta.m"
        bin_o0 = td_p / "bin_o0"
        bin_o2 = td_p / "bin_o2"
        bin_meta = td_p / "bin_meta"
        orig_p.write_text(orig_src, encoding="utf-8")
        meta_p.write_text(meta_src, encoding="utf-8")

        builds = [
            ("O0", [str(veriobjc_cc), "-O0", "-DVERIOBJC_EXAMPLE_MAIN=1", *inc_flags, str(orig_p), *extra_objs, "-lpthread", "-o", str(bin_o0)], bin_o0),
            ("O2", [str(veriobjc_cc), "-O2", "-DVERIOBJC_EXAMPLE_MAIN=1", *inc_flags, str(orig_p), *extra_objs, "-lpthread", "-o", str(bin_o2)], bin_o2),
            ("O2-metamorphic", [str(veriobjc_cc), "-O2", "-DVERIOBJC_EXAMPLE_MAIN=1", *inc_flags, str(meta_p), *extra_objs, "-lpthread", "-o", str(bin_meta)], bin_meta),
        ]
        results: list[tuple[str, int, str]] = []
        for label, cmd, bpath in builds:
            bp = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False)
            if bp.returncode != 0:
                return False, f"[FAIL] {rel_path} [{label}] build failed:\n{bp.stdout}"
            rp = subprocess.run([str(bpath)], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, check=False)
            results.append((label, rp.returncode, rp.stdout))

        base_rc, base_out = results[0][1], results[0][2]
        if base_rc != 0:
            return False, f"[FAIL] {rel_path} [O0] returned non-zero exit code {base_rc}"
        for label, rc, out in results[1:]:
            if rc != base_rc or out != base_out:
                return (
                    False,
                    f"[FAIL] Differential mismatch on {rel_path} between O0 and {label}: "
                    f"rc=({base_rc},{rc}), stdout_match={out == base_out}",
                )

    return True, f"[PASS] {rel_path} (-O0 == -O2 == -O2-metamorphic)"


# ---------------------------------------------------------------------------
# Negative Self-Tests (Fail-Closed Proof)
# ---------------------------------------------------------------------------
def run_self_tests(
    clang_bin: str,
    plugin_path: Path,
    veriobjc_cc: Path,
    rt_archive: Path,
    repo_root: Path,
    c_reorder_count: int,
    objc_reorder_count: int,
) -> tuple[bool, str]:
    if c_reorder_count < 30:
        return (
            False,
            f"[SELF-TEST FAIL] Expected >= 30 top-level C function reorderings, got {c_reorder_count}",
        )
    if objc_reorder_count < 15:
        return (
            False,
            f"[SELF-TEST FAIL] Expected >= 15 ObjC @implementation method reorderings, got {objc_reorder_count}",
        )

    # Self-test 1: Simulated verdict flip on positive file (mutated variant introduces banned @cold call in @nolatency)
    flipped_pos_ok, _ = check_positive_variant(
        clang_bin,
        plugin_path,
        repo_root,
        "examples/hello_world.m",
        "self_test_verdict_flip_pos",
        (
            '#include "veriobjc_runtime.h"\n'
            "veriObjC(cold, effect_io) void st_cold(void) {}\n"
            "veriObjC(nolatency) void st_hot(void) { st_cold(); }\n"
        ),
    )
    if flipped_pos_ok:
        return False, "[SELF-TEST FAIL] Simulated positive->negative verdict flip was NOT caught!"

    # Self-test 2: Simulated verdict flip on negative file (mutated variant drops the violation and compiles cleanly)
    flipped_neg_ok, _ = check_negative_variant(
        clang_bin,
        plugin_path,
        repo_root,
        "examples/banned/valid_objc_dynamic_id.m",
        "Dynamic 'id' type is banned",
        [],
        True,
        "self_test_verdict_flip_neg",
        '#include "veriobjc_runtime.h"\nint clean_fn(int x) { return x + 1; }\n',
    )
    if flipped_neg_ok:
        return False, "[SELF-TEST FAIL] Simulated negative->positive verdict flip was NOT caught!"

    # Self-test 3: Simulated runtime stdout divergence between veriobjc-cc and stock clang
    # `__VERIOBJC__` is predefined by veriobjc-cc (-D__VERIOBJC__=1) or we can branch on __has_attribute(objc_nolatency)!
    # Wait: plugin ParsedAttrInfo is active ONLY when libVeriObjCPlugin.so is loaded (`__has_attribute(objc_nolatency)` == 1 under veriobjc-cc, 0 under stock clang-23)!
    divergent_src = (
        "int printf(const char *, ...);\n"
        "int main(void) {\n"
        "#if __has_attribute(objc_nolatency)\n"
        '    printf("VERIOBJC_PATH\\n");\n'
        "#else\n"
        '    printf("STOCK_CLANG_PATH\\n");\n'
        "#endif\n"
        "    return 0;\n"
        "}\n"
    )
    div_ok, div_msg = run_stock_vs_veriobjc_case(
        clang_bin,
        veriobjc_cc,
        rt_archive,
        repo_root,
        StockDiffCase("examples/hello_world.m"),
        override_src=divergent_src,
    )
    if div_ok or "Stdout semantics divergence" not in div_msg:
        return (
            False,
            f"[SELF-TEST FAIL] Simulated veriobjc-cc vs stock-clang stdout divergence escaped! ({div_msg})",
        )

    return (
        True,
        "[PASS] Negative self-tests 1–3 verified (positive verdict flip, negative verdict flip, and runtime stdout divergence all rejected fail-closed).",
    )


def main() -> int:
    parser = argparse.ArgumentParser(
        description="VeriObjC Task 9.1.2 Metamorphic & Differential Semantics Gate"
    )
    parser.add_argument("--repo-root", required=True, help="Repository root directory")
    parser.add_argument("--plugin", required=True, help="Path to libVeriObjCPlugin.so")
    parser.add_argument("--veriobjc-cc", default="", help="Path to build/bin/veriobjc-cc")
    parser.add_argument("--self-test", action="store_true", help="Run fail-closed negative self-tests")
    parser.add_argument(
        "--jobs",
        type=int,
        default=max(2, os.cpu_count() or 4),
        help="Parallel worker count",
    )
    args = parser.parse_args()

    repo_root = Path(args.repo_root).resolve()
    plugin_path = Path(args.plugin).resolve()
    build_dir = plugin_path.parent
    veriobjc_cc = Path(args.veriobjc_cc).resolve() if args.veriobjc_cc else (build_dir / "bin" / "veriobjc-cc")
    rt_archive = build_dir / "libveriobjc_rt.a"

    for label, p in (("plugin", plugin_path), ("veriobjc-cc", veriobjc_cc), ("libveriobjc_rt.a", rt_archive)):
        if not p.is_file():
            print(f"[FAIL] Missing required {label}: {p}", file=sys.stderr)
            return 1

    clang_bin = discover_tool("clang-23", "clang")

    # -----------------------------------------------------------------------
    # Collect Half A Metamorphic Verdict-Invariance Work Items
    # -----------------------------------------------------------------------
    pos_files: list[str] = []
    for p in sorted((repo_root / "tests" / "plugin" / "positive").glob("*.m")):
        pos_files.append(str(p.relative_to(repo_root)).replace("\\", "/"))
    for p in sorted((repo_root / "examples").glob("*.m")):
        pos_files.append(str(p.relative_to(repo_root)).replace("\\", "/"))
    for p in sorted((repo_root / "examples").glob("*.c")):
        pos_files.append(str(p.relative_to(repo_root)).replace("\\", "/"))
    for p in sorted((repo_root / "examples" / "lowlatency").glob("*.m")):
        pos_files.append(str(p.relative_to(repo_root)).replace("\\", "/"))
    for p in sorted((repo_root / "examples" / "lowlatency" / "classes").glob("Hft*.m")):
        pos_files.append(str(p.relative_to(repo_root)).replace("\\", "/"))
    for p in sorted((repo_root / "examples" / "multi_tu").glob("*.m")):
        pos_files.append(str(p.relative_to(repo_root)).replace("\\", "/"))

    checks_data = load_and_validate_descriptors(
        repo_root, repo_root / "docs" / "spec" / "dialect-v0" / "checks.json"
    )

    pos_jobs: list[tuple[str, str, str]] = []
    neg_jobs: list[tuple[str, str, list[str], bool, str, str]] = []
    c_reorder_count = 0
    objc_reorder_count = 0
    corpus_refactor_count = 0

    for rel in pos_files:
        src = (repo_root / rel).read_text(encoding="utf-8")
        c_rev = transform_reverse_c_functions(src)
        if c_rev is not None:
            pos_jobs.append((rel, "reverse_c_functions", c_rev))
            c_reorder_count += 1
        m_rev = transform_reverse_objc_methods(src)
        if m_rev is not None:
            pos_jobs.append((rel, "reverse_objc_methods", m_rev))
            objc_reorder_count += 1

    for entry in checks_data["checks"]:
        expected_diag = entry["diagnostic_substring"]
        extra_args = entry.get("extra_plugin_args", [])

        for rel in entry["plugin_negative_tests"]:
            src = (repo_root / rel).read_text(encoding="utf-8")
            c_rev = transform_reverse_c_functions(src)
            if c_rev is not None:
                neg_jobs.append((rel, expected_diag, extra_args, False, "reverse_c_functions", c_rev))
                c_reorder_count += 1
            m_rev = transform_reverse_objc_methods(src)
            if m_rev is not None:
                neg_jobs.append((rel, expected_diag, extra_args, False, "reverse_objc_methods", m_rev))
                objc_reorder_count += 1

        for rel in entry.get("ban_corpus_tests", []):
            src = (repo_root / rel).read_text(encoding="utf-8")
            c_rev = transform_reverse_c_functions(src)
            if c_rev is not None:
                neg_jobs.append((rel, expected_diag, extra_args, True, "reverse_c_functions", c_rev))
                c_reorder_count += 1
            m_rev = transform_reverse_objc_methods(src)
            if m_rev is not None:
                neg_jobs.append((rel, expected_diag, extra_args, True, "reverse_objc_methods", m_rev))
                objc_reorder_count += 1
            dead = mutate_inject_dead_code(src, rel)
            if dead is not None:
                neg_jobs.append((rel, expected_diag, extra_args, True, "inject_dead_code", dead))
                corpus_refactor_count += 1

    print(
        f"[INFO] Half A (Metamorphic Verdict Invariance): {len(pos_jobs)} positive + {len(neg_jobs)} negative/corpus variants "
        f"(reverse_c_functions={c_reorder_count}, reverse_objc_methods={objc_reorder_count}, ban_corpus_dead_code={corpus_refactor_count})."
    )
    print(
        f"[INFO] Half B (Runtime Differential Execution): {len(STOCK_CLANG_DIFF_FAMILY)} veriobjc-cc vs stock-clang programs + "
        f"{len(SEALED_AND_LOWERED_DIFF_FAMILY)} 3-way @sealed/lowered executables."
    )

    failures: list[str] = []
    with tempfile.TemporaryDirectory(prefix="veriobjc_diff_companions_") as comp_td:
        comp_td_p = Path(comp_td)
        compiled_companion_obj: dict[str, str] = {}
        unique_companions = sorted({c for comps in MULTI_TU_COMPANIONS.values() for c in comps})
        for idx, comp_rel in enumerate(unique_companions):
            comp_src_p = repo_root / comp_rel
            comp_obj_p = comp_td_p / f"comp_{idx}_{comp_src_p.stem}.o"
            comp_inc = build_common_includes(repo_root, comp_src_p.parent)
            cp = subprocess.run(
                [str(veriobjc_cc), "-O2", *comp_inc, "-c", str(comp_src_p), "-o", str(comp_obj_p)],
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                check=False,
            )
            if cp.returncode != 0:
                print(f"[FAIL] Companion TU {comp_rel} build failed:\n{cp.stdout}", file=sys.stderr)
                return 1
            compiled_companion_obj[comp_rel] = str(comp_obj_p)

        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
            futs = []
            for rel, label, vsrc in pos_jobs:
                futs.append(
                    pool.submit(check_positive_variant, clang_bin, plugin_path, repo_root, rel, label, vsrc)
                )
            for rel, diag, eargs, is_corp, label, vsrc in neg_jobs:
                futs.append(
                    pool.submit(
                        check_negative_variant,
                        clang_bin,
                        plugin_path,
                        repo_root,
                        rel,
                        diag,
                        eargs,
                        is_corp,
                        label,
                        vsrc,
                    )
                )
            for case in STOCK_CLANG_DIFF_FAMILY:
                futs.append(
                    pool.submit(
                        run_stock_vs_veriobjc_case,
                        clang_bin,
                        veriobjc_cc,
                        rt_archive,
                        repo_root,
                        case,
                    )
                )
            for rel in SEALED_AND_LOWERED_DIFF_FAMILY:
                comp_objs = [compiled_companion_obj[c] for c in MULTI_TU_COMPANIONS.get(rel, [])]
                futs.append(pool.submit(run_sealed_three_way_case, veriobjc_cc, repo_root, rel, comp_objs))

            for fut in concurrent.futures.as_completed(futs):
                ok, msg = fut.result()
                if not ok:
                    failures.append(msg)

    if failures:
        for f in sorted(failures):
            print(f, file=sys.stderr)
        print(f"[FAIL] {len(failures)} metamorphic/differential check(s) failed!", file=sys.stderr)
        return 1

    print(
        f"[PASS] Half A passed: {len(pos_jobs) + len(neg_jobs)} reordered/refactored TUs preserved exact accept/reject verdicts."
    )
    print(
        f"[PASS] Half B passed: {len(STOCK_CLANG_DIFF_FAMILY)} programs matched stock clang-23 at runtime; "
        f"{len(SEALED_AND_LOWERED_DIFF_FAMILY)} @sealed/lowered executables matched across -O0 / -O2 / -O2-metamorphic."
    )

    if args.self_test:
        ok, msg = run_self_tests(
            clang_bin,
            plugin_path,
            veriobjc_cc,
            rt_archive,
            repo_root,
            c_reorder_count,
            objc_reorder_count,
        )
        if not ok:
            print(msg, file=sys.stderr)
            return 1
        print(msg)

    return 0


if __name__ == "__main__":
    sys.exit(main())
