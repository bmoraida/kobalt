#pragma once
#include "hosts/shared/reader_lifecycle_controller.h"
#include "library/library_store.h"
#include "hosts/shared/updates/ota.h"
#include "network.h"
#include <QElapsedTimer>
#include <QWidget>
#ifdef KOBALT_DEVICE_EVAL
#  include "tools/scenario/device.h"
#endif

class QStackedWidget;
class QPushButton;
class QLabel;

namespace kobalt::library {
class TransferDialog;
}

namespace kobalt::shell {
class StartScreen;
class WidgetCanvas;
} // namespace kobalt::shell

namespace kobalt::kindle {
class BatteryMonitor;
class Device;
class SleepWallpapers;
class LibraryTools;
class BookTransfer;

class Splash final : public QWidget
{
public:
    enum class Mode { Starting, Returning, Restarting };

    explicit Splash(Mode mode, QWidget *parent = nullptr) : QWidget(parent), mode(mode) { }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    Mode mode;
};

class Window final : public QWidget
{
    Q_OBJECT
public:
    Window(storage::Paths paths, EngineFontInputs fonts, QString placeholder,
           QString libraryOverride, const readerota::Installation &running, const QUrl &feed,
           const QString &storageRoot = QStringLiteral("/mnt/us"));
    ~Window() override;
    void openBook(const QString &path, const QString &position = {},
                  const QString &fingerprint = {});
    void closeBook();

    ReaderWindow *readerWindow() const { return controller.window(); }

    QJsonObject savedState(const QString &path) const { return controller.savedState(path); }

    void resumeAfterUpdate(const QString &resumeFile, bool updated);
    void announceUpdate(const QString &book);
    void interruptClose();

    bool restarting() const
    {
        return restartRequested && closing && controller.idle() && !deviceFailure;
    }

    QString restartBook() const { return resumePath; }

    bool idle() const { return controller.idle(); }

    bool deviceFailed() const { return deviceFailure; }

    // After the event loop ends, when no window takes input.
    void saveBatteryHistory();

    bool libraryContains(const QString &path) const;
    void setPreview(bool enabled);
    void startDeviceLifecycle();
#ifdef KOBALT_DEVICE_EVAL
    void startBenchmark(scenario::DeviceRun &run, const QString &config);
#endif
#ifdef KOBALT_KINDLE_NATIVE_TESTING
    bool deviceInitialized() const;

    shell::WidgetCanvas *readerCanvas() const { return canvas; }

    void simulateUpdateReady(std::function<void()> cancel = {})
    {
        restartAfterUpdate(std::move(cancel));
    }

    void simulatePowerEvent(const QByteArray &event);
    void simulateBattery(int percent, bool charging);
#endif
signals:
    void bookOpened();
    void bookClosed();
    void bookFailed(QString error);

protected:
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void closeEvent(QCloseEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

private:
    std::shared_ptr<Device> device;
    std::unique_ptr<BatteryMonitor> battery;
    const ReaderHostServices host;
    CheckForUpdate check;
    std::shared_ptr<SleepWallpapers> wallpapers;
    // The controller can return orientation to the host during destruction.
    QPointer<QStackedWidget> stack;
    ReaderLifecycleController controller;
    library::Store store;
    std::unique_ptr<LibraryTools> libraryTools;
    std::unique_ptr<BookTransfer> transfer;
    std::function<void()> rescanLibrary;
    bool transferredBooks = false, closeAfterTransfer = false;
    QString openedKey, libraryRoot, pendingOpen, pendingPosition, pendingFingerprint;
    shell::StartScreen *start;
    shell::WidgetCanvas *canvas;
    QLabel *sleepView, *retirementView;
    QTimer standby;
    WifiIdle wifiIdle;
    QElapsedTimer uptime;
    ReaderLifecycleController::CloseReason exitReason =
            ReaderLifecycleController::CloseReason::Interactive;
    void restartAfterUpdate(std::function<void()> cancel = {});
    QString resumePath;
    bool restartRequested = false;
    bool finishingSettings = false;
    std::function<void()> cancelUpdate;
    bool closing = false, failed = false;
    bool deviceFailure = false;
    bool announceLibraryWhenReady = false;
    bool exitFramePending = false, exitFrameReady = false;
    bool preview = false;
    bool wallpaperAwaited = false;
    int bottomInset = 0;
    int readerAngle = 0;
    QSize readerPixels() const;
    void sizeCanvas();
    void sleepingChanged(bool sleeping);
    library::TransferDialog *transferBooks(QWidget *owner, const QString &storageRoot);
    QString transferReason() const;
    void showTransferredBooks();
    void turnOffIdleWifi();
    QImage librarySleepFrame() const;
    void prepareLibraryWallpaper();
    void updateSleepView();
};
} // namespace kobalt::kindle
