// Banned (Task 7a.5): calling @cold host journal file staging inside a
// @nolatency steady-state path.

#include "veriobjc_runtime.h"
#include "veriobjc_host_io.h"
#include <vstd/journal.h>

static uint8_t g_journal_staging[1024];

veriObjC(nolatency)
vjournal_status_t bad_journal_load_in_nolatency(const char *path) {
    struct veriobjc_host_io_result res =
        veriobjc_host_load_file_staged(path, g_journal_staging, sizeof(g_journal_staging));
    if (!res.is_ok) {
        return VJOURNAL_ERR_INVALID_ARG;
    }
    return vjournal_validate_bytes(res.value.data, res.value.len, NULL, NULL);
}
