#pragma once

// Isolated Clara BW test only. Nickel stays running. Never persist screen contents.
// HWTCON ABI values: https://github.com/koreader/koreader-base/blob/master/ffi/mxcfb_kobo_h.lua
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <thread>
#include <cstring>

namespace kobalt {
struct ReaderLocationProbe
{
    static bool hasAhead(EngineDocument &model) { return bool(model.ahead_); }

    static EngineDocument *full(EngineDocument &model) { return model.full_.get(); }

    static bool expand(EngineDocument &model)
    {
        if (model.openingPages_ <= 0 || !model.visiblePages_ || model.page() != 0) {
            model.prepareAhead([] { return true; });
            return true;
        }
        model.openingPages_ = 0;
        return model.layoutSlice(0);
    }
};
} // namespace kobalt

namespace {
class ClaraRefresh
{
    static constexpr int width = 1072, height = 1448, bytes = width * height * 4;
    int fd = -1;
    unsigned marker = 0;
    unsigned char *pixels = nullptr;
    QByteArray saved;

    bool submit()
    {
        unsigned update[] = { 0, 0, width, height, 2, 1, ++marker, 0, 0 };
        return ioctl(fd, _IOW('F', 0x2e, unsigned[9]), update) >= 0;
    }

    bool wait() const
    {
        unsigned completion[] = { marker, 0 };
        return ioctl(fd, _IOWR('F', 0x2f, unsigned[2]), completion) >= 0;
    }

public:
    ClaraRefresh()
    {
        fd = ::open("/dev/fb0", O_RDWR);
        fb_fix_screeninfo fixed{};
        fb_var_screeninfo screen{};
        require(fd >= 0 && ioctl(fd, FBIOGET_FSCREENINFO, &fixed) == 0
                        && ioctl(fd, FBIOGET_VSCREENINFO, &screen) == 0
                        && !std::strncmp(fixed.id, "hwtcon", sizeof(fixed.id))
                        && screen.xres == width && screen.yres == height
                        && screen.bits_per_pixel == 32 && !screen.xoffset && !screen.yoffset
                        && fixed.line_length == width * 4 && fixed.smem_len >= bytes,
                "Unexpected framebuffer");
        pixels = static_cast<unsigned char *>(
                mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
        require(pixels != MAP_FAILED, "Framebuffer unavailable");
        marker = unsigned(getpid()) << 12;
    }

    ~ClaraRefresh()
    {
        munmap(pixels, bytes);
        close(fd);
    }

    void show(kobalt::EngineDocument &model, const QImage &image, QElapsedTimer &clock, int run,
              int target, qint64 first)
    {
        require(image.size() == QSize(width, height) && image.format() == QImage::Format_RGB32
                        && image.bytesPerLine() == width * 4,
                "Unexpected page format");
        require(!std::memcmp(pixels, saved.constData(), bytes), "Screen changed during opening");
        std::memcpy(pixels, image.constBits(), bytes);
        const bool sent = submit();
        const auto posted = clock.nsecsElapsed();
        const auto anchor = model.pageStart(model.page());
        qint64 complete = -1;
        std::thread waiter([&] {
            if (sent && wait())
                complete = clock.nsecsElapsed();
        });
        const auto begin = clock.nsecsElapsed();
        const bool ready = sent && kobalt::ReaderLocationProbe::expand(model);
        const auto end = clock.nsecsElapsed();
        waiter.join();
        require(!std::memcmp(pixels, image.constBits(), bytes),
                "Another display update intervened");
        std::memcpy(pixels, saved.constData(), bytes);
        const bool restored = submit() && wait();
        require(restored && ready && complete > 0, "Display or layout failed");
        std::printf("panel %d %d %lld %lld %lld %lld %lld %d\n", run, target, first / 1000,
                    posted / 1000, begin / 1000, end / 1000, complete / 1000, model.pages());
        std::fflush(stdout);
        require(model.pageStart(model.page()) == anchor
                        && kobalt::test::opening::pageKey(model, model.image(model.page()))
                                == kobalt::test::opening::pageKey(model, image),
                "Expansion changed image");
    }

    void snapshot() { saved = QByteArray(reinterpret_cast<const char *>(pixels), bytes); }
};
} // namespace
