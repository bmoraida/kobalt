#include "associations.h"
#include "publication/book_provider.h"
#include "support/main_thread.h"
#include <QMap>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace kobalt::pocketbook {
namespace {
bool replaceFile(const QString &path, const QByteArray &contents)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size()
            && file.commit();
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

// InkView reads 127 bytes at a time and splits at the first four colons.
// The icon can spill into another read. Moving a chunk with four more
// colons could change which other file types the firmware recognizes.
bool editableEntry(QByteArrayView line)
{
    constexpr int chunk = 127;
    return line.left(chunk).count(':') >= 4
            && (line.size() <= chunk || line.sliced(chunk).count(':') < 4) && !line.contains('\0');
}

// InkView returns the program field verbatim. Finish must still rewrite
// a padded name or a leading comma before reporting Kobalt as the default.
bool kobaltFirst(const QByteArray &field)
{
    return field == "kobalt.app" || field.startsWith("kobalt.app,");
}

QList<QByteArray> programs(const QByteArray &field)
{
    auto readers = field.split(',');
    for (auto &reader : readers)
        reader = reader.trimmed();
    readers.removeAll(QByteArray());
    return readers;
}

const QStringList &bookExtensions()
{
    static const auto extensions = BookProviders::builtIn().extensions();
    return extensions;
}

struct Handlers
{
    QList<QByteArray> lines;
    QMap<QString, int> rows;

    bool load(const QString &path)
    {
        rows.clear();
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return false;
        lines = file.readAll().split('\n');
        if (file.error() != QFile::NoError)
            return false;
        for (int i = 0; i < lines.size(); ++i) {
            const auto &line = lines[i];
            const auto extension = QString::fromLatin1(line.left(line.indexOf(':')).toLower());
            if (!bookExtensions().contains(extension))
                continue;
            if (rows.contains(extension) || !editableEntry(line))
                return false;
            const auto fields = line.split(':');
            if (fields[2].toInt() != 1 || programs(fields[3]).isEmpty())
                return false;
            rows.insert(extension, i);
        }
        return true;
    }
};
} // namespace

bool supportsBookFile(const QString &name)
{
    return !name.startsWith('.') && !name.contains('/')
            && bookExtensions().contains(bookSuffix(name), Qt::CaseInsensitive);
}

QString associationRecord()
{
    const QString installed =
            QStringLiteral("/mnt/ext1/applications/kobalt/installation/associations.json");
    // A website installation owns its file manifest and backups. A manual
    // installation needs only the previous readers.
    return QFileInfo::exists(installed)
            ? installed
            : QStringLiteral("/mnt/ext1/applications/kobalt/installation/reader-associations.json");
}

bool hasPriorProfile(const QString &profile)
{
    return QFileInfo::exists(profile + "/config") || QFileInfo::exists(profile + "/.reader-build")
            || QFileInfo::exists(profile + "/diagnostics");
}

bool takeIntegrationOffer(const QString &profile, bool firstLauncherStart,
                          const QString &extensionsPath, const QString &recordPath)
{
    // Count direct book opens too. Consume the offer before showing any UI,
    // including when the user dismisses it without saving either preference.
    QFile marker(profile + "/.launcher-started");
    if (!marker.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return false;
    return firstLauncherStart && !QFileInfo::exists(recordPath) && !isDefaultReader(extensionsPath);
}

bool isDefaultReader(const QString &extensionsPath)
{
    Handlers handlers;
    if (!handlers.load(extensionsPath))
        return false;
    // A previous installation may have registered only EPUB. Keep Restore
    // available until the last default has been restored.
    for (int row : handlers.rows)
        if (kobaltFirst(handlers.lines[row].split(':')[3]))
            return true;
    return false;
}

bool setDefaultReader(const QString &extensionsPath, const QString &recordPath, bool enabled,
                      const QString &firmwarePath)
{
    mainthread::blocking("PocketBook book associations");
    Handlers handlers;
    if (QFileInfo::exists(extensionsPath) && !handlers.load(extensionsPath))
        return false;
    Handlers firmware;
    const bool haveFirmware = firmware.load(firmwarePath);
    if (enabled && haveFirmware) {
        // Only register formats the device actually defines. A compound
        // extension such as fb2.zip never grants ownership of generic ZIPs.
        for (const auto &ext : bookExtensions()) {
            if (handlers.rows.contains(ext) || !firmware.rows.contains(ext))
                continue;
            if (!handlers.lines.isEmpty() && handlers.lines.last().isEmpty())
                handlers.lines.removeLast();
            handlers.rows.insert(ext, handlers.lines.size());
            handlers.lines.append(firmware.lines[firmware.rows.value(ext)]);
            handlers.lines.append(QByteArray());
        }
    }
    if (handlers.rows.isEmpty())
        return false;
    const bool registered = QFileInfo::exists(recordPath);
    auto original = QJsonDocument::fromJson(readFile(recordPath)).object();
    const bool installing = original.value("phase") == "installing";
    if (registered
        && (original.value("schema").toInt() != 1
            || (!installing && original.value("phase") != "installed")
            || !original.value("previous").isObject()))
        return false;
    // The website copies the book launcher late in the install. A manual copy
    // can supply it without finishing the website's transaction. Keep its phase.
    bool launcherAvailable = true;
    if (installing) {
        const QFileInfo launcher(QFileInfo(extensionsPath).dir(), "../bin/kobalt.app");
        launcherAvailable = launcher.isFile() && launcher.size() > 0;
        if (enabled && !launcherAvailable)
            return false;
    }
    if (!registered)
        original = { { "schema", 1 }, { "phase", "installed" } };
    auto previous = original.value("previous").toObject();
    for (int i : handlers.rows) {
        auto fields = handlers.lines[i].split(':');
        auto readers = programs(fields[3]);
        const auto ext = QString::fromLatin1(fields[0].toLower());
        auto saved = previous.value(ext).toString().toUtf8().trimmed();
        const bool current = kobaltFirst(fields[3]);
        if (!enabled && !readers.contains("kobalt.app"))
            continue;
        readers.removeAll("kobalt.app");
        if (readers.isEmpty()) {
            // A manually copied override may list only Kobalt.
            if (!haveFirmware)
                return false;
            const int index = firmware.rows.value(ext, -1);
            if (index < 0)
                return false;
            readers = programs(firmware.lines[index].split(':')[3]);
            readers.removeAll("kobalt.app");
            if (readers.isEmpty())
                return false;
        }
        if (previous.contains(ext) && saved.isEmpty())
            return false;
        if (!previous.contains(ext) || (enabled && !current)) {
            saved = readers.first();
            previous.insert(ext, QString::fromUtf8(saved));
        }
        if (saved == "kobalt.app")
            return false;
        if (enabled) {
            readers.prepend("kobalt.app");
        } else {
            if (current) {
                if (!readers.contains(saved))
                    return false;
                readers.removeAll(saved);
                readers.prepend(saved);
            }
            if (launcherAvailable)
                readers.append("kobalt.app");
        }
        // Leave the entire icon suffix intact. Adding a newline here can
        // activate a previously ignored reader for a different file type.
        fields[3] = readers.join(',');
        handlers.lines[i] = fields.join(':');
        if (!editableEntry(handlers.lines[i]))
            return false;
    }
    if (previous != original.value("previous").toObject()) {
        auto updated = original;
        updated.insert("previous", previous);
        if (!QDir().mkpath(QFileInfo(recordPath).absolutePath())
            || !replaceFile(recordPath, QJsonDocument(updated).toJson()))
            return false;
    }
    return replaceFile(extensionsPath, handlers.lines.join('\n'));
}

IntegrationResult selectIntegration(IntegrationChoices before, IntegrationChoices after,
                                    const std::function<bool(bool)> &saveLibrary,
                                    const QString &extensionsPath, const QString &recordPath,
                                    const QString &firmwarePath)
{
    const bool libraryChanged = before.showLibrary != after.showLibrary;
    if (libraryChanged && !saveLibrary(after.showLibrary))
        return IntegrationResult::PreferencesError;
    // A Library-only change must leave even a partial association alone.
    if (before.automatic == after.automatic
        || setDefaultReader(extensionsPath, recordPath, after.automatic, firmwarePath))
        return IntegrationResult::Saved;
    if (libraryChanged && !saveLibrary(before.showLibrary))
        return IntegrationResult::RestoreError;
    return IntegrationResult::AssociationError;
}
} // namespace kobalt::pocketbook
