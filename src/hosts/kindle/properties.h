#pragma once

#include <QObject>
#include <QProcess>
#include <QQueue>
#include <QTimer>
#include <functional>
#include <optional>

namespace kobalt::kindle {
struct Property
{
    QString publisher, name;
    bool integer = true;
};

struct PropertyReply
{
    bool ok = false;
    QByteArray value;
};

// Status queries never wait on the GUI thread. Once serveReads() names a helper,
// one long-lived process answers them. Until then, and if that helper fails, each
// query starts its own process. Light writes need an acknowledgement, so their
// subprocess lifetime has a separate hard deadline.
class Properties final : public QObject
{
    Q_OBJECT
public:
    struct Commands
    {
        QString get = QStringLiteral("/usr/bin/lipc-get-prop");
        QString set = QStringLiteral("/usr/bin/lipc-set-prop");
        int timeoutMilliseconds = 1000;
    };

    explicit Properties(Commands commands, QObject *parent = nullptr);
    ~Properties() override;
    using Finished = std::function<void(PropertyReply)>;
    void serveReads(const QString &helper);
    void read(Property property, Finished finished);
    void writeAsync(Property property, int value, Finished finished);
    PropertyReply readNow(const Property &property, int milliseconds);
    bool write(const Property &property, int value, int milliseconds);
    void stop();

    int timeout() const { return commands.timeoutMilliseconds; }

private:
    struct Request
    {
        Property property;
        Finished finished;
        std::optional<int> value;
    };

    Commands commands;
    QString helper;
    QProcess process, server;
    QByteArray serverOutput;
    QTimer deadline;
    QQueue<Request> queued;
    Request current;
    bool active = false, stopped = false, expired = false, served = false;
    void startNext();
    void startCurrent();
    void serverStopped();
    void complete(PropertyReply reply);
    static QStringList arguments(const Property &property);
    static PropertyReply run(const QString &program, const QStringList &arguments,
                             int milliseconds);
};
} // namespace kobalt::kindle
