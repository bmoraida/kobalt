#include "battery_monitor.h"
#include "device.h"
#include <QDateTime>
#include <QPointer>
#include <ctime>
#include <utility>

namespace kobalt::kindle {
namespace {
// The Kindle sysroot can predate the libc name for Linux CLOCK_BOOTTIME.
#ifdef CLOCK_BOOTTIME
constexpr clockid_t bootClock = CLOCK_BOOTTIME;
#else
constexpr clockid_t bootClock = 7;
#endif

qint64 milliseconds(clockid_t clock)
{
    timespec now{};
    return clock_gettime(clock, &now) == 0 ? qint64(now.tv_sec) * 1000 + now.tv_nsec / 1000000
                                           : qint64(-1);
}
} // namespace

BatteryMonitor::BatteryMonitor(Device &device, const QString &directory)
    : device(device),
      history(directory, [](const BatteryHistory::Operation &operation) { return operation(); })
{
    const auto sample = [this] {
        observe();
        history.consider(tracker);
    };
    connect(&device, &Device::batteryChanged, this, sample);
    // Once a minute while awake, so a batch is not held until the next drop.
    connect(&device, &Device::changed, this, sample);
    connect(&device, &Device::sleepingChanged, this, [this, sample](bool sleeping) {
        if (sleeping)
            history.pause();
        sample();
    });
}

void BatteryMonitor::observe()
{
    using State = BatteryTracker::State;
    const auto &state = device.state();
    tracker.observe({ state.battery, milliseconds(bootClock), milliseconds(CLOCK_MONOTONIC),
                      state.sleeping        ? State::Sleep
                              : pageVisible ? State::Reading
                                            : State::Kobalt,
                      QDateTime::currentMSecsSinceEpoch() });
}

void BatteryMonitor::provide(ReaderHostServices &services)
{
    const QPointer<BatteryMonitor> guard(this);
    services.lifecycle.readerVisible = [guard](bool visible, bool page) {
        if (!guard || guard->pageVisible == (visible && page))
            return;
        // The time until now belongs to the previous screen.
        guard->pageVisible = visible && page;
        guard->observe();
    };
    services.diagnostics.batteryKobaltOnly = true;
    services.diagnostics.batteryReport = [guard] {
        if (!guard)
            return BatteryReport{};
        guard->observe();
        return guard->tracker.report();
    };
    services.diagnostics.batteryHistory = [guard](BatteryHistoryReply reply) {
        if (guard && !guard->device.state().sleeping)
            guard->history.requestPrevious(std::move(reply));
    };
}

bool BatteryMonitor::save()
{
    observe();
    return history.finish(tracker.snapshot());
}
} // namespace kobalt::kindle
