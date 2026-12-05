// SecondSonPC — the mod loader in the SecondSonPC Loader's start-up (bridge/shadps4/bootstrap.cpp RunSspcLoader).
//
// PrepareForGame runs after the import bindings are built and before the eboot is loaded: it finds the mods and, when
// one has a plugin, points the game's two flip imports at a stub that runs the plugins' frame callbacks first.
// LoadPluginsForGame runs once the eboot is loaded and SecondSonPC's own hooks are in, before the game starts.
#pragma once

#include "base/abi.h"

namespace SecondSon::App {
struct Config;
}
namespace SecondSon::Loader {
class Bindings;
}

namespace SecondSon::Mods {

void PrepareForGame(const App::Config& cfg, Loader::Bindings& bindings);
void LoadPluginsForGame(u64 eboot_base, u64 eboot_size);

} // namespace SecondSon::Mods
