#pragma once
#include "library/opds/browser.h"
#include "storage/record_writer.h"
#include <QImage>
#include <QNetworkAccessManager>

namespace kobalt::library {
class Store;
class LibraryView;
} // namespace kobalt::library

namespace kobalt::standalone {
class StartScreen;
}

namespace kobalt::kindle {
class SleepWallpapers;
class Device;

class LibraryTools final : public QObject
{
public:
    LibraryTools(standalone::StartScreen &screen, library::Store &store,
                 SleepWallpapers &wallpapers, Device &device, QString storageRoot, QString profile,
                 QString syncAccount);
    void configure(library::LibraryView &view);

private:
    enum class Picker { AddFolder, OpenBook, Download, Wallpaper };
    void openCatalog(bool storyteller);
    void presentCatalog(bool keepPage);
    void openBook(int index);
    void presentBook(bool keepPage);
    void editAccount(bool fromCatalog);
    void pick(Picker purpose, QString path);
    void leavePage();
    void openFile(const QString &path);
    void deleteFile(const QString &key);

    standalone::StartScreen &screen;
    library::Store &store;
    SleepWallpapers &wallpapers;
    Device &device;
    const QString storageRoot, syncAccount, profile;
    QNetworkAccessManager network;
    opds::Browser browser;
    storage::RecordWriter writes{ storage::RecordWriter::Delivery::All };
    opds::Account draft;
    opds::Listing listing;
    bool catalogVisible = false, storyteller = false, loadingCatalog = false;
    // The book whose page is open, or -1 on the list.
    int shownBook = -1;
    QImage shownCover;
    quint64 pickerRequest = 0;
    quint64 themeRequest = 0;
};
} // namespace kobalt::kindle
