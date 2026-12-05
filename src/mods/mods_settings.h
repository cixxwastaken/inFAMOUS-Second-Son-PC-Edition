// SecondSonPC — the [Mods] switches of the user settings file (%LOCALAPPDATA%\SecondSonPC\settings.toml), which the
// inFAMOUS PC Launcher's Mods page writes: `enabled` and `disabled` there override SecondSonPC.toml's. The user file's
// reader keeps them as keys it does not take (settings/user_store.h); they are applied here.
#pragma once

#include <string>
#include <vector>

namespace SecondSon::Mods {

struct UserKey {
    std::string table, key;
    std::string text; ///< the value as TOML text
};

/// Applies [Mods] enabled (a boolean) and disabled (an array of strings) from `keys`; other tables are ignored, and
/// another [Mods] key or a value of the wrong type is left out with a line in `warnings`.
void ApplyUserMods(const std::vector<UserKey>& keys, bool& enabled, std::vector<std::string>& disabled,
                   std::vector<std::string>& warnings);

} // namespace SecondSon::Mods
