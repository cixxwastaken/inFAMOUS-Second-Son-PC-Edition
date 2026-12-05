/* Skip Splash: skips the start-up splash movie (art/movies/ui/splash_<region>.bsf, or v_sp_logo), so the game reaches
 * its title screen sooner. It changes the game, and only this: no file is touched.
 *
 * The start-up sequence (tools/ghidra/README.md, "Start-up sequence") is a step machine whose step function
 * eboot+0x5070c0(sequence rdi, step esi) runs each step: 1 picks the movie's name, 2 starts loading, 3 plays the movie
 * (eboot+0x5073b0, the movie kept at sequence + 0x38) and waits for it to end, 4 and later wait for loading and finish.
 * When the movie ends, the game asks for step 4. This mod asks for step 4 instead of step 3: the movie is never
 * created, and the sequence goes on as if it had just ended. */
#include <sspc_plugin.h>

static const SspcFunction kSetStep = {0x5070c0, 299, 14, 0xfe2235e50327629bull, 0, 0};
enum { kPlayMovie = 3, kAfterMovie = 4 };

static const SspcApi* g_api;

static int SetStepPre(SspcRegs* regs, void* user) {
    (void)user;
    if ((uint32_t)regs->rsi == kPlayMovie) {
        regs->rsi = kAfterMovie;
        g_api->log(SSPC_LOG_INFO, "skip_splash: splash movie skipped");
    }
    return SSPC_CALL_ORIGINAL;
}

SSPC_PLUGIN_EXPORT int sspc_plugin_load(const SspcApi* api) {
    g_api = api;
    char error[256];
    if (api->verify(&kSetStep, error, sizeof(error)) != SSPC_OK) {
        api->log(SSPC_LOG_ERROR, error);
        return 1;
    }
    return api->hook_regs(&kSetStep, &SetStepPre, NULL, NULL) == SSPC_OK ? 0 : 1;
}
