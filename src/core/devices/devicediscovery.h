// SPDX-License-Identifier: MIT
#pragma once

#include "core/devices/devicedescriptor.h"

#include <QList>
#include <QString>

namespace swp {

struct DiscoveryOptions {
    // Explicit OpenOCD executable path; empty means auto-detect via PATH.
    QString openOcdExecutable;
    bool includeSerial = true;
    bool includeUf2 = true;
    bool includeOpenOcd = true;
    bool includeSimulator = true;
};

struct DiscoveryResult {
    QList<DeviceDescriptor> devices;
    QString openOcdResolvedPath;
    bool serialSupported = false;
    QStringList warnings;
};

// Enumerates targets without opening or resetting any device. Safe to call from
// a worker thread; no Qt GUI objects are touched.
class DeviceDiscovery {
public:
    static DiscoveryResult scan(const DiscoveryOptions& options = {});

    static QList<DeviceDescriptor> scanSerialPorts();
    static QList<DeviceDescriptor> scanUf2Volumes();
    static QList<DeviceDescriptor> scanOpenOcd(const QString& executablePath);
    static DeviceDescriptor simulatorDevice();

    static QString findOpenOcd(const QString& configuredPath = {});

    // Builds the stable simulator descriptor with localized strings. Exposed so
    // the app can always offer a virtual target even when scanning is disabled.
    static constexpr const char* kSimulatorId = "simulator:virtual";
};

} // namespace swp

