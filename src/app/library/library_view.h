#pragma once
#include "ui/controls/panels.h"
#include "library/library_index.h"
#include "platform/api/keyboard_controller.h"
#include "platform/api/reader_update.h"
#include <functional>

class QLineEdit;
class QPushButton;

namespace kobalt {
class SavedWords;
class WordList;
class WordPage;
struct SavedWord;
} // namespace kobalt

namespace kobalt::ui {
class CellButton;
class CaptionDropdown;
class PagerBar;
class ModalOverlay;
class ActionMenu;
class LoadingIndicator;
} // namespace kobalt::ui

namespace kobalt::library {
class AboutScreen;
class BookPages;
class FolderPage;
class HostPage;
class SortSheet;

// The Android and desktop library. It draws in device pixels on the reader's
// canvas, with the reader's header, rows, pager and dialogs. The host owns the
// index and every file operation; the view only reports what was chosen.
class LibraryView final : public ui::Panel
{
public:
    LibraryView(const Index &index, std::function<QString(const QString &)> coverPath,
                QWidget *parent = nullptr, QString fixedBookFolder = {});
    ~LibraryView() override;
    // Call after the index changes. While scanning, the view redraws at most
    // once a second, which keeps e-paper refreshes down.
    void refresh();
    void setScanning(bool scanning, int found);
    void cacheCover(const Book &book, const QImage &image);
    QImage cachedCover(const QString &key, bool readFile = false) const;

    bool isScanning() const { return scanning; }

    void setDark(bool dark);
    void setKeyboardFactory(KeyboardFactory factory);
    void showNotice(const QString &title, const QString &message);
    // The system back action: closes the topmost layer. False when only the
    // library itself is left.
    bool dismiss();
    void pageButton(int direction);

    std::function<void(const QString &key)> openBook, removeFolder, removeBook;
    // Opens a book at a saved word's position.
    std::function<void(const QString &key, const QString &position)> openPassage;
    // Adds My Words to the menu. Words live in the profile database there.
    void setWordsDirectory(const QString &directory);

    // The host supplies the current settings when the reader returns to the Library.
    void setReaderPreferences(const QJsonObject &preferences);

    const QJsonObject &readerPreferences();
    // The Library book a saved word came from, found by its path first and
    // then by the content fingerprint of books with the same title. Empty when
    // the book is not in the Library.
    QString bookFor(const SavedWord &word) const;
    std::function<void(const QString &key, Book::Mark mark)> markBook;
    // Reads a book's description for its About page. Without it the book
    // menu has no About entry.
    std::function<void(const QString &key, std::function<void(const QString &)> done)> describeBook;
    CheckForUpdate checkForUpdate;
    UpdateChannelPreference updatePreference;
    std::function<void()> addFolder, openFile, rescan, exitApp, openPocketBookIntegration;
    std::function<void(const Settings &settings)> settingsChanged;
    // On Android a book opened on its own is Kobalt's copy, which removal
    // deletes. The confirmation says so.
    bool singleBooksAreCopies = false;
    // Optional host folder pickers: dictionaries, fonts, custom pins, in that order.
    std::function<QStringList()> resourceFolderLabels;
    std::function<void(int kind, bool clear)> chooseResourceFolder;

    struct HostAction
    {
        QString title, detail, name;
        std::function<void()> run;
    };

    void setHostActions(QVector<HostAction> actions);
    void showHostPage(const QString &title, const QVector<HostAction> &actions,
                      std::function<void()> back, bool keepPage = false);
    void closeHostPage();

    // A page about one book offered by a host: its cover and description.
    struct HostBook
    {
        QString title, author, description;
        QImage cover;
    };

    void showHostBook(const QString &heading, const HostBook &book, const HostAction &action,
                      std::function<void()> back, bool keepPage);

    // A host's books as a grid of covers below the page's rows, drawn like
    // the Library's own grid.
    struct HostGrid
    {
        // Each book's title and author. Covers arrive through setHostCover.
        QVector<HostBook> books;
        std::function<void(int index)> open;
        // The books on the page shown that have no cover yet.
        std::function<void(const QVector<int> &indexes)> coversWanted;
        // The grid's last page is on screen, so a host can fetch more books.
        std::function<void()> lastPageShown;
    };

    void showHostGrid(const QString &title, const QVector<HostAction> &actions,
                      const HostGrid &grid, std::function<void()> back, bool keepPage);
    void setHostCover(int index, const QImage &cover);
    QImage hostCover(int index) const;
    void editHostText(const QString &title, const QString &value, bool secret,
                      std::function<void(QString)> submit);
    // The code a host shows while a server waits for approval from another
    // device. Another overlay or host page replaces it without cancelling.
    void showDeviceLogin(const QString &url, const QString &code, const QByteArray &svg,
                         std::function<void()> cancelled);
    void addHostToggles(std::function<void(bool)> darkChanged, std::function<void()> wifiChanged);
    void setHostWifi(bool enabled, bool connected, int strength);
    void showCoverLabels();
    std::function<void(const QString &key)> deleteBook;

protected:
    void resizeEvent(QResizeEvent *) override;
    void hideEvent(QHideEvent *) override;
    void paintEvent(QPaintEvent *) override;

private:
    const Index &index;
    const QString fixedBookFolder;
    std::function<QString(const QString &)> coverPath;
    ui::CellButton *search, *more, *closeSearch;
    ui::WifiIndicator *hostWifi = nullptr;
    ui::CellButton *hostDark = nullptr;
    QVector<ui::CellButton *> modes;
    QLineEdit *query;
    std::unique_ptr<KeyboardController> keyboard;
    KeyboardFactory hostKeyboardFactory;
    std::unique_ptr<KeyboardController> hostKeyboard;
    ui::CaptionDropdown *sort;
    ui::LoadingIndicator *progress;
    BookPages *pages;
    ui::PagerBar *pager;
    QWidget *empty;
    SortSheet *sortSheet = nullptr;
    ui::ActionMenu *moreSheet = nullptr;
    FolderPage *folderPage = nullptr;
    HostPage *hostPage = nullptr;
    QVector<HostAction> hostActions;
    AboutScreen *about = nullptr;
    std::unique_ptr<SavedWords> savedWords;
    QString savedWordsDirectory;
    // Firmware 4's GCC 4.9 has no std::optional.
    QJsonObject savedPreferences;
    bool preferencesRead = false;
    bool moreSheetWords = false;
    WordList *wordList = nullptr;
    WordPage *wordPage = nullptr;
    void showWords();
    void openWord(const SavedWord &word);
    ui::ModalOverlay *overlay = nullptr;
    QTimer *throttle;
    bool scanning = false, searching = false, dark = false;
    // Counts About pages asked for, so a late description is not shown.
    quint64 aboutRequest = 0;
    // The left edge of the Wi-Fi cell, which draws its own divider.
    int wifiLeft = -1;
    void showBookAbout(const QString &key);
    int found = 0;
    void arrange(bool showPager);
    void rebuild(bool keepPage = true);
    void applySettings(const Settings &settings);
    void showBookMenu(const QString &key);
    void showMoreSheet();
    void showMenu(ui::ActionMenu *menu, const char *name);
    void confirmRemove(const QString &key, bool deleteFile = false);
    void showFolders();
    void showResourceFolders();
    void showAbout();
    void closeOverlay();
    QWidget *buildEmpty();
    void setSearching(bool value);
    void hideSearchKeyboard();
};
} // namespace kobalt::library
