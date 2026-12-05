// SecondSonPC — a mod's mod.json (docs/superpowers/specs/2026-12-05-plugin-loader-design.md). The fields of the
// inFAMOUS Mod Manager's mod.json (game, name, author, version) plus the plugin layer's (plugin, api); other keys,
// nested values included, are skipped so later layers can add theirs.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace SecondSon::Mods {

struct Manifest {
    std::string game, name, author, version;
    std::filesystem::path plugin; ///< folder / "plugin" (inside the mod's folder); empty: the mod has no plugin
    int api = 0;                  ///< the plugin API's major version the plugin was built for
};

/// `text`: mod.json's bytes; `folder`: the mod's folder. nullopt with `error` (one line: why) when it is refused.
std::optional<Manifest> ParseManifest(std::string_view text, const std::filesystem::path& folder, std::string& error);

} // namespace SecondSon::Mods
