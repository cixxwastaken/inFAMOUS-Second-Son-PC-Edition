// SecondSonPC — the mod loader's code plugins (docs/superpowers/specs/2026-12-05-plugin-loader-design.md):
// <mods>\<Mod>\mod.json + plugin.dll, loaded after the game's code is loaded and before it starts.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "base/abi.h"
#include "mods/mod_manifest.h"

namespace SecondSon::Mods {

struct FoundMod {
    std::filesystem::path folder;
    Manifest manifest;
};

/// The mods in `mods_dir`: its folders in name order (case-insensitive) with an accepted mod.json; skips junctions
/// and symbolic links, mod.json files over 1 MB, and the folder names in `disabled`. Logs why a mod is skipped.
std::vector<FoundMod> Scan(const std::filesystem::path& mods_dir, const std::vector<std::string>& disabled);

struct LoadSummary {
    u32 found = 0;   ///< mods given
    u32 loaded = 0;  ///< plugins loaded and applied
    u32 refused = 0; ///< plugins not loaded (missing, no export, failed, crashed, refused requests)
    u32 hooks = 0;   ///< hooks applied (typed, register, replacements)
};

/// Loads each mod's plugin against the eboot at [eboot_base, +eboot_size): LoadLibraryExW, sspc_plugin_load under a
/// structured exception guard, its requests applied when it returned 0, else unloaded. Logs one summary line.
LoadSummary LoadPlugins(u64 eboot_base, u64 eboot_size, const std::vector<FoundMod>& mods);

/// Runs every loaded plugin's frame callbacks (the game's render thread, once per frame).
void RunFrameCallbacks();
/// True when some loaded plugin has a frame callback.
bool HasFrameCallbacks();

} // namespace SecondSon::Mods
