#pragma once
#include "platforms/standalone/reader.h"
#include "library/library_store.h"
#include "opds/browser.h"
#include <QNetworkAccessManager>
#include <QWidget>

class QStackedWidget;
class QPushButton;
class QLabel;

namespace kobalt::standalone {
class StartScreen;
class WidgetCanvas;
} // namespace kobalt::standalone

namespace kobalt::kindle {
class Device;
class FolderBrowser;
class Updater;
class SleepWallpapers;

class Window final : public QWidget
{
    Q_OBJECT
public:
    Window(storage::Paths paths, EngineFontInputs fonts, QString placeholder, QString libraryRoot,
           QString folderStorageRoot = QStringLiteral("/mnt/us"));
    ~Window() override;
    void openBook(const QString &path, const QString &position = {});
    void closeBook();

    ReaderWindow *readerWindow() const { return controller.window(); }

    QJsonObject savedState(const QString &path) const { return controller.savedState(path); }

    bool idle() const { return controller.idle(); }

    bool deviceFailed() const { return deviceFailure; }

    // The user chose to update; the supervisor acts on the exit status.
    bool updateRequested() const;

    bool libraryContains(const QString &path) const;
    void setPreview(bool enabled);
    void setBottomInset(int pixels);
    QWidget *startScreen() const;
    void startDeviceLifecycle();
#ifdef KOBALT_KINDLE_NATIVE_TESTING
    void simulatePowerEvent(const QByteArray &event);
    void simulateBattery(int percent, bool charging);
#endif
signals:
    void bookOpened();
    void bookClosed();
    void bookFailed(QString error);

protected:
    void resizeEvent(QResizeEvent *) override;
    void closeEvent(QCloseEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

private:
    std::shared_ptr<Device> device;
    FolderBrowser *folderBrowser;
    QNetworkAccessManager catalogNetwork;
    opds::Browser *catalog = nullptr;
    bool catalogFolderPending = false;
    Updater *updater = nullptr;
    static constexpr int maxQuietUpdateChecks = 3;
    bool quietUpdateCheck = false, updateChecking = false;
    int quietUpdateChecks = 0;
    int bottomBand = 0;
    standalone::ReaderController controller;
    library::Store store;
    QString openedKey, libraryRoot, pendingOpen, pendingPosition;
    QStackedWidget *stack;
    standalone::StartScreen *start;
    standalone::WidgetCanvas *canvas;
    QLabel *sleepView, *retirementView;
    SleepWallpapers *wallpapers = nullptr;
    QTimer standby;
    bool closing = false, failed = false;
    bool deviceFailure = false;
    bool exitFramePending = false, exitFrameReady = false;
    bool preview = false;
    QSize readerPixels() const;
    void sizeCanvas();
    void recordProgress();
    void sleepingChanged(bool sleeping);
    QImage librarySleepFrame() const;
    void updateSleepView();
    void prepareWallpaper();
};
} // namespace kobalt::kindle
