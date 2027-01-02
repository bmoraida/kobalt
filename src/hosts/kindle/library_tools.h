#pragma once
#include "library/opds/browser.h"
#include "storage/record_writer.h"
#include <QImage>
#include <QNetworkAccessManager>
#include <memory>

namespace kobalt::library {
class Store;
class LibraryView;
} // namespace kobalt::library

namespace kobalt::kosync {
class Client;
}

namespace kobalt::shell {
class StartScreen;
}

namespace kobalt::kindle {
class SleepWallpapers;
class Device;

class LibraryTools final : public QObject
{
public:
    LibraryTools(shell::StartScreen &screen, library::Store &store, SleepWallpapers &wallpapers,
                 Device &device, QString storageRoot, QString profile, QString syncAccount,
                 bool inAppUpdates);
    ~LibraryTools() override;
    void configure(library::LibraryView &view);

private:
    enum class Picker { AddFolder, OpenBook, Download, Wallpaper };
    void openCatalog();
    void presentCatalog(bool keepPage);
    void openBook(int index);
    void presentBook(bool keepPage);
    void presentSignIn();
    void signIn(bool withCode);
    void pick(Picker purpose, QString path);
    void leavePage();
    void openFile(const QString &path);
    void readDownloaded(const QString &path);
    void deleteFile(const QString &key);

    shell::StartScreen &screen;
    library::Store &store;
    SleepWallpapers &wallpapers;
    Device &device;
    const QString storageRoot, syncAccount, profile;
    const bool inAppUpdates;
    QNetworkAccessManager network;
    opds::Browser browser;
    storage::RecordWriter writes{ storage::RecordWriter::Delivery::All };
    // Storyteller sign-in from the Library. The client lives while its page is open.
    std::unique_ptr<kosync::Client> sync;
    QString signInServer, signInUsername, signInPassword;
    bool signingIn = false;
    quint64 signInRequest = 0;
    opds::Listing listing;
    bool catalogVisible = false, loadingCatalog = false;
    // The book whose page is open, or -1 on the list.
    int shownBook = -1;
    QImage shownCover;
    quint64 pickerRequest = 0;
    quint64 themeRequest = 0;
};
} // namespace kobalt::kindle
