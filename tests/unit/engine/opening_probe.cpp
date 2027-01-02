#include "opening_probe.h"
#include "clara_refresh.h"
#include "publication/local_resources.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>

namespace {
using namespace kobalt;

qint64 cpuUs()
{
    timespec stamp{};
    require(clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &stamp) == 0, "No CPU clock");
    return stamp.tv_sec * 1000000LL + stamp.tv_nsec / 1000;
}

void handoff(const EngineFontInputs &fonts, const QString &path, bool takeOver)
{
    setChapterModeOverride(2);
    test::BookFiles contents;
    test::EpubPackage package("Crossing", "en");
    for (int item : { 0, 1 }) {
        QByteArray body;
        for (int i = 0; i < 95; ++i)
            body += "<p>" + test::opening::prose(i + 100 * item, 5) + "</p>";
        const auto name = QString("chapter%1.xhtml").arg(item);
        package.spine.append(name);
        contents[name] = "<html xmlns='http://www.w3.org/1999/xhtml'><head/><body>" + body
                + "</body></html>";
    }
    const auto files = test::epub(contents, package);
    for (int step : { -1, 1 }) {
        QString reference;
        for (int phase : { 0, 1, 2, 3 }) {
            EngineDocument model(fonts);
            model.setChapterSlices(25);
            QJsonObject settings;
            settings["font_pixels"] = 28;
            settings["normalize_body_font_size"] = false;
            settings["koblaze_first_spine_item"] = step < 0 ? (path.isEmpty() ? 1 : 2) : 0;
            QString error;
            if (path.isEmpty()) {
                require(model.openResources(test::memoryResources(files),
                                            test::resourceSizes(files), { 1072, 1448 }, settings,
                                            &error),
                        qPrintable(error));
            } else {
                QFile file(path);
                BookInspection book;
                require(file.open(QIODevice::ReadOnly) && book.inspect(file, &error),
                        qPrintable(error));
                const auto factory =
                        localResourceFactory(path, std::make_shared<SourceLease>(), book.index);
                const auto sizes = book.publication.sizes();
                require(model.openResources(factory(sizes, {}, {}), sizes, { 1072, 1448 }, settings,
                                            &error),
                        qPrintable(error));
            }
            model.go(step < 0 ? 0 : model.pages() - 1);
            model.image(model.page());
            QElapsedTimer clock;
            clock.start();
            const auto startCpu = cpuUs();
            qint64 tap = -1;
            const auto current = [&] {
                if (tap < 0
                    && ((phase == 1 && clock.elapsed() >= 40)
                        || (phase == 2 && ReaderLocationProbe::hasAhead(model))))
                    tap = clock.nsecsElapsed();
                return tap < 0;
            };
            if (phase)
                model.prepareAhead(current, [&](int direction) {
                    return takeOver && tap >= 0 && direction == step;
                });
            require(!phase || phase == 3 || tap >= 0, "Missed interruption");
            if (tap < 0)
                tap = clock.nsecsElapsed();
            const bool retained = ReaderLocationProbe::hasAhead(model);
            require(model.turnInWindow(step), "Crossing failed");
            const auto image = model.image(model.page());
            const auto elapsed = clock.nsecsElapsed();
            // The reader also needs both lists before it publishes a frame.
            // Charge the control arm for this work when it skipped preview.
            model.chapters();
            model.chapterGraph();
            const auto indexed = clock.nsecsElapsed();
            const auto totalCpu = cpuUs() - startCpu;
            const auto key = test::opening::pageKey(model, image);
            if (!phase)
                reference = key;
            require(key == reference, "Wrong page after handoff");
            printf("turn=%d phase=%d tap=%lld retained=%d bitmap=%lld indexed=%lld cpu=%lld pages=%d %s\n",
                   step, phase, tap / 1000000, int(retained), (elapsed - tap) / 1000000,
                   (indexed - tap) / 1000000, totalCpu / 1000, model.pages(), qPrintable(key));
            fflush(stdout);
        }
    }
}

void paginate(EngineDocument &model, bool estimate)
{
    QElapsedTimer timer;
    timer.start();
    const auto start = cpuUs();
    if (estimate) {
        while (model.refinePageEstimate()) { }
    }
    const auto scanned = cpuUs();
    const auto scanMs = timer.elapsed();
    const auto result = model.prepareFullDocument([] { return true; });
    const auto built = cpuUs();
    const auto elapsed = timer.elapsed();
    auto *full = ReaderLocationProbe::full(model);
    require(result == Engine::FullDocument::Ready && full, "Whole book was not built");
    const auto stats = full->resourceStats();
    QByteArray starts;
    for (int i = 0; i < full->pages(); ++i)
        starts += full->pageStart(i).toUtf8() + '\n';
    QByteArray samples;
    for (int i = 0; i < full->pages(); i += qMax(1, full->pages() / 10)) {
        const auto image = full->image(i);
        require(!image.isNull(), "Sample did not render");
        const auto hash =
                XXH3_64bits(image.constBits(), size_t(image.bytesPerLine()) * image.height());
        samples += QByteArray::number(qulonglong(hash), 16);
    }
    const auto digest = XXH3_64bits(samples.constData(), samples.size());
    std::printf("images %llx ", static_cast<unsigned long long>(digest));
    std::printf("full %d %lld %lld %lld %lld %.2f %.2f %d %d %llx\n", int(estimate), scanMs,
                scanned - start, elapsed - scanMs, built - scanned,
                stats.value("model_parse_ms").toDouble(),
                stats.value("model_paginate_ms").toDouble(),
                int(stats.value("fast_shaping").toBool()), full->pages(),
                static_cast<unsigned long long>(XXH3_64bits(starts.constData(), starts.size())));
    std::fflush(stdout);
}

void sweep(const EngineFontInputs &fonts, const QString &path, bool prepare, bool panel, int turns)
{
    const auto args = QCoreApplication::arguments();
    const bool whole = args.contains("--full");
    const bool power = args.contains("--cpu");
    const int targets[] = { 25, 1, 8, 2, 4 };
    setChapterModeOverride(2);
    qputenv("KOBALT_CHAPTER_PAGES", "25");
    QJsonObject settings;
    settings["font_pixels"] = 28;
    const auto face = QString::fromUtf8(qgetenv("PROBE_FONT"));
    if (!face.isEmpty())
        settings["font_face"] = face;
    settings["line_spacing_version"] = 1;
    settings["top_margin_pixels"] = 24;
    settings["bottom_margin_pixels"] = 24;
    QStringList reference;
    std::unique_ptr<ClaraRefresh> display;
    if (panel)
        display.reset(new ClaraRefresh);
    for (int run = 0; run < 5; ++run) {
        for (int pass = 0; pass < 5; ++pass) {
            if (whole && (run || pass))
                return;
            const int target = targets[(run + pass) % 5];
            // Exercise the shipped Hybrid default directly in the two-page arm.
            if (target == 2)
                qunsetenv("KOBALT_OPENING_PAGES");
            else
                qputenv("KOBALT_OPENING_PAGES", QByteArray::number(target == 25 ? 0 : target));
            QString error;
            QElapsedTimer clock;
            if (display)
                display->snapshot();
            clock.start();
            const auto before = cpuUs();
            EngineDocument model(fonts);
            QFile file(path);
            BookInspection book;
            require(file.open(QIODevice::ReadOnly) && book.inspect(file, &error),
                    qPrintable(error));
            const auto factory =
                    localResourceFactory(path, std::make_shared<SourceLease>(), book.index);
            const auto sizes = book.publication.sizes();
            const auto resources = factory(sizes, {}, {});
            const auto inspect = clock.nsecsElapsed();
            require(model.openResources(resources, sizes, { 1072, 1448 }, settings, &error),
                    qPrintable(error));
            require(face.isEmpty() || face == model.fontFace(), "Requested face unavailable");
            const auto image = model.image(model.page());
            const auto first = clock.nsecsElapsed();
            const auto opening = cpuUs() - before;
            if (whole) {
                std::printf("face %s\n", qPrintable(model.fontFace()));
                paginate(model, !args.contains("--skip-estimate"));
                return;
            }
            if (power) {
                const auto start = cpuUs();
                require(ReaderLocationProbe::expand(model), "No expansion");
                const auto cost = cpuUs() - start;
                std::printf("cpu %d %d %lld %lld %lld\n", run, target, opening, cost,
                            opening + cost);
                std::fflush(stdout);
                continue;
            }
            if (display)
                display->show(model, image, clock, run, target, first);
            const int initial = model.resourceStats().value("model_initial_pages").toInt();
            QStringList pages;
            pages.append(test::opening::pageKey(model, image));
            qint64 slowest = 0, prep = 0, immediate = 0;
            int worst = 0;
            for (int turn = 1; turn <= turns; ++turn) {
                if (prepare) {
                    clock.start();
                    model.prepareAhead([] { return true; });
                    if (turn == 1)
                        prep = clock.nsecsElapsed();
                }
                clock.start();
                require(model.turnInWindow(1), "Could not turn");
                const auto next = model.image(model.page());
                const auto elapsed = clock.nsecsElapsed();
                if (turn == 1)
                    immediate = elapsed;
                if (elapsed > slowest) {
                    slowest = elapsed;
                    worst = turn;
                }
                pages.append(test::opening::pageKey(model, next));
            }
            if (reference.isEmpty())
                reference = pages;
            std::printf("sweep %d %d %d %lld %lld %lld %lld %lld %d %d\n", run, target, initial,
                        inspect / 1000, first / 1000, prep / 1000, immediate / 1000, slowest / 1000,
                        worst, int(reference == pages));
            std::fflush(stdout);
            require(reference == pages, "Page pixels or position changed");
        }
    }
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    kobalt::EngineFontInputs fonts;
    const auto directory = QDir::current();
    for (const auto &file : directory.entryList(QStringList() << "*.ttf", QDir::Files))
        fonts.sources.bundled.append(directory.absoluteFilePath(file));
    fonts.hyphenationDirectory = directory.absolutePath();
    if (app.arguments().contains("--handoff")) {
        const auto book = app.arguments().value(1);
        handoff(fonts, book.endsWith(".epub") ? book : QString(),
                !app.arguments().contains("--cancel"));
        return 0;
    }
    if (app.arguments().value(1).endsWith(".epub")) {
        sweep(fonts, app.arguments().at(1), app.arguments().contains("prepared"),
              app.arguments().contains("--clara-bw-screen"),
              app.arguments().contains("--burst") ? 50 : 14);
        return 0;
    }
    kobalt::test::opening::run(fonts, 6, app.arguments().contains("prepared"));
}
