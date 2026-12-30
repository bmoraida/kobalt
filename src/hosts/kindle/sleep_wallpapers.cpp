#include "sleep_wallpapers.h"
#include "storage/reader_storage.h"
#include "storage/record_writer.h"
#include "storage/sleep_snapshot.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QThreadPool>
#include <exception>

namespace kobalt::kindle {
namespace {
const auto folderKey = QStringLiteral("sleep_wallpaper_folder");

storage::RecordWriter &wallpaperWriter()
{
    static auto *writer = new storage::RecordWriter(storage::RecordWriter::Delivery::All);
    return *writer;
}

bool supported(const QJsonObject &object)
{
    return (!object.contains(QStringLiteral("schema"))
            || object.value(QStringLiteral("schema")) == QJsonValue(1))
            && (!object.contains(folderKey) || object.value(folderKey).isString());
}
} // namespace

SleepWallpapers::SleepWallpapers(QString settingsPath, QString defaultFolder, QObject *parent)
    : QObject(parent), settingsPath(std::move(settingsPath))
{
    folder_ = readFolder(this->settingsPath);
    if (folder_.isEmpty())
        folder_ = std::move(defaultFolder);
}

QString SleepWallpapers::readFolder(const QString &settingsPath)
{
    const auto saved = storage::readJsonFile(settingsPath, 64 * 1024);
    if (saved.status != storage::ReadStatus::Ok || !supported(saved.object))
        return {};
    return saved.object.value(folderKey).toString();
}

bool SleepWallpapers::writeFolder(const QString &settingsPath, const QString &folder)
{
    const auto saved = storage::readJsonFile(settingsPath, 64 * 1024);
    if (saved.status != storage::ReadStatus::Missing
        && (saved.status != storage::ReadStatus::Ok || !supported(saved.object)))
        return false;
    auto settings = saved.object;
    settings[QStringLiteral("schema")] = 1;
    settings[folderKey] = folder;
    return storage::writeFileAtomically(settingsPath,
                                        QJsonDocument(settings).toJson(QJsonDocument::Indented),
                                        "kindle-save-wallpaper-folder");
}

void SleepWallpapers::setFolder(const QString &folder)
{
    if (folder.isEmpty() || (folder == folder_ && !folderUnsaved))
        return;
    folder_ = folder;
    folderUnsaved = true;
    const auto saveId = ++saveGeneration;
    const QPointer<SleepWallpapers> guard(this);
    try {
        wallpaperWriter().post([path = settingsPath, folder] { return writeFolder(path, folder); },
                               [guard, saveId](bool saved) {
                                   auto *app = QCoreApplication::instance();
                                   if (app)
                                       QMetaObject::invokeMethod(
                                               app,
                                               [guard, saveId, saved] {
                                                   if (!guard || saveId != guard->saveGeneration)
                                                       return;
                                                   guard->folderUnsaved = !saved;
                                                   if (!saved)
                                                       emit guard->saveFailed();
                                               },
                                               Qt::QueuedConnection);
                               });
    } catch (const std::exception &) {
        emit saveFailed();
        if (!guard)
            return;
    }
    if (lastScreen.isValid())
        prepare(lastScreen, lastGrayscale);
}

void SleepWallpapers::prepare(QSize screen, bool grayscale)
{
    lastScreen = screen;
    lastGrayscale = grayscale;
    const auto id = ++generation;
    QThreadPool::globalInstance()->start([guard = QPointer<SleepWallpapers>(this), id,
                                          directories = directories(), screen, grayscale] {
        auto image = storage::loadSleepWallpaper(directories, {}, screen);
        if (!image.isNull()) {
            // Fill the screen and crop the longer side, as the reader's wallpaper does.
            image = image.scaled(screen, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
            image = image.copy(QRect(QPoint((image.width() - screen.width()) / 2,
                                            (image.height() - screen.height()) / 2),
                                     screen));
            image = image.convertToFormat(grayscale ? QImage::Format_Grayscale8
                                                    : QImage::Format_RGB32);
        }
        QMetaObject::invokeMethod(
                QCoreApplication::instance(),
                [guard, id, image = std::move(image)]() mutable {
                    if (!guard || guard->generation != id)
                        return;
                    guard->delivered = id;
                    guard->image_ = std::move(image);
                    emit guard->prepared();
                },
                Qt::QueuedConnection);
    });
}
} // namespace kobalt::kindle
