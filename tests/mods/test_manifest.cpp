// SecondSonPC — mod.json reader tests (src/mods/mod_manifest.h).
#include "mods/mod_manifest.h"
#include "test_main.h"

using SecondSon::Mods::ParseManifest;

namespace {
const std::filesystem::path kFolder = L"C:\\game\\mods\\Laser Beam";
}

TEST(Manifest_Valid) {
    std::string error;
    const auto m = ParseManifest(
        R"({"game":"iss","name":"Laser Beam","author":"a","version":"0.1","plugin":"plugin.dll","api":1})", kFolder,
        error);
    CHECK(m.has_value());
    if (m) {
        CHECK(m->game == "iss");
        CHECK(m->name == "Laser Beam");
        CHECK(m->author == "a");
        CHECK(m->version == "0.1");
        CHECK(m->plugin == kFolder / "plugin.dll");
        CHECK(m->api == 1);
    }
}

TEST(Manifest_NoPlugin) {
    std::string error;
    const auto m = ParseManifest(R"({"game":"iss","name":"Data Only"})", kFolder, error);
    CHECK(m.has_value());
    if (m) {
        CHECK(m->plugin.empty());
    }
}

TEST(Manifest_WrongGame) {
    std::string error;
    const auto m = ParseManifest(R"({"game":"inf2","name":"Red Jacket","plugin":"p.dll","api":1})", kFolder, error);
    CHECK(!m.has_value());
    CHECK(error.find("iss") != std::string::npos);
}

TEST(Manifest_PluginEscapes) {
    std::string error;
    CHECK(!ParseManifest(R"({"game":"iss","name":"n","plugin":"..\\x.dll","api":1})", kFolder, error));
    CHECK(!ParseManifest(R"({"game":"iss","name":"n","plugin":"C:\\x.dll","api":1})", kFolder, error));
    CHECK(!ParseManifest(R"({"game":"iss","name":"n","plugin":"sub/../../x.dll","api":1})", kFolder, error));
    CHECK(ParseManifest(R"({"game":"iss","name":"n","plugin":"bin/plugin.dll","api":1})", kFolder, error));
}

TEST(Manifest_WrongApi) {
    std::string error;
    CHECK(!ParseManifest(R"({"game":"iss","name":"n","plugin":"p.dll","api":2})", kFolder, error));
    CHECK(error.find("api") != std::string::npos);
    error.clear();
    CHECK(!ParseManifest(R"({"game":"iss","name":"n","plugin":"p.dll"})", kFolder, error));
    CHECK(error.find("api") != std::string::npos);
}

TEST(Manifest_BadJson) {
    std::string error;
    CHECK(!ParseManifest(R"({"game":"iss",)", kFolder, error));
    CHECK(!error.empty());
    CHECK(!ParseManifest(R"(["game"])", kFolder, error));
    CHECK(!ParseManifest(R"({"game":"iss","name":"n"} trailing)", kFolder, error));
}

TEST(Manifest_NestedSkipped) {
    std::string error;
    const auto m = ParseManifest(
        R"({"game":"iss","name":"n","karma_levels":{"Hero":"x","List":[1,2,{"a":[]}]},"live":true,"x":null,"api":1})",
        kFolder, error);
    CHECK(m.has_value());
}

TEST(Manifest_MissingName) {
    std::string error;
    CHECK(!ParseManifest(R"({"game":"iss"})", kFolder, error));
    CHECK(error.find("name") != std::string::npos);
}

TEST(Manifest_Escapes) {
    std::string error;
    const auto m = ParseManifest("{\"game\":\"iss\",\"name\":\"A \\\"q\\\" \\u00e9\\n\"}", kFolder, error);
    CHECK(m.has_value());
    if (m) {
        CHECK(m->name == "A \"q\" \xC3\xA9\n");
    }
}
