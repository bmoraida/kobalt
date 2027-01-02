#pragma once
#include "update_wifi.h"
#include <QObject>

namespace kobalt::nickel {
// Call on Nickel's thread. The renewal timer belongs to the owner.
void protectBookTransfer(QObject *owner);

// Cover both Nickel's idle clocks and Kobalt's own Wi-Fi cleanup.
struct TransferPower final : QObject
{
    explicit TransferPower(QObject *parent = nullptr) : QObject(parent)
    {
        protectBookTransfer(this);
    }

    UpdateWifiUse wifi;
};
} // namespace kobalt::nickel
