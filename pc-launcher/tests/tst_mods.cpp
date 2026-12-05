// Mods (ModManager): the mods folder as the runtime's mod loader sees it (src/mods in the runtime), the [Mods] switches
// written to the user settings file, and each mod's result from the game's last log.
#include <QTemporaryDir>
#include <QtTest>

#include "fixtures.h"
#include "mods/ModManager.h"
#include "settings/TomlDocument.h"

using namespace Launcher;

namespace {

QByteArray Manifest(const QString& name, const QString& plugin = QStringLiteral("plugin.dll"), int api = 1,
                    const QString& game = QStringLiteral("iss")) {
    QString json = QStringLiteral("{\n  \"name\": \"%1\",\n  \"version\": \"1.0\",\n  \"author\": \"someone\",\n"
                                  "  \"description\": \"what %1 does\",\n  \"game\": \"%2\"")
                       .arg(name, game);
    if (!plugin.isEmpty()) json += QStringLiteral(",\n  \"plugin\": \"%1\",\n  \"api\": %2").arg(plugin).arg(api);
    return (json + QStringLiteral("\n}\n")).toUtf8();
}

const ModEntry* Find(const QList<ModEntry>& list, const QString& folder) {
    for (const auto& m : list) {
        if (m.folder == folder) return &m;
    }
    return nullptr;
}

} // namespace

class TstMods : public QObject {
    Q_OBJECT

    QTemporaryDir tmp_;
    QString mods() { return tmp_.filePath("game/mods"); }
    QString product() { return tmp_.filePath("game/SecondSonPC.toml"); }
    QString user() { return tmp_.filePath("local/SecondSonPC/settings.toml"); }

private slots:
    void initTestCase() {
        QVERIFY(tmp_.isValid());
        QVERIFY(Fixture::Write(mods() + "/Hello Hooks/mod.json", Manifest("Hello Hooks")));
        QVERIFY(Fixture::Write(mods() + "/Hello Hooks/plugin.dll", "MZ"));
        QVERIFY(Fixture::Write(mods() + "/b textures/mod.json", Manifest("B Textures", QString())));
        QVERIFY(Fixture::Write(mods() + "/Laser Beam/mod.json", Manifest("Laser Beam")));        // no plugin.dll
        QVERIFY(Fixture::Write(mods() + "/Broken/mod.json", "{ \"name\": "));                    // not JSON
        QVERIFY(Fixture::Write(mods() + "/Other Game/mod.json", Manifest("Other", QString(), 1, "if2")));
        QVERIFY(Fixture::Write(mods() + "/Escape/mod.json", Manifest("Escape", "../../evil.dll")));
        QVERIFY(QDir().mkpath(mods() + "/Empty Folder"));                                         // no mod.json
        QVERIFY(Fixture::Write(mods() + "/stray.txt", "not a mod"));
    }

    void scanListsFoldersInNameOrder() {
        const auto list = ModManager::Scan(mods(), {});
        QStringList folders;
        for (const auto& m : list) folders << m.folder;
        // folders only (stray.txt is not one), case-insensitive name order as the runtime loads them
        QCOMPARE(folders, QStringList({"b textures", "Broken", "Empty Folder", "Escape", "Hello Hooks", "Laser Beam",
                                       "Other Game"}));
    }

    void scanReadsManifests() {
        const auto list = ModManager::Scan(mods(), {});
        const ModEntry* hello = Find(list, "Hello Hooks");
        QVERIFY(hello);
        QCOMPARE(hello->name, QStringLiteral("Hello Hooks"));
        QCOMPARE(hello->version, QStringLiteral("1.0"));
        QCOMPARE(hello->author, QStringLiteral("someone"));
        QCOMPARE(hello->description, QStringLiteral("what Hello Hooks does"));
        QVERIFY(hello->hasPlugin);
        QVERIFY(hello->problem.isEmpty());
        QVERIFY(hello->enabled);

        const ModEntry* data = Find(list, "b textures");
        QVERIFY(data && !data->hasPlugin && data->problem.isEmpty());
    }

    void scanReportsProblems() {
        const auto list = ModManager::Scan(mods(), {});
        for (const char* folder : {"Laser Beam", "Broken", "Other Game", "Escape", "Empty Folder"}) {
            const ModEntry* m = Find(list, QString::fromLatin1(folder));
            QVERIFY2(m, folder);
            QVERIFY2(!m->problem.isEmpty(), folder);
        }
        QVERIFY(Find(list, "Laser Beam")->problem.contains(QStringLiteral("plugin.dll")));
        QVERIFY(Find(list, "Other Game")->problem.contains(QStringLiteral("game")));
        // a broken manifest still lists the folder, named by it
        QCOMPARE(Find(list, "Broken")->name, QStringLiteral("Broken"));
    }

    void scanMarksDisabledCaseInsensitively() {
        const auto list = ModManager::Scan(mods(), {QStringLiteral("hello hooks")});
        QVERIFY(!Find(list, "Hello Hooks")->enabled);
        QVERIFY(Find(list, "Laser Beam")->enabled);
    }

    void scanOfAMissingFolderIsEmpty() {
        QVERIFY(ModManager::Scan(tmp_.filePath("nowhere"), {}).isEmpty());
    }

    void configDefaultsWithoutFiles() {
        const ModsConfig c = ModManager::ReadConfig(tmp_.filePath("none.toml"), tmp_.filePath("none2.toml"),
                                                    tmp_.filePath("game"));
        QVERIFY(c.enabled);
        QVERIFY(c.disabled.isEmpty());
        QCOMPARE(QDir::cleanPath(c.dir), QDir::cleanPath(mods()));
    }

    void configUserFileWinsOverProductFile() {
        QVERIFY(Fixture::Write(product(), "# product\n[Mods]\nenabled = true\ndir = \"mods\"\ndisabled = [\"Laser Beam\"]\n"));
        ModsConfig c = ModManager::ReadConfig(product(), user(), tmp_.filePath("game"));
        QVERIFY(c.enabled);
        QCOMPARE(c.disabled, QStringList({"Laser Beam"}));

        QVERIFY(Fixture::Write(user(), "[Mods]\nenabled = false\ndisabled = []\n"));
        c = ModManager::ReadConfig(product(), user(), tmp_.filePath("game"));
        QVERIFY(!c.enabled);
        QVERIFY(c.disabled.isEmpty());
        QFile::remove(user());
    }

    void writeSwitchesKeepsTheRestOfTheUserFile() {
        QVERIFY(Fixture::Write(user(), "# my settings\n[Display]\nfov = 90 # wide\n"));
        QString error;
        QVERIFY2(ModManager::WriteUserMods(user(), false, {"Laser Beam", "Hello Hooks"}, &error), qPrintable(error));
        TomlDocument doc;
        QVERIFY(doc.parse(Fixture::Read(user())));
        QCOMPARE(doc.value("Mods", "enabled").toBool(), false);
        QCOMPARE(doc.value("Mods", "disabled").toStringList(), QStringList({"Hello Hooks", "Laser Beam"}));
        QCOMPARE(doc.value("Display", "fov").toLongLong(), 90);
        const QByteArray text = Fixture::Read(user());
        QVERIFY(text.contains("# my settings"));
        QVERIFY(text.contains("# wide"));

        // and what was written is what is read back
        const ModsConfig c = ModManager::ReadConfig(product(), user(), tmp_.filePath("game"));
        QVERIFY(!c.enabled);
        QCOMPARE(c.disabled, QStringList({"Hello Hooks", "Laser Beam"}));
    }

    void writeCreatesTheUserFile() {
        const QString fresh = tmp_.filePath("fresh/SecondSonPC/settings.toml");
        QString error;
        QVERIFY2(ModManager::WriteUserMods(fresh, true, {}, &error), qPrintable(error));
        TomlDocument doc;
        QVERIFY(doc.parse(Fixture::Read(fresh)));
        QCOMPARE(doc.value("Mods", "enabled").toBool(), true);
        QVERIFY(doc.contains("Mods", "disabled"));
    }

    void writeRefusesADamagedUserFile() {
        const QString bad = tmp_.filePath("bad/settings.toml");
        QVERIFY(Fixture::Write(bad, "[Mods\nenabled = = true\n"));
        QString error;
        QVERIFY(!ModManager::WriteUserMods(bad, false, {}, &error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(Fixture::Read(bad), QByteArray("[Mods\nenabled = = true\n")); // untouched
    }

    void lastResultsFromTheLog() {
        const QByteArray log =
            "[15:34:13.900] [Info] [Mods] (tid 1) mods: Broken: mod.json, byte 12: a value, skipped\n"
            "[15:34:13.920] [Error] [Mods] (tid 1) [Laser Beam] eboot+0x14d6f0 (1427 bytes): hash 0x1, expected 0x2 "
            "(another game version)\n"
            "[15:34:13.921] [Warning] [Mods] (tid 1) mods: Laser Beam: sspc_plugin_load returned 1, not loaded\n"
            "[15:34:13.925] [Info] [Mods] (tid 1) [Hello Hooks] hello_hooks: hooks asked for on the camera integrator\n"
            "[15:34:13.925] [Info] [Mods] (tid 1) mods: Hello Hooks 1.0 by someone: loaded, 2 hook(s), 1 frame "
            "callback(s)\n"
            "[15:34:13.926] [Info] [Mods] (tid 1) mods: B Textures 1.0 (no plugin)\n"
            "[15:34:13.927] [Info] [Mods] (tid 1) mods: 3 found, 1 loaded, 1 refused, 2 hooks\n";
        const auto results = ModManager::LastResults(log, {"Hello Hooks", "Laser Beam", "B Textures", "Hello"});
        QCOMPARE(results.value("Hello Hooks").state, QStringLiteral("loaded"));
        QVERIFY(results.value("Hello Hooks").detail.contains(QStringLiteral("2 hook(s)")));
        QCOMPARE(results.value("B Textures").state, QStringLiteral("data"));
        QCOMPARE(results.value("Laser Beam").state, QStringLiteral("refused"));
        // the plugin's own error line says why
        QVERIFY(results.value("Laser Beam").detail.contains(QStringLiteral("another game version")));
        // a name that is only a prefix of another mod's ("Hello" / "Hello Hooks") has no result
        QVERIFY(!results.contains("Hello"));
    }

    void lastResultsCrashAndMissingPlugin() {
        const QByteArray log =
            "[1] [Error] [Mods] (tid 1) mods: A: crashed while loading (exception 0xc0000005), not loaded\n"
            "[2] [Warning] [Mods] (tid 1) mods: B: C:\\g\\mods\\B\\plugin.dll not found, not loaded\n";
        const auto results = ModManager::LastResults(log, {"A", "B", "C"});
        QCOMPARE(results.value("A").state, QStringLiteral("refused"));
        QVERIFY(results.value("A").detail.contains(QStringLiteral("crashed")));
        QCOMPARE(results.value("B").state, QStringLiteral("refused"));
        QVERIFY(!results.contains("C"));
    }

    void managerTogglesAndLocks() {
        QVERIFY(Fixture::Write(product(), "[Mods]\nenabled = true\ndisabled = []\n"));
        QFile::remove(user());
        ModManager m;
        m.setGame(true, tmp_.filePath("game"), product(), user(), tmp_.filePath("game/logs/SecondSonPC.log"));
        m.refresh();
        QVERIFY(m.available());
        QVERIFY(m.modsEnabled());
        QCOMPARE(m.mods().size(), 7);

        QVERIFY(m.setModEnabled("Hello Hooks", false));
        QCOMPARE(ModManager::ReadConfig(product(), user(), tmp_.filePath("game")).disabled, QStringList({"Hello Hooks"}));
        QVERIFY(m.setModEnabled("Hello Hooks", true));
        QVERIFY(ModManager::ReadConfig(product(), user(), tmp_.filePath("game")).disabled.isEmpty());

        QVERIFY(m.setModsEnabled(false));
        QVERIFY(!m.modsEnabled());
        QVERIFY(!ModManager::ReadConfig(product(), user(), tmp_.filePath("game")).enabled);

        // the game is running: nothing is written
        m.setLocked(true);
        const QByteArray before = Fixture::Read(user());
        QVERIFY(!m.setModsEnabled(true));
        QVERIFY(!m.setModEnabled("Laser Beam", false));
        QCOMPARE(Fixture::Read(user()), before);
    }

    void managerUnavailableForOtherGames() {
        ModManager m;
        m.setGame(false, tmp_.filePath("game"), product(), user(), QString());
        m.refresh();
        QVERIFY(!m.available());
        QVERIFY(m.mods().isEmpty());
        QVERIFY(!m.setModsEnabled(false));
    }
};

QTEST_GUILESS_MAIN(TstMods)
#include "tst_mods.moc"
