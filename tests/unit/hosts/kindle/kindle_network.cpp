#include "hosts/kindle/network.h"
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <cstdio>
#include <optional>

namespace {
void require(bool ok, const char *why)
{
    if (!ok)
        qFatal("%s", why);
}

QByteArray read(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void write(const QString &path, const QByteArray &value)
{
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(value) == value.size(),
            "Cannot write fake Kindle property");
}

// Stand in for lipc-get-prop and lipc-set-prop. Record every accepted write.
int propertyCommand(const QStringList &args)
{
    const auto name = args.at(4);
    if (args.at(1) != "-i" || args.at(2) != "-q"
        || !((args.at(3) == "com.lab126.wifid" && name == "enable")
             || (args.at(3) == "com.lab126.cmd" && name == "wirelessEnable")))
        return 1;
    if (args.size() == 5) {
        const auto value = read(name);
        std::puts(value.constData());
        return value.isEmpty() ? 1 : 0;
    }
    const auto value = args.at(5).toLatin1();
    if (value == "0" && QFile::remove("fail-first-disable"))
        return 1;
    if (value == "0" && QFile::exists("hold-disable")) {
        write("disabling", "1");
        if (!QTest::qWaitFor([] { return !QFile::exists("hold-disable"); }, 3000))
            return 1;
    }
    write(name, value);
    write("writes", read("writes") + value);
    return 0;
}
} // namespace

// Idle Wi-Fi goes off only if it was off when Kobalt started.
void checkIdleWifi()
{
    using kobalt::kindle::WifiIdle;
    constexpr qint64 minute = 60000, limit = WifiIdle::timeout / minute;
    // Broadcasts alone add up over ten minutes without counting as use.
    const auto quiet = [](qint64 minutes) {
        return kobalt::kindle::WifiTraffic{ minutes * 2000, minutes * 40000 };
    };
    WifiIdle existing;
    for (qint64 at = 0; at < 3 * limit; ++at)
        require(!existing.expired(true, false, at * minute, quiet(at)),
                "Wi-Fi from before Kobalt was turned off");

    WifiIdle idle;
    require(!idle.expired(false, false, 0, {}), "Disabled Wi-Fi expired");
    for (qint64 at = 1; at <= limit; ++at)
        require(!idle.expired(true, false, at * minute, quiet(at)), "Wi-Fi expired early");
    require(idle.expired(true, false, (limit + 1) * minute, quiet(limit + 1)),
            "Idle Wi-Fi stayed on");
    // A refused request is repeated. Turning Wi-Fi on again starts over.
    require(idle.expired(true, false, (limit + 2) * minute, quiet(limit + 2)),
            "A refused shutdown was forgotten");
    require(!idle.expired(false, false, (limit + 3) * minute, {})
                    && !idle.expired(true, false, (limit + 4) * minute, quiet(limit + 4)),
            "New Wi-Fi inherited the old idle time");

    const auto lasts = [&](int kind) {
        WifiIdle busy;
        busy.expired(false, false, 0, {});
        bool expired = false;
        for (qint64 at = 1; at <= 3 * limit; ++at) {
            auto traffic = quiet(at);
            if (kind == 1)
                traffic.received += at * 300 * 1024;
            if (kind == 2)
                traffic.sent += at * 20 * 1024;
            if (kind == 3)
                traffic = {};
            expired |= busy.expired(true, kind == 0, at * minute, traffic);
        }
        return !expired;
    };
    require(lasts(0) && lasts(1) && lasts(2), "Wi-Fi in use was turned off");
    require(lasts(3), "Missing counters turned Wi-Fi off");
}

// Manual and silent syncs use the same Kindle radio.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc == 5 || argc == 6)
        return propertyCommand(app.arguments());
    checkIdleWifi();
    QTemporaryDir dir;
    require(dir.isValid() && QDir::setCurrent(dir.path()), "Cannot create Kindle test profile");
    const auto exe = QCoreApplication::applicationFilePath();
    auto networks = kobalt::kindle::networkFactories(
            { exe, exe }, [] { return read("enable") == "1" && QFile::exists("linked"); });
    auto sync = networks.sync();
    auto manual = networks.dictionary();
    auto prepare = [](kobalt::SyncNetwork &network, bool interactive, bool expected) {
        std::optional<bool> result;
        network.prepare(interactive, [&](bool ok) { result = ok; });
        require(QTest::qWaitFor([&] { return result.has_value(); }, 3000) && *result == expected,
                "Unexpected connection result");
    };
    write("enable", "0");
    write("wirelessEnable", "0");
    require(!sync->connected(), "Sleep found an offline connection");
    prepare(*sync, false, false);
    sync->release();
    require(read("writes").isEmpty(), "Airplane mode enabled Wi-Fi");
    write("wirelessEnable", "1");
    write("linked", "1");
    prepare(*sync, false, true);
    require(sync->connected() && read("writes") == "1", "Wake failed to enable Wi-Fi");
    auto update = networks.sync();
    require(update->borrowConnected(), "Cannot borrow Wi-Fi for an automatic update check");
    write("fail-first-disable", "1");
    write("hold-disable", "1");
    sync->release();
    require(update->connected(), "Silent sync queued a disconnect during the update check");
    update->release();
    require(QTest::qWaitFor([] { return QFile::exists("disabling"); }, 3000),
            "Failed disable was not retried");
    require(!sync->connected() && read("enable") == "1",
            "Sleep started an exchange on Wi-Fi being turned off");
    require(QFile::remove("hold-disable"), "Cannot finish simulated disable");
    require(QTest::qWaitFor([] { return read("writes") == "10"; }, 3000),
            "Silent sync failed to restore Wi-Fi");

    write("enable", "1");
    prepare(*sync, false, true);
    sync->release();
    prepare(*manual, true, true);
    require(read("writes") == "10", "Existing Wi-Fi was changed");

    write("enable", "0");
    prepare(*sync, false, true);
    prepare(*manual, true, true);
    sync->release();
    prepare(*manual, true, true);
    require(read("writes") == "101" && manual->connected(),
            "Silent release disabled the manual user's Wi-Fi");

    write("enable", "0");
    require(QFile::remove("linked"), "Cannot simulate association delay");
    sync->prepare(false, [](bool) { qFatal("Cancelled sync reported a connection"); });
    require(QTest::qWaitFor([] { return read("writes") == "1011"; }, 3000),
            "Silent preparation did not start");
    sync.reset();
    require(QTest::qWaitFor([] { return read("writes") == "10110"; }, 3000),
            "Closing the reader left its radio on");
}
