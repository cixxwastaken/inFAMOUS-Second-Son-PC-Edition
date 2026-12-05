/* A plugin that loads: a typed hook adding 100 to the fake add's result and a frame callback counting frames; keeps
 * the api to try a hook too late. */
#include "test_target.h"

static int64_t(SSPC_TYPED_HOOK* g_original)(int64_t, int64_t);
static const SspcApi* g_api;
static SspcFunction g_target;
static int g_frames;

static SSPC_TYPED_HOOK int64_t Plus100(int64_t a, int64_t b) {
    return g_original(a, b) + 100;
}

static void OnFrame(void* user) {
    ++*(int*)user;
}

SSPC_PLUGIN_EXPORT int sspc_plugin_load(const SspcApi* api) {
    g_api = api;
    if (!ReadTarget(&g_target)) {
        api->log(SSPC_LOG_ERROR, "SSPC_TEST_TARGET not set");
        return 1;
    }
    api->log(SSPC_LOG_INFO, "ok_plugin loading");
    if (api->on_frame(&OnFrame, &g_frames) != SSPC_OK) {
        return 1;
    }
    return api->hook_typed(&g_target, (void*)&Plus100, (void**)&g_original);
}

SSPC_PLUGIN_EXPORT int try_hook_later(void) {
    return g_api->hook_typed(&g_target, (void*)&Plus100, (void**)&g_original);
}

SSPC_PLUGIN_EXPORT int frames(void) {
    return g_frames;
}
