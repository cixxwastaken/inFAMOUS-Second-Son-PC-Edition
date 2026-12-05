#include "mods/ModManager.h"

#include <algorithm>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QVariantMap>

#include "settings/TomlDocument.h"
#include "system/FileUtils.h"

namespace Launcher {

namespace {

constexpr qint64 kMaxManifest = 1024 * 1024; // the runtime skips a larger mod.json
const QString kModsTable = QStringLiteral("Mods");

TomlDocument ReadToml(const QString& path, bool* ok = nullptr, QString* error = nullptr) {
    TomlDocument doc;
    QFile f(path);
    bool good = true;
    if (f.exists()) {
        good = f.open(QIODevice::ReadOnly) && doc.parse(f.readAll(), error);
        if (!good && error != nullptr && error->isEmpty()) *error = f.errorString();
    }
    if (ok != nullptr) *ok = good;
    return good ? doc : TomlDocument();
}

QStringList ToStrings(const QVariant& v) {
    QStringList out;
    for (const QVariant& item : v.toList()) {
        if (item.typeId() == QMetaType::QString) out << item.toString();
    }
    return out;
}

/// The checks of the runtime's mod.json reader (src/mods/mod_manifest.cpp), with the launcher's words.
QString CheckManifest(const QJsonObject& m, const QString& folder, bool ru, bool* hasPlugin) {
    *hasPlugin = false;
    if (m.value(QStringLiteral("game")).toString() != QLatin1String("iss")) {
        return ru ? QStringLiteral("mod.json: \"game\" не \"iss\" — мод для другой игры")
                  : QStringLiteral("mod.json: \"game\" is not \"iss\" (a mod for another game)");
    }
    if (m.value(QStringLiteral("name")).toString().isEmpty()) {
        return ru ? QStringLiteral("mod.json: нет \"name\"") : QStringLiteral("mod.json: no \"name\"");
    }
    const QString plugin = m.value(QStringLiteral("plugin")).toString();
    if (plugin.isEmpty()) return {};
    *hasPlugin = true;
    const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(plugin));
    if (QDir::isAbsolutePath(clean) || clean.startsWith(QLatin1String("..")) || clean.contains(u':')) {
        return ru ? QStringLiteral("mod.json: \"plugin\" выходит за папку мода")
                  : QStringLiteral("mod.json: \"plugin\" points outside the mod's folder");
    }
    if (m.value(QStringLiteral("api")).toInt(-1) != 1) {
        return ru ? QStringLiteral("mod.json: \"api\" не 1") : QStringLiteral("mod.json: \"api\" is not 1");
    }
    if (!QFileInfo(QDir(folder).filePath(clean)).isFile()) {
        return ru ? QStringLiteral("нет файла %1").arg(clean) : QStringLiteral("%1 is missing").arg(clean);
    }
    return {};
}

} // namespace

ModManager::ModManager(QObject* parent) : QObject(parent) {}

void ModManager::setGame(bool available, const QString& gameDir, const QString& productToml, const QString& userFile,
                         const QString& logFile) {
    available_ = available;
    gameDir_ = gameDir;
    productToml_ = productToml;
    userFile_ = userFile;
    logFile_ = logFile;
    mods_.clear();
    results_.clear();
    lastError_.clear();
    config_ = ModsConfig();
    emit changed();
}

void ModManager::setLocked(bool locked) {
    locked_ = locked;
    emit lockedChanged();
    if (!locked) refresh(); // the run's results are in the log now
}

QString ModManager::modsDir() const {
    return config_.dir.isEmpty() ? QString() : QDir::toNativeSeparators(config_.dir);
}

void ModManager::refresh() {
    mods_.clear();
    results_.clear();
    if (available_) {
        config_ = ReadConfig(productToml_, userFile_, gameDir_);
        mods_ = Scan(config_.dir, config_.disabled, ru_);
        QStringList names;
        for (const auto& m : mods_) names << m.name;
        QFile log(logFile_);
        if (!logFile_.isEmpty() && log.open(QIODevice::ReadOnly)) results_ = LastResults(log.readAll(), names);
    }
    emit changed();
}

QVariantList ModManager::modsVariant() const {
    QVariantList out;
    for (const auto& m : mods_) {
        const ModResult r = results_.value(m.name);
        out << QVariantMap{{QStringLiteral("folder"), m.folder},
                           {QStringLiteral("name"), m.name},
                           {QStringLiteral("version"), m.version},
                           {QStringLiteral("author"), m.author},
                           {QStringLiteral("description"), m.description},
                           {QStringLiteral("hasPlugin"), m.hasPlugin},
                           {QStringLiteral("enabled"), m.enabled},
                           {QStringLiteral("problem"), m.problem},
                           {QStringLiteral("result"), r.state},
                           {QStringLiteral("resultDetail"), r.detail}};
    }
    return out;
}

bool ModManager::write(bool enabled, const QStringList& disabled) {
    lastError_.clear();
    if (!available_) {
        lastError_ = ru_ ? QStringLiteral("Для этой игры модов нет.") : QStringLiteral("This game has no mod loader.");
    } else if (locked_) {
        lastError_ = ru_ ? QStringLiteral("Игра запущена: моды можно менять после её закрытия.")
                         : QStringLiteral("The game is running: mods can be changed once it is closed.");
    } else if (QString error; !WriteUserMods(userFile_, enabled, disabled, &error)) {
        lastError_ = error;
    }
    if (!lastError_.isEmpty()) {
        emit changed();
        return false;
    }
    refresh();
    return true;
}

bool ModManager::setModsEnabled(bool on) {
    return write(on, config_.disabled);
}

bool ModManager::setModEnabled(const QString& folder, bool on) {
    QStringList disabled;
    for (const QString& d : config_.disabled) {
        if (d.compare(folder, Qt::CaseInsensitive) != 0) disabled << d;
    }
    if (!on) disabled << folder;
    return write(config_.enabled, disabled);
}

void ModManager::openFolder() {
    if (!available_ || config_.dir.isEmpty()) return;
    QDir().mkpath(config_.dir);
    Files::Reveal(config_.dir);
}

ModsConfig ModManager::ReadConfig(const QString& productToml, const QString& userFile, const QString& gameDir) {
    ModsConfig c;
    QString dir = QStringLiteral("mods");
    const TomlDocument product = ReadToml(productToml);
    c.enabled = product.value(kModsTable, QStringLiteral("enabled"), true).toBool();
    dir = product.value(kModsTable, QStringLiteral("dir"), dir).toString();
    c.disabled = ToStrings(product.value(kModsTable, QStringLiteral("disabled")));
    // the user file overrides enabled and disabled (the runtime: app/main.cpp, the user settings' kept keys)
    const TomlDocument user = ReadToml(userFile);
    if (user.contains(kModsTable, QStringLiteral("enabled"))) {
        c.enabled = user.value(kModsTable, QStringLiteral("enabled")).toBool();
    }
    if (user.contains(kModsTable, QStringLiteral("disabled"))) {
        c.disabled = ToStrings(user.value(kModsTable, QStringLiteral("disabled")));
    }
    c.dir = QDir::isAbsolutePath(dir) ? QDir::cleanPath(dir) : QDir::cleanPath(QDir(gameDir).filePath(dir));
    return c;
}

QList<ModEntry> ModManager::Scan(const QString& modsDir, const QStringList& disabled, bool ru) {
    QList<ModEntry> out;
    const QDir dir(modsDir);
    if (modsDir.isEmpty() || !dir.exists()) return out;
    for (const QFileInfo& fi : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (Files::IsReparsePoint(fi.absoluteFilePath())) continue; // the runtime does not follow them
        ModEntry e;
        e.folder = fi.fileName();
        e.path = fi.absoluteFilePath();
        e.name = e.folder;
        e.enabled = std::none_of(disabled.begin(), disabled.end(), [&](const QString& d) {
            return d.compare(e.folder, Qt::CaseInsensitive) == 0;
        });
        const QFileInfo manifest(QDir(e.path).filePath(QStringLiteral("mod.json")));
        QFile f(manifest.absoluteFilePath());
        if (!manifest.isFile()) {
            e.problem = ru ? QStringLiteral("нет mod.json") : QStringLiteral("no mod.json");
        } else if (manifest.size() > kMaxManifest) {
            e.problem = ru ? QStringLiteral("mod.json больше 1 МБ") : QStringLiteral("mod.json is over 1 MB");
        } else if (!f.open(QIODevice::ReadOnly)) {
            e.problem = f.errorString();
        } else {
            QJsonParseError error{};
            const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &error);
            if (!doc.isObject()) {
                e.problem = ru ? QStringLiteral("mod.json не читается (%1)").arg(error.errorString())
                               : QStringLiteral("mod.json does not parse (%1)").arg(error.errorString());
            } else {
                const QJsonObject m = doc.object();
                if (const QString n = m.value(QStringLiteral("name")).toString(); !n.isEmpty()) e.name = n;
                e.version = m.value(QStringLiteral("version")).toString();
                e.author = m.value(QStringLiteral("author")).toString();
                e.description = m.value(QStringLiteral("description")).toString();
                e.problem = CheckManifest(m, e.path, ru, &e.hasPlugin);
            }
        }
        out << e;
    }
    std::sort(out.begin(), out.end(), [](const ModEntry& a, const ModEntry& b) {
        return a.folder.compare(b.folder, Qt::CaseInsensitive) < 0;
    });
    return out;
}

QHash<QString, ModResult> ModManager::LastResults(const QByteArray& log, const QStringList& names) {
    QHash<QString, ModResult> out;
    QHash<QString, QString> lastError; // name -> the plugin's last warning / error line
    // longest first: a line is the longest name it starts with ("Hello Hooks 1.0 ..." is not "Hello"'s, version "Hooks")
    QStringList byLength = names;
    std::sort(byLength.begin(), byLength.end(), [](const QString& a, const QString& b) { return a.size() > b.size(); });
    static const QRegularExpression kLine(QStringLiteral("\\[(Info|Warning|Error|Critical)\\] \\[Mods\\] \\(tid \\d+\\) (.*)$"));
    for (const QString& raw : QString::fromUtf8(log).split(u'\n')) {
        const auto m = kLine.match(raw.trimmed());
        if (!m.hasMatch()) continue;
        const QString level = m.captured(1);
        const QString text = m.captured(2);
        for (const QString& name : byLength) {
            // the plugin's own line: "[Name] ..."
            if (text.startsWith(u'[' + name + QStringLiteral("] "))) {
                if (level != QLatin1String("Info")) lastError[name] = text.mid(name.size() + 3);
                break;
            }
            // the loader's line: "mods: Name 1.0 by X: loaded, ..." / "mods: Name 1.0 (no plugin)" / "mods: Name: ..."
            const QString prefix = QStringLiteral("mods: ") + name;
            if (!text.startsWith(prefix)) continue;
            const QString rest = text.mid(prefix.size());
            if (!rest.startsWith(u' ') && !rest.startsWith(u':')) continue; // a longer name ("Hello" / "Hello Hooks")
            ModResult r;
            if (rest.contains(QLatin1String(": loaded, "))) {
                r.state = QStringLiteral("loaded");
                r.detail = rest.mid(rest.indexOf(QLatin1String(": loaded, ")) + 2);
            } else if (rest.endsWith(QLatin1String("(no plugin)"))) {
                r.state = QStringLiteral("data");
            } else if (rest.startsWith(u':') && (rest.contains(QLatin1String("not loaded")) ||
                                                 rest.contains(QLatin1String("skipped")))) {
                r.state = QStringLiteral("refused");
                r.detail = lastError.value(name, rest.mid(1).trimmed());
            } else {
                break; // (another of its lines, e.g. "turned off")
            }
            out[name] = r;
            break;
        }
    }
    return out;
}

bool ModManager::WriteUserMods(const QString& userFile, bool enabled, QStringList disabled, QString* error) {
    bool ok = true;
    QString why;
    TomlDocument doc = ReadToml(userFile, &ok, &why);
    if (!ok) {
        if (error) *error = QStringLiteral("%1: %2 (not written)").arg(QDir::toNativeSeparators(userFile), why);
        return false;
    }
    if (!QFileInfo::exists(userFile)) {
        doc.parse(QByteArrayLiteral("# user settings, written by the PC settings (the game's Settings screen) and by "
                                    "inFAMOUS PC Launcher.\n"));
    }
    disabled.removeDuplicates();
    std::sort(disabled.begin(), disabled.end(), [](const QString& a, const QString& b) {
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });
    doc.set(kModsTable, QStringLiteral("enabled"), enabled);
    doc.set(kModsTable, QStringLiteral("disabled"), QVariant(QVariantList(disabled.begin(), disabled.end())));
    const QByteArray text = doc.toUtf8();
    TomlDocument check;
    if (!check.parse(text, &why)) {
        if (error) *error = QStringLiteral("internal: the text does not parse (%1); nothing was written").arg(why);
        return false;
    }
    QDir().mkpath(QFileInfo(userFile).absolutePath());
    return Files::WriteAtomic(userFile, text, error);
}

} // namespace Launcher
