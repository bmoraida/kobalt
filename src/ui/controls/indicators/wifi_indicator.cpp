#include "wifi_indicator.h"
#include "ui/controls/icons.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "support/percentage_text.h"
#include <QPainter>
#include <QMouseEvent>
#include <utility>
#include <cmath>
#include <QtMath>

namespace kobalt::ui {
WifiIndicator::WifiIndicator(QWidget *parent) : QWidget(parent)
{
    const int width = metrics::panel::wifiIconWidth;
    const int reference = metrics::panel::bluetoothIconSize;
    // Equal width parity keeps their centers on the same pixel grid.
    setFixedSize(width + (width - reference) % 2, metrics::panel::statusHeight);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    pulse.setInterval(500);
    connect(&pulse, &QTimer::timeout, this, [this] {
        pulseBright = !pulseBright;
        update();
    });
    hide();
}

bool WifiIndicator::setStatus(bool radio, bool online, int bars)
{
    online = radio && online;
    bars = online && bars >= 0 ? qBound(0, bars, 4) : -1;
    if (enabled == radio && connected == online && strength == bars)
        return false;
    enabled = radio;
    connected = online;
    strength = bars;
    setAccessibleName(online && bars >= 0
                              ? strings::get("components.wifi_signal").arg(bars)
                              : strings::get(!radio            ? "components.wifi_off"
                                                     : !online ? "components.wifi_disconnected"
                                                               : "components.wifi_connected"));
    update();
    updatePulse();
    return true;
}

void WifiIndicator::setToggle(std::function<void(bool)> action)
{
    toggle = std::move(action);
    setAttribute(Qt::WA_TransparentForMouseEvents, !toggle);
    setFocusPolicy(toggle ? Qt::StrongFocus : Qt::NoFocus);
    if (toggle && accessibleName().isEmpty())
        setAccessibleName(strings::get("features.wifi_switch"));
    updatePulse();
}

void WifiIndicator::updatePulse()
{
    const bool searching = toggle && enabled && !connected && isVisible();
    if (searching && !pulse.isActive())
        pulse.start();
    else if (!searching) {
        pulse.stop();
        pulseBright = false;
    }
}

void WifiIndicator::mousePressEvent(QMouseEvent *event)
{
    if (toggle && event->button() == Qt::LeftButton) {
        pressed = true;
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void WifiIndicator::mouseReleaseEvent(QMouseEvent *event)
{
    if (toggle && std::exchange(pressed, false) && event->button() == Qt::LeftButton) {
        event->accept();
        if (rect().contains(event->pos()))
            toggle(!enabled);
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void WifiIndicator::keyPressEvent(QKeyEvent *event)
{
    if (toggle && !event->isAutoRepeat()
        && (event->key() == Qt::Key_Space || event->key() == Qt::Key_Return)) {
        event->accept();
        toggle(!enabled);
        return;
    }
    QWidget::keyPressEvent(event);
}

void WifiIndicator::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    updatePulse();
}

void WifiIndicator::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    pressed = false;
    pulse.stop();
    pulseBright = false;
}

void WifiIndicator::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const int side = metrics::panel::bluetoothIconSize;
    const ControlIcon levels[] = { ControlIcon::WifiNone, ControlIcon::WifiLow,
                                   ControlIcon::WifiMedium, ControlIcon::WifiHigh };
    // Map Nickel's 0..4 reports to Phosphor's four signal silhouettes. Before
    // the first report, and while not connected, the icon shows full signal.
    // Without a network it is dimmed.
    const auto icon = !enabled && toggle ? ControlIcon::WifiDisconnected
            : !connected || strength < 0 ? ControlIcon::WifiHigh
                                         : levels[(strength * 3 + 2) / 4];
    if (!connected && !pulseBright)
        painter.setOpacity(.45);
    paintWifiStatusIcon(painter, icon, QRectF(0, (height() - side) / 2. - px(1), width(), side),
                        palette().color(QPalette::WindowText));
}
} // namespace kobalt::ui
