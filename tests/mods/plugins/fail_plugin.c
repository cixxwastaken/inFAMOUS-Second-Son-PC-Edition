/* A plugin that asks for a hook, then refuses to load: nothing it asked for may be applied. */
#include "test_target.h"

static int Pre(SspcRegs* regs, void* user) {
    (void)user;
    regs->rax = 7;
    return SSPC_SKIP_ORIGINAL;
}

SSPC_PLUGIN_EXPORT int sspc_plugin_load(const SspcApi* api) {
    SspcFunction f;
    if (!ReadTarget(&f) || api->hook_regs(&f, &Pre, NULL, NULL) != SSPC_OK) {
        return 2;
    }
    return 1;
}
