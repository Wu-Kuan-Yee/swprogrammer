// SPDX-License-Identifier: MIT
#pragma once

#include "core/devices/devicedescriptor.h"

#include <QList>
#include <QString>
#include <QStringList>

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

    // Pure filtering helper used by scanSerialPorts() and exposed for tests.
    // Returns true for obvious non-target serial pseudo-ports (the macOS
    // "Bluetooth-Incoming-Port" and "debug-console" devices) and, on macOS,
    // for a tty.* entry that duplicates a cu.* device; outgoing serial
    // connections should use cu.*. `allPortNames` lists every port name and
    // device node reported by the platform and is only consulted on macOS.
    static bool shouldSkipSerialPort(const QString& portName,
                                     const QString& systemLocation,
                                     const QString& description,
                                     const QStringList& allPortNames);

    static QList<DeviceDescriptor> scanUf2Volumes();
    static QList<DeviceDescriptor> scanOpenOcd(const QString& executablePath);
    static DeviceDescriptor simulatorDevice();

    static QString findOpenOcd(const QString& configuredPath = {});

    // Builds the stable simulator descriptor with localized strings. Exposed so
    // the app can always offer a virtual target even when scanning is disabled.
    static constexpr const char* kSimulatorId = "simulator:virtual";
};

} // namespace swp

