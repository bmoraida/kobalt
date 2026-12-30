#pragma once
#include "ui/style/theme.h"
#include <QLabel>
#include <QTimer>
#include <functional>

namespace kobalt::ui {
class WifiIndicator final : public QWidget
{
public:
    explicit WifiIndicator(QWidget *parent);

    // The radio is on, whether or not it has a network.
    bool active() const { return enabled || bool(toggle); }

    bool setStatus(bool enabled, bool connected, int strength);
    // Makes the indicator a switch for the radio. An empty action restores it.
    void setToggle(std::function<void(bool)> action);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void updatePulse();
    std::function<void(bool)> toggle;
    QTimer pulse;
    bool pulseBright = false, pressed = false;
    bool enabled = false, connected = false;
    int strength = -1;
};
} // namespace kobalt::ui
