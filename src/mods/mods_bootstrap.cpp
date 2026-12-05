// SecondSonPC — the mod loader in the SecondSonPC Loader's start-up (see mods_bootstrap.h).
#include "mods/mods_bootstrap.h"

#include <string>
#include <vector>

#include "app/config.h"
#include "base/log.h"
#include "loader/bindings.h"
#include "mods/plugin_loader.h"
#include "mods/regs_stub.h"

namespace SecondSon::Mods {

namespace {

std::vector<FoundMod> g_mods;

/// The game's flips (once a frame): the frame stub runs in front of them.
struct FlipImport {
    const char* nid;
    const char* name;
};
constexpr FlipImport kFlips[] = {
    {"xbxNatawohc", "sceGnmSubmitAndFlipCommandBuffers"},
    {"Ga6r7H6Y0RI", "sceGnmSubmitAndFlipCommandBuffersForWorkload"},
};

int FramePre(SspcRegs*, void*) {
    RunFrameCallbacks();
    return SSPC_CALL_ORIGINAL;
}

void RedirectFlips(Loader::Bindings& bindings) {
    for (const FlipImport& flip : kFlips) {
        auto* hook = new RegsHook{&FramePre, nullptr, nullptr, 0, nullptr}; // (lives as long as the game)
        std::string error;
        void* stub = BuildRegsStub(hook, error);
        if (stub == nullptr) {
            SSPC_LOG(Mods, Warning, "mods: no frame callbacks through {}: {}", flip.name, error);
            delete hook;
            continue;
        }
        const u64 previous =
            bindings.Redirect(flip.nid, "libSceGnmDriver", "libSceGnmDriver", reinterpret_cast<u64>(stub));
        if (previous == 0) {
            SSPC_LOG(Mods, Warning, "mods: {} is not bound, no frame callbacks through it", flip.name);
            continue; // (the stub and its hook stay unused)
        }
        hook->original = reinterpret_cast<void*>(previous);
    }
}

} // namespace

void PrepareForGame(const App::Config& cfg, Loader::Bindings& bindings) {
    if (!cfg.mods_enabled) {
        SSPC_LOG(Mods, Info, "mods: off ([Mods] enabled = false)");
        return;
    }
    g_mods = Scan(cfg.mods_dir, cfg.mods_disabled);
    for (const FoundMod& mod : g_mods) {
        if (!mod.manifest.plugin.empty()) {
            RedirectFlips(bindings); // (only with a plugin: data-only mods leave the flips alone)
            break;
        }
    }
}

void LoadPluginsForGame(u64 eboot_base, u64 eboot_size) {
    if (!g_mods.empty()) {
        LoadPlugins(eboot_base, eboot_size, g_mods);
    }
}

} // namespace SecondSon::Mods
