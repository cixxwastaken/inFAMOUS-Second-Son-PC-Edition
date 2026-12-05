/* A plugin that asks for a hook, then crashes while loading: it is unloaded and nothing it asked for is applied. */
#include "test_target.h"

static int Pre(SspcRegs* regs, void* user) {
    (void)user;
    regs->rax = 7;
    return SSPC_SKIP_ORIGINAL;
}

SSPC_PLUGIN_EXPORT int sspc_plugin_load(const SspcApi* api) {
    SspcFunction f;
    if (ReadTarget(&f)) {
        api->hook_regs(&f, &Pre, NULL, NULL);
    }
    volatile int* nowhere = (volatile int*)0;
    *nowhere = 1;
    return 0;
}
