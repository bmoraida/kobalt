#pragma once
#include <functional>
#include <memory>

namespace kobalt {
// The reader owns one controller. Preparing a connection is asynchronous;
// cancel stops this caller's wait without changing the user's Wi-Fi preference.
class SyncNetwork
{
public:
    virtual ~SyncNetwork() = default;
    virtual bool connected() const = 0;

    // Borrow an existing link until release(), without starting a connection
    // or taking over the user's Wi-Fi preference.
    virtual bool borrowConnected() { return connected(); }

    virtual void prepare(bool interactive, std::function<void(bool)> finished) = 0;
    virtual void cancel() = 0;

    // Turns Wi-Fi off again when a silent preparation of this controller
    // found it off and asked for it, whether the connection came up or not.
    // Wi-Fi that was already on, or that an interactive preparation turned
    // on, stays on.
    virtual void release() { }
};

using SyncNetworkFactory = std::function<std::unique_ptr<SyncNetwork>()>;
} // namespace kobalt
