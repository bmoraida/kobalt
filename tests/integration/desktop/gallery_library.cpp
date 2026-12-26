#include "suite.h"
#include "ui/style/widget_theme.h"

#include "fixture.h"
#include "app/reader/settings/kosync_page.h"
#include <QFile>
#include <algorithm>

using namespace desktop_tests;

void ScreenshotTests::screens_data()
{
    screenshotVariants();
}

void ScreenshotTests::screens()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark, false, false, true, true);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto device = screenshotDevice(preset);
    const auto name = device + ('-' + screenshotTheme(dark));
    // Onboarding is part of the Library and follows both themes.
    auto *start = fixture.window.findChild<standalone::StartScreen *>();
    QTRY_VERIFY(start && start->library()->size() == librarySize(preset));
    QVERIFY(capture(fixture, name + "-library-empty"));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    auto *reader = fixture.window.readerWindow();
    QVERIFY(reader);
    QCOMPARE(kobalt::ui::WidgetTheme::locallyDark(reader), dark);
    QVERIFY(hasText(reader->findChild<QWidget *>("readingPage")->grab().toImage()));
    QVERIFY(capture(fixture, name + "-cover"));
    openPrologueBody(fixture);
    QVERIFY(capture(fixture, name + "-reading"));
    tour(fixture, name, true);
    if (QTest::currentTestFailed())
        return;
    reader = fixture.window.readerWindow();
    QVERIFY(reader);
    QVERIFY(fixture.press("bookmarkListClose"));
    QTRY_VERIFY(!fixture.visible("bookmarkList"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsKosync"));
    QVERIFY(fixture.press("kosyncPassword"));
    QTRY_VERIFY(fixture.visible("kosyncInput"));
    auto *input = reader->findChild<QLineEdit *>("kosyncInput");
    QVERIFY(input);
    input->setText("sample-password");
    QVERIFY(capture(fixture, name + "-kosync-password-masked"));
    QVERIFY(fixture.press("kosyncPasswordReveal"));
    QCOMPARE(input->echoMode(), QLineEdit::Normal);
    QVERIFY(capture(fixture, name + "-kosync-password-shown"));
    QVERIFY(fixture.press("kosyncEditCancel"));
    auto *sync = dynamic_cast<kobalt::reader::KosyncPage *>(fixture.widget("kosyncPage"));
    QVERIFY(sync);
    QFile qr(QFINDTESTDATA("storyteller-device-qr.svg"));
    QVERIFY(qr.open(QIODevice::ReadOnly));
    sync->showDeviceLogin("https://storyteller.example/device", "ABCD-1234", qr.readAll());
    auto *qrDialog = fixture.widget("storytellerQrDialog");
    QVERIFY(qrDialog && qrDialog->isVisible());
    const auto labels = qrDialog->findChildren<QLabel *>();
    QVERIFY(std::any_of(labels.begin(), labels.end(), [](const QLabel *label) {
        return label->isVisible() && label->height() > 0 && !label->pixmap().isNull();
    }));
    QVERIFY(capture(fixture, name + "-storyteller-qr-login"));
    QVERIFY(fixture.press("storytellerQrCancel"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    captureReturnPressed(fixture, name);
}

// Captures the Library About screen without creating a reader or opening a book.
void ScreenshotTests::libraryAbout_data()
{
    screenshotVariants();
}

void ScreenshotTests::libraryAbout()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    auto *start = fixture.window.findChild<standalone::StartScreen *>();
    auto *view = start->library();
    QTRY_COMPARE(view->size(), librarySize(preset));
    view->findChild<QPushButton *>("libraryMore")->click();
    view->findChild<QPushButton *>("libraryMoreAbout")->click();
    QTRY_VERIFY(view->findChild<QWidget *>("libraryAbout")->isVisible());
    QVERIFY(!fixture.window.readerWindow());
    const auto name = screenshotDevice(preset) + '-' + screenshotTheme(dark) + "-library-about";
    auto *next = view->findChild<QPushButton *>("libraryAboutNext");
    auto *counter = view->findChild<QLabel *>("libraryAboutPage");
    QVERIFY(next && counter);
    for (int page = 1; page <= 20; ++page) {
        QVERIFY(capture(fixture, name + (page == 1 ? QString() : '-' + QString::number(page))));
        if (!next->isVisible() || !next->isEnabled())
            break;
        QVERIFY(page < 20);
        const auto previous = counter->text();
        next->click();
        QTRY_VERIFY(counter->text() != previous);
    }
    view->findChild<QPushButton *>("openAcknowledgments")->click();
    auto *first = view->findChild<QPushButton *>("acknowledgment0");
    QTRY_VERIFY(first && first->isVisible() && first->updatesEnabled());
    QVERIFY(capture(fixture,
                    screenshotDevice(preset) + '-' + screenshotTheme(dark)
                            + "-library-acknowledgments"));
    first->click();
    auto *license = view->findChild<QWidget *>("licenseText");
    QTRY_VERIFY(license && license->isVisible() && license->updatesEnabled());
    QVERIFY(capture(fixture,
                    screenshotDevice(preset) + '-' + screenshotTheme(dark) + "-library-license"));
}

void ScreenshotTests::pocketbookIntegration_data()
{
    screenshotVariants();
}

void ScreenshotTests::pocketbookIntegration()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    auto *start = fixture.window.findChild<standalone::StartScreen *>();
    QVERIFY(start);
    start->showLibrary();
    auto *view = start->library();
    QTRY_VERIFY(view->isVisible() && view->size() == librarySize(preset));
    const auto name = screenshotVariant(preset, dark) + "-pocketbook-";
    library::Index index;
    library::LibraryView pocketbookLibrary(index, {}, view, "/mnt/ext1/books");
    pocketbookLibrary.setDark(dark);
    pocketbookLibrary.setGeometry(view->rect());
    pocketbookLibrary.exitApp = [] { };
    pocketbookLibrary.show();
    QWidget page(view);
    page.setGeometry(view->rect());
    page.setAutoFillBackground(true);
    QPointer<pocketbook::Integration> notice;
    pocketbookLibrary.openPocketBookIntegration = [&] {
        page.show();
        page.raise();
        notice = new pocketbook::Integration(&page, &pocketbookLibrary, true, true);
        notice->show();
    };
    pocketbookLibrary.findChild<QPushButton *>("libraryMore")->click();
    auto *entry = pocketbookLibrary.findChild<QPushButton *>("libraryPocketBookIntegration");
    QVERIFY(entry && entry->isVisible());
    QVERIFY(capture(fixture, name + "menu"));
    entry->click();
    QTRY_VERIFY(notice && notice->isVisible());
    QVERIFY(notice->standaloneChoice->isChecked() && notice->apply->isEnabled());
    auto *standaloneHint = notice->findChild<QLabel *>("pocketbookChangeModeHint");
    QVERIFY(standaloneHint && standaloneHint->isVisible());
    QCOMPARE(standaloneHint->text(), strings::get("pocketbook.change_standalone"));
    QVERIFY(capture(fixture, name + "integration"));
    delete notice;
    pocketbook::Integration firstLaunch(&page, &pocketbookLibrary, false, false);
    firstLaunch.show();
    auto *defaultReader = firstLaunch.findChild<QCheckBox *>("pocketbookDefaultReader");
    QVERIFY(defaultReader && !defaultReader->isChecked()
            && !firstLaunch.standaloneChoice->isChecked());
    auto *changeMode = firstLaunch.findChild<QLabel *>("pocketbookChangeModeHint");
    QVERIFY(changeMode && changeMode->isHidden());
    QVERIFY(!firstLaunch.apply->isEnabled());
    QVERIFY(capture(fixture, name + "setup"));
    defaultReader->click();
    QVERIFY(defaultReader->isChecked() && firstLaunch.apply->isEnabled());
    QVERIFY(changeMode->isVisible());
    QCOMPARE(changeMode->text(), strings::get("pocketbook.change_default"));
    QCOMPARE(firstLaunch.apply->text(), strings::get("pocketbook.finish"));
    QVERIFY(capture(fixture, name + "default-reader"));
    firstLaunch.standaloneChoice->click();
    QVERIFY(!defaultReader->isChecked() && firstLaunch.standaloneChoice->isChecked());
    QCOMPARE(changeMode->text(), strings::get("pocketbook.change_standalone"));
    QCOMPARE(firstLaunch.apply->text(), strings::get("pocketbook.continue"));
    pocketbook::Integration configured(&page, &pocketbookLibrary, true, false);
    QVERIFY(configured.findChild<QCheckBox *>("pocketbookDefaultReader")->isChecked());
    QVERIFY(!configured.standaloneChoice->isChecked() && configured.apply->isEnabled());
}

void ScreenshotTests::library_data()
{
    screenshotVariants();
}

void ScreenshotTests::library()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    const auto device = screenshotDevice(preset);
    const auto name = device + ('-' + screenshotTheme(dark)) + "-library";
    captureBook = { { "title", "Library fixtures" },
                    { "fixture", "invented books, authors and generated covers" } };
    const auto resetBook = qScopeGuard([] { captureBook = {}; });
    {
        Fixture fixture(dark);
        QVERIFY(fixture.prepared);
        selectPreview(fixture, preset);
        auto *start = fixture.window.findChild<standalone::StartScreen *>();
        auto *view = start->library();
        auto *canvas = start->libraryCanvas();
        // The portrait phone's Library starts below its camera band.
        QTRY_VERIFY(view->isVisible()
                    && view->geometry().bottomRight() + QPoint(1, 1)
                            == canvas->sceneRect().bottomRight().toPoint()
                    && view->width() > 600);
        view->findChild<QPushButton *>("libraryMore")->click();
        view->findChild<QPushButton *>("libraryMoreFolders")->click();
        QTRY_VERIFY(view->findChild<QWidget *>("libraryFolders")->isVisible());
        QVERIFY(capture(fixture, name + "-folders-empty"));
    }
    for (const bool reading : { true, false }) {
        Fixture fixture(dark, false, true, reading);
        QVERIFY(fixture.prepared);
        selectPreview(fixture, preset);
        auto *start = fixture.window.findChild<standalone::StartScreen *>();
        QVERIFY(start);
        start->showLibrary();
        auto *view = start->library();
        // The preset applies on a short timer; wait until the library has the reader's size.
        auto *canvas = start->libraryCanvas();
        // The portrait phone's Library starts below its camera band.
        QTRY_VERIFY(view->isVisible()
                    && view->geometry().bottomRight() + QPoint(1, 1)
                            == canvas->sceneRect().bottomRight().toPoint()
                    && view->width() > 600);
        // The window starts a scan of the fixture library, and its progress
        // would show in the toolbar.
        QTRY_VERIFY_WITH_TIMEOUT(!view->isScanning(), 10000);
        // The library opens as a cover grid.
        QVERIFY(capture(fixture, name + (reading ? "-grid" : "-grid-new")));
        // The book menus below are captured without About this book, which
        // gets its own capture. One more row does not fit a phone in landscape.
        const auto describe = std::exchange(view->describeBook, {});
        const auto press = [view](const char *control) {
            auto *button = view->findChild<QAbstractButton *>(control);
            QTRY_VERIFY2(button && button->isVisible() && button->isEnabled(), control);
            button->click();
        };
        const auto bookMenu = [view] {
            auto *pages = view->findChild<QWidget *>("libraryPages");
            const QPoint point(pages->width() / 8, pages->height() / 8);
            QContextMenuEvent menu(QContextMenuEvent::Mouse, point, pages->mapToGlobal(point));
            QApplication::sendEvent(pages, &menu);
            QVERIFY(view->findChild<QWidget *>("libraryBookMenu"));
        };
        if (reading) {
            // A pressed cover gets its frame. Releasing on paper opens nothing.
            auto *pages = view->findChild<QWidget *>("libraryPages");
            QVERIFY(pages);
            const QPoint book(pages->width() / 8, pages->height() / 8);
            QTest::mousePress(pages, Qt::LeftButton, Qt::NoModifier, book);
            QVERIFY(capture(fixture, name + "-pressed"));
            QTest::mouseRelease(pages, Qt::LeftButton, Qt::NoModifier,
                                QPoint(pages->width() - 2, pages->height() - 2));
            // The book's menu, opened at once with a secondary click rather than a timed hold.
            QContextMenuEvent menu(QContextMenuEvent::Mouse, book, pages->mapToGlobal(book));
            QApplication::sendEvent(pages, &menu);
            QVERIFY(view->findChild<QWidget *>("libraryBookMenu"));
            QVERIFY(capture(fixture, name + "-book-menu"));
            press("libraryBookMenuRemove");
            QTRY_VERIFY(view->findChild<QPushButton *>("libraryRemoveCancel")->isVisible());
            QVERIFY(capture(fixture, name + "-remove-confirmation"));
            press("libraryRemoveCancel");
        } else {
            bookMenu();
            QVERIFY(capture(fixture, name + "-new-book-menu"));
            QVERIFY(view->dismiss());
        }
        // Home shows only the books in progress, or a note when there are none.
        press("libraryViewHome");
        QVERIFY(capture(fixture, name + (reading ? "-home" : "-home-empty")));
        if (!reading)
            continue;
        bookMenu();
        QVERIFY(capture(fixture, name + "-reading-book-menu"));
        QVERIFY(view->dismiss());
        press("libraryViewList");
        QVERIFY(capture(fixture, name + "-list"));
        press("libraryNext");
        QVERIFY(capture(fixture, name + "-list-next"));
        press("libraryPrevious");
        press("librarySearch");
        auto *query = view->findChild<QLineEdit *>("librarySearchQuery");
        QVERIFY(query && query->isVisible());
        query->setText("Neralis");
        QVERIFY(capture(fixture, name + "-search-results"));
        query->setText("No matching invented book");
        QVERIFY(capture(fixture, name + "-search-empty"));
        press("libraryCloseSearch");
        press("librarySort");
        QVERIFY(capture(fixture, name + "-sort"));
        auto *bySeries = view->findChild<QAbstractButton *>("librarySortSeries");
        QVERIFY(bySeries);
        bySeries->click();
        QVERIFY(capture(fixture, name + "-list-series"));
        press("libraryViewGrid");
        press("librarySort");
        QVERIFY(capture(fixture, name + "-grid-sort"));
        press("libraryCoverSmall");
        QVERIFY(capture(fixture, name + "-grid-small"));
        press("librarySort");
        press("libraryCoverLarge");
        QVERIFY(capture(fixture, name + "-grid-large"));
        press("libraryPrevious"); // The pager wraps from the first page to the last.
        QVERIFY(capture(fixture, name + "-grid-last"));
        press("libraryMore");
        QVERIFY(capture(fixture, name + "-more"));
        press("libraryMoreFolders");
        QTRY_VERIFY(view->findChild<QWidget *>("libraryFolders")->isVisible());
        QVERIFY(capture(fixture, name + "-folders"));
        press("libraryFoldersBack");
        view->setScanning(true, 17);
        auto *progress = dynamic_cast<ui::LoadingIndicator *>(
                view->findChild<QWidget *>("libraryScanProgress"));
        QVERIFY(progress);
        // On the narrowest preset, the caption takes the squares' place.
        // At 150% the six-inch still fits both.
        QTRY_VERIFY(progress->isRunning());
        QCOMPARE(progress->isVisible(), preset != 3);
        // Capture the same revealed animation frame on every run.
        auto *timer = progress->findChild<QTimer *>();
        QVERIFY(timer);
        progress->start(0);
        timer->stop();
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        timer->stop();
        QVERIFY(capture(fixture, name + "-scanning"));
        view->setScanning(false, 17);
        start->showLibraryError("This EPUB could not be opened. Choose another book or try again.");
        QTRY_VERIFY(view->findChild<QPushButton *>("libraryNoticeOk")->isVisible());
        QVERIFY(capture(fixture, name + "-opening-error"));
        if (reading) {
            press("libraryNoticeOk");
            view->setHostActions({
                    { "Storyteller",
                      {},
                      "libraryMoreStoryteller",
                      [view] {
                          view->showHostPage(
                                  "Storyteller",
                                  { { "Download folder", "Books", "libraryCatalogFolder", [] {} },
                                    { "Trevelyan's Type Tester", "Trevelyan", "libraryCatalogRow0",
                                      [view] {
                                          QImage cover(400, 600, QImage::Format_RGB32);
                                          cover.fill(Qt::darkGray);
                                          view->showHostBook(
                                                  "Storyteller",
                                                  { "Trevelyan's Type Tester", "Trevelyan",
                                                    "<p>"
                                                            + QString("A book about type. ")
                                                                      .repeated(150)
                                                            + "</p>",
                                                    cover },
                                                  { "Download",
                                                    {},
                                                    "libraryCatalogDownload",
                                                    [] {} },
                                                  [view] { view->closeHostPage(); }, false);
                                      } } },
                                  [view] { view->closeHostPage(); });
                      } },
            });
            press("libraryMore");
            QVERIFY(capture(fixture, name + "-kindle-more"));
            press("libraryMoreStoryteller");
            QVERIFY(capture(fixture, name + "-storyteller"));
            press("libraryCatalogRow0");
            QVERIFY(capture(fixture, name + "-storyteller-book"));
            press("libraryHostBack");
            // A device without a Storyteller account signs in from the Library.
            QFile qr(QFINDTESTDATA("storyteller-device-qr.svg"));
            QVERIFY(qr.open(QIODevice::ReadOnly));
            int cancelled = 0;
            view->showHostPage(
                    "Storyteller sign-in",
                    { { "Server URL", "https://storyteller.example", "librarySignInField0", [] {} },
                      { "Username", {}, "librarySignInField1", [] {} },
                      { "Password", {}, "librarySignInField2", [] {} },
                      { "Sign in", {}, "librarySignIn", [] {} },
                      { "Storyteller QR sign-in…", {}, "librarySignInCode", [] {} } },
                    [view] { view->closeHostPage(); });
            QVERIFY(capture(fixture, name + "-storyteller-sign-in"));
            // A short page puts the last rows on a second page, so show the code directly.
            view->showDeviceLogin("https://storyteller.example/device", "ABCD-1234", qr.readAll(),
                                  [&cancelled] { ++cancelled; });
            const auto codeShown = [view] {
                const auto dialogs = view->findChildren<QWidget *>("storytellerQrDialog");
                return std::any_of(dialogs.begin(), dialogs.end(),
                                   [](const QWidget *dialog) { return dialog->isVisible(); });
            };
            QVERIFY(codeShown());
            QVERIFY(capture(fixture, name + "-storyteller-sign-in-code"));
            // A notice that replaces the code is not a cancellation.
            view->showNotice("Storyteller sign-in", "Storyteller sign-in was denied.");
            QCOMPARE(cancelled, 0);
            QVERIFY(!codeShown());
            view->showHostPage("Storyteller sign-in", {}, [view] { view->closeHostPage(); });
            view->showDeviceLogin("https://storyteller.example/device", "ABCD-1234", {},
                                  [&cancelled] { ++cancelled; });
            QVERIFY(codeShown());
            for (auto *cancel : view->findChildren<QAbstractButton *>("storytellerQrCancel"))
                if (cancel->isVisible())
                    cancel->click();
            QCOMPARE(cancelled, 1);
            QVERIFY(!codeShown());
            press("libraryHostBack");
            // A feed of books is a grid of covers, which asks for the covers it shows.
            QVector<int> wanted;
            int opened = -1;
            kobalt::library::LibraryView::HostGrid grid;
            for (int i = 0; i < 7; ++i)
                grid.books.append({ QStringLiteral("Book %1").arg(i + 1), "Ann Author", {}, {} });
            grid.open = [&opened](int index) { opened = index; };
            grid.coversWanted = [&wanted](const QVector<int> &indexes) { wanted = indexes; };
            view->showHostGrid(
                    "Storyteller",
                    { { "Download folder", "Books", "libraryCatalogFolder", [] {} } }, grid,
                    [view] { view->closeHostPage(); }, false);
            QVERIFY(!wanted.isEmpty() && wanted.first() == 0);
            QImage thumbnail(400, 600, QImage::Format_RGB32);
            thumbnail.fill(Qt::darkGray);
            view->setHostCover(0, thumbnail);
            QVERIFY(!view->hostCover(0).isNull() && view->hostCover(wanted.last()).isNull());
            QVERIFY(capture(fixture, name + "-storyteller-grid"));
            auto *covers = view->findChild<QWidget *>("libraryHostGrid");
            QVERIFY(covers && covers->isVisible());
            // Rows are spread over the page, so look for the first one.
            for (int y = covers->height() / 16; y < covers->height() && opened < 0;
                 y += covers->height() / 16)
                QTest::mouseClick(covers, Qt::LeftButton, {}, QPoint(covers->width() / 6, y));
            QVERIFY(opened >= 0);
            press("libraryHostBack");
            // The book menu opens a page with the book's description.
            QString asked;
            std::function<void(const QString &)> answer;
            view->describeBook = [&](const QString &key,
                                     std::function<void(const QString &)> done) {
                asked = key;
                answer = std::move(done);
            };
            // The first book's place depends on the view and the screen, so look for it.
            auto *shelf = view->findChild<QWidget *>("libraryPages");
            QVERIFY(shelf);
            const auto menuShown = [view] {
                auto *menu = view->findChild<QWidget *>("libraryBookMenu");
                return menu && menu->isVisible();
            };
            for (int y = shelf->height() / 16; y < shelf->height() && !menuShown();
                 y += shelf->height() / 16) {
                const QPoint point(shelf->width() / 6, y);
                QContextMenuEvent menu(QContextMenuEvent::Mouse, point, shelf->mapToGlobal(point));
                QApplication::sendEvent(shelf, &menu);
            }
            QVERIFY(menuShown());
            press("libraryBookMenuAbout");
            QVERIFY(!asked.isEmpty() && answer);
            answer("<p>" + QString("A book about type. ").repeated(20) + "</p>");
            QVERIFY(view->findChild<QAbstractButton *>("libraryBookAboutOpen"));
            QVERIFY(capture(fixture, name + "-book-about"));
            press("libraryHostBack");
            view->describeBook = describe;
        }
    }
}
