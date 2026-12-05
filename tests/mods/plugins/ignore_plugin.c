/* A plugin that ignores a refused hook (the wrong hash: another game version) and returns 0: the loader must still
 * refuse it, and apply nothing of what it asked for. */
#include "test_target.h"

static int Pre(SspcRegs* regs, void* user) {
    (void)user;
    regs->rax = 7;
    return SSPC_SKIP_ORIGINAL;
}

SSPC_PLUGIN_EXPORT int sspc_plugin_load(const SspcApi* api) {
    SspcFunction f;
    if (!ReadTarget(&f)) {
        return 2;
    }
    SspcFunction moved = f;
    moved.fnv1a64 ^= 1;
    (void)api->hook_regs(&moved, &Pre, NULL, NULL); /* refused; the plugin does not look */
    (void)api->hook_regs(&f, &Pre, NULL, NULL);
    return 0;
}
