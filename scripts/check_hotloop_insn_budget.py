#!/usr/bin/env python3
"""Task 7f.7: Deterministic Hot-Loop Instruction & Zero-Indirect-Call CI Gate.

Compiles steady hot-path translation units at `-O2` with `clang-23` + `libVeriObjCPlugin.so`,
parses `llvm-objdump -d` disassembly of each named steady hot-path function, and enforces:
  1. Deterministic instruction-count ceilings (`total_insns <= max_insns`)
  2. Deterministic memory-operand ceilings (`mem_insns <= max_mem_insns`)
  3. Zero indirect calls (`indirect_calls == 0`)
  4. Zero dynamic Objective-C / heap runtime calls (`forbidden_calls == 0`)

Includes 3 built-in negative self-tests (`--self-test`) injecting instruction bloat,
indirect function-pointer dispatch, and missing symbols to prove the gate fails closed.

Uses Python 3 standard library modules ONLY.
"""

from __future__ import annotations

import argparse
import json
import platform
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

FUNC_HDR_RE = re.compile(r"^[0-9a-fA-F]+\s+<([^>]+)>:\s*$")
INSN_LINE_RE = re.compile(r"^\s*[0-9a-fA-F]+:\s+(?:[0-9a-fA-F]{2}\s+)+\s*([a-zA-Z0-9_.]+)(?:\s+(.*))?$")

FORBIDDEN_CALLEE_SUBSTRINGS = (
    "objc_msgSend",
    "objc_msg_lookup",
    "__objc_exec_class",
    "malloc",
    "free",
    "calloc",
    "realloc",
)


def discover_tool(*candidates: str) -> str:
    for cand in candidates:
        found = shutil.which(cand)
        if found:
            return found
    raise RuntimeError(f"Required tool not found on PATH: {candidates}")


def compile_tu_o2(clang_bin: str, plugin_path: Path, repo_root: Path, src_path: Path, out_obj: Path) -> None:
    cmd = [
        clang_bin,
        "-std=gnu23",
        "-O2",
        "-fno-optimize-sibling-calls",
        "-Werror",
        "-Wno-objc-root-class",
        "-fblocks",
        "-Xclang",
        "-load",
        "-Xclang",
        str(plugin_path),
        "-Xclang",
        "-add-plugin",
        "-Xclang",
        "veriobjc-check",
        f"-fpass-plugin={plugin_path}",
        f"-I{repo_root / 'examples' / 'lowlatency' / 'classes'}",
        f"-I{repo_root / 'examples' / 'lowlatency'}",
        f"-I{repo_root / 'rt' / 'include'}",
        f"-I{repo_root / 'vstd' / 'include'}",
        f"-I{repo_root / 'sys0' / 'include'}",
        f"-I{repo_root / 'hw' / 'include'}",
        f"-I{repo_root / 'host' / 'include'}",
        "-c",
        str(src_path),
        "-o",
        str(out_obj),
    ]
    proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False)
    if proc.returncode != 0:
        raise RuntimeError(f"Compilation failed for {src_path}:\n{proc.stdout}")


def parse_objdump_functions(objdump_bin: str, obj_path: Path) -> dict[str, dict[str, int]]:
    proc = subprocess.run(
        [objdump_bin, "-d", str(obj_path)],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        check=False,
    )
    if proc.returncode != 0:
        raise RuntimeError(f"llvm-objdump failed on {obj_path}:\n{proc.stdout}")

    funcs: dict[str, dict[str, int]] = {}
    cur_fn: str | None = None

    for raw_line in proc.stdout.splitlines():
        hdr_m = FUNC_HDR_RE.match(raw_line)
        if hdr_m:
            cur_fn = hdr_m.group(1)
            funcs[cur_fn] = {
                "total_insns": 0,
                "mem_insns": 0,
                "direct_calls": 0,
                "indirect_calls": 0,
                "forbidden_calls": 0,
            }
            continue
        if cur_fn is None:
            continue
        if not raw_line.strip():
            continue

        insn_m = INSN_LINE_RE.match(raw_line)
        if not insn_m:
            continue

        mnem = insn_m.group(1).lower()
        ops = (insn_m.group(2) or "").strip()
        if mnem in ("nop", "nopl", "nopw", "endbr64"):
            continue

        st = funcs[cur_fn]
        st["total_insns"] += 1

        # Memory operand heuristic: x86 AT&T `(...)` or ARM `[...]` (excluding direct call/jmp targets)
        is_call = mnem in ("call", "callq", "bl", "blr")
        is_branch = mnem.startswith("j") or mnem in ("b", "br", "cbz", "cbnz", "tbz", "tbnz")
        if not is_call and not is_branch and ("(" in ops or "[" in ops):
            st["mem_insns"] += 1

        if is_call:
            # With -fno-optimize-sibling-calls, every direct or tail call emits `call`/`callq`/`bl`/`blr`;
            # indirect function-pointer calls emit `callq *%reg` / `blr` while intra-function switch tables use `jmpq`.
            if ops.startswith("*") or mnem == "blr":
                st["indirect_calls"] += 1
            else:
                st["direct_calls"] += 1
            for bad in FORBIDDEN_CALLEE_SUBSTRINGS:
                if bad in raw_line:
                    st["forbidden_calls"] += 1

    return funcs


def check_target_metrics(
    entry: dict,
    measured: dict[str, int] | None,
    enforce_arch_ceilings: bool,
) -> tuple[bool, str]:
    sym = entry["symbol"]
    tu = entry["source_tu"]
    if measured is None:
        return False, f"[FAIL] Missing hot-loop symbol '{sym}' in disassembly of {tu}!"

    if measured["indirect_calls"] > entry["max_indirect_calls"]:
        return (
            False,
            f"[FAIL] {sym} ({tu}): indirect_calls={measured['indirect_calls']} exceeds max_indirect_calls={entry['max_indirect_calls']}!",
        )
    if measured["forbidden_calls"] > 0:
        return (
            False,
            f"[FAIL] {sym} ({tu}): forbidden_calls={measured['forbidden_calls']} (dynamic ObjC / heap call in hot path)!",
        )

    if enforce_arch_ceilings:
        if measured["total_insns"] == 0:
            return False, f"[FAIL] {sym} ({tu}): measured 0 instructions!"
        if measured["total_insns"] > entry["max_insns"]:
            return (
                False,
                f"[FAIL] {sym} ({tu}): total_insns={measured['total_insns']} exceeds max_insns={entry['max_insns']} "
                f"(baseline={entry['baseline_insns']})!",
            )
        if measured["mem_insns"] > entry["max_mem_insns"]:
            return (
                False,
                f"[FAIL] {sym} ({tu}): mem_insns={measured['mem_insns']} exceeds max_mem_insns={entry['max_mem_insns']} "
                f"(baseline={entry['baseline_mem_insns']})!",
            )

    return (
        True,
        f"[PASS] {sym}: insns={measured['total_insns']}/{entry['max_insns']} "
        f"mem={measured['mem_insns']}/{entry['max_mem_insns']} "
        f"indirect_calls={measured['indirect_calls']}",
    )


def run_negative_self_tests(
    clang_bin: str,
    objdump_bin: str,
    plugin_path: Path,
    repo_root: Path,
    entries: list[dict],
) -> None:
    # Self-Test 1: Missing symbol MUST fail closed
    ok_missing, msg_missing = check_target_metrics(entries[0], None, True)
    if ok_missing or "Missing hot-loop symbol" not in msg_missing:
        raise RuntimeError("Self-test 1 failed: missing symbol was not rejected!")

    # Self-Test 2: Injected instruction bloat in a copy of HftFeedPipeline.m MUST fail closed
    hot_entry = next(e for e in entries if e["symbol"] == "_i_HftFeedPipeline__hotStep_")
    orig_src = (repo_root / hot_entry["source_tu"]).read_text(encoding="utf-8")
    bloat_stmt = (
        "    volatile uint64_t __bloat_acc = 1ULL;\n"
        + "".join(
            f"    __bloat_acc = (__bloat_acc * {3 + (k % 7)}ULL) ^ {0x9E37 + k}ULL;\n"
            for k in range(32)
        )
        + "    (void)__bloat_acc;\n"
    )
    target_anchor = "- (HftStepResult)hotStep:(struct hft_wire_frame)wire_msg veriObjC(nolatency) {"
    if target_anchor not in orig_src:
        raise RuntimeError("Self-test 2 setup failed: could not locate hotStep: anchor in HftFeedPipeline.m")
    bloated_src = orig_src.replace(target_anchor, target_anchor + "\n" + bloat_stmt, 1)

    with tempfile.TemporaryDirectory(prefix="veriobjc_7f7_st_") as td:
        td_p = Path(td)
        bad_m = td_p / "HftFeedPipeline_bloated.m"
        bad_o = td_p / "HftFeedPipeline_bloated.o"
        bad_m.write_text(bloated_src, encoding="utf-8")
        compile_tu_o2(clang_bin, plugin_path, repo_root, bad_m, bad_o)
        bad_funcs = parse_objdump_functions(objdump_bin, bad_o)
        ok_bloat, msg_bloat = check_target_metrics(hot_entry, bad_funcs.get(hot_entry["symbol"]), True)
        if ok_bloat or "exceeds max_insns" not in msg_bloat:
            raise RuntimeError(f"Self-test 2 failed: injected instruction bloat did not fail gate! ({msg_bloat})")

        # Self-Test 3: Injected indirect function-pointer call MUST fail closed on max_indirect_calls == 0
        ind_src = (
            '#include "veriobjc_runtime.h"\n'
            "typedef uint32_t (*hot_cb_fn)(uint32_t) veriObjC(fn_effect(nolatency));\n"
            "veriObjC(nolatency)\n"
            "uint32_t __injected_indirect_hot_probe(hot_cb_fn cb, uint32_t x) {\n"
            "    return cb ? cb(x) : 0u;\n"
            "}\n"
        )
        ind_m = td_p / "ind_probe.m"
        ind_o = td_p / "ind_probe.o"
        ind_m.write_text(ind_src, encoding="utf-8")
        compile_tu_o2(clang_bin, plugin_path, repo_root, ind_m, ind_o)
        ind_funcs = parse_objdump_functions(objdump_bin, ind_o)
        synth_entry = {
            "symbol": "__injected_indirect_hot_probe",
            "source_tu": "ind_probe.m",
            "baseline_insns": 10,
            "max_insns": 100,
            "baseline_mem_insns": 4,
            "max_mem_insns": 20,
            "max_indirect_calls": 0,
        }
        ok_ind, msg_ind = check_target_metrics(
            synth_entry, ind_funcs.get("__injected_indirect_hot_probe"), True
        )
        if ok_ind or "indirect_calls=" not in msg_ind:
            raise RuntimeError(f"Self-test 3 failed: injected indirect call was not rejected! ({msg_ind})")

    print("[PASS] Self-tests 1-3 passed (missing symbol, injected instruction bloat, and injected indirect call all rejected).")


def main() -> int:
    ap = argparse.ArgumentParser(description="Task 7f.7 Deterministic Hot-Loop Instruction Budget Gate")
    ap.add_argument("--repo-root", required=True)
    ap.add_argument("--plugin", required=True)
    ap.add_argument("--budget-json", required=True)
    ap.add_argument("--write-baseline", action="store_true", help="Record current deterministic -O2 counts into --budget-json")
    ap.add_argument("--self-test", action="store_true", help="Run injected-regression negative self-tests")
    args = ap.parse_args()

    repo_root = Path(args.repo_root).resolve()
    plugin_path = Path(args.plugin).resolve()
    budget_path = Path(args.budget_json).resolve()

    clang_bin = discover_tool("clang-23", "clang")
    objdump_bin = discover_tool("llvm-objdump-23", "llvm-objdump", "objdump")
    host_arch = platform.machine()

    target_specs = [
        ("examples/lowlatency/classes/HftFeedPipeline.m", "_i_HftFeedPipeline__hotStep_"),
        ("examples/lowlatency/classes/HftFeedPipeline.m", "_i_HftFeedPipeline__stepSteady"),
        ("examples/lowlatency/classes/HftPollableRunloop.m", "_i_HftPollableRunloop__stepAt_trace_"),
        ("examples/lowlatency/classes/HftMarketDataRxPollable.m", "_i_HftMarketDataRxPollable__poll_budget_"),
        ("examples/lowlatency/classes/HftOrderBook.m", "_i_HftOrderBook__applyDecodedEvent_at_"),
    ]

    with tempfile.TemporaryDirectory(prefix="veriobjc_7f7_insn_") as td:
        td_p = Path(td)
        tu_cache: dict[str, dict[str, dict[str, int]]] = {}
        for idx, (rel_tu, _) in enumerate(target_specs):
            if rel_tu in tu_cache:
                continue
            obj_p = td_p / f"tu_{idx}.o"
            compile_tu_o2(clang_bin, plugin_path, repo_root, repo_root / rel_tu, obj_p)
            tu_cache[rel_tu] = parse_objdump_functions(objdump_bin, obj_p)

    if args.write_baseline:
        entries = []
        for rel_tu, sym in target_specs:
            m = tu_cache[rel_tu].get(sym)
            if m is None:
                print(f"[FAIL] Symbol {sym} not found in {rel_tu}", file=sys.stderr)
                return 1
            base_i = m["total_insns"]
            base_m = m["mem_insns"]
            # Tight deterministic budget: +15% (+4 insn floor) for minor LLVM point-release codegen variance
            entries.append(
                {
                    "source_tu": rel_tu,
                    "symbol": sym,
                    "baseline_insns": base_i,
                    "max_insns": base_i + max(4, (base_i * 15 + 99) // 100),
                    "baseline_mem_insns": base_m,
                    "max_mem_insns": base_m + max(2, (base_m * 15 + 99) // 100),
                    "max_indirect_calls": 0,
                }
            )
        payload = {
            "schema": "veriobjc.hotloop_insn_budget.v1",
            "arch": host_arch,
            "opt_level": "-O2",
            "targets": entries,
        }
        budget_path.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")
        print(f"[WROTE] {budget_path} ({len(entries)} targets on {host_arch}).")
        return 0

    if not budget_path.is_file():
        print(f"[FAIL] Missing hot-loop instruction budget file: {budget_path}", file=sys.stderr)
        return 1

    budget_data = json.loads(budget_path.read_text(encoding="utf-8"))
    entries = budget_data["targets"]
    enforce_arch = budget_data.get("arch") == host_arch

    failures: list[str] = []
    for entry in entries:
        rel_tu = entry["source_tu"]
        if rel_tu not in tu_cache:
            with tempfile.TemporaryDirectory(prefix="veriobjc_7f7_extra_") as td2:
                obj_p = Path(td2) / "extra.o"
                compile_tu_o2(clang_bin, plugin_path, repo_root, repo_root / rel_tu, obj_p)
                tu_cache[rel_tu] = parse_objdump_functions(objdump_bin, obj_p)
        ok, msg = check_target_metrics(entry, tu_cache[rel_tu].get(entry["symbol"]), enforce_arch)
        print(msg)
        if not ok:
            failures.append(msg)

    if failures:
        return 1

    if args.self_test:
        run_negative_self_tests(clang_bin, objdump_bin, plugin_path, repo_root, entries)

    return 0


if __name__ == "__main__":
    sys.exit(main())
