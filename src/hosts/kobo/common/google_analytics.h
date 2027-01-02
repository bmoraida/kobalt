#pragma once
#include <QUrl>

namespace kobalt::nickel {
extern void (*nativeGoogleAdd)(void *, const QUrl &);
extern void (*nativeGooglePump)(void *);
extern bool (*nativeGoogleOnline)(void *);
extern void (*nativeGoogleSend)(void *, const QUrl &);

// Owned by the foreground reader on the GUI thread. Nickel's event
// thread only observes the aggregate state, never the reader or its URLs.
class GoogleAnalyticsPause
{
public:
    GoogleAnalyticsPause() = default;
    GoogleAnalyticsPause(const GoogleAnalyticsPause &) = delete;
    GoogleAnalyticsPause &operator=(const GoogleAnalyticsPause &) = delete;

    ~GoogleAnalyticsPause() { release(); }

    void acquire();
    void release();

private:
    bool active = false;
};
} // namespace kobalt::nickel

extern "C" {
__attribute__((visibility("default"))) void kobalt_google_add(void *, const QUrl &);
__attribute__((visibility("default"))) void kobalt_google_pump(void *);
__attribute__((visibility("default"))) bool kobalt_google_online(void *);
__attribute__((visibility("default"))) void kobalt_google_send(void *, const QUrl &);
}
