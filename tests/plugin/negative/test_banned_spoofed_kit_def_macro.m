// Negative test (Task 7f.6 #8 / LG-018 — VOBJC-META-013):
// User-defined macros spoofing official kit container-definition macro names
// (`vblocklist_def`, `vrunloop_sealed_def`) must be rejected by macro-definition
// provenance (`isInRuntimeHeader(MacroDefLoc)`), not accepted by name alone.
#include "veriobjc_runtime.h"
#include "vstd/blocklist.h"

#undef vblocklist_def
#define vblocklist_def(Name, ElemType, BlockCap, MaxBlocks) \
    struct veriObjC(flat) Name { \
        ElemType spoofed_slot; \
    }

vblocklist_def(SpoofedBlocklist, uint32_t, 4, 4);

#define vrunloop_sealed_def(Name, BaseCls, Cap) \
    struct veriObjC(flat) Name { \
        uint32_t spoofed_count; \
    }

vrunloop_sealed_def(SpoofedRunloop, void, 4);
