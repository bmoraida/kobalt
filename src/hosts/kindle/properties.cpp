#include "properties.h"
#include <QDeadlineTimer>
#include <QPointer>
#include <utility>

namespace kobalt::kindle {
Properties::Properties(Commands commands, QObject *parent)
    : QObject(parent), commands(std::move(commands))
{
    deadline.setSingleShot(true);
    connect(&deadline, &QTimer::timeout, this, [this] {
        expired = true;
        (served ? server : process).kill();
    });
    connect(&process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        const auto bytes = process.readAllStandardOutput();
        process.readAllStandardError();
        const bool valid =
                !expired && code == 0 && status == QProcess::NormalExit && bytes.size() <= 4096;
        complete({ valid, valid ? bytes.trimmed() : QByteArray() });
    });
    connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            complete({});
    });
    server.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    connect(&server, &QProcess::readyReadStandardOutput, this, [this] {
        serverOutput += server.readAllStandardOutput();
        const int end = serverOutput.indexOf('\n');
        if (end < 0 && serverOutput.size() <= 4096)
            return;
        const auto line = serverOutput.left(end);
        serverOutput.clear();
        // A reply that misses its deadline belongs to a helper already being killed.
        if (!active || !served || expired)
            return;
        if (line != "0" && !line.startsWith("1 ")) {
            server.kill();
            return;
        }
        complete({ line != "0", line.mid(2).trimmed() });
    });
    connect(&server, &QProcess::finished, this, [this] { serverStopped(); });
    connect(&server, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            serverStopped();
    });
}

Properties::~Properties()
{
    stop();
}

QStringList Properties::arguments(const Property &property)
{
    return { property.integer ? QStringLiteral("-i") : QStringLiteral("-s"), QStringLiteral("-q"),
             property.publisher, property.name };
}

void Properties::serveReads(const QString &program)
{
    helper = program;
}

void Properties::read(Property property, Finished finished)
{
    if (stopped) {
        finished({});
        return;
    }
    queued.enqueue({ std::move(property), std::move(finished), {} });
    if (!active)
        startNext();
}

void Properties::writeAsync(Property property, int value, Finished finished)
{
    if (stopped || !property.integer) {
        finished({});
        return;
    }
    queued.enqueue({ std::move(property), std::move(finished), value });
    if (!active)
        startNext();
}

void Properties::startNext()
{
    if (stopped || active || queued.isEmpty())
        return;
    current = queued.dequeue();
    active = true;
    startCurrent();
}

void Properties::startCurrent()
{
    expired = false;
    served = !current.value && !helper.isEmpty();
    if (served) {
        deadline.start(commands.timeoutMilliseconds);
        if (server.state() == QProcess::NotRunning) {
            serverOutput.clear();
            server.start(helper, { QStringLiteral("--properties") });
            if (!served)
                return;
        }
        const auto &property = current.property;
        server.write((property.integer ? "i " : "s ") + property.publisher.toUtf8() + ' '
                     + property.name.toUtf8() + '\n');
        return;
    }
    auto args = arguments(current.property);
    if (current.value)
        args.append(QString::number(*current.value));
    process.setProgram(current.value ? commands.set : commands.get);
    process.setArguments(args);
    deadline.start(commands.timeoutMilliseconds);
    process.start();
}

void Properties::serverStopped()
{
    if (stopped)
        return;
    // A publisher that hangs costs one reply, and the next read starts a new
    // helper. A helper that fails by itself would fail again.
    if (active && served && expired) {
        complete({});
        return;
    }
    qWarning("Kindle property helper stopped. Each read now starts a process.");
    helper.clear();
    if (active && served) {
        deadline.stop();
        startCurrent();
    }
}

void Properties::complete(PropertyReply reply)
{
    if (stopped || !active)
        return;
    deadline.stop();
    auto finished = std::move(current.finished);
    current = {};
    active = false;
    QPointer<Properties> guard(this);
    finished(std::move(reply));
    if (guard)
        QTimer::singleShot(0, this, [this] { startNext(); });
}

PropertyReply Properties::run(const QString &program, const QStringList &arguments,
                              int milliseconds)
{
    if (milliseconds <= 0)
        return {};
    QProcess child;
    QDeadlineTimer limit(milliseconds);
    child.start(program, arguments);
    if (!child.waitForStarted(int(limit.remainingTime()))
        || !child.waitForFinished(int(limit.remainingTime()))) {
        child.kill();
        child.waitForFinished(200);
        return {};
    }
    const auto bytes = child.readAllStandardOutput();
    return { child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0
                     && bytes.size() <= 4096,
             bytes.size() <= 4096 ? bytes.trimmed() : QByteArray() };
}

PropertyReply Properties::readNow(const Property &property, int milliseconds)
{
    return stopped ? PropertyReply{} : run(commands.get, arguments(property), milliseconds);
}

bool Properties::write(const Property &property, int value, int milliseconds)
{
    if (stopped || !property.integer)
        return false;
    auto args = arguments(property);
    args.append(QString::number(value));
    return run(commands.set, args, milliseconds).ok;
}

void Properties::stop()
{
    if (std::exchange(stopped, true))
        return;
    deadline.stop();
    queued.clear();
    current = {};
    active = false;
    process.disconnect(this);
    if (process.state() != QProcess::NotRunning) {
        process.kill();
        process.waitForFinished(200);
    }
    server.disconnect(this);
    if (server.state() != QProcess::NotRunning) {
        server.kill();
        server.waitForFinished(200);
    }
}
} // namespace kobalt::kindle
