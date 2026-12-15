// SPDX-License-Identifier: MIT
#pragma once

#include <QMetaType>
#include <QString>
#include <QVariantMap>
#include <QtGlobal>

namespace swp {

enum class TransportKind {
    Serial,
    Uf2Volume,
    OpenOcd,
    Simulator,
};

// Stable lowercase keys: "serial", "uf2", "openocd", "simulator".
QString transportKindKey(TransportKind kind);

struct DeviceDescriptor {
    // Stable identifier used to keep a selection across rescans, e.g.
    // "simulator:virtual", "serial:/dev/ttyUSB0", "uf2:/Volumes/RPI-RP2",
    // "openocd:default".
    QString id;
    QString displayName;
    QString detail;
    TransportKind transport = TransportKind::Simulator;

    // Serial targets: system path passed to the transport (e.g. /dev/cu.usbmodem1101
    // or COM3) and the short port name shown to the user.
    QString openPath;
    QString portName;

    // UF2 targets: mounted volume root and board identifier from INFO_UF2.TXT.
    QString volumePath;
    QString boardId;

    // USB metadata when available.
    quint16 vendorId = 0;
    quint16 productId = 0;
    bool hasVendorIds = false;
    QString serialNumber;
    QString manufacturer;
    QString product;

    // OpenOCD targets: resolved executable path.
    QString toolPath;

    bool available = true;
    QString unavailableReason;

    // Free-form hints. Recognized keys:
    //   "suggestedProtocol": backend key recommended for this device
    //                        (e.g. "stm32" or "stk500" for serial ports).
    //   "volumeLabel":       human-readable volume label for UF2 targets.
    QVariantMap metadata;
};

} // namespace swp

Q_DECLARE_METATYPE(swp::DeviceDescriptor)

