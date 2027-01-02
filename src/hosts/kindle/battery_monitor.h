#pragma once
#include "hosts/shared/battery_history.h"
#include "platform/api/reader_host_services.h"
#include <QObject>

namespace kobalt::kindle {
class Device;

// Feeds the shared battery history from the device's own status events. It adds
// no timer and no battery reads. Only time with Kobalt open counts.
class BatteryMonitor final : public QObject
{
public:
    BatteryMonitor(Device &device, const QString &directory);

    void provide(ReaderHostServices &services);
    // Waits for the worker. Call it once no window takes input.
    bool save();

private:
    Device &device;
    BatteryTracker tracker;
    BatteryHistory history;
    bool pageVisible = false;
    void observe();
};
} // namespace kobalt::kindle
