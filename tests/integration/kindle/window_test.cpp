#include "app/library/library_settings.h"
#include "app/library/library_view.h"
#include "app/reader_window.h"
#include "hosts/kindle/dictionary.h"
#include "hosts/kindle/network.h"
#include "hosts/kindle/window.h"
#include "hosts/shared/start_screen.h"
#include "storage/profile_database.h"
#include "storage/reader_storage.h"
#include "support/book_fixtures.h"
#include "support/engine_fixtures.h"
#include "support/input_clock.h"
#include "support/main_thread.h"
#include "support/reader_inputs.h"
#include "support/reading_density.h"
#include "support/strings.h"
#include "ui/style/fonts.h"
#include "ui/style/scale.h"
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QSqlQuery>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>

using namespace kobalt;

namespace kobalt::kindle {
// The dictionaries on a Kindle need libmobi, which the desktop build does not have.
std::unique_ptr<DictionaryService> installedDictionaries(const QString &, const QString &,
                                                         const QByteArray &)
{
    return {};
}
} // namespace kobalt::kindle

// Only the offer and exit behavior matter here. The standalone OTA test
// covers ZIP staging. Keep the desktop test offline.
QByteArray kobalt::readerota::fetchFeed(const QUrl &)
{
    return QByteArray(R"({"packages":{},"kindle":{"version":"v1.1","size":1,"sha256":"HASH",
        "file":"kobalt-kindle-universal-HASH.zip","ota":{"format":"kindle-v1","buildNumber":3}}})")
            .replace("HASH", QByteArray(64, 'a'));
}

bool kobalt::readerota::downloadRelease(const Installation &, const QUrl &, const Release &,
                                        const Progress &)
{
    return true;
}

class KindleWindowTests final : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void bookFolders_data();
    void bookFolders();
    void batteryHistory();
    void bookTransfer();
    void bookTransferExit_data();
    void bookTransferExit();
    void finishedBookStartsAgain();
    void sleepDuringOpening_data();
    void sleepDuringOpening();
    void sleepAndUsbExit_data();
    void sleepAndUsbExit();
    void updateMenu_data();
    void updateMenu();
    void updateFromSettings_data();
    void updateFromSettings();
    void updateSuccess_data();
    void updateSuccess();

private:
    std::unique_ptr<QTemporaryDir> directory;
    std::unique_ptr<kindle::Window> window;
    QString book;

    QByteArray script(const QString &name, const QByteArray &body) const;
    void show(bool waitForExposure = true, const QUrl &feed = {});
    CheckForUpdate installUpdate(readerota::Restart restart = {});
    void startTransfer();

    QString transferLabel(const char *name) const
    {
        auto *label =
                window->findChild<shell::StartScreen *>()->library()->findChild<QLabel *>(name);
        return label ? label->text() : QString();
    }

    QByteArray firewallRules() const
    {
        QFile file(directory->filePath("rules"));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    bool settled() const
    {
        return window->readerWindow() && window->readerWindow()->isVisible()
                && !window->readerWindow()->automation().busy();
    }

    QJsonObject state() const { return window->readerWindow()->automation().inspect(); }
};

void KindleWindowTests::init()
{
    directory = std::make_unique<QTemporaryDir>(QDir::tempPath() + "/kobalt-kindle-XXXXXX");
    QVERIFY(directory->isValid());
    const auto library = directory->filePath("documents");
    QVERIFY(QDir().mkpath(library));
    QVERIFY(test::writeBook(library, "text.epub", test::engineBook()));
    book = library + "/text.epub";
    // The device is awake and its radio is on, but no connection arrives.
    const auto properties =
            script("lipc-get", "case \"$*\" in *powerd*state*) echo active;; *) echo 1;; esac");
    const auto bridge =
            script("power-bridge", "[ $# = 0 ] || exit 1; echo ready; exec cat > /dev/null");
    QVERIFY(!properties.isEmpty() && !bridge.isEmpty());
    qputenv("KOBALT_KINDLE_TEST_LIPC_GET", properties);
    qputenv("KOBALT_KINDLE_POWER_BRIDGE", bridge);
}

QByteArray KindleWindowTests::script(const QString &name, const QByteArray &body) const
{
    QFile file(directory->filePath(name));
    if (!file.open(QIODevice::WriteOnly) || file.write("#!/bin/sh\n" + body + '\n') < 0
        || !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner))
        return {};
    return file.fileName().toUtf8();
}

void KindleWindowTests::cleanup()
{
    if (window) {
        window->closeBook();
        QTRY_VERIFY(window->idle());
    }
    window.reset();
    directory.reset();
    qunsetenv("KOBALT_KINDLE_TEST_ADDRESS");
    qunsetenv("KOBALT_KINDLE_TEST_IPTABLES");
}

void KindleWindowTests::show(bool waitForExposure, const QUrl &feed)
{
    window = std::make_unique<kindle::Window>(storage::Paths{ directory->filePath("profile") },
                                              test::readerFonts(), test::readerPlaceholder(),
                                              directory->filePath("documents"),
                                              readerota::Installation{}, feed);
    window->resize(1072, 1448);
    window->show();
    window->startDeviceLifecycle();
    if (waitForExposure)
        QVERIFY(QTest::qWaitForWindowExposed(window.get()));
}

void KindleWindowTests::bookFolders_data()
{
    QTest::addColumn<QString>("folder");
    QTest::addColumn<bool>("overrideLibrary");
    QTest::newRow("lowercase") << QStringLiteral("books") << false;
    QTest::newRow("capitalized") << QStringLiteral("Books") << false;
    QTest::newRow("explicit library") << QStringLiteral("books") << true;
}

// Startup and rescan discover default folders unless the launcher supplied a library.
void KindleWindowTests::bookFolders()
{
    QFETCH(QString, folder);
    QFETCH(bool, overrideLibrary);
    const auto path = directory->filePath(folder);
    QVERIFY(QDir().mkpath(path));
    QVERIFY(QFile::copy(book, path + "/outside.epub"));
    const auto documents = directory->filePath("documents");
    window = std::make_unique<kindle::Window>(storage::Paths{ directory->filePath("profile") },
                                              test::readerFonts(), test::readerPlaceholder(),
                                              overrideLibrary ? documents : QString{},
                                              readerota::Installation{}, QUrl{}, directory->path());
    auto *start = window->findChild<shell::StartScreen *>();
    QVERIFY(start && start->library());
    QTRY_VERIFY(window->libraryContains(book));
    QTRY_VERIFY(!start->library()->isScanning());
    QCOMPARE(window->libraryContains(path + "/outside.epub"), !overrideLibrary);
    const auto other = folder == "books" ? "Books" : "books";
    const auto alias = directory->filePath(other);
    QVERIFY(!window->libraryContains(alias + "/outside.epub"));

    // On case-insensitive storage a rename must not register the same folder twice.
    if (QFileInfo(alias).isDir()) {
        QVERIFY(QDir().rename(path, directory->filePath("temporary")));
        QVERIFY(QDir().rename(directory->filePath("temporary"), alias));
    }
    const auto added = directory->filePath("kobalt/books");
    QVERIFY(QDir().mkpath(added));
    QVERIFY(QFile::copy(book, added + "/added.epub"));
    start->library()->rescan();
    QTRY_VERIFY(!start->library()->isScanning());
    QCOMPARE(window->libraryContains(added + "/added.epub"), !overrideLibrary);
    QVERIFY(!window->libraryContains(alias + "/outside.epub"));
    QCOMPARE(window->libraryContains(path + "/outside.epub"), !overrideLibrary);
}

void KindleWindowTests::startTransfer()
{
    qputenv("KOBALT_KINDLE_TEST_ADDRESS", "127.0.0.1");
    // Record the rules instead of changing the host's firewall.
    qputenv("KOBALT_KINDLE_TEST_IPTABLES",
            script("iptables", "echo \"$*\" >> '" + directory->filePath("rules").toUtf8() + "'"));
    show();
    QTRY_VERIFY(window->deviceInitialized());
    auto *library = window->findChild<shell::StartScreen *>()->library();
    QTRY_VERIFY(!library->isScanning());
    for (const char *name : { "libraryMore", "libraryMoreTransfer" }) {
        auto *button = library->findChild<QAbstractButton *>(name);
        QVERIFY2(button && button->isEnabled(), name);
        button->click();
    }
    QTRY_VERIFY(!transferLabel("transferAddress").isEmpty());
    const auto port = QByteArray::number(QUrl(transferLabel("transferAddress")).port(80));
    QTRY_COMPARE(firewallRules(),
                 "-I INPUT -i wlan0 -p udp --dport 5353 -j ACCEPT\n"
                 "-I INPUT -i wlan0 -p tcp --dport "
                         + port
                         + " -j ACCEPT\n"
                           "-I OUTPUT -o wlan0 -p tcp --sport "
                         + port + " -j ACCEPT\n");
}

// A browser sends a book, and it appears in the Library after the session ends.
void KindleWindowTests::bookTransfer()
{
    startTransfer();
    if (QTest::currentTestFailed())
        return;
    const QUrl url(transferLabel("transferAddress"));
    const auto request = [&](const QByteArray &path, const QByteArray &headers,
                             const QByteArray &body = {}) {
        QTcpSocket socket;
        socket.connectToHost(url.host(), quint16(url.port(80)));
        QByteArray reply;
        if (!socket.waitForConnected(3000))
            return reply;
        socket.write("POST /" + path + " HTTP/1.1\r\nHost: " + url.authority().toUtf8() + "\r\n"
                     + headers + "\r\n" + body);
        // The window must keep running while the browser waits.
        if (!QTest::qWaitFor([&] { return socket.state() == QAbstractSocket::UnconnectedState; },
                             15000))
            return reply;
        reply = socket.readAll();
        return reply.startsWith("HTTP/1.1 20") ? reply.mid(reply.indexOf("\r\n\r\n") + 4)
                                               : QByteArray();
    };
    const auto token =
            request("pair", "X-Kobalt-Code: " + transferLabel("transferCode").toLatin1() + "\r\n");
    QVERIFY(!token.isEmpty());
    QFile source(book);
    QVERIFY(source.open(QIODevice::ReadOnly));
    const auto contents = source.readAll();
    QCOMPARE(request("upload",
                     "Authorization: Bearer " + token
                             + "\r\nX-Kobalt-Name: sent.epub\r\nContent-Length: "
                             + QByteArray::number(contents.size()) + "\r\n",
                     contents),
             QByteArray("sent.epub"));
    const auto sent = directory->filePath("documents/Kobalt/sent.epub");
    QVERIFY(QFileInfo::exists(sent));
    auto *library = window->findChild<shell::StartScreen *>()->library();
    library->findChild<QPushButton *>("transferDone")->click();
    QTRY_VERIFY(window->libraryContains(sent));
    QTRY_COMPARE(firewallRules().count("-D "), 3);
    QVERIFY(!library->findChild<QLabel *>("transferAddress"));
}

void KindleWindowTests::bookTransferExit_data()
{
    QTest::addColumn<QByteArray>("event");
    QTest::newRow("sleep") << QByteArray("goingToScreenSaver");
    QTest::newRow("USB") << QByteArray("userstoreIsLikelyToUnMount");
}

// Sleep and USB end the session, and USB waits for the receiver before the window closes.
void KindleWindowTests::bookTransferExit()
{
    QFETCH(QByteArray, event);
    startTransfer();
    if (QTest::currentTestFailed())
        return;
    const QUrl url(transferLabel("transferAddress"));
    const auto listening = [&] {
        QTcpSocket socket;
        socket.connectToHost(url.host(), quint16(url.port(80)));
        return socket.waitForConnected(1000);
    };
    QVERIFY(listening());
    window->simulatePowerEvent(event);
    if (event == "goingToScreenSaver") {
        QTRY_VERIFY(!listening());
        QVERIFY(window->isVisible());
        window->simulatePowerEvent("outOfScreenSaver");
    } else {
        QTRY_VERIFY(!window->isVisible());
        QVERIFY(!listening());
    }
    QTRY_COMPARE(firewallRules().count("-D "), 3);
}

// The battery page counts reading, the Library and sleep, and a restart keeps the totals.
void KindleWindowTests::batteryHistory()
{
    QVERIFY(QDir().mkpath(directory->filePath("profile")));
    // The simulated level is the only source, so a status poll cannot replace it.
    qputenv("KOBALT_KINDLE_TEST_LIPC_GET",
            script("battery-get",
                   "case \"$*\" in *battLevel*|*isCharging*) exit 1;; *powerd*state*) echo active;; *) echo 1;; esac"));
    // A graphics scene holds the Library, so the window cannot find its rows.
    const auto library = [this]() -> QWidget * {
        return window->findChild<shell::StartScreen *>()->library();
    };
    const auto openPage = [&] {
        auto *view = library();
        for (const char *name : { "libraryMore", "libraryMoreSettings", "settingsSystem",
                                  "settingsPowerSavings", "settingsBatteryInformation" }) {
            auto *button = view->findChild<QAbstractButton *>(name);
            QVERIFY2(button && button->isEnabled(), name);
            button->click();
        }
    };
    const auto caption = [&](const char *name) {
        auto *row = library()->findChild<QWidget *>(name);
        return row ? row->accessibleDescription() : QString();
    };
    show();
    QTRY_VERIFY(window->deviceInitialized());
    QSignalSpy opened(window.get(), &kindle::Window::bookOpened);
    window->simulateBattery(80, false);
    window->openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(settled());
    window->simulateBattery(77, false);
    window->simulatePowerEvent("goingToScreenSaver");
    QTRY_VERIFY(window->readerWindow()->asleep());
    window->simulatePowerEvent("outOfScreenSaver");
    QTRY_VERIFY(settled());
    window->closeBook();
    QTRY_VERIFY(window->idle());
    openPage();
    QTRY_VERIFY2(caption("batteryReading").contains("3%"), qPrintable(caption("batteryReading")));
    QCOMPARE(caption("batteryTimeline"), QString("77%"));
    for (const char *name : { "batteryHome", "batteryTotalStore", "batteryOther", "batteryBuiltIn",
                              "batteryStandby" }) {
        auto *row = library()->findChild<QWidget *>(name);
        QVERIFY2(row && row->isHidden(), name);
    }
    for (const char *name : { "batterySleep", "batteryMixed", "batteryTotalReading" }) {
        auto *row = library()->findChild<QWidget *>(name);
        QVERIFY2(row && !row->isHidden(), name);
    }
    window->close();
    QTRY_VERIFY(!window->isVisible());
    window->saveBatteryHistory();
    QVERIFY(QFileInfo::exists(directory->filePath("profile/battery.sqlite")));

    window.reset();
    show();
    QTRY_VERIFY(window->deviceInitialized());
    window->simulateBattery(77, false);
    openPage();
    QTRY_VERIFY(caption("batteryTotalReading").contains("3%"));
    QVERIFY(!caption("batteryReading").contains("3%"));
}

// A book marked as finished in the Library opens at the start, as on the other devices.
void KindleWindowTests::finishedBookStartsAgain()
{
    show();
    QSignalSpy opened(window.get(), &kindle::Window::bookOpened);
    window->openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(settled());
    const int first = state().value("page").toInt();
    test::skipPageTurnWindow();
    window->readerWindow()->pageButton(1);
    QTRY_VERIFY(settled() && state().value("page").toInt() == first + 1);
    window->closeBook();
    QTRY_VERIFY(window->idle());
    auto *start = window->findChild<shell::StartScreen *>();
    QVERIFY(start && start->library());
    start->library()->markBook(QFileInfo(book).absoluteFilePath(), library::Book::Mark::Finished);
    window->openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    QTRY_VERIFY(settled());
    QCOMPARE(state().value("page").toInt(), first);
}

void KindleWindowTests::sleepDuringOpening_data()
{
    QTest::addColumn<bool>("sync");
    QTest::newRow("loading") << false;
    QTest::newRow("sync") << true;
}

// A Kindle that falls asleep while a book opens shows the working book after it wakes.
void KindleWindowTests::sleepDuringOpening()
{
    QFETCH(bool, sync);
    show();
    QSignalSpy opened(window.get(), &kindle::Window::bookOpened);
    // The first opening also waits until the device is ready.
    window->openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(settled());
    window->closeBook();
    QTRY_VERIFY(window->idle());
    if (sync)
        QVERIFY(storage::writeJson(storage::Paths{ directory->filePath("profile") }.syncAccount(),
                                   { { "schema", 1 },
                                     { "server", "http://127.0.0.1:9" },
                                     { "username", "reader" },
                                     { "key", QString(32, 'a') },
                                     { "device_id", "kindle" },
                                     { "automatic", true } }));
    window->openBook(book);
    QVERIFY(!window->idle());
    if (sync) {
        // The new window starts its sync in the next pass, and the opening waits briefly for it.
        while (!window->readerWindow())
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents);
        bool started = false;
        QTimer::singleShot(0, window.get(), [&started] { started = true; });
        while (!started)
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents);
    }
    QCOMPARE(opened.count(), 1);
    window->simulatePowerEvent("goingToScreenSaver");
    if (!sync) {
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 5000);
        QVERIFY(window->readerWindow()->asleep());
    }
    window->simulatePowerEvent("outOfScreenSaver");
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 5000);
    QTRY_VERIFY(settled());
}

CheckForUpdate KindleWindowTests::installUpdate(readerota::Restart restart)
{
    const readerota::Installation running{ QDir(directory->path()), 1, 2, "a",
                                           readerota::Target::Kindle };
    auto renewals = std::make_shared<int>(0);
    const auto check = readerota::updater(
            window.get(), running, QUrl("https://example.invalid/release.json"),
            kindle::networkFactories({}, [] { return true; }).sync,
            [this] { return window->palette(); }, std::move(restart),
            [renewals] {
                QVERIFY(readerota::transferActive());
                ++*renewals;
            });
    check(UpdateChannel::Stable, UpdateCheckMode::Manual,
          [renewals](QString, std::function<void()> install) {
              QVERIFY(bool(install));
              QVERIFY(!readerota::transferActive());
              QCOMPARE(*renewals, 1);
              install();
              QCOMPARE(*renewals, 2);
          });
    return check;
}

void KindleWindowTests::updateMenu_data()
{
    QTest::addColumn<QUrl>("feed");
    QTest::newRow("kpm") << QUrl();
    QTest::newRow("in-app") << QUrl("https://example.invalid/release.json");
}

// The KPM instructions only appear in builds without an update feed.
void KindleWindowTests::updateMenu()
{
    QFETCH(QUrl, feed);
    show(true, feed);
    auto *start = window->findChild<shell::StartScreen *>();
    QVERIFY(start && start->library());
    auto *view = start->library();
    QTRY_VERIFY(view->isVisible());
    auto *more = view->findChild<QAbstractButton *>("libraryMore");
    QVERIFY(more);
    more->click();
    QVERIFY(view->findChild<QAbstractButton *>("libraryMoreWallpapers"));
    QCOMPARE(view->findChild<QAbstractButton *>("libraryMoreKindleUpdates") != nullptr,
             feed.isEmpty());
}

void KindleWindowTests::updateFromSettings_data()
{
    QTest::addColumn<QString>("action");
    for (const char *action : { "save", "manual", "retry", "sleep", "usb", "pending-download" })
        QTest::newRow(action) << QString::fromLatin1(action);
}

// An update waits for the Library draft and respects save errors, sleep and USB.
void KindleWindowTests::updateFromSettings()
{
    QFETCH(QString, action);
    show();
    if (action == "pending-download") {
        struct Link
        {
            bool borrowed = false;
            std::function<void(bool)> prepared;
        };

        struct Network final : SyncNetwork
        {
            explicit Network(std::shared_ptr<Link> link) : link(std::move(link)) { }

            bool connected() const override { return true; }

            bool borrowConnected() override
            {
                link->borrowed = true;
                return true;
            }

            void release() override { link->borrowed = false; }

            void prepare(bool interactive, std::function<void(bool)> done) override
            {
                QVERIFY(interactive);
                link->prepared = std::move(done);
            }

            void cancel() override { }

            std::shared_ptr<Link> link;
        };

        const auto link = std::make_shared<Link>();
        const readerota::Installation running{ QDir(directory->path()), 1, 2, "a",
                                               readerota::Target::Kindle };
        const auto check = readerota::updater(
                window.get(), running, QUrl("https://example.invalid/release.json"),
                [link] { return std::make_unique<Network>(link); },
                [this] { return window->palette(); });
        check(UpdateChannel::Stable, UpdateCheckMode::Automatic,
              [link](QString, std::function<void()> install) {
                  QVERIFY(!link->borrowed);
                  QVERIFY(install);
                  install();
              });
        QVERIFY(link->borrowed);
        QTRY_VERIFY(link->prepared);
        readerota::cancelTransfers();
        link->prepared(true);
        QVERIFY(!readerota::transferActive());
        return;
    }
    // The bridge's initial active state must arrive before the simulated sleep event.
    if (action == "sleep")
        QTRY_VERIFY(window->deviceInitialized());
    auto *start = window->findChild<shell::StartScreen *>();
    QVERIFY(start && start->library());
    auto *view = start->library();
    QTRY_VERIFY(view->isVisible());
    const auto click = [view](const char *name) {
        auto *button = view->findChild<QAbstractButton *>(name);
        QVERIFY2(button && button->isVisible() && button->isEnabled(), name);
        button->click();
    };
    click("libraryMore");
    click("libraryMoreSettings");
    click("settingsDarkMode");
    click("settingsAbout");
    const auto path = storage::Paths{ directory->filePath("profile") }.preferences();
    const auto saved = [&] {
        return storage::readPreferences(path).object.value("dark_mode").toBool();
    };
    QVERIFY(!saved());
    if (action == "retry") {
        auto *settings = dynamic_cast<library::LibrarySettings *>(
                view->findChild<QWidget *>("librarySettings"));
        QVERIFY(settings);
        const auto save = settings->save;
        settings->save = [](const auto &, const auto &, auto done) { done(false); };
        const auto check = installUpdate([this](int, std::function<void()> cancel) {
            window->simulateUpdateReady(std::move(cancel));
        });
        QTRY_VERIFY(view->findChild<QAbstractButton *>("librarySettingsRetry"));
        settings->save = save;
        click("librarySettingsRetry");
        QTRY_VERIFY(!view->findChild<QWidget *>("librarySettings"));
        QVERIFY(saved());
        QVERIFY(window->isVisible());
        QVERIFY(!window->restarting());
        // The supervisor still owns the pending update. Do not fetch it again.
        check(UpdateChannel::Stable, UpdateCheckMode::Manual,
              [](QString, std::function<void()> install) { QVERIFY(!install); });
        auto *exit = window->findChild<QPushButton *>("exitAfterUpdate");
        QVERIFY(exit && exit->isVisible());
        exit->click();
        QVERIFY(!window->isVisible());
        QVERIFY(!window->restarting());
        return;
    }
    // Deliver firmware events before the asynchronous write reports its result.
    QSignalSpy applied(start, &shell::StartScreen::libraryThemeApplied);
    if (action == "manual")
        window->close();
    else
        window->simulateUpdateReady();
    QVERIFY(window->isVisible());
    if (action == "usb")
        window->simulatePowerEvent("userstoreIsLikelyToUnMount");
    if (action == "sleep")
        window->simulatePowerEvent("goingToScreenSaver");
    QTRY_VERIFY(!applied.isEmpty());
    QVERIFY(saved());
    QCoreApplication::processEvents();
    if (action == "usb") {
        QVERIFY(!window->isVisible());
        QVERIFY(!window->restarting());
        return;
    }
    if (action == "sleep") {
        QVERIFY(window->isVisible());
        window->simulatePowerEvent("outOfScreenSaver");
    }
    QTRY_VERIFY(!window->isVisible());
    QCOMPARE(window->restarting(), action != "manual");
}

void KindleWindowTests::updateSuccess_data()
{
    QTest::addColumn<QString>("destination");
    QTest::newRow("sleeping-library") << QStringLiteral("sleeping-library");
    QTest::newRow("slow-status") << QStringLiteral("slow-status");
    QTest::newRow("dark-library") << QStringLiteral("dark-library");
    QTest::newRow("dark-reader") << QStringLiteral("dark-reader");
    QTest::newRow("library") << QStringLiteral("library");
    QTest::newRow("reader") << QStringLiteral("reader");
    QTest::newRow("missing") << QStringLiteral("missing");
    QTest::newRow("disappeared") << QStringLiteral("disappeared");
    QTest::newRow("invalid") << QStringLiteral("invalid");
    QTest::newRow("no-handoff") << QStringLiteral("no-handoff");
    QTest::newRow("opening") << QStringLiteral("opening");
    QTest::newRow("device-failure") << QStringLiteral("device-failure");
    QTest::newRow("rollback") << QStringLiteral("rollback");
}

void KindleWindowTests::updateSuccess()
{
    QFETCH(QString, destination);
    const bool asleep = destination == "sleeping-library";
    if (asleep) {
        destination = "library";
        const auto properties = script(
                "sleep-get", R"(case "$*" in *powerd*state*) echo screenSaver;; *) echo 1;; esac)");
        QVERIFY(!properties.isEmpty());
        qputenv("KOBALT_KINDLE_TEST_LIPC_GET", properties);
    }
    const bool slowStatus = destination == "slow-status";
    if (slowStatus) {
        destination = "library";
        // Keep the first status query pending until its normal deadline.
        const auto properties = script("slow-get", R"(case "$*" in
            *battLevel*) exec cat ;;
            *powerd*state*) echo active ;;
            *) echo 1 ;;
        esac)");
        QVERIFY(!properties.isEmpty());
        qputenv("KOBALT_KINDLE_TEST_LIPC_GET", properties);
    }
    const bool dark = destination.startsWith("dark-");
    if (dark) {
        destination.remove(0, 5);
        const storage::Paths paths{ directory->filePath("profile") };
        QVERIFY(QDir().mkpath(paths.directory));
        QVERIFY(storage::writePreferences(paths.preferences(), { { "dark_mode", true } }));
    }
    const auto handoff = directory->filePath("restart-book");
    if (destination != "no-handoff") {
        QFile file(handoff);
        QVERIFY(file.open(QFile::WriteOnly));
        QByteArray bytes;
        if (destination == "reader" || destination == "rollback" || destination == "disappeared")
            bytes = QFile::encodeName(book);
        else if (destination == "missing")
            bytes = QFile::encodeName(book + ".missing");
        else if (destination == "invalid")
            bytes = "relative.epub";
        QCOMPARE(file.write(bytes), bytes.size());
    }
    if (destination == "device-failure") {
        qputenv("KOBALT_KINDLE_POWER_BRIDGE", directory->filePath("missing").toUtf8());
        QTest::ignoreMessage(QtCriticalMsg, "Kindle power service could not start");
    }
    show(false);
    const auto button = [this] { return window->findChild<QPushButton *>("continueAfterUpdate"); };
    QVERIFY(!window->deviceInitialized());
    window->resumeAfterUpdate(handoff, destination != "rollback");
    QVERIFY(!button());
    if (destination == "device-failure") {
        QTRY_VERIFY(window->deviceFailed());
        QVERIFY(!button());
        return;
    }
    if (destination == "opening")
        window->openBook(book);
    if (destination == "disappeared") {
        QSignalSpy failure(window.get(), &kindle::Window::bookFailed);
        QVERIFY(QFile::rename(book, book + ".away"));
        QTRY_VERIFY(failure.count() == 1 && window->idle());
        QVERIFY(QFile::rename(book + ".away", book));
    }
    if (slowStatus) {
        QTRY_VERIFY(button() && button()->isVisible());
        QVERIFY(!window->deviceInitialized());
    }
    QTRY_VERIFY(window->deviceInitialized());
    if (asleep) {
        QVERIFY(!button());
        window->simulatePowerEvent("outOfScreenSaver");
    }
    const bool reading = destination == "reader";
    if (reading || destination == "opening" || destination == "rollback")
        QTRY_VERIFY(settled());
    if (reading || destination == "library") {
        QTRY_VERIFY(button() && button()->isVisible());
        QCOMPARE(button()->text(),
                 reading ? strings::get("library.continue_reading")
                         : strings::get("common.continue"));
        const auto colors = button()->palette();
        QCOMPARE(colors.color(QPalette::Window).lightness() < 128, dark);
        QCOMPARE(colors.color(QPalette::WindowText).lightness() >= 128, dark);
        const auto text = strings::get("about.reader_update_success").arg("v1.1");
        bool found = false;
        for (auto *label : window->findChildren<QLabel *>())
            found |= label->isVisible() && label->text() == text;
        QVERIFY(found);
        button()->click();
        QTRY_VERIFY(!button());
        if (asleep) {
            window->simulatePowerEvent("goingToScreenSaver");
            window->simulatePowerEvent("outOfScreenSaver");
            QVERIFY(!button());
        }
    } else {
        QVERIFY(!button());
    }
    if (!window->idle()) {
        window->closeBook();
        QTRY_VERIFY(window->idle());
    }
    window->openBook(book);
    QTRY_VERIFY(settled());
    QVERIFY(!button());
}

void KindleWindowTests::sleepAndUsbExit_data()
{
    QTest::addColumn<QString>("action");
    QTest::addColumn<bool>("refuseSave");
    QTest::addColumn<bool>("update");
    QTest::newRow("usb") << QStringLiteral("usb") << false << false;
    QTest::newRow("usb-with-save-error") << QStringLiteral("usb") << true << false;
    QTest::newRow("terminate-asleep-with-save-error") << QStringLiteral("asleep") << true << false;
    QTest::newRow("second-update-retry") << QStringLiteral("retry") << true << true;
    QTest::newRow("second-update-usb") << QStringLiteral("usb") << true << true;
    QTest::newRow("second-update-term") << QStringLiteral("term") << true << true;
}

void KindleWindowTests::sleepAndUsbExit()
{
    QFETCH(QString, action);
    QFETCH(bool, refuseSave);
    QFETCH(bool, update);
    show();
    window->openBook(book);
    QTRY_VERIFY_WITH_TIMEOUT(settled(), 30000);
    QPointer<ReaderWindow> reader = window->readerWindow();
    reader->checkpoint();
    const auto saved = [&] { return window->savedState(book).value("position").toString(); };
    const auto before = saved();
    QVERIFY(!before.isEmpty());
    if (refuseSave) {
        QVERIFY(storage::profileTransaction(directory->filePath("profile"), [](QSqlDatabase &db) {
            return QSqlQuery(db).exec(
                    "CREATE TRIGGER refuse_checkpoint BEFORE UPDATE ON book_state "
                    "BEGIN SELECT RAISE(ABORT,'test'); END");
        }));
    }
    reader->automation().scriptedPageButton(1);
    QTRY_VERIFY(settled() && state().value("position").toString() != before);
    const auto after = state().value("position").toString();
    QVERIFY(!after.isEmpty());
    QSignalSpy closed(window.get(), &kindle::Window::bookClosed);
    const auto retry = [&] {
        return reader ? reader->findChild<QPushButton *>("closeSaveRetry") : nullptr;
    };
    if (update) {
        // A second update has no automatic restart callback. Exercise its
        // actual Exit Kobalt button after the profile refuses a checkpoint.
        installUpdate();
        const auto exitButton = [&] { return window->findChild<QPushButton *>("exitAfterUpdate"); };
        QTRY_VERIFY(exitButton() && exitButton()->isVisible());
        exitButton()->click();
        QTRY_VERIFY(window->idle() || (retry() && retry()->isVisible()));
        QVERIFY(!window->idle());
        auto *cover = window->findChild<QLabel *>("kindleRetirementView");
        QVERIFY(cover && !cover->isVisible());
        if (action == "retry") {
            QVERIFY(storage::profileTransaction(
                    directory->filePath("profile"), [](QSqlDatabase &db) {
                        return QSqlQuery(db).exec("DROP TRIGGER refuse_checkpoint");
                    }));
            retry()->click();
            QTRY_VERIFY(window->idle());
            QCOMPARE(saved(), after);
            QCOMPARE(closed.count(), 1);
            QVERIFY(!window->isVisible());
            QVERIFY(!window->restarting());
            return;
        }
    }
    bool usbDeadline = false;
    if (action == "usb") {
        window->simulatePowerEvent("userstoreIsLikelyToUnMount");
        usbDeadline = reader && reader->findChild<QTimer *>("usbSaveDeadline");
    } else if (action == "term") {
        window->interruptClose();
    } else {
        window->simulatePowerEvent("goingToScreenSaver");
        QVERIFY(reader->asleep());
        window->close();
    }
    QTRY_VERIFY(window->idle() || (!update && retry()));
    if (!window->idle()) {
        // Let the controller finish before cleanup destroys the window on failure.
        QVERIFY(storage::profileTransaction(directory->filePath("profile"), [](QSqlDatabase &db) {
            return QSqlQuery(db).exec("DROP TRIGGER IF EXISTS refuse_checkpoint");
        }));
        retry()->click();
        QTRY_VERIFY(window->idle());
        QFAIL("Kindle exit is waiting for input behind the last frame");
    }
    if (action == "usb" && refuseSave)
        QVERIFY(usbDeadline);
    QCOMPARE(closed.count(), 1);
    QVERIFY(!window->isVisible());
    QCOMPARE(saved(), refuseSave ? before : after);
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "minimal:enable_fonts:freetype");
    QApplication app(argc, argv);
    app.setApplicationVersion(QStringLiteral("v1.1"));
    app.setStyle("Fusion");
    app.setQuitOnLastWindowClosed(false);
    auto &assets = test::readerAssets();
    if (!assets.available() || !ui::initializeInterfaceFonts(assets))
        return 2;
    ui::setDensity(300);
    readingPpi.store(300);
    app.setFont(ui::interfaceFont());
    KindleWindowTests tests;
    QTimer::singleShot(0, &app, [&] {
        mainthread::checkEventsOnly(true);
        app.exit(QTest::qExec(&tests, argc, argv));
    });
    return app.exec();
}

#include "window_test.moc"
