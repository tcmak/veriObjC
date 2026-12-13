// GENERATED FILE: DO NOT EDIT MANUALLY.
// Regenerate via: python3 scripts/gen_dialect_spec.py
#pragma once

#include <cstddef>
#include <string_view>

namespace veriobjc {

struct RegisteredCheckEntry {
    std::string_view Id;
    std::string_view Replacement;
};

inline constexpr RegisteredCheckEntry kRegisteredChecks[78] = {
    {"VOBJC-DYN-001", "Concrete nominal class pointers or veriObjC(sealed) protocols"},
    {"VOBJC-DYN-002", "Freestanding veriObjC(sealed) or veriObjC(sealed, final) root classes"},
    {"VOBJC-DYN-003", "Closed-world nominal receiver types"},
    {"VOBJC-DYN-004", "Statically declared @interface methods"},
    {"VOBJC-DYN-005", "Explicit non-null proof or vvariant sum types"},
    {"VOBJC-DYN-006", "Compile-time veriobjc_reflect_offset structural queries and static dispatch"},
    {"VOBJC-DYN-007", "Immutable compile-time sealed dispatch tables"},
    {"VOBJC-DYN-008", "Primary @interface declarations and veriObjC(sealed) protocols"},
    {"VOBJC-DYN-009", "Compile-time veriobjc_reflect_offset and veriobjc_gen_pool handles"},
    {"VOBJC-DYN-010", "Statically laid-out ivars"},
    {"VOBJC-DYN-011", "Direct calls, static task DAGs, or vtimer_wheel_schedule"},
    {"VOBJC-DYN-012", "Constrained monomorphized vgeneric interfaces"},
    {"VOBJC-DYN-013", "Boot-pinned core topology, vrunloop, or static vasync DAGs"},
    {"VOBJC-DYN-014", "vresult error unions or veriobjc_return_err_from"},
    {"VOBJC-DYN-015", "veriObjC(sealed) on base classes and veriObjC(sealed, final) on leaves"},
    {"VOBJC-DYN-016", "Compose collaborators or inherit from a veriObjC(sealed) non-final base class"},
    {"VOBJC-DYN-017", "veriObjC(sealed) on protocol declarations"},
    {"VOBJC-DYN-018", "veriobjc_alloc_sealed(Cls, stack) and safe derived-to-base upcasts"},
    {"VOBJC-DYN-019", "Explicitly restate base/protocol veriObjC(...) constraints on every subclass override without widening effects"},
    {"VOBJC-DYN-020", "Declare private helper methods in '@interface Cls () ... @end' inside the same .m file as '@implementation Cls', implement them in '@implementation Cls', and message them only from '@implementation Cls'"},
    {"VOBJC-DYN-021", "Declare abstract methods with 'veriObjC(abstract, ...)' on a non-final 'veriObjC(sealed)' base without a base body, implement every abstract selector on concrete 'veriObjC(sealed, final)' subclasses, and allocate only concrete subclasses via veriobjc_alloc_sealed"},
    {"VOBJC-HW-001", "Zip vstream_def types with identical static lane counts"},
    {"VOBJC-HW-002", "Bound token positions strictly below vstream_kv_arena_def ContextCap"},
    {"VOBJC-HW-003", "Branchless shift, CMUX, and popcount reductions (<vstd/ternary.h>)"},
    {"VOBJC-HW-004", "Statically visible inline/in-TU helper bodies or vconstexpr constants"},
    {"VOBJC-MEM-001", "Keep references within VERIOBJC_SCOPED_STACK lifetime, copy flat values out, or use veriobjc_gen_pool handles"},
    {"VOBJC-MEM-002", "Non-escaping function blocks monomorphized at compile time"},
    {"VOBJC-MEM-003", "Recursively pointer-free veriObjC(flat) value structs or self-relative offsets"},
    {"VOBJC-MEM-004", "veriobjc_stack arenas, veriobjc_pool, or static staging buffers"},
    {"VOBJC-MEM-005", "Single-consumption linear transfer via veriobjc_move or branch-symmetric moves"},
    {"VOBJC-MEM-006", "Quarantine boot calibration, capability reservation, and host file staging inside veriObjC(cold) functions"},
    {"VOBJC-MEM-007", "Annotate verified FFI declarations or call external C helpers inside veriObjC(cold) init"},
    {"VOBJC-MEM-008", "Pass flat value structs or opaque generation-counted handles across @export boundaries"},
    {"VOBJC-MEM-009", "VERIOBJC_SCOPED_STACK single-store resets and veriobjc_gen_pool_free"},
    {"VOBJC-MEM-010", "Non-blocking vdma_ring, vspsc_channel, vrunloop_step, and vtimer_spin_until"},
    {"VOBJC-MEM-011", "Scoped data stacks (VERIOBJC_SCOPED_STACK), veriobjc_pool, or veriobjc_gen_pool handles"},
    {"VOBJC-MEM-012", "Destination-slot construction via veriobjc_push_inplace"},
    {"VOBJC-MEM-013", "Acyclic static task topologies with bounded critical-path WCET"},
    {"VOBJC-MEM-014", "Guard '.value' reads with if (res.is_ok) or if (!res.is_ok) return"},
    {"VOBJC-MEM-015", "Separate veriobjc_stack instances or disjoint nested VERIOBJC_SCOPED_STACK lifetimes"},
    {"VOBJC-MEM-016", "Size VVector_decl / VVector capacity N >= worst-case burst count"},
    {"VOBJC-MEM-017", "Mark value-carried interfaces veriObjC(flat, sealed, final) or pass arena pointers"},
    {"VOBJC-MEM-018", "Size power-of-two vhash_flat_def capacity so max entries <= 3/4 * CapPow2"},
    {"VOBJC-MEM-019", "Dedicate one vspsc_channel per producer-consumer pair"},
    {"VOBJC-MEM-020", "Use vatomic_acquire linear guards or <sys0/mem.h>/<sys0/mmu.h> capability accessors"},
    {"VOBJC-MEM-021", "Size vdma_ring_def RingCap >= burst bound or drain between bursts"},
    {"VOBJC-MEM-022", "Interrupt-driven vasync_irq_wake or bounded vrunloop_step / vtimer_spin_until"},
    {"VOBJC-MEM-023", "Portable <vstd/simd.h> vector types and operations"},
    {"VOBJC-MEM-024", "Iterate over VVector or fixed-capacity array-backed containers"},
    {"VOBJC-MEM-025", "Ensure every call path raising 'from f' originates inside target function 'f'"},
    {"VOBJC-MEM-026", "Convert explicitly via sys0_ticks_to_ns / sys0_ns_to_ticks using a calibrated sys0_clock_cal"},
    {"VOBJC-MEM-027", "Size vblocklist_def(Name, T, BlockCap, MaxBlocks) for the worst-case bound or rewind scratch marks"},
    {"VOBJC-MEM-028", "Consume element pointers and vspan views before vblocklist_rewind or re-acquire after rewind"},
    {"VOBJC-MEM-029", "Rewind vblocklist_mark_t handles in strict nested LIFO order (inner marks before outer marks)"},
    {"VOBJC-MEM-030", "Wrap per-worker state in vcacheline_slot_def or annotate per-worker fields valign_cacheline (<vstd/pad.h>)"},
    {"VOBJC-MEM-031", "Keep all @sealed overrides effect-compatible with steady callers and quarantine @cold/@blocking methods to veriObjC(cold)"},
    {"VOBJC-MEM-032", "Construct capabilities exclusively in @cold @io boot code via sys0_boot_reserve_cores, sys0_boot_reserve_arena, sys0_boot_map_dma, or sys0_boot_map_from_arena"},
    {"VOBJC-MEM-033", "Close veriObjC(steady_begin) with veriObjC(steady_end) in the same file, move @cold/@io/@blocking work to boot/cold regions, and pass mutable state via parameters/ivars or sealed capabilities"},
    {"VOBJC-MEM-034", "Copy reduced results into veriObjC(flat) value structs, use veriobjc_gen_pool handles, or pass outer/static (Depth 0) storage across callbacks"},
    {"VOBJC-MEM-035", "Keep veriObjC(pure) functions strictly side-effect-free or move effectful calls to callers declaring the required veriObjC(effect_*) permission"},
    {"VOBJC-MEM-036", "Assign every non-nullable @private collaborator ivar a proven non-null object on every success return path of a veriObjC(cold) init/boot/wire method (mark optional collaborators '_Nullable'), and dominate steady calls or factory returns with a checked initializer call"},
    {"VOBJC-META-001", "Declare explicit veriObjC(sealed) upper bounds (<T : SealedBound *>)"},
    {"VOBJC-META-002", "Annotate concrete type arguments with veriObjC(sealed)"},
    {"VOBJC-META-003", "Definition-site constrained vgeneric or closed vtrait tables"},
    {"VOBJC-META-004", "Fueled vconstexpr inline functions"},
    {"VOBJC-META-005", "Bounded recursion/loops within MAX_STEPS = 4096, MAX_DEPTH = 64"},
    {"VOBJC-META-006", "Explicit nominal parameter and return types"},
    {"VOBJC-META-007", "Pure regular expressions compilable to O(1)-per-byte .rodata DFAs"},
    {"VOBJC-META-008", "Factor or Bound vregex state count <= 16 minimized states (4096 bytes)"},
    {"VOBJC-META-009", "Handle every vvariant enum tag explicitly in vmatch"},
    {"VOBJC-META-010", "Deduplicate specializations or size package monomorphization budget explicitly"},
    {"VOBJC-META-011", "Strengthen veriObjC(pre(\"...\")) guards or fix arithmetic/bounds logic so Z3 proves UNSAT_PROVEN"},
    {"VOBJC-META-012", "Canonical veriObjC(...) annotations (veriObjC(cold), veriObjC(pure), veriObjC(nolatency), veriObjC(export), veriObjC(steady_begin)/veriObjC(steady_end), and veriObjC(fn_effect(...)) in function-pointer type position)"},
    {"VOBJC-META-013", "Single canonical veriObjC(...) surface (plus whitelisted vconstexpr/vtrait/layout keywords and rt/vstd *_def macros including vrunloop_sealed_def)"},
    {"VOBJC-META-014", "Qualify function-pointer typedefs/parameters with veriObjC(fn_effect(nolatency)) or veriObjC(fn_effect(pure, nolatency))"},
    {"VOBJC-META-015", "Annotate callbacks explicitly with veriObjC(...) matching the target veriObjC(fn_effect(...)) guarantees and permissions"},
    {"VOBJC-META-016", "Provide an in-TU or header-inline vconstexpr function definition"},
    {"VOBJC-META-017", "Declare every @interface in a @sealed hierarchy within the exact same FileID as its @sealed root @interface"},
};

constexpr const RegisteredCheckEntry *lookupRegisteredCheck(std::string_view Id) {
    for (const auto &Entry : kRegisteredChecks) {
        if (Entry.Id == Id) {
            return &Entry;
        }
    }
    return nullptr;
}

constexpr bool isRegisteredCheckId(std::string_view Id) {
    return lookupRegisteredCheck(Id) != nullptr;
}

} // namespace veriobjc
