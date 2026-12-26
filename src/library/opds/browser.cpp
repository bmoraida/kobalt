#include "browser.h"
#include "client.h"
#include "support/main_thread.h"
#include "support/strings.h"
#include <QUrlQuery>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCoreApplication>
#include <QPointer>
#include <QSet>
#include <QRunnable>
#include <QSaveFile>
#include <QThreadPool>

namespace kobalt::opds {
namespace {
// An account file is a few short fields; anything larger is not one.
constexpr qint64 maxAccountBytes = 64 * 1024;

bool validAccountObject(const QJsonObject &object)
{
    if (object.contains(QStringLiteral("schema"))
        && object.value(QStringLiteral("schema")) != QJsonValue(1))
        return false;
    for (const auto *key : { "url", "username", "password", "folder" }) {
        const auto value = object.value(QLatin1String(key));
        if (!value.isUndefined() && !value.isString())
            return false;
    }
    const auto url = object.value(QStringLiteral("url")).toString();
    return catalogUrl(url).isValid()
            || (url.isEmpty() && object.value(QStringLiteral("username")).toString().isEmpty()
                && object.value(QStringLiteral("password")).toString().isEmpty());
}

// Keep writes ordered without making destruction of a browser wait for storage.
QThreadPool &accountWriter()
{
    static QThreadPool pool;
    static const bool configured = [] {
        pool.setMaxThreadCount(1);
        pool.setExpiryTimeout(-1);
        return true;
    }();
    Q_UNUSED(configured);
    return pool;
}

// The feed an entry leads to: its first Atom link that is not an acquisition.
QUrl sectionUrl(const Entry &entry)
{
    for (const auto &link : entry.links)
        if (link.type.startsWith(QLatin1String("application/atom+xml"))
            && !link.rel.startsWith(QLatin1String("http://opds-spec.org/acquisition")))
            return link.href;
    return {};
}
} // namespace

QUrl catalogUrl(const QString &text)
{
    const auto trimmed = text.trimmed();
    if (trimmed.isEmpty())
        return {};
    QUrl url(trimmed.contains(QLatin1String("://")) ? trimmed
                                                    : QStringLiteral("https://") + trimmed);
    const auto scheme = url.scheme().toLower();
    if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty()
        || (scheme != QLatin1String("https") && scheme != QLatin1String("http")))
        return {};
    return url;
}

bool readAccount(const QString &path, Account *account)
{
    QFile file(path);
    if (file.size() > maxAccountBytes || !file.open(QIODevice::ReadOnly))
        return false;
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return false;
    const auto object = document.object();
    if (!validAccountObject(object))
        return false;
    Account result;
    result.url = catalogUrl(object.value(QStringLiteral("url")).toString());
    result.username = object.value(QStringLiteral("username")).toString();
    result.password = object.value(QStringLiteral("password")).toString();
    result.folder = object.value(QStringLiteral("folder")).toString();
    *account = result;
    return true;
}

Browser::Browser(QString accountPath, QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), accountPath(std::move(accountPath)), network(network)
{
    qRegisterMetaType<Listing>("kobalt::opds::Listing");
}

Browser::~Browser() = default;

const Account &Browser::account()
{
    if (!std::exchange(loaded, true))
        readAccount(accountPath, &current);
    return current;
}

void Browser::save()
{
    const QJsonObject object{ { QStringLiteral("schema"), 1 },
                              { QStringLiteral("url"), current.url.toString() },
                              { QStringLiteral("username"), current.username },
                              { QStringLiteral("password"), current.password },
                              { QStringLiteral("folder"), current.folder } };
    // Storage writes run on a worker thread, never on the GUI thread.
    accountWriter().start(QRunnable::create([path = accountPath, object,
                                             guard = QPointer<Browser>(this)] {
        mainthread::blocking("opds-account-save");
        QJsonObject saved;
        QFile existing(path);
        if (existing.exists()) {
            QJsonParseError error;
            if (!existing.open(QIODevice::ReadOnly) || existing.size() > maxAccountBytes) {
                QMetaObject::invokeMethod(
                        QCoreApplication::instance(),
                        [guard] {
                            if (guard)
                                emit guard->saveFailed(
                                        QStringLiteral("The catalog account could not be read."));
                        },
                        Qt::QueuedConnection);
                return;
            }
            const auto document = QJsonDocument::fromJson(existing.readAll(), &error);
            const auto account = document.object();
            if (error.error != QJsonParseError::NoError || !document.isObject()
                || !validAccountObject(account)) {
                QMetaObject::invokeMethod(
                        QCoreApplication::instance(),
                        [guard] {
                            if (guard)
                                emit guard->saveFailed(QStringLiteral(
                                        "The catalog account is invalid and was not replaced."));
                        },
                        Qt::QueuedConnection);
                return;
            }
            saved = account;
        }
        for (auto it = object.constBegin(); it != object.constEnd(); ++it)
            saved.insert(it.key(), it.value());
        QSaveFile file(path);
        const auto bytes = QJsonDocument(saved).toJson(QJsonDocument::Indented);
        const bool opened = file.open(QIODevice::WriteOnly);
        if (opened)
            file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        const bool written = opened && file.write(bytes) == bytes.size() && file.commit();
        if (!written)
            QMetaObject::invokeMethod(
                    QCoreApplication::instance(),
                    [guard] {
                        if (guard)
                            emit guard->saveFailed(
                                    QStringLiteral("The catalog account could not be saved."));
                    },
                    Qt::QueuedConnection);
    }));
}

void Browser::setAccount(const QUrl &url, const QString &username, const QString &password)
{
    account();
    current.url = url;
    current.username = username;
    current.password = password;
    save();
}

bool Browser::saved(const Entry &entry) const
{
    return !current.folder.isEmpty()
            && QFileInfo::exists(QDir(current.folder).filePath(fileName(entry)));
}

Listing Browser::listing(const QString &error) const
{
    Listing result;
    result.title = title;
    result.folder = current.folder;
    result.error = error;
    result.more = nextPage.isValid();
    // One folder listing covers every row.
    QSet<QString> files;
    if (!current.folder.isEmpty())
        for (const auto &name :
             QDir(current.folder).entryList({ QStringLiteral("*.epub") }, QDir::Files))
            files.insert(name);
    for (const auto &entry : entries) {
        Item item;
        item.title = entry.title;
        item.book = entry.acquisition;
        item.author = entry.acquisition ? entry.author : QString();
        item.detail = entry.acquisition ? entry.author : entry.summary;
        if (entry.acquisition && !epubLink(entry))
            item.detail = strings::get("catalog.no_epub");
        else if (entry.acquisition && files.contains(fileName(entry)))
            item.detail = strings::get("catalog.downloaded");
        result.items.append(item);
    }
    return result;
}

void Browser::open()
{
    const auto &saved = account();
    const auto authorization = saved.username.isEmpty()
            ? QByteArray()
            : "Basic " + (saved.username + QLatin1Char(':') + saved.password).toUtf8().toBase64();
    open(saved.url, authorization);
}

void Browser::open(const QUrl &url, const QByteArray &authorization)
{
    close();
    title.clear();
    account();
    if (!url.isValid()) {
        emit listed(listing(strings::get("catalog.no_account")), false);
        return;
    }
    delete feeds;
    feeds = new Client(url, {}, {}, network, this);
    feeds->setAuthorization(authorization);
    delete covers;
    covers = new Client(url, {}, {}, network, this);
    covers->setAuthorization(authorization);
    connect(covers, &Client::imageLoaded, this, [this](const QImage &image) {
        if (coverShown == shown && coverLoading >= 0)
            emit coverLoaded(coverLoading, image);
    });
    connect(covers, &Client::imageFinished, this, [this] {
        coverLoading = -1;
        nextCover();
    });
    storyteller = authorization.startsWith("Bearer ");
    // A running download finishes with the client that started it.
    if (downloading < 0) {
        delete downloads;
        downloads = nullptr;
    } else
        downloads = nullptr; // The existing transfer keeps its original client and credentials.
    if (!downloads) {
        downloads = new Client(url, {}, {}, network, this);
        downloads->setAuthorization(authorization);
        auto *client = downloads;
        connect(downloads, &Client::downloaded, this, [this, client](const QString &path) {
            downloading = -1;
            if (client != downloads)
                client->deleteLater();
            if (downloadShown == shown)
                emit itemChanged(downloadRow, strings::get("catalog.downloaded"));
            emit downloaded(path);
        });
        connect(downloads, &Client::failed, this, [this, client](const QString &message) {
            downloading = -1;
            if (client != downloads)
                client->deleteLater();
            if (downloadShown == shown)
                emit itemChanged(downloadRow, message);
        });
    }
    connect(feeds, &Client::feedLoaded, this,
            [this, epubOnly = authorization.startsWith("Bearer ")](const Feed &feed) {
                const bool appended = appending;
                appending = false;
                if (!appended) {
                    entries.clear();
                    dropCovers();
                    ++shown;
                }
                for (auto entry : feed.entries) {
                    // Only Storyteller signs in with a token.
                    if (epubOnly)
                        keepPlainEbook(entry);
                    if (!epubOnly || !entry.acquisition || epubLink(entry))
                        entries.append(entry);
                }
                if (!feed.title.isEmpty())
                    title = feed.title;
                nextPage = feed.next();
                emit listed(listing(), appended);
            });
    connect(feeds, &Client::failed, this, [this](const QString &message) {
        // A failed further page keeps the pages already shown.
        if (appending) {
            appending = false;
            emit listed(listing(), true);
            return;
        }
        entries.clear();
        nextPage.clear();
        dropCovers();
        ++shown;
        emit listed(listing(message), false);
    });
    trail = { url };
    fetch(url);
}

void Browser::fetch(const QUrl &url)
{
    feeds->cancel();
    appending = false;
    emit loading();
    feeds->fetch(url);
}

void Browser::select(int index)
{
    if (!feeds || index < 0 || index >= entries.size())
        return;
    const auto &entry = entries[index];
    if (!entry.acquisition) {
        const auto url = sectionUrl(entry);
        if (!url.isValid())
            return;
        waiting = -1;
        trail.append(url);
        fetch(url);
        return;
    }
    if (!epubLink(entry) || downloading >= 0)
        return;
    if (saved(entry)) {
        emit itemChanged(index, strings::get("catalog.downloaded"));
        return;
    }
    if (current.folder.isEmpty() || !QFileInfo(current.folder).isDir()) {
        waiting = index;
        emit folderNeeded();
        return;
    }
    download(index);
}

Details Browser::details(int index) const
{
    if (index < 0 || index >= entries.size() || !entries[index].acquisition)
        return {};
    const auto &entry = entries[index];
    const bool kept = saved(entry);
    return { entry.title,   entry.author,
             entry.summary, epubLink(entry) != nullptr,
             kept,          kept ? QDir(current.folder).filePath(fileName(entry)) : QString() };
}

void Browser::loadCover(int index)
{
    if (!covers || index < 0 || index >= entries.size())
        return;
    coverQueue.removeAll(index);
    coverQueue.prepend(index);
    nextCover();
}

void Browser::loadCovers(const QVector<int> &indexes)
{
    coverQueue = indexes;
    nextCover();
}

void Browser::nextCover()
{
    if (!covers || coverLoading >= 0)
        return;
    while (!coverQueue.isEmpty()) {
        const int index = coverQueue.takeFirst();
        if (index < 0 || index >= entries.size())
            continue;
        const auto *link = coverLink(entries[index]);
        if (!link)
            continue;
        auto url = link->href;
        QUrlQuery query(url);
        if (storyteller && query.hasQueryItem(QStringLiteral("w"))
            && query.hasQueryItem(QStringLiteral("h"))) {
            query.removeQueryItem(QStringLiteral("w"));
            query.removeQueryItem(QStringLiteral("h"));
            query.addQueryItem(QStringLiteral("w"), QStringLiteral("400"));
            query.addQueryItem(QStringLiteral("h"), QStringLiteral("600"));
            url.setQuery(query);
        }
        if (!covers->fetchImage(url))
            continue;
        coverLoading = index;
        coverShown = shown;
        return;
    }
}

void Browser::dropCovers()
{
    // The rows change, so a cover still on its way belongs to none of them.
    coverQueue.clear();
    if (covers)
        covers->cancel();
    coverLoading = -1;
}

void Browser::download(int index)
{
    downloading = downloadRow = index;
    downloadShown = shown;
    emit itemChanged(index, strings::get("catalog.downloading"));
    downloads->download(entries[index], current.folder);
}

bool Browser::back()
{
    if (!feeds || trail.size() < 2)
        return false;
    waiting = -1;
    trail.removeLast();
    fetch(trail.last());
    return true;
}

void Browser::more()
{
    if (!feeds || !nextPage.isValid() || appending)
        return;
    appending = true;
    feeds->fetch(nextPage);
}

void Browser::close()
{
    if (feeds)
        feeds->cancel();
    dropCovers();
    appending = false;
    waiting = -1;
    ++shown;
    entries.clear();
    trail.clear();
    nextPage.clear();
}

void Browser::setFolder(const QString &folder)
{
    account();
    current.folder = folder;
    save();
    emit listed(listing(), true);
    if (waiting >= 0 && waiting < entries.size() && downloading < 0)
        download(std::exchange(waiting, -1));
}
} // namespace kobalt::opds
