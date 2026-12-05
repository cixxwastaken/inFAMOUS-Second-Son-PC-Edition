// The [Mods] keys of the user settings file (the launcher's switches) over SecondSonPC.toml's.
#include "mods/mods_settings.h"
#include "test_main.h"

using namespace SecondSon;
using namespace SecondSon::Mods;

TEST(UserMods_OverrideEnabledAndDisabled) {
    bool enabled = true;
    std::vector<std::string> disabled{"From Toml"};
    std::vector<std::string> warnings;
    ApplyUserMods({{"Mods", "enabled", "false"}, {"Mods", "disabled", "[\"Laser Beam\", \"Hello Hooks\"]"},
                   {"Display", "fov", "90"}},
                  enabled, disabled, warnings);
    CHECK(!enabled);
    CHECK(disabled.size() == 2 && disabled[0] == "Laser Beam" && disabled[1] == "Hello Hooks");
    CHECK(warnings.empty());
}

TEST(UserMods_NothingKeepsTheToml) {
    bool enabled = false;
    std::vector<std::string> disabled{"A"};
    std::vector<std::string> warnings;
    ApplyUserMods({{"Display", "fov", "90"}}, enabled, disabled, warnings);
    CHECK(!enabled);
    CHECK(disabled.size() == 1 && disabled[0] == "A");
}

TEST(UserMods_EmptyListTurnsNothingOff) {
    bool enabled = true;
    std::vector<std::string> disabled{"A"};
    std::vector<std::string> warnings;
    ApplyUserMods({{"Mods", "disabled", "[]"}}, enabled, disabled, warnings);
    CHECK(disabled.empty());
}

TEST(UserMods_WrongTypesWarnAndChangeNothing) {
    bool enabled = true;
    std::vector<std::string> disabled{"A"};
    std::vector<std::string> warnings;
    ApplyUserMods({{"Mods", "enabled", "\"yes\""}, {"Mods", "disabled", "[1, 2]"}, {"Mods", "dir", "\"x\""}}, enabled,
                  disabled, warnings);
    CHECK(enabled);
    CHECK(disabled.size() == 1 && disabled[0] == "A");
    CHECK(warnings.size() == 3); // (dir is not taken from the user file either)
}
