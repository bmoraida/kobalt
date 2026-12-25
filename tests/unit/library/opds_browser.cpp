#include "library/opds/browser.h"
#include "library/opds/client.h"
#include "check.h"
#include "book_fixtures.h"

#include <QBuffer>
#include <QImage>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <functional>

using namespace kobalt::opds;

namespace {
QByteArray feed(const QByteArray &title, const QByteArray &body)
{
    return "<?xml version=\"1.0\"?><feed xmlns=\"http://www.w3.org/2005/Atom\"><title>" + title
            + "</title>" + body + "</feed>";
}

QByteArray book(const QByteArray &title, const QByteArray &href)
{
    return "<entry><title>" + title
            + "</title><author><name>Ann Author</name></author>"
              "<link rel=\"http://opds-spec.org/acquisition\" type=\"application/epub+zip\" href=\""
            + href + "\"/></entry>";
}

// A catalog that asks for Basic credentials on every path.
class Server final : public QTcpServer
{
public:
    QByteArray expected = "Basic " + QByteArray("admin:secret").toBase64();
    QByteArray bookBytes, largeBookBytes;
    QList<QByteArray> requests;
    quint16 redirectPort = 0;

    Server()
    {
        connect(this, &QTcpServer::newConnection, this, [this] {
            auto *socket = nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                if (!socket->property("request").isValid())
                    socket->setProperty("request", QByteArray());
                auto request = socket->property("request").toByteArray() + socket->readAll();
                socket->setProperty("request", request);
                if (!request.contains("\r\n\r\n"))
                    return;
                const auto target = request.split(' ').value(1);
                requests.append(target);
                if (target == "/redirect") {
                    socket->write("HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1:"
                                  + QByteArray::number(redirectPort)
                                  + "/other\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    socket->disconnectFromHost();
                    return;
                }
                if (target == "/oversized") {
                    socket->write("HTTP/1.1 200 OK\r\nContent-Length: 9000000\r\n"
                                  "Connection: close\r\n\r\n");
                    socket->disconnectFromHost();
                    return;
                }
                const bool allowed = request.contains("uthorization: " + expected + "\r\n");
                QByteArray status = "200 OK", type = "application/atom+xml", body;
                if (!allowed) {
                    status = "401 Unauthorized";
                    body = "Unauthorized Access";
                } else if (target == "/opds")
                    body = feed("Home",
                                "<entry><title>New books</title><content>Latest</content>"
                                "<link rel=\"subsection\" href=\"/opds/new\" "
                                "type=\"application/atom+xml;profile=opds-catalog\"/></entry>");
                else if (target == "/opds/new")
                    body = feed("New books",
                                "<link rel=\"next\" href=\"/opds/new?page=2\"/>"
                                        + book("First", "/download/1.epub")
                                                  .replace("</entry>",
                                                           "<summary>About it</summary><link "
                                                           "rel=\"http://opds-spec.org/image\" "
                                                           "href=\"/cover.webp\"/></entry>"));
                else if (target == "/opds/new?page=2")
                    body = feed("New books", book("Second", "/download/2.epub"));
                else if (target == "/cover.webp") {
                    // A 20 by 30 black image. Storyteller sends covers as WebP.
                    type = "image/webp";
                    body = QByteArray::fromBase64(
                            "UklGRhoAAABXRUJQVlA4TA0AAAAvE0AHAChAAQrQ/wIAAA==");
                } else if (target == "/download/1.epub") {
                    type = "application/epub+zip";
                    body = bookBytes;
                } else if (target == "/download/large.epub") {
                    type = "application/epub+zip";
                    body = largeBookBytes;
                } else
                    status = "404 Not Found";
                socket->write("HTTP/1.1 " + status + "\r\nContent-Type: " + type
                              + "\r\nContent-Length: " + QByteArray::number(body.size())
                              + "\r\nConnection: close\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        });
    }
};

// Runs the event loop until the condition holds. The limit only guards against a hang.
void waitFor(const std::function<bool()> &done, const char *message)
{
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < 10000)
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
    require(done(), message);
}

} // namespace

// Checks the catalog browser against a local server: sign-in failure, sections, further pages, the way back, the download folder and a download.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    require(catalogUrl("books.example.test/opds") == QUrl("https://books.example.test/opds"),
            "An address without a scheme did not become https");
    require(!catalogUrl("ftp://books.example.test").isValid() && !catalogUrl("  ").isValid(),
            "An unusable address was accepted");

    Server server;
    require(server.listen(QHostAddress::LocalHost), "The local catalog did not start");
    const auto url = QStringLiteral("http://127.0.0.1:%1/opds").arg(server.serverPort());
    QTemporaryDir directory;
    const auto fixture = kobalt::test::songbook(1);
    require(kobalt::test::writeBook(directory.path(), "book.epub", fixture),
            "The test EPUB could not be created");
    QFile fixtureFile(directory.filePath("book.epub"));
    require(fixtureFile.open(QIODevice::ReadOnly), "The test EPUB could not be read");
    const auto bookBytes = fixtureFile.readAll();
    server.bookBytes = bookBytes;
    auto larger = fixture;
    QByteArray payload(3 * 1024 * 1024, '\0');
    quint32 state = 42;
    for (auto &byte : payload) {
        state = state * 1664525U + 1013904223U;
        byte = char(state >> 24);
    }
    larger.insert("payload.bin", payload);
    require(kobalt::test::writeBook(directory.path(), "large.epub", larger),
            "The large test EPUB could not be created");
    QFile largerFile(directory.filePath("large.epub"));
    require(largerFile.open(QIODevice::ReadOnly), "The large test EPUB could not be read");
    server.largeBookBytes = largerFile.readAll();
    const auto accountPath = directory.filePath("opds.json");
    const auto folder = directory.filePath("books");
    require(QDir().mkpath(folder), "The download folder could not be created");

    QNetworkAccessManager network;
    QTcpServer otherServer;
    require(otherServer.listen(QHostAddress::LocalHost), "The redirect target did not start");
    server.redirectPort = otherServer.serverPort();
    Client redirectClient(QUrl(url), "admin", "secret", &network);
    bool redirectFailed = false;
    QObject::connect(&redirectClient, &Client::failed, &app,
                     [&](const QString &) { redirectFailed = true; });
    redirectClient.fetch(QUrl(url).resolved(QUrl("/redirect")));
    waitFor([&] { return redirectFailed; }, "A cross-origin redirect was not rejected");
    require(!otherServer.hasPendingConnections(),
            "A catalog redirect forwarded a request to another origin");
    server.expected = "Bearer test-token";
    Client bearerClient(QUrl(url), {}, {}, &network);
    bearerClient.setAuthorization("Bearer test-token");
    bool bearerLoaded = false;
    QObject::connect(&bearerClient, &Client::feedLoaded, &app,
                     [&](const Feed &) { bearerLoaded = true; });
    bearerClient.fetch(QUrl(url));
    waitFor([&] { return bearerLoaded; }, "A Storyteller bearer token was not sent");
    bool bearerRedirectFailed = false;
    QObject::connect(&bearerClient, &Client::failed, &app,
                     [&](const QString &) { bearerRedirectFailed = true; });
    bearerClient.fetch(QUrl(url).resolved(QUrl("/redirect")));
    waitFor([&] { return bearerRedirectFailed; }, "A bearer redirect was not rejected");
    require(!otherServer.hasPendingConnections(),
            "A Storyteller bearer token could be forwarded to another origin");
    Browser storytellerBrowser(directory.filePath("storyteller-opds.json"), &network);
    bool storytellerListed = false;
    QObject::connect(&storytellerBrowser, &Browser::listed, &app,
                     [&](const Listing &listing, bool) {
                         storytellerListed = listing.error.isEmpty() && !listing.items.isEmpty();
                     });
    storytellerBrowser.open(QUrl(url), "Bearer test-token");
    waitFor([&] { return storytellerListed; }, "The Storyteller catalog did not use its token");
    server.expected = "Basic " + QByteArray("admin:secret").toBase64();
    server.requests.clear();
    Client audioClient(QUrl(url), "admin", "secret", &network);
    bool audioRejected = false;
    QObject::connect(&audioClient, &Client::failed, &app,
                     [&](const QString &) { audioRejected = true; });
    Entry audio;
    audio.acquisition = true;
    audio.links.append({ QStringLiteral("http://opds-spec.org/acquisition"),
                         QStringLiteral("audio/mpeg"),
                         {},
                         QUrl(url) });
    audioClient.download(audio, folder);
    require(audioRejected && server.requests.isEmpty(),
            "An audio-only acquisition started a download");
    QTcpServer slowServer;
    require(slowServer.listen(QHostAddress::LocalHost), "The slow catalog did not start");
    bool slowRequest = false, slowClosed = false;
    QObject::connect(&slowServer, &QTcpServer::newConnection, &app, [&] {
        auto *socket = slowServer.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
            socket->readAll();
            slowRequest = true;
        });
        QObject::connect(socket, &QTcpSocket::disconnected, &app, [&] { slowClosed = true; });
    });
    const auto slowUrl = QUrl(QStringLiteral("http://127.0.0.1:%1/").arg(slowServer.serverPort()));
    Client slowClient(slowUrl, {}, {}, &network);
    slowClient.fetch(slowUrl);
    waitFor([&] { return slowRequest; }, "The slow catalog was not contacted");
    slowClient.cancel();
    waitFor([&] { return slowClosed; }, "Cancelling the catalog left its connection open");
    slowRequest = false;
    slowClosed = false;
    Client slowDownload(slowUrl, {}, {}, &network);
    Entry stalled;
    stalled.title = QStringLiteral("Stalled");
    stalled.links.append({ QStringLiteral("http://opds-spec.org/acquisition"),
                           QStringLiteral("application/epub+zip"),
                           {},
                           slowUrl });
    slowDownload.download(stalled, folder);
    waitFor([&] { return slowRequest; }, "The stalled download did not start");
    slowDownload.cancel();
    waitFor([&] { return slowClosed; }, "Cancelling the download left its connection open");
    // A damaged account is reported and left intact when an edit is attempted.
    const auto damagedPath = directory.filePath("damaged.json");
    {
        QFile damaged(damagedPath);
        require(damaged.open(QIODevice::WriteOnly), "Could not create damaged account");
        require(damaged.write("{broken") == 7, "Could not write damaged account");
    }
    Browser damagedBrowser(damagedPath, &network);
    bool saveFailed = false;
    QObject::connect(&damagedBrowser, &Browser::saveFailed, &app,
                     [&](const QString &) { saveFailed = true; });
    damagedBrowser.setAccount(QUrl(url), "admin", "secret");
    waitFor([&] { return saveFailed; }, "A damaged account did not report a save error");
    {
        QFile damaged(damagedPath);
        require(damaged.open(QIODevice::ReadOnly) && damaged.readAll() == "{broken",
                "Saving replaced a damaged account");
    }
    const auto futurePath = directory.filePath("future.json");
    const QByteArray futureBytes = "{\"schema\":2,\"url\":\"https://example.test\"}";
    {
        QFile future(futurePath);
        require(future.open(QIODevice::WriteOnly)
                        && future.write(futureBytes) == futureBytes.size(),
                "Could not create a future account");
    }
    Browser futureBrowser(futurePath, &network);
    bool futureSaveFailed = false;
    QObject::connect(&futureBrowser, &Browser::saveFailed, &app,
                     [&](const QString &) { futureSaveFailed = true; });
    futureBrowser.setAccount(QUrl(url), "admin", "secret");
    waitFor([&] { return futureSaveFailed; }, "A future account did not report a save error");
    {
        QFile future(futurePath);
        require(future.open(QIODevice::ReadOnly) && future.readAll() == futureBytes,
                "Saving replaced a future account");
    }
    const auto legacyPath = directory.filePath("legacy.json");
    {
        QFile legacy(legacyPath);
        require(legacy.open(QIODevice::WriteOnly)
                        && legacy.write("{\"url\":\"https://example.test\",\"extra\":\"kept\"}")
                                > 0,
                "Could not create a legacy account");
    }
    Browser legacyBrowser(legacyPath, &network);
    legacyBrowser.setAccount(QUrl(url), "admin", "secret");
    waitFor(
            [&] {
                QFile legacy(legacyPath);
                if (!legacy.open(QIODevice::ReadOnly))
                    return false;
                const auto object = QJsonDocument::fromJson(legacy.readAll()).object();
                return object.value("schema") == 1 && object.value("username") == "admin"
                        && object.value("extra") == "kept";
            },
            "Updating a legacy account did not preserve its other fields");
    Browser browser(accountPath, &network);
    QVector<Listing> listings;
    QVector<bool> appendedFlags;
    QStringList details, files;
    int folderRequests = 0;
    QObject::connect(&browser, &Browser::listed, &app, [&](const Listing &listing, bool appended) {
        listings.append(listing);
        appendedFlags.append(appended);
    });
    QObject::connect(&browser, &Browser::itemChanged, &app, [&](int index, const QString &detail) {
        details.append(QString::number(index) + ':' + detail);
    });
    QObject::connect(&browser, &Browser::downloaded, &app,
                     [&](const QString &path) { files.append(path); });
    QObject::connect(&browser, &Browser::folderNeeded, &app, [&] { ++folderRequests; });

    require(!browser.account().url.isValid(), "A missing account file gave an account");
    // A missing account is an error on the catalog screen, not a request.
    browser.open();
    require(listings.size() == 1 && !listings[0].error.isEmpty() && server.requests.isEmpty(),
            "A missing account did not report an error");

    // A wrong password reports the sign-in failure.
    browser.setAccount(QUrl(url), "admin", "wrong");
    browser.open();
    waitFor([&] { return listings.size() == 2; }, "A rejected sign-in gave no listing");
    require(listings[1].error.contains("password"), "A rejected sign-in was not explained");

    // The first feed lists its section.
    browser.setAccount(QUrl(url), "admin", "secret");
    browser.open();
    waitFor([&] { return listings.size() == 3; }, "The catalog did not load");
    require(listings[2].error.isEmpty() && listings[2].title == "Home"
                    && listings[2].items.size() == 1 && !listings[2].items[0].book
                    && listings[2].items[0].detail == "Latest" && !listings[2].more,
            "The first feed was not listed");
    require(!browser.back(), "The first feed had a way back");

    // A section opens, and its next page is appended.
    browser.select(0);
    waitFor([&] { return listings.size() == 4; }, "The section did not load");
    require(listings[3].title == "New books" && listings[3].items.size() == 1
                    && listings[3].items[0].book && listings[3].items[0].detail == "Ann Author"
                    && listings[3].more && !appendedFlags[3],
            "The section was not listed");
    // A book's page has its description and fetches its cover with the same sign-in.
    const auto about = browser.details(0);
    require(about.title == "First" && about.author == "Ann Author"
                    && about.description == "About it" && about.epub,
            "The book's details differ");
    QSize coverSize;
    QObject::connect(&browser, &Browser::coverLoaded, &browser,
                     [&coverSize](int, const QImage &image) { coverSize = image.size(); });
    browser.loadCover(0);
    waitFor([&] { return coverSize.isValid(); }, "The cover did not load");
    require(coverSize == QSize(20, 30), "The cover differs");

    browser.more();
    waitFor([&] { return listings.size() == 5; }, "The next page did not load");
    require(listings[4].items.size() == 2 && listings[4].items[1].title == "Second"
                    && !listings[4].more && appendedFlags[4],
            "The next page was not appended");

    // A book waits for a download folder, then downloads into it.
    browser.select(0);
    require(folderRequests == 1 && files.isEmpty(), "A download started without a folder");
    browser.setFolder(folder);
    waitFor([&] { return files.size() == 1; }, "The book was not downloaded");
    require(files[0] == folder + "/Ann Author - First.epub", "The book got another file name");
    QFile saved(files[0]);
    require(saved.open(QIODevice::ReadOnly) && saved.readAll() == bookBytes,
            "The saved book differs from the served one");
    require(details.size() == 2 && details[0].startsWith("0:") && details[1].startsWith("0:"),
            "The row did not report its download");
    require(browser.folder() == folder, "The folder was not kept");
    waitFor(
            [&] {
                QFile account(accountPath);
                return account.open(QIODevice::ReadOnly)
                        && QJsonDocument::fromJson(account.readAll())
                                   .object()
                                   .value("folder")
                                   .toString()
                        == folder;
            },
            "The folder was not saved in the account file");
    QFile account(accountPath);
    require(account.open(QIODevice::ReadOnly)
                    && QJsonDocument::fromJson(account.readAll()).object().value("password")
                            == "secret",
            "Saving the folder lost the password");

    // A book already in the folder is not downloaded again.
    require(browser.details(0).downloaded, "The saved book was not recognised");
    browser.select(0);
    require(details.size() == 3 && details[2] == details[1] && files.size() == 1
                    && !QFileInfo::exists(folder + "/Ann Author - First (2).epub"),
            "The same book was downloaded twice");
    browser.setFolder(folder);
    require(listings.last().items[0].detail == details[1].mid(2)
                    && listings.last().items[1].detail != details[1].mid(2),
            "The listing did not mark the saved book");

    Client largeClient(QUrl(url), "admin", "secret", &network);
    Entry large;
    large.title = QStringLiteral("Large");
    large.links.append({ QStringLiteral("http://opds-spec.org/acquisition"),
                         QStringLiteral("application/epub+zip"),
                         {},
                         QUrl(url).resolved(QUrl("/download/large.epub")) });
    QString largePath, largeError;
    QObject::connect(&largeClient, &Client::downloaded, &app,
                     [&](const QString &path) { largePath = path; });
    QObject::connect(&largeClient, &Client::failed, &app,
                     [&](const QString &error) { largeError = error; });
    largeClient.download(large, folder);
    waitFor([&] { return !largePath.isEmpty() || !largeError.isEmpty(); },
            "The large download did not finish");
    require(largeError.isEmpty(), "The large download failed");
    QFile largeFile(largePath);
    require(largeFile.open(QIODevice::ReadOnly) && largeFile.readAll() == server.largeBookBytes,
            "The streamed download did not preserve its contents");

    // A failed download reports on its row and frees the next one.
    browser.select(1);
    waitFor([&] { return details.size() == 5; }, "A failed download was not reported");
    require(files.size() == 1, "A missing book was saved");

    // Another browser reads the saved account back.
    Browser second(accountPath, &network);
    require(second.account().url == QUrl(url) && second.account().username == "admin"
                    && second.account().password == "secret" && second.account().folder == folder,
            "The saved account was not read back");

    // The way back returns to the first feed.
    require(browser.back(), "The section had no way back");
    waitFor([&] { return listings.last().title == "Home" && listings.last().items.size() == 1; },
            "The way back did not load the first feed");
    require(!browser.back(), "The first feed had a way back after returning");
    Browser oversized(directory.filePath("oversized.json"), &network);
    oversized.setAccount(QUrl(url).resolved(QUrl("/oversized")), {}, {});
    QString oversizedError;
    QObject::connect(&oversized, &Browser::listed, &app,
                     [&](const Listing &listing, bool) { oversizedError = listing.error; });
    oversized.open();
    waitFor([&] { return !oversizedError.isEmpty(); }, "An oversized feed did not fail");
    require(oversizedError.contains("too large"), "The oversized feed error was not explained");
    return 0;
}
