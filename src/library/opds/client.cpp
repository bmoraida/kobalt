#include "client.h"
#include "publication/zip_resource.h"
#include "support/main_thread.h"
#include <QImageReader>
#include <QBuffer>
#include <QByteArray>
#include <QCoreApplication>
#include <QEventLoop>
#include <QPointer>
#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkProxy>
#include <QRunnable>
#include <QTemporaryFile>
#include <QThreadPool>
#include <QTimer>
#include <atomic>
#include <webp/decode.h>

namespace kobalt::opds {
namespace {
// Refuse oversized books while streaming them to storage.
constexpr qint64 maxDownloadBytes = 200LL * 1024 * 1024;
constexpr qint64 maxFeedBytes = 8LL * 1024 * 1024;
constexpr int transferTimeoutMilliseconds = 60000;

// Abort before Qt's reply buffer can grow without limit when the server does
// not send a reliable Content-Length header.
void limitReply(QNetworkReply *reply, qint64 maximum)
{
    const auto check = [reply, maximum] {
        if (reply->header(QNetworkRequest::ContentLengthHeader).toLongLong() > maximum
            || reply->bytesAvailable() > maximum) {
            reply->setProperty("kobalt.opdsTooLarge", true);
            reply->abort();
        }
    };
    QObject::connect(reply, &QNetworkReply::metaDataChanged, reply, check);
    QObject::connect(reply, &QNetworkReply::readyRead, reply, check);
}

QString describe(QNetworkReply *reply)
{
    if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 401)
        return QStringLiteral("The server rejected the username or password.");
    return reply->errorString();
}

// Storyteller sends WebP covers, which not every device's Qt can read.
QImage decodeCover(QByteArray bytes)
{
    const auto fits = [](int width, int height) {
        return width > 0 && height > 0 && width <= 2048 && height <= 2048;
    };
    const auto *data = reinterpret_cast<const uint8_t *>(bytes.constData());
    int width = 0, height = 0;
    if (WebPGetInfo(data, bytes.size(), &width, &height)) {
        if (!fits(width, height))
            return {};
        QImage image(width, height, QImage::Format_ARGB32);
        if (image.isNull()
            || !WebPDecodeBGRAInto(data, bytes.size(), image.bits(), image.sizeInBytes(),
                                   image.bytesPerLine()))
            return {};
        return image;
    }
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    const auto size = reader.size();
    return fits(size.width(), size.height()) ? reader.read() : QImage();
}

// Adds " (2)", " (3)" and so on until the name is free.
QString uniquePath(const QString &folder, const QString &name)
{
    QString path = QDir(folder).filePath(name);
    const auto info = QFileInfo(name);
    for (int number = 2; QFileInfo::exists(path); ++number)
        path = QDir(folder).filePath(info.completeBaseName()
                                     + QStringLiteral(" (%1).epub").arg(number));
    return path;
}
} // namespace

struct Client::DownloadControl
{
    std::atomic_bool cancelled{ false };
};

Client::Client(QUrl root, QString username, QString password, QNetworkAccessManager *network,
               QObject *parent)
    : QObject(parent),
      root(std::move(root)),
      authorization(username.isEmpty() ? QByteArray()
                                       : "Basic "
                                    + (username + QLatin1Char(':') + password).toUtf8().toBase64()),
      network(network)
{
    qRegisterMetaType<Feed>("kobalt::opds::Feed");
}

Client::~Client()
{
    cancel();
}

QNetworkRequest Client::request(const QUrl &url) const
{
    QNetworkRequest result(url);
    const bool authenticated = !authorization.isEmpty() && sameServer(root, url);
    result.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                        authenticated ? QNetworkRequest::SameOriginRedirectPolicy
                                      : QNetworkRequest::NoLessSafeRedirectPolicy);
    result.setTransferTimeout(transferTimeoutMilliseconds);
    result.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Kobalt OPDS"));
    if (authorization.startsWith("Bearer ")) {
        result.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        result.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        result.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    }
    // Credentials go only to the catalog's own server, never to another host a link names.
    if (authenticated)
        result.setRawHeader("Authorization", authorization);
    return result;
}

void Client::fetch(const QUrl &url)
{
    if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty()
        || (url.scheme() != "http" && url.scheme() != "https")) {
        emit failed(QStringLiteral("The catalog address is not valid."));
        return;
    }
    const auto id = generation;
    auto *reply = network->get(request(url));
    limitReply(reply, maxFeedBytes);
    // A reply ends with its client.
    reply->setParent(this);
    connect(reply, &QNetworkReply::finished, this, [this, reply, id, url] {
        reply->deleteLater();
        if (id != generation)
            return;
        if (reply->property("kobalt.opdsTooLarge").toBool()) {
            emit failed(QStringLiteral("The catalog response is too large."));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            emit failed(describe(reply));
            return;
        }
        Feed feed;
        QString error;
        if (!parseFeed(reply->readAll(), url, &feed, &error))
            emit failed(error);
        else
            emit feedLoaded(feed);
    });
}

bool Client::fetchImage(const QUrl &url)
{
    if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty()
        || (url.scheme() != "http" && url.scheme() != "https"))
        return false;
    const auto id = generation;
    auto *reply = network->get(request(url));
    limitReply(reply, maxFeedBytes);
    reply->setParent(this);
    connect(reply, &QNetworkReply::finished, this, [this, reply, id] {
        reply->deleteLater();
        if (id != generation)
            return;
        const auto image =
                reply->error() == QNetworkReply::NoError ? decodeCover(reply->readAll()) : QImage();
        if (!image.isNull())
            emit imageLoaded(image);
        emit imageFinished();
    });
    return true;
}

void Client::download(const Entry &entry, const QString &folder)
{
    const auto *link = epubLink(entry);
    if (!link || link->href.host().isEmpty() || !link->href.userInfo().isEmpty()
        || (link->href.scheme() != "http" && link->href.scheme() != "https")) {
        emit failed(QStringLiteral("This entry does not offer an EPUB."));
        return;
    }
    if (downloadControl) {
        emit failed(QStringLiteral("A download is already in progress."));
        return;
    }
    const auto id = generation;
    const auto control = std::make_shared<DownloadControl>();
    downloadControl = control;
    const auto downloadRequest = request(link->href);
    const auto proxy = network->proxy();
    const auto name = fileName(entry);
    QThreadPool::globalInstance()->start(QRunnable::create(
            [guard = QPointer<Client>(this), control, id, folder, name, downloadRequest, proxy] {
                mainthread::blocking("opds-book-download-save");
                QString error, target;
                QTemporaryFile file(
                        QDir(folder).filePath(QStringLiteral(".kobalt-download-XXXXXX")));
                if (control->cancelled.load())
                    error = QStringLiteral("The download was cancelled.");
                else if (!QFileInfo(folder).isDir())
                    error = QStringLiteral("The download folder is missing.");
                else if (!file.open())
                    error = QStringLiteral("The book could not be saved.");
                if (error.isEmpty()) {
                    QNetworkAccessManager manager;
                    manager.setProxy(proxy);
                    auto *reply = manager.get(downloadRequest);
                    reply->setReadBufferSize(64 * 1024);
                    qint64 total = 0;
                    QEventLoop loop;
                    QTimer cancellation;
                    cancellation.setInterval(100);
                    QObject::connect(&cancellation, &QTimer::timeout, reply, [control, reply] {
                        if (control->cancelled.load())
                            reply->abort();
                    });
                    cancellation.start();
                    const auto drain = [&] {
                        while (error.isEmpty() && reply->bytesAvailable() > 0) {
                            const auto bytes = reply->read(64 * 1024);
                            if (bytes.isEmpty())
                                break;
                            total += bytes.size();
                            if (total > maxDownloadBytes)
                                error = QStringLiteral("The book is too large to download.");
                            else if (file.write(bytes) != bytes.size())
                                error = QStringLiteral("The book could not be saved.");
                            if (!error.isEmpty())
                                reply->abort();
                        }
                    };
                    QObject::connect(reply, &QNetworkReply::metaDataChanged, reply, [&] {
                        if (reply->header(QNetworkRequest::ContentLengthHeader).toLongLong()
                            > maxDownloadBytes) {
                            error = QStringLiteral("The book is too large to download.");
                            reply->abort();
                        }
                    });
                    QObject::connect(reply, &QNetworkReply::readyRead, reply, drain);
                    QObject::connect(reply, &QNetworkReply::finished, reply, [&] {
                        drain();
                        if (error.isEmpty() && reply->error() != QNetworkReply::NoError)
                            error = describe(reply);
                        loop.quit();
                    });
                    if (!reply->isFinished())
                        loop.exec();
                    if (control->cancelled.load() && error.isEmpty())
                        error = QStringLiteral("The download was cancelled.");
                    if (error.isEmpty() && !file.flush())
                        error = QStringLiteral("The book could not be saved.");
                    if (error.isEmpty()) {
                        ZipResource mime;
                        ZipResourceIndex index;
                        ZipResource container;
                        if (!mime.open(file, QStringLiteral("mimetype"), index, 64)
                            || mime.next() != "application/epub+zip" || !mime.valid()
                            || !container.open(file, QStringLiteral("META-INF/container.xml"),
                                               index, 64 * 1024))
                            error = QStringLiteral("The download is not an EPUB.");
                    }
                    if (error.isEmpty()) {
                        file.close();
                        target = uniquePath(folder, name);
                        if (!file.rename(target))
                            error = QStringLiteral("The book could not be saved.");
                        else
                            file.setAutoRemove(false);
                    }
                }
                auto *app = QCoreApplication::instance();
                if (app)
                    QMetaObject::invokeMethod(
                            app,
                            [guard, control, id, target, error] {
                                if (!guard)
                                    return;
                                if (guard->downloadControl == control)
                                    guard->downloadControl.reset();
                                if (id != guard->generation)
                                    return;
                                if (error.isEmpty())
                                    emit guard->downloaded(target);
                                else
                                    emit guard->failed(error);
                            },
                            Qt::QueuedConnection);
            }));
}

void Client::cancel()
{
    ++generation;
    // Discarding a result alone leaves its network transfer and reply buffer alive.
    const auto replies = findChildren<QNetworkReply *>(QString(), Qt::FindDirectChildrenOnly);
    for (auto *reply : replies)
        reply->abort();
    if (downloadControl) {
        downloadControl->cancelled.store(true);
        downloadControl.reset();
    }
}
} // namespace kobalt::opds
