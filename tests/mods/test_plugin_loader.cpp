// SecondSonPC — plugin loader tests (src/mods/plugin_loader.h). The test plugins (tests/mods/plugins) are built next
// to this program as <bin>/mods_test_plugins/<name>.dll; each test makes its own mods folder from them.
#include <cstdlib>
#include <fstream>
#include <string>

#include <fmt/format.h>
#include <windows.h>

#include "fake_module.h"
#include "mods/plugin_loader.h"
#include "test_main.h"

namespace fs = std::filesystem;
using SecondSon::Mods::FoundMod;
using SecondSon::Mods::LoadPlugins;
using SecondSon::Mods::LoadSummary;
using SecondSon::Mods::Scan;
using SecondSon::Tests::FakeModule;

using namespace SecondSon;

namespace {

fs::path ExeDir() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return fs::path(path).parent_path();
}

/// A fresh mods folder for one test.
fs::path NewModsDir(const char* test) {
    const fs::path dir = fs::temp_directory_path() / "sspc_mods_tests" / test;
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    return dir;
}

void WriteFile(const fs::path& file, const std::string& text) {
    std::ofstream out(file, std::ios::binary);
    out << text;
}

/// <mods>/<name>/mod.json (+ plugin.dll copied from the test plugin `plugin`, when given).
void AddMod(const fs::path& mods, const std::string& name, const char* plugin) {
    const fs::path folder = mods / name;
    fs::create_directories(folder);
    if (plugin != nullptr) {
        fs::copy_file(ExeDir() / "mods_test_plugins" / fmt::format("{}.dll", plugin), folder / "plugin.dll",
                      fs::copy_options::overwrite_existing);
        WriteFile(folder / "mod.json",
                  fmt::format(R"({{"game":"iss","name":"{}","plugin":"plugin.dll","api":1}})", name));
    } else {
        WriteFile(folder / "mod.json", fmt::format(R"({{"game":"iss","name":"{}"}})", name));
    }
}

void SetTarget(const FakeModule& m) {
    const std::string v = fmt::format("{:x} {:x} {:x}", m.add.rva, m.add.size, m.add.fnv1a64);
    _putenv_s("SSPC_TEST_TARGET", v.c_str());
}

bool Same(const LoadSummary& s, u32 found, u32 loaded, u32 refused, u32 hooks) {
    return s.found == found && s.loaded == loaded && s.refused == refused && s.hooks == hooks;
}

} // namespace

TEST(Scan_OrderAndDisabled) {
    const fs::path mods = NewModsDir("Scan_OrderAndDisabled");
    AddMod(mods, "b", nullptr);
    AddMod(mods, "A", nullptr);
    AddMod(mods, "c", nullptr);
    const auto found = Scan(mods, {"c"});
    CHECK(found.size() == 2);
    if (found.size() == 2) {
        CHECK(found[0].manifest.name == "A");
        CHECK(found[1].manifest.name == "b");
    }
}

TEST(Scan_SkipsBadManifests) {
    const fs::path mods = NewModsDir("Scan_SkipsBadManifests");
    AddMod(mods, "good", nullptr);
    fs::create_directories(mods / "huge");
    WriteFile(mods / "huge" / "mod.json", std::string(1024 * 1024 + 1, ' '));
    fs::create_directories(mods / "broken");
    WriteFile(mods / "broken" / "mod.json", "{");
    fs::create_directories(mods / "no manifest");
    WriteFile(mods / "loose file.txt", "x");
    const auto found = Scan(mods, {});
    CHECK(found.size() == 1);
}

TEST(Scan_NoFolder) {
    CHECK(Scan(fs::temp_directory_path() / "sspc_mods_tests" / "does not exist", {}).empty());
}

TEST(OkPluginLoads) {
    const FakeModule m = FakeModule::Make();
    SetTarget(m);
    const fs::path mods = NewModsDir("OkPluginLoads");
    AddMod(mods, "Ok", "ok_plugin");
    const LoadSummary s = LoadPlugins(m.base, m.size, Scan(mods, {}));
    CHECK(Same(s, 1, 1, 0, 1));
    CHECK(m.CallAdd(2, 3) == 105);
}

TEST(FailedPluginCommitsNothing) {
    const FakeModule m = FakeModule::Make();
    SetTarget(m);
    const fs::path mods = NewModsDir("FailedPluginCommitsNothing");
    AddMod(mods, "Fail", "fail_plugin");
    const LoadSummary s = LoadPlugins(m.base, m.size, Scan(mods, {}));
    CHECK(Same(s, 1, 0, 1, 0));
    CHECK(m.CallAdd(2, 3) == 5);
    CHECK(GetModuleHandleW((mods / "Fail" / "plugin.dll").c_str()) == nullptr);
}

TEST(IgnoredRefusalFailsTheLoad) {
    const FakeModule m = FakeModule::Make();
    SetTarget(m);
    const fs::path mods = NewModsDir("IgnoredRefusalFailsTheLoad");
    AddMod(mods, "Ignore", "ignore_plugin");
    const LoadSummary s = LoadPlugins(m.base, m.size, Scan(mods, {}));
    CHECK(Same(s, 1, 0, 1, 0));
    CHECK(m.CallAdd(2, 3) == 5);
    CHECK(GetModuleHandleW((mods / "Ignore" / "plugin.dll").c_str()) == nullptr);
}

TEST(FaultingPluginIsSkipped) {
    const FakeModule m = FakeModule::Make();
    SetTarget(m);
    const fs::path mods = NewModsDir("FaultingPluginIsSkipped");
    AddMod(mods, "A Fault", "fault_plugin");
    AddMod(mods, "B Ok", "ok_plugin");
    const LoadSummary s = LoadPlugins(m.base, m.size, Scan(mods, {}));
    CHECK(Same(s, 2, 1, 1, 1));
    CHECK(m.CallAdd(2, 3) == 105);
}

TEST(TooLateAfterLoad) {
    const FakeModule m = FakeModule::Make();
    SetTarget(m);
    const fs::path mods = NewModsDir("TooLateAfterLoad");
    AddMod(mods, "Late", "ok_plugin");
    CHECK(Same(LoadPlugins(m.base, m.size, Scan(mods, {})), 1, 1, 0, 1));
    const HMODULE dll = GetModuleHandleW((mods / "Late" / "plugin.dll").c_str());
    CHECK(dll != nullptr);
    if (dll != nullptr) {
        const auto later = reinterpret_cast<int (*)()>(GetProcAddress(dll, "try_hook_later"));
        CHECK(later != nullptr && later() == SSPC_E_TOO_LATE);
    }
}

TEST(DataOnlyModNeedsNoPlugin) {
    const FakeModule m = FakeModule::Make();
    const fs::path mods = NewModsDir("DataOnlyModNeedsNoPlugin");
    AddMod(mods, "Data", nullptr);
    CHECK(Same(LoadPlugins(m.base, m.size, Scan(mods, {})), 1, 0, 0, 0));
}

TEST(FrameCallbacksRun) {
    const FakeModule m = FakeModule::Make();
    SetTarget(m);
    const fs::path mods = NewModsDir("FrameCallbacksRun");
    AddMod(mods, "Frames", "ok_plugin");
    CHECK(Same(LoadPlugins(m.base, m.size, Scan(mods, {})), 1, 1, 0, 1));
    const HMODULE dll = GetModuleHandleW((mods / "Frames" / "plugin.dll").c_str());
    const auto frames = dll != nullptr ? reinterpret_cast<int (*)()>(GetProcAddress(dll, "frames")) : nullptr;
    CHECK(frames != nullptr);
    if (frames != nullptr) {
        CHECK(frames() == 0);
        SecondSon::Mods::RunFrameCallbacks();
        SecondSon::Mods::RunFrameCallbacks();
        CHECK(frames() == 2);
    }
}
