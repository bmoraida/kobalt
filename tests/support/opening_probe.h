#pragma once
#include "check.h"
#include "epub_fixture.h"
#include <QElapsedTimer>
#include <xxhash.h>

namespace kobalt::test::opening {
inline QByteArray prose(int seed, int sentences)
{
    static const QByteArray words[] = { "reader",   "chapter", "keeps", "the",  "page",
                                        "turning",  "quietly", "while", "a",    "lantern",
                                        "flickers", "beside",  "old",   "town", "walls" };
    QByteArray text;
    for (int sentence = 0; sentence < sentences; ++sentence) {
        const int length = 4 + (seed * 7 + sentence * 5) % 13;
        for (int word = 0; word < length; ++word)
            text += words[(seed * 3 + sentence * 11 + word * 7) % 15]
                    + QByteArray(word + 1 < length ? " " : ". ");
    }
    return text;
}

inline QString pageKey(EngineDocument &model, const QImage &image)
{
    require(!image.isNull(), "Opening produced a blank buffer");
    const auto digest =
            XXH3_128bits(image.constBits(), size_t(image.bytesPerLine()) * image.height());
    return model.pageStart(model.page()) + ' ' + QString::number(qulonglong(digest.high64), 16)
            + '/' + QString::number(qulonglong(digest.low64), 16);
}

// Time through the first bitmap, then charge both layouts for crossing their
// slice boundaries without idle time. Exclude hashing from the measurements.
inline void compareOpening(const EngineFontInputs &fonts, const QByteArray &body, const char *name,
                           int runs, bool prepare)
{
    BookFiles contents;
    contents["text.xhtml"] = "<html xmlns='http://www.w3.org/1999/xhtml'><head>"
                             "<link rel='stylesheet' href='style.css'/></head><body>"
            + body + "</body></html>";
    contents["style.css"] = "p { margin: 0 }";
    const auto files = epub(contents, { "Slices", "en" });
    QJsonObject settings;
    settings["font_pixels"] = 28;
    settings["line_spacing_version"] = 1;
    settings["top_margin_pixels"] = 24;
    settings["bottom_margin_pixels"] = 24;
    const auto sizes = test::resourceSizes(files);
    int baseline = 0, reduced = 0;
    QStringList reference;
    for (int run = 0; run < runs; ++run) {
        for (int pass = 0; pass < 2; ++pass) {
            const bool narrow = (run + pass) % 2;
            if (narrow && runs == 1)
                qunsetenv("KOBALT_OPENING_PAGES");
            else
                qputenv("KOBALT_OPENING_PAGES", narrow ? "8" : "0");
            EngineDocument model(fonts);
            auto source = test::memoryResources(files);
            QString error;
            QElapsedTimer clock;
            clock.start();
            require(model.openResources(source, sizes, { 1072, 1448 }, settings, &error),
                    qPrintable(error));
            const auto first = model.image(model.page());
            const auto firstUs = clock.nsecsElapsed() / 1000;
            const auto stats = model.resourceStats();
            const int laidOut = stats.value("model_initial_pages").toInt();
            (narrow ? reduced : baseline) = laidOut;
            QStringList pages;
            pages.append(pageKey(model, first));
            qint64 turnsUs = 0, slowestUs = 0, totalUs = firstUs;
            for (int i = 1; i < 40; ++i) {
                if (prepare) {
                    // Isolate idle slice preparation. Do not prepaint the next bitmap.
                    clock.start();
                    model.prepareAhead([] { return true; });
                    totalUs += clock.nsecsElapsed() / 1000;
                }
                clock.start();
                require(model.turnInWindow(1), "Opening slice stopped early");
                const auto image = model.image(model.page());
                const auto turnUs = clock.nsecsElapsed() / 1000;
                totalUs += turnUs;
                slowestUs = qMax(slowestUs, turnUs);
                if (i <= 2)
                    turnsUs += turnUs;
                pages.append(pageKey(model, image));
            }
            if (reference.isEmpty())
                reference = pages;
            require(reference == pages, "Opening slice changed a page or its source position");
            if (runs > 1) {
                std::printf("opening %s %d %s %d %lld %lld %lld %lld %.3f %.3f %.3f %d\n", name,
                            run, narrow ? "short" : "normal", laidOut,
                            static_cast<long long>(firstUs), static_cast<long long>(turnsUs),
                            static_cast<long long>(slowestUs), static_cast<long long>(totalUs),
                            stats.value("model_load_document_ms").toDouble(),
                            stats.value("model_initial_render_ms").toDouble(),
                            stats.value("model_cut_and_extend_ms").toDouble(),
                            int(stats.value("fast_shaping").toBool()));
                std::fflush(stdout);
            }
        }
    }
    require(reduced > 0 && reduced < baseline, "Opening slice did not reduce pagination");
}

inline void run(const EngineFontInputs &fonts, int runs, bool prepare)
{
    setChapterModeOverride(2);
    qputenv("KOBALT_CHAPTER_PAGES", "25");
    QByteArray body, rich;
    for (int i = 0; i < 360; ++i) {
        const auto text = prose(i, 3 + i % 5);
        body += "<p>" + text + "</p>";
        if (i % 40 == 0)
            rich += "<h2 style='page-break-after:avoid'>Section " + QByteArray::number(i) + "</h2>";
        rich += "<p><em>Opening words.</em> " + text + "</p>";
    }
    compareOpening(fonts, body, "plain", runs, prepare);
    compareOpening(fonts, rich, "mixed", runs, prepare);
}
} // namespace kobalt::test::opening
