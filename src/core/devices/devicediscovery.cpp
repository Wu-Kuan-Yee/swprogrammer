// SPDX-License-Identifier: MIT
#include "core/devices/devicediscovery.h"

#include "core/backends/backendkind.h"

#include <QCoreApplication>

namespace swp {

QString transportKindKey(TransportKind kind)
{
    switch (kind) {
    case TransportKind::Serial:
        return QStringLiteral("serial");
    case TransportKind::Uf2Volume:
        return QStringLiteral("uf2");
    case TransportKind::OpenOcd:
        return QStringLiteral("openocd");
    case TransportKind::Simulator:
        return QStringLiteral("simulator");
    }
    return QStringLiteral("unknown");
}

QString DeviceDiscovery::findOpenOcd(const QString& configuredPath)
{
    Q_UNUSED(configuredPath)
    return {};
}

QList<DeviceDescriptor> DeviceDiscovery::scanSerialPorts()
{
    return {};
}

QList<DeviceDescriptor> DeviceDiscovery::scanUf2Volumes()
{
    return {};
}

QList<DeviceDescriptor> DeviceDiscovery::scanOpenOcd(const QString& executablePath)
{
    Q_UNUSED(executablePath)
    return {};
}

DeviceDescriptor DeviceDiscovery::simulatorDevice()
{
    DeviceDescriptor device;
    device.id = QString::fromLatin1(kSimulatorId);
    device.displayName = QCoreApplication::translate("Devices", "Virtual target");
    device.detail = QCoreApplication::translate("Devices", "Simulated 2 MiB flash - no hardware required");
    device.transport = TransportKind::Simulator;
    device.boardId = QStringLiteral("SWP-VIRTUAL");
    device.metadata.insert(QStringLiteral("suggestedProtocol"), QStringLiteral("simulator"));
    return device;
}

DiscoveryResult DeviceDiscovery::scan(const DiscoveryOptions& options)
{
    DiscoveryResult result;
    if (options.includeSimulator)
        result.devices.append(simulatorDevice());
    return result;
}

} // namespace swp

