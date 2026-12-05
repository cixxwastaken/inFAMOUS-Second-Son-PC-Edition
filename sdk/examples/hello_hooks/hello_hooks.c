/* Hello Hooks: both hook styles on one game function, the follow camera's integrator (eboot+0x14d6f0, runs every
 * frame the camera moves), and a frame callback that logs how often each ran:
 *
 *     [Hello Hooks] hello_hooks: typed 60, regs 60 calls in the last second
 *
 * The typed hook needs clang / clang-cl (SSPC_TYPED_HOOK is the System V ABI); the register hook works with any
 * compiler. Neither changes what the function does. */
#include <intrin.h>
#include <stdio.h>
#include <windows.h>

#include <sspc_plugin.h>

/* the camera integrator: (camera, params, params, ?, float* angles out, float* velocities out, yaw input, pitch
 * input); 0x593 bytes, the first 17 (whole instructions, no branch) move to the trampoline */
static const SspcFunction kIntegrate = {0x14d6f0, 0x593, 17, 0x724cebb9e1f76f99ull, 0, 0};

typedef void(SSPC_TYPED_HOOK* IntegrateFn)(void*, void*, void*, void*, float*, float*, float, float);

static const SspcApi* g_api;
static IntegrateFn g_original; /* written once the plugin's requests are applied */
static volatile long g_typed, g_regs;
static ULONGLONG g_last_log;

static SSPC_TYPED_HOOK void Integrate(void* camera, void* params, void* params2, void* arg3, float* angles,
                                      float* velocities, float yaw, float pitch) {
    _InterlockedIncrement(&g_typed);
    g_original(camera, params, params2, arg3, angles, velocities, yaw, pitch);
}

static int IntegratePre(SspcRegs* regs, void* user) {
    (void)regs;
    (void)user;
    _InterlockedIncrement(&g_regs);
    return SSPC_CALL_ORIGINAL;
}

static void OnFrame(void* user) {
    (void)user;
    const ULONGLONG now = GetTickCount64();
    if (now - g_last_log < 1000) {
        return;
    }
    g_last_log = now;
    char line[128];
    snprintf(line, sizeof(line), "hello_hooks: typed %ld, regs %ld calls in the last second",
             _InterlockedExchange(&g_typed, 0), _InterlockedExchange(&g_regs, 0));
    g_api->log(SSPC_LOG_INFO, line);
}

SSPC_PLUGIN_EXPORT int sspc_plugin_load(const SspcApi* api) {
    g_api = api;
    char error[256];
    if (api->verify(&kIntegrate, error, sizeof(error)) != SSPC_OK) {
        api->log(SSPC_LOG_ERROR, error); /* another game version: stay out */
        return 1;
    }
    /* the register hook first, the typed one on top of it: the typed detour runs first, its original is the
     * register hook's stub, whose original is the game's function (or SecondSonPC's own mouse-camera probe) */
    if (api->hook_regs(&kIntegrate, &IntegratePre, NULL, NULL) != SSPC_OK ||
        api->hook_typed(&kIntegrate, (void*)&Integrate, (void**)&g_original) != SSPC_OK ||
        api->on_frame(&OnFrame, NULL) != SSPC_OK) {
        return 1;
    }
    api->log(SSPC_LOG_INFO, "hello_hooks: hooks asked for on the camera integrator");
    return 0;
}
