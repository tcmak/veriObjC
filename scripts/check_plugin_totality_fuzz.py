#!/usr/bin/env python3
"""Task 9.1.3 (brought forward in Task 7f.9): Plugin Totality Fuzzing CI Gate.

Verifies the totality property of `libVeriObjCPlugin.so` (`veriobjc-check` AST/CFG/SMT
frontend action + `VeriObjCStaticDispatchPass` LLVM IR pass):
  For EVERY input `.m` file — valid, dialect-illegal, syntax-corrupted, truncated,
  brace-imbalanced, attribute-corrupted, cyclic, or high-byte garbage — compilation
  MUST terminate within the per-file timeout with returncode in {0, 1} and ZERO:
    - fatal signals (SIGSEGV, SIGABRT, SIGILL, SIGFPE, SIGBUS; rc < 0 or rc >= 128),
    - Clang/LLVM internal compiler errors ("PLEASE submit a bug report",
      "Stack dump:", "clang: error: unable to execute command: Segmentation fault",
      "Assertion `" / "failed."), or
    - hangs / timeouts.

Includes `--self-test` verifying that the runner fails closed on:
  1. a simulated SIGSEGV (`exit 139` / `-11`),
  2. a simulated LLVM crash dump (`"Stack dump:\nPLEASE submit a bug report"` with `rc=1`), and
  3. a simulated compiler hang exceeding `--timeout-sec`.

Uses Python 3 standard library modules ONLY.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import os
import random
import shutil
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path


ICE_MARKERS = (
    "PLEASE submit a bug report",
    "Stack dump:",
    "unable to execute command: Segmentation fault",
    "unable to execute command: Aborted",
    "LLVM ERROR:",
    "UNREACHABLE executed",
)


@dataclass(frozen=True)
class FuzzCase:
    case_id: str
    family: str
    source: bytes
    enable_smt: bool = False


@dataclass(frozen=True)
class FuzzOutcome:
    case_id: str
    family: str
    ok: bool
    reason: str


def discover_clang() -> str:
    override = os.environ.get("VERIOBJC_CLANG")
    if override and shutil.which(override):
        return override
    for cand in ("clang-23", "clang"):
        found = shutil.which(cand)
        if found:
            return found
    raise RuntimeError("Could not find clang-23 or clang on PATH")


def build_handcrafted_adversarial_cases() -> list[FuzzCase]:
    """Targeted AST/CFG/attribute/hierarchy/SMT pathology probes."""
    raw_cases: list[tuple[str, str, str, bool]] = [
        ("empty_file", "handcrafted", "", False),
        ("single_at_sign", "handcrafted", "@", False),
        ("unterminated_interface", "handcrafted", '#include <rt/dispatch.h>\nveriObjC(sealed) @interface Broken {', False),
        ("unterminated_impl", "handcrafted", '#include <rt/dispatch.h>\n@implementation Ghost\n- (int)foo veriObjC(nolatency) {', False),
        ("cyclic_sealed_super", "handcrafted", (
            '#include <rt/dispatch.h>\n'
            'veriObjC(sealed) @interface CycA : CycB @end\n'
            'veriObjC(sealed) @interface CycB : CycA @end\n'
        ), False),
        ("self_superclass", "handcrafted", (
            '#include <rt/dispatch.h>\n'
            'veriObjC(sealed) @interface SelfLoop : SelfLoop\n'
            '- (int)tick veriObjC(nolatency);\n@end\n'
        ), False),
        ("orphan_sealed_method_call", "handcrafted", (
            '#include <rt/dispatch.h>\n'
            '__attribute__((objc_root_class)) veriObjC(sealed) @interface Base\n'
            '- (int)go:(int)x veriObjC(nolatency);\n@end\n'
            'veriObjC(nolatency) int caller(Base *b) { return [b go:1]; }\n'
        ), False),
        ("corrupt_veriobjc_empty_args", "handcrafted", (
            '#include <veriobjc_runtime.h>\n'
            'veriObjC() int f(void) { return 0; }\n'
        ), False),
        ("corrupt_veriobjc_nested_garbage", "handcrafted", (
            '#include <veriobjc_runtime.h>\n'
            'veriObjC(fn_effect(,,,), pre(123), post()) int f(int x) { return x; }\n'
        ), True),
        ("unclosed_steady_begin", "handcrafted", (
            '#include <veriobjc_runtime.h>\n'
            'veriObjC(steady_begin);\n'
            'int steady_orphan(int x) { return x + 1; }\n'
        ), False),
        ("unmatched_steady_end", "handcrafted", (
            '#include <veriobjc_runtime.h>\n'
            'veriObjC(steady_end);\n'
            'veriObjC(steady_end);\n'
            'int after_orphan(void) { return 0; }\n'
        ), False),
        ("vmatch_on_non_variant_and_empty", "handcrafted", (
            '#include <vstd/variant.h>\n'
            'int bad_match(int x) { vmatch(x) {} return 0; }\n'
        ), False),
        ("vresult_half_recovered_cfg", "handcrafted", (
            '#include <vstd/result.h>\n'
            'vresult_def(RInt, int, int);\n'
            'veriObjC(nolatency) int broken_cfg(RInt r) {\n'
            '  if (vresult_is_ok(r)) { return undeclared_ident + vresult_unwrap_checked(r); }\n'
            '  return vresult_unwrap_checked(r);\n'
            '}\n'
        ), False),
        ("recursive_broken_cfg_escape", "handcrafted", (
            '#include <veriobjc_runtime.h>\n'
            'int *rec_a(int *p); int *rec_b(int *q);\n'
            'int *rec_a(int *p) { int local = 1; return rec_b(&local + bogus_sym); }\n'
            'int *rec_b(int *q) { return rec_a(q); }\n'
        ), False),
        ("malformed_smt_contracts", "handcrafted", (
            '#include <vstd/contracts.h>\n'
            'veriObjC(pure, pre("x >>> ??? && ))"), post("result == "))\n'
            'uint32_t bad_smt(uint32_t x) { return x; }\n'
        ), True),
        ("malformed_vconstexpr_cycle", "handcrafted", (
            '#include <veriobjc_runtime.h>\n'
            'vconstexpr uint32_t ca(uint32_t n) { return cb(n); }\n'
            'vconstexpr uint32_t cb(uint32_t n) { return ca(n); }\n'
        ), False),
        ("deep_nested_parens_and_ternary", "handcrafted", (
            '#include <veriobjc_runtime.h>\n'
            'veriObjC(pure, nolatency) int deep(int x) { return '
            + "(".join(["" for _ in range(48)])
            + "x"
            + " ? x + 1 : x - 1)".join(["" for _ in range(48)])
            + "; }\n"
        ), False),
        ("incomplete_ivar_and_message_recovery", "handcrafted", (
            '#include <rt/dispatch.h>\n'
            '__attribute__((objc_root_class)) veriObjC(sealed, final)\n'
            '@interface Box { @private UnknownType *ptr; int x; }\n'
            '- (void)put:(int *)p veriObjC(nolatency);\n@end\n'
            '@implementation Box\n'
            '- (void)put:(int *)p veriObjC(nolatency) { self->ptr = p; [self missingSel:p]; }\n'
            '@end\n'
        ), False),
        ("spoofed_def_macro_unterminated", "handcrafted", (
            '#define vspoof_def(N) struct N { int a;\n'
            'vspoof_def(HalfStruct)\n'
        ), False),
        ("high_byte_non_utf8_noise", "handcrafted", "", False),
    ]

    out: list[FuzzCase] = []
    for cid, fam, text, smt in raw_cases:
        if cid == "high_byte_non_utf8_noise":
            data = bytes([0x2F, 0x2A, 0xFF, 0xFE, 0x80, 0x99]) + b"\nint x = \xff;\n@interface \xfe\n"
        else:
            data = text.encode("utf-8")
        out.append(FuzzCase(case_id=cid, family=fam, source=data, enable_smt=smt))
    return out


def collect_seed_files(repo_root: Path) -> list[Path]:
    seeds: list[Path] = []
    for rel_dir in (
        "examples",
        "examples/lowlatency",
        "examples/banned",
        "tests/plugin/positive",
        "tests/plugin/negative",
    ):
        d = repo_root / rel_dir
        if d.is_dir():
            seeds.extend(sorted(d.glob("*.m")))
    return seeds


def mutate_truncation(rng: random.Random, text: str) -> str:
    lines = text.splitlines(keepends=True)
    if len(lines) <= 2:
        cut = max(1, len(text) // 2)
        return text[:cut]
    keep = rng.randint(1, len(lines) - 1)
    prefix = "".join(lines[:keep])
    if len(prefix) > 12:
        prefix = prefix[: rng.randint(len(prefix) // 2, len(prefix) - 1)]
    return prefix


def mutate_delimiter_drop(rng: random.Random, text: str) -> str:
    targets = [i for i, ch in enumerate(text) if ch in "{}()[];@"]
    if not targets:
        return text + "{"
    picks = set(rng.sample(targets, k=min(len(targets), rng.randint(1, 4))))
    return "".join(ch for idx, ch in enumerate(text) if idx not in picks)


def mutate_corrupt_veriobjc_attr(rng: random.Random, text: str) -> str:
    replacements = [
        "veriObjC()",
        "veriObjC(,,,)",
        "veriObjC(fn_effect())",
        "veriObjC(steady_begin)",
        "veriObjC(pre(\"1 ==\"), post(\"???\"))",
        "veriObjC(sealed, final, unknown_tag_xyz)",
        "veriObjC(nolatency",
    ]
    idx = text.find("veriObjC(")
    choice = rng.choice(replacements)
    if idx < 0:
        return choice + "\n" + text
    end = text.find(")", idx)
    if end < 0:
        return text[:idx] + choice
    return text[:idx] + choice + text[end + 1 :]


def mutate_line_shuffle_or_delete(rng: random.Random, text: str) -> str:
    lines = text.splitlines(keepends=True)
    if len(lines) < 4:
        return text + "\n@end\n"
    # Keep `#include` lines near top so header ASTs load and fuzz the plugin passes deeply!
    inc = [ln for ln in lines if ln.lstrip().startswith("#include") or ln.lstrip().startswith("#import")]
    body = [ln for ln in lines if ln not in inc]
    if len(body) >= 3:
        drop_n = rng.randint(1, min(4, len(body) - 1))
        for _ in range(drop_n):
            body.pop(rng.randrange(len(body)))
        if len(body) >= 2 and rng.random() < 0.6:
            i, j = rng.sample(range(len(body)), 2)
            body[i], body[j] = body[j], body[i]
    return "".join(inc + body)


def mutate_token_splice(rng: random.Random, text: str, donor: str) -> str:
    lines_a = text.splitlines(keepends=True)
    lines_b = [
        ln for ln in donor.splitlines(keepends=True)
        if not ln.lstrip().startswith("#include")
    ]
    if not lines_a or not lines_b:
        return text + "\n" + donor[:120]
    pos = rng.randrange(len(lines_a))
    chunk = lines_b[: min(len(lines_b), rng.randint(1, 5))]
    return "".join(lines_a[:pos] + chunk + lines_a[pos:])


def generate_fuzz_corpus(repo_root: Path, target_count: int, seed: int) -> list[FuzzCase]:
    rng = random.Random(seed)
    cases = build_handcrafted_adversarial_cases()
    seed_files = collect_seed_files(repo_root)
    if not seed_files:
        raise RuntimeError(f"No .m seed files found under {repo_root}")

    seed_texts = [(p.name, p.read_text(encoding="utf-8", errors="replace")) for p in seed_files]
    mutators = [
        ("truncate", mutate_truncation),
        ("delim_drop", mutate_delimiter_drop),
        ("attr_corrupt", mutate_corrupt_veriobjc_attr),
        ("line_drop_swap", mutate_line_shuffle_or_delete),
    ]

    idx = 0
    while len(cases) < target_count:
        src_name, src_text = seed_texts[idx % len(seed_texts)]
        fam_idx = idx % (len(mutators) + 1)
        if fam_idx < len(mutators):
            fam, fn = mutators[fam_idx]
            mutated = fn(rng, src_text)
        else:
            fam = "cross_splice"
            _, donor_text = seed_texts[(idx * 7 + 3) % len(seed_texts)]
            mutated = mutate_token_splice(rng, src_text, donor_text)

        enable_smt = ("pre(" in mutated or "post(" in mutated) and (idx % 5 == 0)
        digest = hashlib.sha1(mutated.encode("utf-8", errors="surrogatepass")).hexdigest()[:8]
        cid = f"fuzz_{idx:03d}_{fam}_{Path(src_name).stem}_{digest}"
        cases.append(
            FuzzCase(
                case_id=cid,
                family=fam,
                source=mutated.encode("utf-8", errors="replace"),
                enable_smt=enable_smt,
            )
        )
        idx += 1

    return cases


def run_single_fuzz_case(
    case: FuzzCase,
    clang_bin: str,
    plugin_path: Path,
    repo_root: Path,
    work_dir: Path,
    timeout_sec: float,
) -> FuzzOutcome:
    src_path = work_dir / f"{case.case_id}.m"
    obj_path = work_dir / f"{case.case_id}.o"
    src_path.write_bytes(case.source)

    cmd = [
        clang_bin,
        "-std=gnu23",
        "-O1",
        "-Wno-objc-root-class",
        "-fblocks",
        "-ferror-limit=20",
        "-Xclang", "-load", "-Xclang", str(plugin_path),
        "-Xclang", "-add-plugin", "-Xclang", "veriobjc-check",
        "-Xclang", "-plugin-arg-veriobjc-check", "-Xclang", "--effects-report",
        "-Xclang", "-plugin-arg-veriobjc-check", "-Xclang", "--opaque-report",
        f"-fpass-plugin={plugin_path}",
        f"-I{repo_root / 'rt' / 'include'}",
        f"-I{repo_root / 'vstd' / 'include'}",
        f"-I{repo_root / 'sys0' / 'include'}",
        f"-I{repo_root / 'hw' / 'include'}",
        f"-I{repo_root / 'host' / 'include'}",
        f"-I{repo_root / 'examples' / 'lowlatency'}",
        f"-I{repo_root / 'tests' / 'plugin' / 'negative'}",
        "-isystem", str(repo_root / "tests" / "plugin" / "isystem_ext"),
        "-c", str(src_path),
        "-o", str(obj_path),
    ]
    if case.enable_smt:
        cmd[10:10] = [
            "-Xclang", "-plugin-arg-veriobjc-check", "-Xclang", "--smt-verify",
            "-Xclang", "-plugin-arg-veriobjc-check", "-Xclang", "--smt-timeout-ms=500",
        ]

    try:
        proc = subprocess.run(
            cmd,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            timeout=timeout_sec,
        )
    except subprocess.TimeoutExpired:
        return FuzzOutcome(case.case_id, case.family, False, f"TIMEOUT after {timeout_sec}s")
    finally:
        if obj_path.exists():
            obj_path.unlink()

    combined = (proc.stdout + b"\n" + proc.stderr).decode("utf-8", errors="replace")

    if proc.returncode < 0 or proc.returncode >= 128:
        return FuzzOutcome(
            case.case_id,
            case.family,
            False,
            f"SIGNAL/CRASH returncode={proc.returncode}\n{combined[:600]}",
        )
    if proc.returncode not in (0, 1):
        return FuzzOutcome(
            case.case_id,
            case.family,
            False,
            f"UNEXPECTED returncode={proc.returncode} (expected 0 or 1)\n{combined[:600]}",
        )
    for marker in ICE_MARKERS:
        if marker in combined:
            return FuzzOutcome(
                case.case_id,
                case.family,
                False,
                f"ICE marker '{marker}' detected in compiler output:\n{combined[:600]}",
            )
    if "Assertion `" in combined and "failed." in combined:
        return FuzzOutcome(
            case.case_id,
            case.family,
            False,
            f"Assertion failure detected in compiler output:\n{combined[:600]}",
        )

    return FuzzOutcome(case.case_id, case.family, True, f"rc={proc.returncode}")


def run_self_tests(plugin_path: Path, repo_root: Path) -> None:
    """Verify the totality runner catches crashes, ICE stack dumps, and hangs fail-closed."""
    probe = FuzzCase(case_id="selftest_probe", family="selftest", source=b"int x = 0;\n")
    with tempfile.TemporaryDirectory(prefix="veriobjc_fuzz_selftest_") as tmp:
        tmp_dir = Path(tmp)

        # 1. Simulated SIGSEGV exit (rc = 139)
        fake_segv = tmp_dir / "fake_clang_segv.sh"
        fake_segv.write_text("#!/usr/bin/env bash\nexit 139\n", encoding="utf-8")
        fake_segv.chmod(0o755)
        out1 = run_single_fuzz_case(probe, str(fake_segv), plugin_path, repo_root, tmp_dir, 5.0)
        if out1.ok or "SIGNAL/CRASH" not in out1.reason:
            raise RuntimeError(f"Self-test 1 failed: SIGSEGV wrapper was not caught: {out1}")

        # 2. Simulated LLVM ICE banner with rc = 1
        fake_ice = tmp_dir / "fake_clang_ice.sh"
        fake_ice.write_text(
            "#!/usr/bin/env bash\necho 'Stack dump:\nPLEASE submit a bug report' >&2\nexit 1\n",
            encoding="utf-8",
        )
        fake_ice.chmod(0o755)
        out2 = run_single_fuzz_case(probe, str(fake_ice), plugin_path, repo_root, tmp_dir, 5.0)
        if out2.ok or "ICE marker" not in out2.reason:
            raise RuntimeError(f"Self-test 2 failed: ICE stack dump was not caught: {out2}")

        # 3. Simulated compiler hang exceeding timeout
        fake_hang = tmp_dir / "fake_clang_hang.sh"
        fake_hang.write_text("#!/usr/bin/env bash\nsleep 3\nexit 0\n", encoding="utf-8")
        fake_hang.chmod(0o755)
        out3 = run_single_fuzz_case(probe, str(fake_hang), plugin_path, repo_root, tmp_dir, 0.25)
        if out3.ok or "TIMEOUT" not in out3.reason:
            raise RuntimeError(f"Self-test 3 failed: hang timeout was not caught: {out3}")


def main() -> int:
    ap = argparse.ArgumentParser(description="Task 9.1.3 VeriObjC Plugin Totality Fuzzing Gate")
    ap.add_argument("--repo-root", type=Path, required=True)
    ap.add_argument("--plugin", type=Path, required=True)
    ap.add_argument("--cases", type=int, default=240)
    ap.add_argument("--seed", type=int, default=20261213)
    ap.add_argument("--timeout-sec", type=float, default=10.0)
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()

    repo_root = args.repo_root.resolve()
    plugin_path = args.plugin.resolve()
    if not plugin_path.is_file():
        print(f"[FAIL] Plugin shared object not found: {plugin_path}", file=sys.stderr)
        return 1

    if args.self_test:
        run_self_tests(plugin_path, repo_root)
        print("[PASS] Totality fuzzer self-tests 1-3 passed (SIGSEGV, ICE stack dump, and timeout all caught).")

    clang_bin = discover_clang()
    corpus = generate_fuzz_corpus(repo_root, max(args.cases, 200), args.seed)

    failures: list[FuzzOutcome] = []
    accepted = 0
    diagnosed = 0

    with tempfile.TemporaryDirectory(prefix="veriobjc_totality_fuzz_") as tmp:
        work_dir = Path(tmp)
        workers = min(os.cpu_count() or 4, 8)
        with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
            futs = [
                pool.submit(
                    run_single_fuzz_case,
                    c,
                    clang_bin,
                    plugin_path,
                    repo_root,
                    work_dir,
                    args.timeout_sec,
                )
                for c in corpus
            ]
            for fut in concurrent.futures.as_completed(futs):
                res = fut.result()
                if not res.ok:
                    failures.append(res)
                elif res.reason == "rc=0":
                    accepted += 1
                else:
                    diagnosed += 1

    if failures:
        print(f"[FAIL] Plugin totality fuzzing detected {len(failures)} crash/ICE/hang failure(s)!", file=sys.stderr)
        for f in failures[:10]:
            print(f"  - {f.case_id} ({f.family}): {f.reason}", file=sys.stderr)
        return 1

    print(
        f"[PASS] All {len(corpus)} totality fuzz inputs terminated cleanly without crash, ICE, or hang "
        f"(diagnosed={diagnosed}, accepted={accepted}, seed={args.seed})."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
