#include "library_tools.h"
#include "device.h"
#include "sleep_wallpapers.h"
#include "app/library/library_view.h"
#include "hosts/shared/start_screen.h"
#include "library/library_store.h"
#include "support/strings.h"
#include "support/main_thread.h"
#include "storage/reader_storage.h"
#include "sync/kosync.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>

namespace kobalt::kindle {
namespace {
using Action = library::LibraryView::HostAction;

bool inside(const QString &root, const QString &path)
{
    return !root.isEmpty() && (path == root || path.startsWith(root + QLatin1Char('/')));
}

struct Location
{
    QString path, parent;
    QFileInfoList entries;
};

Location listFolder(const QString &root, const QString &path, bool files)
{
    const auto base = QFileInfo(root).canonicalFilePath();
    const QFileInfo directory(path);
    const auto canonical = directory.canonicalFilePath();
    if (!directory.isDir() || !directory.isReadable() || !inside(base, canonical))
        return {};
    return { canonical, canonical == base ? QString() : QFileInfo(canonical).absolutePath(),
             QDir(canonical).entryInfoList(QDir::Dirs | QDir::Readable | QDir::NoDotAndDotDot
                                                   | QDir::NoSymLinks
                                                   | (files ? QDir::Files : QDir::Filter(0)),
                                           QDir::DirsFirst | QDir::Name | QDir::IgnoreCase) };
}
} // namespace

LibraryTools::LibraryTools(shell::StartScreen &screen, library::Store &store,
                           SleepWallpapers &wallpapers, Device &device, QString storageRoot,
                           QString profile, QString syncAccount, bool inAppUpdates)
    : screen(screen),
      store(store),
      wallpapers(wallpapers),
      device(device),
      storageRoot(std::move(storageRoot)),
      syncAccount(std::move(syncAccount)),
      profile(std::move(profile)),
      inAppUpdates(inAppUpdates),
      browser(QFileInfo(this->profile).dir().filePath(QStringLiteral("opds.json")), &network)
{
    connect(&browser, &opds::Browser::loading, this, [this] {
        loadingCatalog = true;
        shownBook = -1;
        if (catalogVisible)
            presentCatalog(false);
    });
    connect(&browser, &opds::Browser::listed, this, [this](opds::Listing result, bool appended) {
        listing = std::move(result);
        loadingCatalog = false;
        if (catalogVisible)
            presentCatalog(appended);
    });
    connect(&browser, &opds::Browser::itemChanged, this, [this](int index, const QString &detail) {
        if (index < 0 || index >= listing.items.size())
            return;
        listing.items[index].detail = detail;
        if (catalogVisible)
            presentCatalog(true);
    });
    connect(&browser, &opds::Browser::coverLoaded, this, [this](int index, const QImage &cover) {
        this->screen.library()->setHostCover(index, cover);
        if (index != shownBook)
            return;
        shownCover = cover;
        if (catalogVisible)
            presentBook(true);
    });
    connect(&browser, &opds::Browser::folderNeeded, this,
            [this] { pick(Picker::Download, this->storageRoot); });
    connect(&browser, &opds::Browser::downloaded, this, [this](const QString &path) {
        // A book the Library cannot read stays out of it, so say so.
        this->store.importBook(path, [guard = QPointer<LibraryTools>(this)](bool added) {
            if (guard && !added)
                guard->screen.library()->showNotice(strings::get("catalog.storyteller"),
                                                    strings::get("catalog.unreadable"));
        });
    });
    connect(&browser, &opds::Browser::saveFailed, this, [this](const QString &message) {
        this->screen.library()->showNotice(strings::get("catalog.storyteller"), message);
    });
    connect(&wallpapers, &SleepWallpapers::saveFailed, this, [this] {
        this->screen.library()->showNotice(strings::get("library.sleep_wallpapers"),
                                           tr("The wallpaper folder could not be saved."));
    });
}

LibraryTools::~LibraryTools() = default;

void LibraryTools::configure(library::LibraryView &view)
{
    QList<Action> actions{
        { strings::get("catalog.storyteller"),
          {},
          "libraryMoreStoryteller",
          [this] { openCatalog(); } },
        { strings::get("library.sleep_wallpapers"),
          {},
          "libraryMoreWallpapers",
          [this] {
              const auto path = wallpapers.folder();
              pick(Picker::Wallpaper, QFileInfo(path).isDir() ? path : storageRoot);
          } },
    };
    // With an update feed, About -> Manage updates replaces the KPM instructions.
    if (!inAppUpdates)
        actions.append(
                { strings::get("library.kindle_updates"), {}, "libraryMoreKindleUpdates", [this] {
                     screen.library()->showNotice(
                             strings::get("library.kindle_updates"),
                             strings::get("library.kindle_update_instructions"));
                 } });
    view.setHostActions(std::move(actions));
    view.addFolder = [this] { pick(Picker::AddFolder, storageRoot); };
    view.openFile = [this] { pick(Picker::OpenBook, storageRoot); };
    view.deleteBook = [this](const QString &key) { deleteFile(key); };
    view.showCoverLabels();
    view.addHostToggles(
            [this](bool enabled) {
                const auto id = ++themeRequest;
                writes.post(
                        [path = storage::Paths{ profile }.preferences(), enabled] {
                            return storage::updatePreferences(
                                    path, {}, QJsonObject{ { "dark_mode", enabled } });
                        },
                        [guard = QPointer<LibraryTools>(this), id, enabled](bool saved) {
                            QMetaObject::invokeMethod(
                                    QCoreApplication::instance(),
                                    [guard, id, enabled, saved] {
                                        if (!guard || id != guard->themeRequest)
                                            return;
                                        auto *view = guard->screen.library();
                                        if (!saved) {
                                            view->setDark(view->readerPreferences()
                                                                  .value("dark_mode")
                                                                  .toBool());
                                            view->showNotice(
                                                    strings::get("library.dark_mode"),
                                                    strings::get("library.dark_mode_save_failed"));
                                            return;
                                        }
                                        auto preferences = view->readerPreferences();
                                        preferences.insert("dark_mode", enabled);
                                        view->setReaderPreferences(preferences);
                                        guard->screen.setDark(enabled);
                                    },
                                    Qt::QueuedConnection);
                        });
            },
            [this] { device.setWifiEnabled(!device.state().wifi.enabled); });
    const auto updateWifi = [device = &device, view = &view] {
        const auto wifi = device->state().wifi;
        view->setHostWifi(wifi.enabled, wifi.connected, wifi.strength);
    };
    connect(&device, &Device::wifiChanged, &view, updateWifi);
    updateWifi();
}

void LibraryTools::openCatalog()
{
    ++signInRequest;
    sync.reset();
    listing = {};
    shownBook = -1;
    const auto account = kosync::readStorytellerCatalog(syncAccount);
    if (account.url.isEmpty()) {
        // Read the account again: the reader may have changed it since.
        sync = std::make_unique<kosync::Client>(syncAccount);
        signInServer = signInUsername = signInPassword = {};
        signingIn = false;
        presentSignIn();
        return;
    }
    catalogVisible = true;
    browser.open(account.url, account.authorization);
}

void LibraryTools::openBook(int index)
{
    shownBook = index;
    // The grid's thumbnail stands in until the cover arrives.
    shownCover = screen.library()->hostCover(index);
    presentBook(false);
    browser.loadCover(index);
}

void LibraryTools::presentBook(bool keepPage)
{
    const auto details = browser.details(shownBook);
    const auto status = listing.items.value(shownBook).detail;
    Action download{ strings::get("catalog.download"),
                     status == details.author ? QString() : status,
                     "libraryCatalogDownload",
                     {} };
    if (details.downloaded) {
        // Reading starts from here, without the way back through the catalog.
        download.title = strings::get("library.start_reading");
        download.name = "libraryCatalogRead";
        download.run = [this, path = details.file] { readDownloaded(path); };
    } else if (details.epub)
        download.run = [this, index = shownBook] { browser.select(index); };
    screen.library()->showHostBook(
            listing.title.isEmpty() ? strings::get("catalog.storyteller") : listing.title,
            { details.title, details.author, details.description, shownCover }, download,
            [this] {
                shownBook = -1;
                presentCatalog(true);
            },
            keepPage);
}

void LibraryTools::presentCatalog(bool keepPage)
{
    if (shownBook >= 0) {
        presentBook(keepPage);
        return;
    }
    const auto heading =
            listing.title.isEmpty() ? strings::get("catalog.storyteller") : listing.title;
    QVector<Action> actions;
    actions.append(Action{ strings::get("catalog.folder"),
                           browser.folder().isEmpty() ? strings::get("catalog.folder_not_selected")
                                                      : browser.folder(),
                           "libraryCatalogFolder", [this] {
                               const auto folder = browser.folder();
                               pick(Picker::Download,
                                    QFileInfo(folder).isDir() ? folder : storageRoot);
                           } });
    if (loadingCatalog || !listing.error.isEmpty() || listing.items.isEmpty()) {
        const auto status = loadingCatalog ? strings::get("catalog.loading")
                : listing.error.isEmpty()  ? strings::get("catalog.empty")
                                           : listing.error;
        actions.append(Action{ status, {}, "libraryCatalogStatus", {} });
    }
    const auto back = [this] {
        if (!browser.back())
            leavePage();
    };
    // A feed of books only is shown as covers, like the Library's grid.
    bool books = !loadingCatalog && listing.error.isEmpty() && !listing.items.isEmpty();
    for (const auto &item : listing.items)
        books = books && item.book;
    if (books) {
        library::LibraryView::HostGrid grid;
        for (const auto &item : listing.items)
            grid.books.append({ item.title, item.author, {}, {} });
        grid.open = [this](int index) { openBook(index); };
        grid.coversWanted = [this](const QVector<int> &indexes) { browser.loadCovers(indexes); };
        if (listing.more)
            grid.lastPageShown = [this] { browser.more(); };
        screen.library()->showHostGrid(heading, actions, grid, back, keepPage);
        return;
    }
    if (!loadingCatalog) {
        for (int i = 0; i < listing.items.size(); ++i) {
            const auto &item = listing.items[i];
            actions.append(Action{ item.title, item.detail,
                                   QStringLiteral("libraryCatalogRow%1").arg(i), [this, i] {
                                       if (listing.items.value(i).book)
                                           openBook(i);
                                       else
                                           browser.select(i);
                                   } });
        }
        if (listing.more)
            actions.append(
                    Action{ strings::get("catalog.load_more"), {}, "libraryCatalogMore", [this] {
                               browser.more();
                           } });
    }
    screen.library()->showHostPage(
            heading, actions,
            [this] {
                if (!browser.back())
                    leavePage();
            },
            keepPage);
}

// The same sign-in as Settings → Sync in the reader, for a device with no book
// to open yet. It saves the same account, so the reader syncs with it too.
void LibraryTools::presentSignIn()
{
    catalogVisible = false;
    QVector<Action> actions;
    if (signingIn) {
        actions.append(
                Action{ strings::get("kosync.server"), signInServer, "librarySignInServer", {} });
        actions.append(Action{ strings::get("kosync.signing_in"), {}, "librarySignInStatus", {} });
    } else {
        const char *keys[] = { "kosync.server", "kosync.username", "kosync.password" };
        QString *values[] = { &signInServer, &signInUsername, &signInPassword };
        for (int field = 0; field < 3; ++field) {
            const auto label = strings::get(keys[field]);
            const bool secret = field == 2;
            auto *value = values[field];
            actions.append(Action{
                    label, secret && !value->isEmpty() ? QStringLiteral("••••••••") : *value,
                    QStringLiteral("librarySignInField%1").arg(field),
                    [this, label, value, field, secret] {
                        // Use HTTPS as the default when the server has not been set.
                        screen.library()->editHostText(
                                label,
                                field == 0 && value->isEmpty() ? QStringLiteral("https://")
                                                               : *value,
                                secret, [this, value, field, secret](QString text) {
                                    // An address without a scheme uses HTTPS.
                                    if (field == 0)
                                        text = opds::catalogUrl(text).toString();
                                    *value = secret ? text : text.trimmed();
                                    presentSignIn();
                                });
                    } });
        }
        actions.append(Action{
                strings::get("kosync.login"), {}, "librarySignIn", [this] { signIn(false); } });
        actions.append(
                Action{ strings::get("storyteller.qr_login"), {}, "librarySignInCode", [this] {
                           signIn(true);
                       } });
    }
    screen.library()->showHostPage(strings::get("storyteller.qr_title"), actions,
                                   [this] { leavePage(); });
}

void LibraryTools::signIn(bool withCode)
{
    const auto fail = [this](const QString &error) {
        signingIn = false;
        presentSignIn();
        screen.library()->showNotice(strings::get("storyteller.qr_title"), error);
    };
    const auto request = ++signInRequest;
    const auto done = [this, request, fail](const QString &error) {
        if (request != signInRequest)
            return;
        // The client reports from inside its own request. Leave it first.
        QTimer::singleShot(0, this, [this, request, fail, error] {
            if (request != signInRequest)
                return;
            signInPassword.clear();
            if (!error.isEmpty())
                fail(error);
            else if (kosync::readStorytellerCatalog(syncAccount).url.isEmpty())
                // A password also signs in to other sync servers, which have no catalog.
                fail(strings::get("storyteller.qr_server_required"));
            else
                openCatalog();
        });
    };
    signingIn = true;
    presentSignIn();
    if (withCode)
        sync->loginWithDevice(
                signInServer,
                [this, request](const QString &url, const QString &code, const QByteArray &qr) {
                    if (request != signInRequest)
                        return;
                    screen.library()->showDeviceLogin(url, code, qr, [this] {
                        ++signInRequest;
                        sync->cancel();
                        signingIn = false;
                        presentSignIn();
                    });
                },
                done);
    else
        // The empty callback asks the client to find out which server this is.
        sync->login(signInServer, signInUsername, signInPassword, done, [](const QString &) { });
}

void LibraryTools::pick(Picker purpose, QString path)
{
    catalogVisible = false;
    const auto id = ++pickerRequest;
    const char *titleKey = purpose == Picker::OpenBook ? "library.open_book"
            : purpose == Picker::Download              ? "catalog.choose_folder"
            : purpose == Picker::Wallpaper             ? "library.sleep_wallpapers"
                                                       : "library.add_folder";
    const auto heading = strings::get(titleKey);
    const auto back = [this, purpose] {
        ++pickerRequest;
        if (purpose == Picker::Download) {
            catalogVisible = true;
            presentCatalog(true);
        } else
            leavePage();
    };
    screen.library()->showHostPage(heading, { Action{ path, {}, "libraryFolderPath", {} } }, back);
    QThreadPool::globalInstance()->start([guard = QPointer<LibraryTools>(this), id,
                                          root = storageRoot, path, purpose, heading, back] {
        auto location = listFolder(root, path, purpose == Picker::OpenBook);
        if (location.path.isEmpty() && path != root)
            location = listFolder(root, root, purpose == Picker::OpenBook);
        QMetaObject::invokeMethod(
                QCoreApplication::instance(),
                [guard, id, location = std::move(location), purpose, heading, back] {
                    if (!guard || guard->pickerRequest != id)
                        return;
                    auto &owner = *guard;
                    if (location.path.isEmpty()) {
                        back();
                        owner.screen.library()->showNotice(
                                heading, strings::get("library.folder_picker_unavailable"));
                        return;
                    }
                    QVector<Action> actions;
                    actions.append(Action{ location.path, {}, "libraryFolderPath", {} });
                    if (!location.parent.isEmpty())
                        actions.append(Action{ QStringLiteral(".."), location.parent,
                                               "libraryFolderUp", [&owner, purpose, location] {
                                                   owner.pick(purpose, location.parent);
                                               } });
                    if (purpose != Picker::OpenBook)
                        actions.append(
                                Action{ strings::get("library.choose_folder"),
                                        {},
                                        "libraryFolderSelect",
                                        [&owner, purpose, path = location.path] {
                                            if (purpose == Picker::Download) {
                                                owner.catalogVisible = true;
                                                owner.browser.setFolder(path);
                                            } else {
                                                owner.leavePage();
                                                if (purpose == Picker::Wallpaper)
                                                    owner.wallpapers.setFolder(path);
                                                else
                                                    owner.store.addFolder(
                                                            { path, QFileInfo(path).fileName() });
                                            }
                                        } });
                    for (const auto &entry : location.entries) {
                        const auto name = entry.fileName();
                        const auto path = entry.absoluteFilePath();
                        if (entry.isDir()
                            && !name.endsWith(QStringLiteral(".sdr"), Qt::CaseInsensitive))
                            actions.append(Action{ name, {}, {}, [&owner, purpose, path] {
                                                      owner.pick(purpose, path);
                                                  } });
                        else if (entry.isFile() && library::isBookName(name))
                            actions.append(Action{
                                    name, {}, {}, [&owner, path] { owner.openFile(path); } });
                    }
                    owner.screen.library()->showHostPage(heading, actions, back);
                },
                Qt::QueuedConnection);
    });
}

void LibraryTools::leavePage()
{
    ++pickerRequest;
    ++signInRequest;
    sync.reset();
    signInPassword.clear();
    catalogVisible = false;
    browser.close();
    screen.library()->closeHostPage();
}

void LibraryTools::readDownloaded(const QString &path)
{
    const auto request = ++pickerRequest;
    store.importBook(path, [guard = QPointer<LibraryTools>(this), path, request](bool added) {
        if (!guard || request != guard->pickerRequest)
            return;
        if (!added) {
            guard->screen.library()->showNotice(strings::get("catalog.storyteller"),
                                                strings::get("catalog.unreadable"));
            return;
        }
        guard->leavePage();
        emit guard->screen.bookRequested(path);
    });
}

void LibraryTools::openFile(const QString &path)
{
    const QFileInfo file(path);
    if (!file.isFile() || file.isSymLink()
        || !inside(QFileInfo(storageRoot).canonicalFilePath(), file.canonicalFilePath())) {
        screen.library()->showNotice(strings::get("library.open_book"),
                                     strings::get("library.book_picker_unavailable"));
        return;
    }
    const auto canonical = file.canonicalFilePath();
    const auto request = ++pickerRequest;
    store.importBook(canonical,
                     [guard = QPointer<LibraryTools>(this), canonical, request](bool added) {
                         if (!guard || request != guard->pickerRequest)
                             return;
                         if (!added) {
                             guard->screen.library()->showNotice(
                                     strings::get("library.open_book"),
                                     strings::get("library.book_picker_unavailable"));
                             return;
                         }
                         guard->leavePage();
                         emit guard->screen.bookRequested(canonical);
                     });
}

void LibraryTools::deleteFile(const QString &key)
{
    writes.post(
            [root = storageRoot, key] {
                mainthread::blocking("kindle-delete-book");
                const auto base = QFileInfo(root).canonicalFilePath();
                const QFileInfo file(key);
                const auto canonical = file.canonicalFilePath();
                return canonical != base && inside(base, canonical) && file.isFile()
                        && !file.isSymLink() && library::isBookName(file.fileName())
                        && QFile::remove(canonical);
            },
            [guard = QPointer<LibraryTools>(this), key](bool removed) {
                QMetaObject::invokeMethod(
                        QCoreApplication::instance(),
                        [guard, key, removed] {
                            if (!guard)
                                return;
                            if (removed)
                                guard->store.removeBook(key);
                            else
                                guard->screen.library()->showNotice(
                                        strings::get("library.delete_book"),
                                        strings::get("library.delete_failed"));
                        },
                        Qt::QueuedConnection);
            });
}
} // namespace kobalt::kindle
