#pragma once
#include "library/transfer_server.h"
#include "platform/api/sync_network.h"
#include <QPointer>
#include <QTimer>
#include <memory>

class QProcess;
class QWidget;

namespace kobalt::library {
class TransferDialog;
}

namespace kobalt::kindle {
class Device;

// Kindle drops incoming connections. This opens the receiver's port and the
// shortcut's multicast DNS port for one session. A shell holds the openings and
// removes them when its input closes, which also happens if Kobalt crashes.
class TransferFirewall final
{
public:
    ~TransferFirewall();
    void open();
    void allow(int port);
    void close();

private:
    std::unique_ptr<QProcess> shell;
    int allowed = 0;
};

// One Transfer Books session: Wi-Fi, the receiver and its dialog. The receiver
// stops on its own thread, so storage is free only after running() turns false.
class BookTransfer final : public QObject
{
public:
    BookTransfer(Device &device, SyncNetworkFactory network);
    library::TransferDialog *show(QWidget *parent, const QString &folder,
                                  const QString &requiredMount, library::TransferCatalog books);
    void finish(library::TransferServer::StopReason reason =
                        library::TransferServer::StopReason::Interrupted);

    bool active() const { return listening || !dialog.isNull(); }

    // The receiver is open or waiting for Wi-Fi.
    bool running() const { return listening || connecting; }

    // The session is over. Reports whether it saved any books.
    std::function<void(bool)> ended;

private:
    void awaitAddress(int retries);
    void changed(const library::TransferStatus &state);
    void checkLink();

    Device &device;
    const SyncNetworkFactory makeNetwork;
    std::unique_ptr<SyncNetwork> network;
    TransferFirewall firewall;
    library::TransferServer server;
    library::TransferCatalog catalog;
    QPointer<library::TransferDialog> dialog;
    QTimer watchdog;
    QString address, folder, mount;
    bool connecting = false, listening = false, lost = false, received = false;
};
} // namespace kobalt::kindle
