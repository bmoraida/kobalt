#pragma once

#include "platform/api/sync_network.h"
#include "properties.h"
#include <optional>

namespace kobalt::kindle {
bool wifiConnected();
// The IPv4 address a phone or computer on the same network can reach, if any.
QString wifiAddress();

struct WifiTraffic
{
    qint64 sent = -1, received = -1;
};

// Counters for all programs on the device. Negative if the driver has none.
WifiTraffic wifiTraffic();

// Decides when to switch off Wi-Fi that was off when Kobalt started. Wi-Fi that
// was already on belongs to the Kindle and stays on.
class WifiIdle
{
public:
    static constexpr qint64 timeout = 10 * 60000;

    // Call at each status update with monotonic milliseconds. Returns whether to
    // switch Wi-Fi off now.
    bool expired(bool enabled, bool inUse, qint64 now, WifiTraffic traffic);

private:
    std::optional<bool> ours;
    bool wasEnabled = false;
    qint64 lastUse = 0, minute = 0;
    WifiTraffic mark;
};

struct NetworkFactories
{
    SyncNetworkFactory sync, dictionary;
};

NetworkFactories networkFactories(Properties::Commands commands,
                                  std::function<bool()> connected = wifiConnected);
} // namespace kobalt::kindle
