# veriObjC — Usability execution guide

Dec 13, 2026 · @smak. Guide by Vibe review; plan by Fable; execution by agy.

**Authority:** Fable's usability plan (9 steps), amended by the 13 December Vibe review. **Division of labor:** plan.md tracks; this guide specifies how. **Position in the roadmap:** runs before Phase 8 as two waves, not a wall (see Part 0). Every finding below marked *verified* was checked against main on 13 December; everything else inherits Fable's read-only status and must be behaviour-verified before its task lands.

## Why this plan

This plan makes veriObjC usable by a programmer who did not build it. The 13 December review read the project as a newcomer would. The compiler, the checks and the test evidence are in good shape. The way in is not:

- **The documents describe a different language from the one the compiler accepts.** Several use keywords such as `guard`, `borrow`, `vweak` and `vpool<T>` that the dialect spec does not contain.
- **There is no tutorial.** No document walks from hello world to a working class with a build command and expected output at each step.
- **The first hour has traps.** The front page has no hello world, `hello_world.m` does not link with a plain compile, and the install script covers Debian and Ubuntu only.
- **Daily work has no support.** Nothing explains how to test, debug or edit your own code, and the library headers carry no usage examples.
- **Every line of veriObjC so far was written by an agent that can read the compiler source.** No person has yet written a program from the documents alone.

Every finding came from reading fetched summaries of main on 13 December. Nothing was built or run. Where a step depends on behaviour, its first task is to check that behaviour. The claim ledger below records which findings are verified, amended, or still to verify.

## Part 0 · Ordering, waves, and what gates Phase 8

Fable's dependency table is correct; the execution must not be single-file. Three lanes run in parallel:

- **Lane A (the spine, strictly serial):** Step 1 → Step 2 → Step 3. The cold-start log drives everything; do not fix anything before it exists.
- **Lane B (independent, start immediately with Step 1):** Step 5, Step 7, Step 8.
- **Lane C (after the spine, interleaves with Phase 8's read-only start):** Step 4, Step 6, Step 9.

**Lane B baseline pin (Dec 13, locked):** tag `coldstart-baseline` on `0486426` and have the Step 1 tester clone that tag, so Lane B commits to main immediately without contaminating the test. Requirements: (1) the friction log header records the pinned SHA and date as its provenance (no number, no claim applies to the log too); (2) the cold-start run happens within days of the pin, not weeks, or triage drowns in drift; (3) triage rule for race conditions: any UX entry whose root cause already changed on main by triage time is marked `resolved-by <commit>` after rerunning the stumble against main, never silently dropped; (4) the pin covers only the *test*, not the fixes: Steps 2 and 3 land on main and their done-when runs against main's README commands.

Two hard gates relative to Phase 8:

- [ ] **Step 5 completes before Phase 8's diagnostic-vocabulary expansion begins.** Check IDs in every diagnostic plus `--explain` generated from `checks.json` is infrastructure the new 8.x checks must be born into, not retrofitted onto. This is the same logic that put 9.1.1/9.1.2 before the 7c checker edits.
- [ ] **Step 8's compiler changes land before Phase 8 Block 8.1 starts editing the same checker files** (`AstBanChecks.cpp`, `CfgDataflowChecks.cpp`), to avoid churn on shared surfaces.

Meanwhile **8.0.1 (read-only reconciliation inventory) may start at any time** in parallel; it touches no code. The Phase 8 entry gate itself is already verified as met (13 December repo review), so nothing here re-opens it.

### The order to work in

Step 1 comes first on purpose. Its log is the only evidence of what a real newcomer trips over, and fixing things beforehand would erase it.

| Step | What it does | Rough size | Depends on | Lane |
| --- | --- | --- | --- | --- |
| 1 | Cold-start test by a person | Half a day | Nothing | A |
| 2 | Fix the first hour | 1 to 2 days | Step 1's log | A |
| 3 | One tutorial, compiled in CI | 2 to 3 days | Step 2 | A |
| 4 | Reorganise the documents; separate what works today from design | 3 days | Step 3 | C |
| 5 | Diagnostics a newcomer can act on | 2 days | Nothing | B |
| 6 | Testing, debugging and editing your own code | 2 to 3 days | Step 2 | C |
| 7 | Library reference | 2 to 3 days | Nothing | B |
| 8 | Close the daily object-style frictions | Several days (amended: 1 to 2 weeks, see Step 8) | Nothing | B |
| 9 | Make the front page and the evidence consistent | 1 to 2 days | Steps 2 and 4 | C |

House rules for every step: Red→Green per task; audit trifecta on compiler changes (llvm-cov 100% on new paths, `nm` zero libc/objc symbols, `llvm-objdump` codegen-neutrality where claimed); new check ids through the 7d.1 registry and 7d.3 compliance gate; friction-log discipline for UX entries; plan.md tasks land as new numbered items, completed records immutable.

## Claim ledger (Fable's findings vs the live tree)

| Finding | Status |
| --- | --- |
| `hello_world.m` guards `main` behind `VERIOBJC_EXAMPLE_MAIN` | **Verified** (`examples/hello_world.m`, the `#ifdef` is present) |
| README front page teaches conceptual spellings | **Verified** (`vpool` and `guard` in the thesis table, `return err from f`; `borrow`, `vweak`, `@erased` in the vmeta design doc) |
| Docs describe keywords the spec does not contain | **Verified** for the design docs; the 13 Dec sweep (`04864265`) fixed canonical `veriObjC(...)` spellings, not conceptual vocabulary |
| Sealed family split across two files (tutorial Ch 6) | **Wrong as written, amended below**: VOBJC-META-017 (`fdba818e`) rejects out-of-header sealed subclasses |
| Benchmark oddities: p99 = p99.9 in every row; padded worse than unpadded | **Stale**: the 10k provisional run has distinct percentiles (4352/7088/59900 flagship) and padded p99 (2142) now beats unpadded (2500). Re-verify before writing tasks |
| `sealed_mixed_scope.m` has no visible output; install script covers Debian/Ubuntu only; README says 16 suites vs plan dashboard 13; checks counted 74/67/54 | **Unverified**: each is the first task of its step |
| 7f.6b-7f.9 ticked but dashboard lists them as next | **Plausible** (dashboard line is stale relative to plan.md lines 435-446); confirm at execution |

**Rule for every count in this plan:** read it from the source of truth at execution time (`checks.json` for check counts, the CTest list for suite counts, `stability.json` for header counts), never from a document.

## Step 1 · Cold-start test by a person (Lane A, half a day)

One person writes one small program by hand, using only the documents. The result is a log of every stumble, which then drives steps 2 to 9.

- [ ] Program not in `examples/`, about 200 lines: one `@final` class with private state, one sealed hierarchy with two subclasses, boot-time arena allocation, one `veriObjC(nolatency)` function, one mutation returning a `vresult`, printed output. Token-bucket rate limiter with two refill policies fits.
- [ ] Rules fixed before starting: fresh clone in a clean container, four-hour time box, **no agent, no reading of `compiler/`, `tests/`, or `plan.md`**. README, INSTALL.md, BUILDING.md, `docs/`, and linked examples allowed.
- [ ] **The tester must be a person with no compiler-source access.** The log's value collapses otherwise. If the only available human works from web/mobile, run it there against the container; hold the no-agent rule strictly either way.
- [ ] Create `docs/veriobjc-usability-frictions.md` (later filed under `docs/frictions/` by Step 4). Every stumble: what was tried, what happened, minutes lost, which document should have answered it. Ids UX-001 upward.
- [ ] Record two times: clone to hello world output, clone to finished program.
- [ ] Keep the program under `examples/coldstart/` with a note on where it stopped.
- [ ] Triage every entry onto a Step 2-9 task, or add a task.

**Done when:** the program compiles with `-Werror` and runs, or the box ends; the log is committed; every entry points at a task.

## Step 2 · Fix the first hour (Lane A, 1-2 days)

Target: a newcomer sees their own program print within fifteen minutes of cloning.

- [ ] **Verified defect:** drop the `VERIOBJC_EXAMPLE_MAIN` guard for `hello_world.m` (or put the full command in its header comment) so `veriobjc-cc examples/hello_world.m -o hello && ./hello` prints the greeting. Red first: a driver test asserting the plain command works.
- [ ] README quick start leads with hello world: source, one command, expected output.
- [ ] `sealed_mixed_scope.m`: **verify the no-visible-output claim first**, then give it output or replace it with an example that prints.
- [ ] Container image or devcontainer pinned to the toolchain versions `install.sh` actually pins (read them out of the script; do not copy a version number into this guide). Built in CI, one-line run command in README.
- [ ] `--freestanding` mode in `veriobjc-cc` applying the bare-metal flags from `docs/writing-for-bare-metal.md`. Failing driver test first, then the guide update.
- [ ] Supported-platforms table: OS, architecture, tested-in-CI / untested / unsupported.
- [ ] License statement in README; confirm the `LICENSE` holder name ("Setun Contributors") is intended.
- [ ] Expected install time in INSTALL.md. **Verify the Debian/Ubuntu-only claim first**, then either widen coverage or state the boundary honestly.

**Done when:** a CI job starts from the container image, runs the README quick-start commands exactly as written, and sees the output.

## Step 3 · One tutorial, compiled in CI (Lane A, 2-3 days)

One path from nothing to a small working program. Every code block is a real file that CI builds, so the tutorial cannot drift from the compiler.

- [ ] `docs/tutorial/` + `examples/tutorial/`, six chapters. Each chapter: one compilable file, the build command, expected output. **Every chapter carries a version line**: "verified against commit X / dialect state Y", matching the evidence discipline.
- [ ] Ch 1: hello world and the driver, including why `printf` carries an effect annotation.
- [ ] Ch 2: flat struct and `@final` class with private state; explain each boilerplate piece once (`objc_root_class`, `veriObjC(...)`, `veriobjc_alloc_sealed`).
- [ ] Ch 3: boot versus steady; the arena, `VERIOBJC_SCOPED_STACK`, a `veriObjC(nolatency)` function.
- [ ] Ch 4: the first effect error; blocking call from nolatency code, the real diagnostic, the fix.
- [ ] Ch 5: sealed hierarchy with static dispatch, plus an unchecked-`vresult` error and its fix.
- [ ] **Ch 6, amended:** "one sealed family, many TUs." Teach the post-7f.6b reality: all `@interface` declarations of the family live in one header (VOBJC-META-017 rejects out-of-header and `.m`-local sealed subclasses), while `@implementation`s split across multiple `.m` files with ODR-identical dispatch. Do **not** teach a two-file family; that program fails to compile. Close with `vresult` error handling.
- [ ] Both deliberate-error files registered as negative tests with expected diagnostics.
- [ ] CI job builds every tutorial file and diffs its output against the chapter text.

**Done when:** all six chapters build and match their documented output in CI, both error files fail with the documented diagnostic, and the tutorial uses only syntax the compiler accepts.

## Step 4 · Reorganise the documents (Lane C, 3 days, after Step 3)

Fable's folder table is adopted as-is. The repository root then keeps only README.md, INSTALL.md, BUILDING.md, CONTRIBUTING.md, AGENTS.md, LICENSE and plan.md.

| Folder | The reader's question | What goes there | Rule |
| --- | --- | --- | --- |
| `docs/README.md` | Where do I start? | An index with one line per document | The only entry point; every document is listed |
| `docs/tutorial/` | How do I learn it? | The six chapters from step 3 | Every code block compiles in CI |
| `docs/guides/` | How do I do a task? | Coming to veriObjC, writing for bare metal, testing, debugging, building a project | Compilable spellings only |
| `docs/reference/` | What exactly is the rule? | Dialect spec, checks table, stability matrix, library reference, concept-to-code table | Must match the compiler; generated where possible |
| `docs/design/` | Why is it this way, and where is it going? | Architecture specification, language comparison, conceptual examples, library and metaprogramming design | Banner on every page: syntax may not compile |
| `docs/evidence/` | What was measured or decided, and when? | Phase audits, gate evidence, justification memos, spikes | Dated and frozen; never edited after the fact |
| `docs/frictions/` | What gets in the way today? | The low-latency, generics and usability friction logs | Living logs; one entry per problem |
| `docs/archive/` | What used to be the plan? | The proof-of-concept plan, `old_execution_guides/`, the root execution guide | Read-only; linked from nowhere but the index |

Amendments:

- [ ] `git mv` mapping recorded in the PR; drop the redundant `veriobjc-` prefix.
- [ ] Move `old_execution_guides/` and the root execution guide into `docs/archive/`.
- [ ] Three-line header on every document: kind, status (current / frozen / superseded with successor link), date last checked against the compiler.
- [ ] `docs/README.md` index; README's document list cut to a link plus the tutorial.
- [ ] Deduplicate: `veriobjc-ban-list.md` vs the generated checks table; `veriobjc-examples.md` vs `examples/README.md`. One fact, one home.
- [ ] Filing rules into AGENTS.md and CONTRIBUTING.md: where each kind goes, phase evidence lands in `docs/evidence/`, every new document gets an index line.
- [ ] **CI gate, scoped rollout:** the compile-or-tag rule (every fenced block compiles, or is tagged conceptual, and no tagged block sits outside `docs/design/`) lands for `docs/tutorial/` first, extends to `guides/` and `reference/` once the markdown-extraction script is proven. This is the fiddliest check in the plan; prove the extractor on six chapters before aiming it at 25 files.
- [ ] `docs/reference/concept-to-code.md`: concept, compilable spelling today, status (implemented / experimental / planned / dropped). Rows must include `@cold`, `@io`, `@blocking`, `@steady`, `@scoped`, `return err from f`, `move`, `borrow`, `guard`, `vweak`, `vpool<T>`, `@owned`, `@erased`, `vasync`, `vatomic_channel` (all present in the README or design docs per the claim ledger).
- [ ] Rewrite "Coming to veriObjC" with implemented spellings only; add boot-vs-steady and for-C-programmers sections. Replace the README's conceptual sample with a compilable one.
- [ ] "Not specified yet" section in the dialect spec: init, private methods, abstract methods, properties, each linked to its friction entry.
- [ ] Design banner on every `docs/design/` page: "Design intent. Syntax on this page may not compile."
- [ ] CI check: every file has a header and an index entry; no broken relative link; negative self-test proving each gate can fail.

**Done when:** no file at `docs/` top level except the index; every document headed and indexed in CI; no document outside `docs/design/` uses a spelling the concept table marks planned or dropped.

## Step 5 · Diagnostics a newcomer can act on (Lane B, 2 days)

The generated checks table already holds a fix for each check (Fable counted 74; read the real number from `checks.json`). The aim is to bring that fix to the terminal, where the error appears.

- [x] Capture full compiler output for the ten most common checks; review each. Current state is unverified: the checks table holds generic substrings, not terminal output.
- [x] **Diagnostic format, locked Dec 13.** Emit, with the existing message text byte-identical so every `diagnostic_substring` contract and negative test survives untouched:
  - Error: `[VOBJC-MEM-010] <existing message>`
  - Note: `VeriObjC approved replacement: <checks.json replacement> (see 'veriobjc-cc --explain VOBJC-MEM-010')`
  Amendments to agy's proposal: the note text is new registry-controlled surface, so use the checks table's own vocabulary ("approved replacement", not a second name for it); emit the note **only when the entry has a non-empty replacement** (never print an empty one); and add a CI test asserting every plugin diagnostic begins with `[<ID>]`, that the ID exists in `checks.json`, and that the old substrings still match. A FixItHint for mechanical cases is a later tightening, not part of this step.
- [x] Registry process for the format change: plan.md amendment, Red→Green, and the new format asserted in the first-week errors page.
- [x] `veriobjc-cc --explain <ID>` generated from `checks.json`: rule, replacement, path of a passing example.
- [x] Give every check a passing example (Fable counts about 22 of 74 without one; recount from `checks.json`).
- [x] "First-week errors" page: the ten most likely diagnostics, before/after code, each backed by a test.
- [x] **This step is the Phase 8 gate**: `--explain` and ID-bearing diagnostics must exist before Block 8.1 adds new check ids.

**Done when:** every diagnostic carries its ID; a test runs `--explain` for every `checks.json` entry; every check lists a passing example.

## Step 6 · Testing, debugging, editing your own code (Lane C, 2-3 days)

Nothing in the documents says how a user tests, debugs or edits a veriObjC program. This step answers each question with a verified recipe.

- [ ] `docs/testing-your-code.md` based on the existing `tests/unit_rt` pattern (`.m` probe + CppUTest `.cpp`).
- [ ] `examples/template/`: one class, one test, one build file. This retires the starter-template debt deferred with vpm (7a.6).
- [ ] Decide whether hosted drivers need a small assertion helper (they report failures by numbered exit codes today).
- [ ] **Check, then document** debugging: does `-g` survive the lowering pass; can gdb/lldb step into a sealed message send? CI build of one example with `-g -O0`. If stepping does not survive, document that honestly rather than promising it.
- [ ] **Check, then document** editor support: `compile_commands.json` recipe for clangd; which errors clangd shows versus plugin-only.
- [ ] User project build in BUILDING.md: CMake snippet plus exact commands for a multi-file program with a sealed family (one header for the family, many `.m` files, per the Ch 6 amendment).

**Done when:** CI clones the template project, then builds, tests and runs it with three commands; the debugging and editor pages state checked behaviour, not assumed.

## Step 7 · Library reference (Lane B, 2-3 days)

The kit has 26 `vstd/` headers. By reading `vector.h` (verified 13 Dec), a header has no usage example and no comment on any function, so the only way to learn the library is to read its source.

- [x] Header block at the top of each of the 26 `vstd/` headers: purpose, stability tier, ~10-line usage example, error-reporting convention.
- [x] One-line comment on every public function and macro.
- [x] Every header example compiles in CI.
- [x] Generate `docs/reference/vstd.md` from the headers by script, the way `gen_dialect_spec.py` generates the checks table.
- [x] **Error convention, locked Dec 13: codify the two-tier split.** Low-level slot/container primitives (`vector.h`, `channel.h`) return `bool`/nullable pointers: total functions with one enumerable failure condition, where `vresult` would add ceremony without information. Higher-level subsystems return `*_status_t` or `vresult`: multiple distinct failure modes, allocation, or effects. Write the rule down with the boundary criterion, grandfather existing Stable headers as documented exceptions (converting them is a breaking change to the Stable tier, which the 7f.5 reconciliation cautions against), put the convention in the concept-to-code table, and require new headers to follow it. Do not add `vresult` APIs across `vstd/` in this step.
- [x] **`vector.h` dual surface, locked Dec 13: retire the generic class from the library by default.** `VVector_decl` (inline macro struct, arbitrary C/ObjC types, no fixed cap) is the one general container. The `VVector<T : VVectorItem *>` object-pointer class with fixed capacity 4 is a second way to do the same job, and duplicated paths for one property get rejected elsewhere in this project. Default: relocate it to `examples/` as the `vgeneric` language showcase (its real role, per plan.md's language verification record), gated Experimental. Exception path: if a grep finds a real consumer in Stable examples or the flagship, keep it but document the decision rule instead ("use `VVector_decl` for value and layout types; the generic class exists to exercise `vgeneric` constraints"). Either way the shipped library answers "which container do I use" with one name.
- [x] **Macro naming, locked Dec 13: `v<name>_def(...)` is the rule going forward.** Lowercase `v`-prefixed snake_case is what every other kit macro already uses (`vresult`, `vbatch_handler_fn`, `veriobjc_*`); `VVector_decl` is the outlier. Add `vvector_def(...)` as the canonical spelling and keep `VVector_decl` as a deprecated alias, exactly the 7f.3 pattern (new canonical surface graded Experimental in `stability.json`, alias keeps its tier with a deprecation note, both recorded in the concept-to-code table, alias retired at the first tagged release). Do not mass-migrate call sites in this step; Step 7 is documentation, the mechanical sweep rides a later commit with CI proof.

**Done when:** every public symbol in `stability.json` appears in the generated reference with a description, and every header example builds in CI.

## Step 8 · Close the daily object-style frictions (Lane B, resized: 1-2 weeks)

Three open friction entries each force a hand-written workaround in every class. A programmer meets them daily, which is why they come before Phase 8's refinement types.

**Amended:** this is compiler-change work, not a documentation step. Each item is 7f.6-scale: full Red→Green, the 9.1.1/9.1.2 order-invariance gates, and the audit trifecta. Sequence within the step:

- [ ] **8.1 · LG-015 first (class extensions / private methods).** Let a method be private to its `@implementation`, so helpers stop being static C functions taking `self`. This lands the mechanism the later items lean on.
- [ ] **8.2 · LG-014 second (abstract methods).** A sealed base declares a method with no body; a `@final` subclass that does not override it is rejected; allocating the base is rejected. **Interaction audit required:** this modifies the sealed dispatch synthesis that 7f.6b made ODR-identical across TUs (VOBJC-META-017), and base-allocation rejection interacts with the MEM-031 sealed-allocation path. One composed test per interaction.
- [ ] **8.3 · LG-013 last (wiring invariants), scope locked Dec 13: purely syntactic/CFG-based.** The guarantee is definite-assignment: every non-nullable `@private` collaborator ivar is assigned on every success return path of the `@cold` initializer/factory, and steady code never sends on an uninitialized raw allocation. This rides the existing CFG machinery (the LG-005 dominance fix), is decidable, and closes the daily NULL-guard ceremony. **Value-predicate class invariants (e.g. "capacity > 0 after init") are out of scope here and belong to Phase 8 Block 8.2's refinement machinery** — building an ad-hoc value-predicate engine now would create exactly the duplicated-enforcement-path shape 8.0.1 exists to reject. Define "success return path" precisely in the plan item (paths returning a non-error `vresult`, or void for void initializers); unanalyzed write shapes fail closed and surface in `--opaque-report`. Record the boundary in the 7d.1 registry: wiring = 8.3, value predicates = Phase 8 refinements.
- [ ] **Root-class ceremony, locked Dec 13: compiler-derived, no token.** `veriobjc-cc` passes `-Wno-objc-root-class` by default while the plugin derives root-ness from `!ID->getSuperClass()`. `veriObjC(sealed)`/`veriObjC(final)` cannot blindly emit the attribute anyway (stock Clang rejects it expanded onto a subclass), and an explicit `veriObjC(root, sealed)` token would be a restatement of a structurally derivable fact, the LG-018/DYN-019 drift class, needing new machinery just to police a redundant annotation. Red tests: a root class with no attribute compiles warning-free under `veriobjc-cc -Wall -Werror`; a subclass of it dispatches correctly; a genuinely missing superclass still hard-errors (that is a stock Clang error, not this warning, and `-Wno` must not mask it); and the stock-Clang macro-path corpus twins stay clean, which means their compile lines document the same `-Wno-objc-root-class` flag. `objc_root_class` is retired from all kit headers and gets a `retired` row in the concept-to-code table.
- [ ] Each change: negative and positive tests first; new check id through the 7d.1 registry.
- [ ] Remove the three workarounds from the flagship; record how many lines went.
- [ ] plan.md amendment recording that this step runs before task 8.0.1's neighbours (the read-only 8.0.1 inventory itself may proceed in parallel).

**Done when:** the three entries are closed with tests; the flagship has no stub base method, no per-method NULL guards, no self-taking static helpers; the friction log has no open object-style entry.

## Step 9 · Front page and evidence consistency (Lane C, 1-2 days)

A newcomer judges a project by whether its own numbers agree. Several do not today.

- [ ] Generate README counts from their sources or remove them (suites from the CTest list, checks from `checks.json`).
- [ ] Regenerate the plan.md dashboard; confirm 7f.6b-7f.9 read as complete.
- [ ] Resolve the Journal v1 conflict in `docs/stability.md` (Stable in one place, helpers Experimental in another).
- [ ] Tighten what "Stable" promises: 36 of 40 headers are Stable with zero outside users. Add the criterion *used by someone other than its author*, and state what a first tagged release requires.
- [ ] **Benchmark table, amended:** the only current 10k-sample data is `fixtures/bench_7b3_lowlatency_v1_vm_provisional.txt`, which is **recorded-only and must never appear as a certified baseline** (7f.9 claim gate). The README table either cites the provisional with its `cycle_claim=recorded-only` label, or waits for the bare-metal `bench_7b3_lowlatency_v1.txt` from `scripts/record_bench_v1.sh`. No cycle number reaches the front page from VM data. Cycle-delta oddities: re-verify against the 10k data first; both of Fable's (equal p99/p99.9, padded worse) appear fixed in the provisional run.
- [ ] Execute one bare-metal example under QEMU in CI (today the bare-metal check is link-level only).
- [ ] Ship a minimal `_start` and linker-script example; the runtime provides neither.
- [ ] Add a way to ask for help (issue templates) and name it in CONTRIBUTING.md.

**Done when:** a CI check compares README counts with generated values; the benchmark table carries CPU, date, sample count **and an honest environment/claim label**; one bare-metal example runs under QEMU in CI.

## Risks

| Risk | Mitigation |
| --- | --- |
| Fix-forward instinct erases the cold-start log | Step 1 is a hard predecessor of Step 2; nothing in Lane B or C fixes a documented stumble before the log lands |
| Stale facts from a read-only review get executed as written | Claim ledger above; every Fable claim is either verified, amended, or marked verify-first |
| Tutorial drifts from the compiler | Every chapter file compiles in CI and diffs its output; version line per chapter |
| Step 8 destabilises the just-landed sealed lowering | LG-015 → LG-014 → LG-013 order, interaction tests with META-017/MEM-031, metamorphic gates re-run per item |
| VM benchmark numbers reach the front page | Claim gate from 7f.9 restated in Step 9; provisional files are recorded-only by name and by CI |
| Scope creep into Phase 8 | Out-of-scope list below is binding; 8.0.1 inventory may run in parallel because it is read-only |

**Out of scope:** Phase 8 refinement types (start after Lane A + Step 5, with Step 8 landed before Block 8.1); vpm and vosh; macOS/Windows/other-architecture ports; new language features beyond the three Step 8 friction entries; any cycle-delta claim from the provisional fixture.
