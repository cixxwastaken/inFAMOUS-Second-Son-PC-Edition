// SecondSonPC — the [Mods] switches of the user settings file (see mods_settings.h).
#include "mods/mods_settings.h"

#include <fmt/format.h>
#include <toml.hpp>

namespace SecondSon::Mods {

void ApplyUserMods(const std::vector<UserKey>& keys, bool& enabled, std::vector<std::string>& disabled,
                   std::vector<std::string>& warnings) {
    for (const UserKey& k : keys) {
        if (k.table != "Mods") {
            continue;
        }
        toml::value v;
        try {
            v = toml::parse_str("v = " + k.text).at("v");
        } catch (const std::exception&) {
            warnings.push_back(fmt::format("[Mods] {}: not TOML, not used", k.key));
            continue;
        }
        if (k.key == "enabled" && v.is_boolean()) {
            enabled = v.as_boolean();
            continue;
        }
        if (k.key == "disabled" && v.is_array()) {
            std::vector<std::string> names;
            bool strings = true;
            for (const auto& item : v.as_array()) {
                strings = strings && item.is_string();
                if (strings) {
                    names.push_back(item.as_string());
                }
            }
            if (strings) {
                disabled = std::move(names);
                continue;
            }
        }
        warnings.push_back(k.key == "enabled" || k.key == "disabled"
                               ? fmt::format("[Mods] {}: the wrong type ({}), not used", k.key, k.text)
                               : fmt::format("[Mods] {}: not taken from the user settings, not used", k.key));
    }
}

} // namespace SecondSon::Mods
