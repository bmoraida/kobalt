#include "platform/posix/diagnostics.h"
#include "window.h"
#include "screen_route.h"
#include <QCommandLineParser>
#include "services.h"
#include <QIcon>
#include <QProcess>
#include <QMessageBox>
#include "engine_monitor.h"
#include "assets/assets.h"
#include "assets/bundled_fonts.h"
#include "ui/style/fonts.h"
#include "support/reading_density.h"
#include "support/diagnostics.h"
#include <QApplication>
#include <QFileOpenEvent>
#include <QScreen>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QDir>
#include <QDebug>
#include <QTextStream>
#include <QFile>
#include <QPixmap>
#include <optional>

namespace {
bool saveScreenshot(QWidget *root, const QString &path)
{
    QFile output(path);
    if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        QTextStream(stderr) << "Could not create " << path << ": " << output.errorString()
                            << Qt::endl;
        return false;
    }
    if (!root->grab().save(&output, "PNG") || !output.flush()) {
        QTextStream(stderr) << "Could not save PNG " << path << ": " << output.errorString()
                            << Qt::endl;
        output.remove();
        return false;
    }
    return true;
}

class Application final : public QApplication
{
public:
    using QApplication::QApplication;
    std::function<void(QString)> open;
    QString pending;

    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::FileOpen) {
            const auto path = static_cast<QFileOpenEvent *>(event)->file();
            if (open)
                open(path);
            else
                pending = path;
            return true;
        }
        return QApplication::event(event);
    }
};
} // namespace

int main(int argc, char **argv)
{
    using namespace kobalt;
#ifdef Q_OS_MACOS
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "cocoa:fontengine=freetype");
#endif
    // Qt selects its platform before QCommandLineParser can process the options.
    for (int i = 1; i < argc; ++i) {
        const QByteArray arg(argv[i]);
        if (arg == "--")
            break;
        if (arg == "--screenshot" || arg.startsWith("--screenshot="))
            qputenv("QT_QPA_PLATFORM", "minimal:enable_fonts:freetype");
    }
    FontCopies copies;
    // Keep screenshot storage through aboutToQuit (SQLite) and Qt's
    // post routines (diagnostics), including failed screen routes.
    std::optional<QTemporaryDir> profile;
    Application app(argc, argv);
    app.setApplicationName(QStringLiteral(KOBALT_PROFILE_NAME));
    app.setOrganizationName("Kobalt");
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addPositionalArgument("book", "Book to open", "[book]");
    parser.addOption({ "screen", "Press widget IDs in order and stop at the last visible ID.",
                       "library|reader/id/.../destination" });
    parser.addOption(
            { "screenshot", "Save the --screen destination as a headless PNG and quit.", "path" });
    parser.process(app);
    const auto screenshot = parser.value("screenshot");
    const auto books = parser.positionalArguments();
    const auto route = parser.value("screen").split('/');
    if (books.size() > 1
        || (parser.isSet("screenshot") && (!parser.isSet("screen") || screenshot.isEmpty()))
        || (parser.isSet("screen")
            && (route.size() < 2 || route.contains(QString())
                || (route.first() != "library" && route.first() != "reader")
                || (route.first() == "library" && !books.isEmpty()))))
        parser.showHelp(2);
    app.setStyle("Fusion");
#ifdef Q_OS_MACOS
    const auto iconPath = QCoreApplication::applicationDirPath() + "/../Resources/Kobalt.icns";
    app.setWindowIcon(QIcon(iconPath));
#endif
    AssetBundle assets(QDir(QCoreApplication::applicationDirPath())
                               .absoluteFilePath(QStringLiteral(KOBALT_RUNTIME_ASSET_PATH)),
                       QStringLiteral(KOBALT_VERSION));
    if (!assets.available() || !ui::initializeInterfaceFonts(assets)) {
        qCritical() << "Kobalt bundled assets are unavailable";
        return 2;
    }
    readingPpi.store(300);
    ui::setDensity(300);
    app.setFont(ui::interfaceFont());
    if (!screenshot.isEmpty() && !profile.emplace().isValid()) {
        qCritical() << "Could not create screenshot profile:" << profile->errorString();
        return 2;
    }
    const auto root = profile ? profile->path()
                              : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    setDiagnosticSystem(platform::processDiagnosticSystem());
    initializeDiagnostics(root + "/diagnostics");
    bool reset = false;
    const auto run = [&] {
        desktop::Window window(storage::Paths{ root + "/config" },
                               engineFontInputs(assets, {}, root + "/fonts"),
                               placeholderFontFamily(assets, copies));
        if (screenshot.isEmpty())
            window.resize(window.size().boundedTo(app.primaryScreen()->availableGeometry().size()
                                                  - QSize(80, 80)));
        app.open = [&window](const QString &path) {
            window.openBook(path);
            window.show();
            window.raise();
        };
        desktop::EngineMonitor monitor(&window);
        setDiagnosticObserver(monitor.observer());
        QObject::connect(&window, &desktop::Window::engineMonitorRequested, &monitor, [&monitor] {
            monitor.show();
            monitor.raise();
            monitor.activateWindow();
        });
        QObject::connect(&window, &desktop::Window::profileResetConfirmed, &app, [&] {
            reset = true;
            app.quit();
        });
        window.show();
        if (screenshot.isEmpty() && qgetenv("KOBALT_ENGINE_MONITOR") == "1") {
            const QRect available = app.primaryScreen()->availableGeometry();
            window.move(available.topLeft());
            monitor.resize(qMax(640, available.width() - window.frameGeometry().width() - 24),
                           qMin(800, available.height() - 60));
            monitor.move(
                    qMin(available.right() - monitor.width(), window.frameGeometry().right() + 16),
                    available.top() + 24);
            monitor.show();
        }
        const auto path = app.pending.isEmpty() ? books.value(0) : app.pending;
        bool routeFailed = !screenshot.isEmpty();
        if (parser.isSet("screen")) {
            desktop::openScreen(window, route, path, [&](QWidget *screen) {
                routeFailed =
                        !screen || (!screenshot.isEmpty() && !saveScreenshot(screen, screenshot));
                // Let the reader drain before the application exits.
                if (routeFailed || !screenshot.isEmpty())
                    window.close();
            });
        } else if (!path.isEmpty()) {
            QTimer::singleShot(0, &window, [&window, path] { window.openBook(path); });
        }
        const int result = app.exec();
        app.open = {};
        setDiagnosticObserver({});
        return routeFailed ? 2 : result;
    };
    const int result = run();
    if (reset) {
        pauseDiagnostics(true);
        const auto error = desktop::removeDesktopProfile(root);
        if (!error.isEmpty())
            QMessageBox::warning(nullptr, QObject::tr("Reset Kobalt Profile"), error);
        if (!QProcess::startDetached(QCoreApplication::applicationFilePath(), {}))
            QMessageBox::warning(nullptr, QObject::tr("Restart Kobalt"),
                                 QObject::tr("Please open Kobalt again."));
    }
    return result;
}
