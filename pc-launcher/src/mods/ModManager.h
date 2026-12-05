// inFAMOUS PC Launcher — the game's mods as its mod loader sees them (the runtime's src/mods, sdk/README.md):
// <game>\mods\<Mod>\mod.json (+ plugin.dll), loaded in folder-name order. The launcher lists them, turns them on and
// off and shows each one's result from the game's last log. The switches are the [Mods] keys of the user settings file
// (%LOCALAPPDATA%\<product>\settings.toml): `enabled` and `disabled` (folder names), which override the same keys of
// <product>.toml; nothing in the game folder is written except the mods folder the user asks to open.
#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>

namespace Launcher {

struct ModEntry {
    QString folder;            // its folder's name (what [Mods] disabled lists)
    QString path;              // the folder
    QString name;              // mod.json "name" (the folder's name when there is none)
    QString version, author, description;
    bool hasPlugin = false;    // mod.json names a plugin
    bool enabled = true;       // not in [Mods] disabled
    QString problem;           // why the runtime will skip it ("" = none): no or bad mod.json, missing plugin, ...
};

/// The effective [Mods] settings: the user file over <product>.toml over the runtime's defaults.
struct ModsConfig {
    bool enabled = true;
    QString dir;               // absolute
    QStringList disabled;
};

/// A mod's line in the game's last log.
struct ModResult {
    QString state;             // "loaded" | "data" (no plugin) | "refused"
    QString detail;            // the log's words (refused: the plugin's own error line when there is one)
};

class ModManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool modsEnabled READ modsEnabled NOTIFY changed)
    Q_PROPERTY(QVariantList mods READ modsVariant NOTIFY changed)
    Q_PROPERTY(QString modsDir READ modsDir NOTIFY changed)
    Q_PROPERTY(bool locked READ locked NOTIFY lockedChanged)
    Q_PROPERTY(bool hasResults READ hasResults NOTIFY changed)
    Q_PROPERTY(QString lastError READ lastError NOTIFY changed)

public:
    explicit ModManager(QObject* parent = nullptr);

    /// `available`: the game has a mod loader (GameCaps::Mods). `productToml`: <game>\<product>.toml; `userFile`:
    /// the user settings file; `logFile`: the game's log (its last run).
    void setGame(bool available, const QString& gameDir, const QString& productToml, const QString& userFile,
                 const QString& logFile);
    void setRussian(bool ru) { ru_ = ru; }
    void setLocked(bool locked); // the game is running: nothing is written

    bool available() const { return available_; }
    bool modsEnabled() const { return config_.enabled; }
    QList<ModEntry> mods() const { return mods_; }
    QVariantList modsVariant() const;
    QString modsDir() const;
    bool locked() const { return locked_; }
    bool hasResults() const { return !results_.isEmpty(); }
    QString lastError() const { return lastError_; }

    Q_INVOKABLE void refresh();
    /// Writes [Mods] enabled; false (lastError) when locked, unavailable or the file cannot be written.
    Q_INVOKABLE bool setModsEnabled(bool on);
    /// Adds the folder to [Mods] disabled or removes it from the list.
    Q_INVOKABLE bool setModEnabled(const QString& folder, bool on);
    /// Opens the mods folder in Explorer (made first when it is not there).
    Q_INVOKABLE void openFolder();

    // ---- the parts (tests)
    static ModsConfig ReadConfig(const QString& productToml, const QString& userFile, const QString& gameDir);
    static QList<ModEntry> Scan(const QString& modsDir, const QStringList& disabled, bool ru = false);
    /// The last result of each of `names` in the log's text (names without a line are left out).
    static QHash<QString, ModResult> LastResults(const QByteArray& log, const QStringList& names);
    /// Sets [Mods] enabled and disabled in the user file (made when missing), keeping the rest of it; false + error
    /// (the file untouched) when it does not parse or cannot be written.
    static bool WriteUserMods(const QString& userFile, bool enabled, QStringList disabled, QString* error);

signals:
    void changed();
    void lockedChanged();

private:
    bool write(bool enabled, const QStringList& disabled);

    bool available_ = false;
    bool ru_ = false;
    bool locked_ = false;
    QString gameDir_, productToml_, userFile_, logFile_;
    ModsConfig config_;
    QList<ModEntry> mods_;
    QHash<QString, ModResult> results_;
    QString lastError_;
};

} // namespace Launcher
