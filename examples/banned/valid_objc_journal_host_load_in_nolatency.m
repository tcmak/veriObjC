// Banned (Task 7a.5): calling @cold host journal file staging
// (`veriobjc_host_load_file_staged`) inside a @nolatency steady-state path.
//
// 100% valid stock Objective-C that compiles cleanly under plain clang-23 -Werror,
// but VeriObjC rejects it with:
//   "@cold function 'veriobjc_host_load_file_staged' cannot be called from non-@cold function"

#include "veriobjc_runtime.h"
#include "veriobjc_host_io.h"
#include <vstd/journal.h>

static uint8_t g_bad_jnl_staging[512];

__attribute__((annotate("objc_nolatency")))
vjournal_status_t valid_objc_journal_bad_host_load(const char *path) {
    struct veriobjc_host_io_result res =
        veriobjc_host_load_file_staged(path, g_bad_jnl_staging, sizeof(g_bad_jnl_staging));
    if (!res.is_ok) {
        return VJOURNAL_ERR_INVALID_ARG;
    }
    return vjournal_validate_bytes(res.value.data, res.value.len, NULL, NULL);
}
