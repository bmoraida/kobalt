#include "book_transfer.h"
#include "app/library/transfer_dialog.h"
#include "device.h"
#include "network.h"
#include "support/diagnostics.h"
#include <QProcess>
#include <QUrl>
#include <utility>

namespace kobalt::kindle {
namespace {
QString firewallProgram()
{
#ifdef KOBALT_KINDLE_NATIVE_TESTING
    // Native checks must never change the host's firewall.
    return qEnvironmentVariable("KOBALT_KINDLE_TEST_IPTABLES",
                                QStringLiteral("/nonexistent/kobalt-kindle-firewall"));
#else
    return QStringLiteral("iptables");
#endif
}

// Insert ahead of the stock rules, which end by dropping everything else. Only
// the end of input may stop the shell, so that it always removes its rules.
const QString firewallScript = QStringLiteral(R"(
unset LD_LIBRARY_PATH
PATH="$PATH:/usr/sbin:/sbin"
trap '' HUP INT TERM
shortcut() { "$0" "$1" INPUT -i wlan0 -p udp --dport 5353 -j ACCEPT; }
receiver() {
    "$0" "$1" INPUT -i wlan0 -p tcp --dport "$port" -j ACCEPT
    "$0" "$1" OUTPUT -o wlan0 -p tcp --sport "$port" -j ACCEPT
}
port=
shortcut -I
if read -r port; then
    receiver -I
    read -r end
    receiver -D
fi
shortcut -D
)");
} // namespace

TransferFirewall::~TransferFirewall()
{
    close();
}

void TransferFirewall::open()
{
    close();
    shell = std::make_unique<QProcess>();
    // The shell must not keep a folder on the USB storage busy.
    shell->setWorkingDirectory(QStringLiteral("/"));
    shell->setStandardOutputFile(QProcess::nullDevice());
    shell->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    shell->start(QStringLiteral("/bin/sh"),
                 { QStringLiteral("-c"), firewallScript, firewallProgram() });
}

void TransferFirewall::allow(int port)
{
    if (!shell || allowed)
        return;
    allowed = port;
    shell->write(QByteArray::number(port) + '\n');
}

void TransferFirewall::close()
{
    allowed = 0;
    if (!shell)
        return;
    // The shell finishes by itself. Deleting a running QProcess would kill it
    // before it removed its rules.
    auto *process = shell.release();
    QObject::connect(process, &QProcess::finished, process, &QObject::deleteLater);
    QObject::connect(process, &QProcess::errorOccurred, process, [process] {
        if (process->state() == QProcess::NotRunning)
            process->deleteLater();
    });
    process->closeWriteChannel();
    if (process->state() == QProcess::NotRunning)
        process->deleteLater();
}

BookTransfer::BookTransfer(Device &device, SyncNetworkFactory network)
    : device(device), makeNetwork(std::move(network))
{
    server.changed = [this](const library::TransferStatus &state) { changed(state); };
    watchdog.setInterval(3000);
    connect(&watchdog, &QTimer::timeout, this, &BookTransfer::checkLink);
}

library::TransferDialog *BookTransfer::show(QWidget *parent, const QString &directory,
                                            const QString &requiredMount,
                                            library::TransferCatalog books)
{
    if (active())
        return nullptr;
    folder = directory;
    mount = requiredMount;
    catalog = std::move(books);
    lost = received = false;
    connecting = true;
    auto *view = new library::TransferDialog(parent, false);
    dialog = view;
    view->done = [this] { finish(library::TransferServer::StopReason::EndedByUser); };
    view->hidden = [this] { finish(); };
    connect(view, &QObject::destroyed, this, [this] {
        if (!dialog && running())
            finish();
    });
    view->show();
    view->raise();
    view->setFocus();
    view->connecting();
    // An interactive request also keeps a silent sync from switching off the
    // Wi-Fi that it turned on.
    network = makeNetwork();
    network->prepare(true, [this](bool) { awaitAddress(40); });
    return view;
}

void BookTransfer::awaitAddress(int retries)
{
    if (!dialog || !connecting)
        return;
    address = wifiAddress();
    if (!address.isEmpty()) {
        connecting = false;
        listening = true;
        checkLink();
        watchdog.start();
        firewall.open();
        server.start(address, folder, mount, std::move(catalog));
    } else if (retries > 0 && wifiConnected()) {
        // The link can have an IPv6 address first.
        QTimer::singleShot(250, dialog.data(), [this, retries] { awaitAddress(retries - 1); });
    } else {
        connecting = false;
        diagnostic("kindle-transfer-no-address");
        dialog->connectionFailed();
    }
}

void BookTransfer::checkLink()
{
    if (!listening || lost)
        return;
    if (wifiAddress() != address) {
        lost = true;
        server.stop();
    } else {
        // An upload needs no touch, so postpone the screensaver for it.
        device.activity();
    }
}

void BookTransfer::changed(const library::TransferStatus &state)
{
    if (state.stopped) {
        listening = false;
        watchdog.stop();
        firewall.close();
        received = state.received > 0;
        // Keep the summary after a disconnect or idle timeout.
        if (!dialog)
            return finish();
    } else if (!state.url.isEmpty()) {
        firewall.allow(QUrl(state.url).port(80));
    }
    if (dialog)
        dialog->updateStatus(state, lost);
}

void BookTransfer::finish(library::TransferServer::StopReason reason)
{
    connecting = false;
    catalog = {};
    network.reset();
    if (dialog) {
        auto *view = dialog.data();
        dialog.clear();
        view->hidden = {};
        view->done = {};
        view->hide();
        view->deleteLater();
    }
    if (listening)
        server.stop(reason);
    else if (ended)
        ended(std::exchange(received, false));
}
} // namespace kobalt::kindle
