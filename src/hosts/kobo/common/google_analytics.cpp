#include "google_analytics.h"
#include "support/diagnostics.h"
#include <atomic>

namespace {
std::atomic<int> readers{ 0 };
std::atomic<int> dropped{ 0 }, deferred{ 0 }, skippedChecks{ 0 }, prevented{ 0 };

bool paused(std::atomic<int> &counter)
{
    if (!readers.load())
        return false;
    ++counter;
    return true;
}
} // namespace

namespace kobalt::nickel {
void (*nativeGoogleAdd)(void *, const QUrl &);
void (*nativeGooglePump)(void *);
bool (*nativeGoogleOnline)(void *);
void (*nativeGoogleSend)(void *, const QUrl &);

void GoogleAnalyticsPause::acquire()
{
    if (active)
        return;
    // Optional NickelHook entries pass through on an incomplete firmware API.
    if (!nativeGoogleAdd || !nativeGooglePump || !nativeGoogleOnline || !nativeGoogleSend) {
        if (diagnosticsActive())
            diagnostic("google-analytics-unavailable",
                       { { "add", bool(nativeGoogleAdd) },
                         { "pump", bool(nativeGooglePump) },
                         { "online", bool(nativeGoogleOnline) },
                         { "send", bool(nativeGoogleSend) } });
        return;
    }
    active = true;
    ++readers;
}

void GoogleAnalyticsPause::release()
{
    if (!active)
        return;
    active = false;
    if (--readers == 0) {
        const int added = dropped.exchange(0);
        const int pumps = deferred.exchange(0);
        const int checks = skippedChecks.exchange(0);
        const int sends = prevented.exchange(0);
        if (diagnosticsActive())
            diagnostic("google-analytics-paused",
                       { { "dropped", added },
                         { "deferred", pumps },
                         { "skipped_checks", checks },
                         { "prevented", sends } });
    }
}
} // namespace kobalt::nickel

// Both enqueue and pump can synchronously ask Nickel about Wi-Fi.
// Leave existing queue ownership, replies and Kobo session sync to Nickel.
void kobalt_google_add(void *requester, const QUrl &url)
{
    if (!paused(dropped))
        kobalt::nickel::nativeGoogleAdd(requester, url);
}

void kobalt_google_pump(void *requester)
{
    if (!paused(deferred))
        kobalt::nickel::nativeGooglePump(requester);
}

// A Qt slot can enter pumpQueue directly. Its offline branch leaves
// the head in the queue. Only the Google requester sees this answer.
bool kobalt_google_online(void *requester)
{
    return !paused(skippedChecks) && kobalt::nickel::nativeGoogleOnline(requester);
}

void kobalt_google_send(void *requester, const QUrl &url)
{
    if (!paused(prevented))
        kobalt::nickel::nativeGoogleSend(requester, url);
}
