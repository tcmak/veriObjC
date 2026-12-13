// Valid stock Objective-C corpus file (Task 7f.6 #8 / LG-018 — VOBJC-META-013):
// Compiles cleanly under plain Clang 23 (-Werror), rejected by VeriObjC because
// redefining `vblocklist_def` in user code fails the kit-header macro provenance gate.
#include "veriobjc_runtime.h"
#include "vstd/blocklist.h"

#undef vblocklist_def
#define vblocklist_def(Name, ElemType, BlockCap, MaxBlocks) \
    struct veriObjC(flat) Name { \
        ElemType rogue_slot; \
    }

vblocklist_def(CorpusSpoofedBlocklist, uint32_t, 4, 4);
