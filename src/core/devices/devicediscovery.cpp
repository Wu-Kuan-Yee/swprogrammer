// SPDX-License-Identifier: MIT
#include "core/devices/devicediscovery.h"

#include "core/backends/backendkind.h"
#include "core/backends/uf2backend.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QStringList>

#include <algorithm>
#include <exception>

#if defined(SWP_HAS_SERIALPORT)
#include <QSerialPortInfo>
#endif

namespace swp {

namespace {

QString formatUsbId(quint16 value)
{
    return QString::number(value, 16).toUpper().rightJustified(4, QLatin1Char('0'));
}

bool isExecutableFile(const QString& path)
{
    if (path.isEmpty())
        return false;
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile())
        return false;
#if defined(Q_OS_WIN)
    // QFileInfo::isExecutable() depends on the platform's executable extension
    // list; accept the common script/batch wrappers as well.
    const QString suffix = info.suffix().toLower();
    if (suffix == QStringLiteral("exe") || suffix == QStringLiteral("com")
        || suffix == QStringLiteral("bat") || suffix == QStringLiteral("cmd")) {
        return true;
    }
#endif
    return info.isExecutable();
}

// Resolves a configured tool path. Bare command names are searched on PATH;
// paths with separators are checked directly and never fall back to PATH.
QString resolveExecutablePath(const QString& rawPath)
{
    const QString candidate = rawPath.trimmed();
    if (candidate.isEmpty())
        return {};

    const bool hasSeparator = candidate.contains(QLatin1Char('/'))
        || candidate.contains(QLatin1Char('\\'));
    if (!hasSeparator && !QFileInfo(candidate).isAbsolute()) {
        const QString found = QStandardPaths::findExecutable(candidate);
        if (found.isEmpty())
            return {};
        return QDir::cleanPath(QFileInfo(found).absoluteFilePath());
    }

    if (isExecutableFile(candidate))
        return QDir::cleanPath(QFileInfo(candidate).absoluteFilePath());

#if defined(Q_OS_WIN)
    if (!candidate.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) {
        const QString withSuffix = candidate + QStringLiteral(".exe");
        if (isExecutableFile(withSuffix))
            return QDir::cleanPath(QFileInfo(withSuffix).absoluteFilePath());
    }
#endif
    return {};
}

bool isArduinoLike(const DeviceDescriptor& device)
{
    if (device.hasVendorIds) {
        // Arduino LLC, Arduino SRL, and SparkFun boards that ship with an
        // optiboot-compatible STK500 bootloader.
        if (device.vendorId == 0x2341 || device.vendorId == 0x2A03 || device.vendorId == 0x1B4F)
            return true;
    }
    return device.displayName.contains(QStringLiteral("Arduino"), Qt::CaseInsensitive)
        || device.product.contains(QStringLiteral("Arduino"), Qt::CaseInsensitive)
        || device.manufacturer.contains(QStringLiteral("Arduino"), Qt::CaseInsensitive);
}

} // namespace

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
    const QString configured = configuredPath.trimmed();
    if (!configured.isEmpty())
        return resolveExecutablePath(configured);
    return resolveExecutablePath(QStringLiteral("openocd"));
}

bool DeviceDiscovery::shouldSkipSerialPort(const QString& portName,
                                           const QString& systemLocation,
                                           const QString& description,
                                           const QStringList& allPortNames)
{
    const QString lowerPort = portName.toLower();
    const QString lowerLocation = systemLocation.toLower();
    const QString lowerDescription = description.toLower();

    // macOS exposes pseudo-ports for incoming Bluetooth connections and the
    // system debug console. They cannot host a bootloader and only clutter the
    // target list; the names are specific enough to filter on every platform.
    static const QStringList kPseudoPortMarkers = {
        QStringLiteral("bluetooth-incoming-port"),
        QStringLiteral("debug-console"),
    };
    for (const QString& marker : kPseudoPortMarkers) {
        if (lowerPort.contains(marker) || lowerLocation.contains(marker)
            || lowerDescription.contains(marker)) {
            return true;
        }
    }

#if defined(Q_OS_MACOS)
    // Outgoing serial connections belong on cu.*; a tty.* node for the same
    // UART is a duplicate of the cu.* entry.
    QString deviceName = portName.trimmed();
    if (deviceName.isEmpty())
        deviceName = QFileInfo(systemLocation.trimmed()).fileName();
    if (deviceName.startsWith(QStringLiteral("tty."), Qt::CaseInsensitive)) {
        const QString cuName = QStringLiteral("cu.") + deviceName.mid(4);
        for (const QString& other : allPortNames) {
            if (other.trimmed().compare(cuName, Qt::CaseInsensitive) == 0)
                return true;
        }
    }
#else
    Q_UNUSED(allPortNames)
#endif

    return false;
}

QList<DeviceDescriptor> DeviceDiscovery::scanSerialPorts()
{
    QList<DeviceDescriptor> devices;
#if defined(SWP_HAS_SERIALPORT)
    const QList<QSerialPortInfo> ports = QSerialPortInfo::availablePorts();

    // On macOS each UART appears once as cu.* and once as tty.*. Collect every
    // reported name first so tty.* duplicates can be dropped before descriptors
    // are built.
    QStringList allPortNames;
#if defined(Q_OS_MACOS)
    allPortNames.reserve(ports.size() * 2);
    for (const QSerialPortInfo& info : ports) {
        const QString name = info.portName().trimmed();
        if (!name.isEmpty())
            allPortNames.append(name);
        const QString location = info.systemLocation().trimmed();
        if (!location.isEmpty())
            allPortNames.append(QFileInfo(location).fileName());
    }
#endif

    QSet<QString> seenIds;
    devices.reserve(ports.size());

    for (const QSerialPortInfo& info : ports) {
        DeviceDescriptor device;
        device.transport = TransportKind::Serial;
        device.portName = info.portName().trimmed();
        device.openPath = info.systemLocation().trimmed();
        if (device.openPath.isEmpty())
            device.openPath = device.portName;
        if (device.openPath.isEmpty())
            continue;

        const QString description = info.description().trimmed();
        if (shouldSkipSerialPort(device.portName, device.openPath, description, allPortNames))
            continue;

        device.id = QStringLiteral("serial:") + device.openPath;
        if (seenIds.contains(device.id))
            continue;
        seenIds.insert(device.id);

        if (!description.isEmpty())
            device.displayName = description;
        else if (!device.portName.isEmpty())
            device.displayName = device.portName;
        else
            device.displayName = device.openPath;

        device.product = description;
        device.manufacturer = info.manufacturer().trimmed();
        device.serialNumber = info.serialNumber().trimmed();
        device.hasVendorIds = info.hasVendorIdentifier() && info.hasProductIdentifier();
        if (device.hasVendorIds) {
            device.vendorId = info.vendorIdentifier();
            device.productId = info.productIdentifier();
        }

        QStringList parts;
        const QString portLabel = device.portName.isEmpty() ? device.openPath : device.portName;
        if (!portLabel.isEmpty())
            parts.append(portLabel);
        if (!device.manufacturer.isEmpty()
            && device.manufacturer.compare(device.displayName, Qt::CaseInsensitive) != 0) {
            parts.append(device.manufacturer);
        }
        if (device.hasVendorIds) {
            parts.append(QStringLiteral("%1:%2")
                             .arg(formatUsbId(device.vendorId), formatUsbId(device.productId)));
        }
        device.detail = parts.join(QStringLiteral(" · "));

        device.metadata.insert(QStringLiteral("suggestedProtocol"),
                               isArduinoLike(device) ? QStringLiteral("stk500") : QStringLiteral("stm32"));
        device.available = true;
        devices.append(device);
    }

    std::sort(devices.begin(), devices.end(),
              [](const DeviceDescriptor& left, const DeviceDescriptor& right) {
                  const int byPort = left.portName.compare(right.portName, Qt::CaseInsensitive);
                  if (byPort != 0)
                      return byPort < 0;
                  return left.openPath.compare(right.openPath, Qt::CaseInsensitive) < 0;
              });
#endif
    return devices;
}

QList<DeviceDescriptor> DeviceDiscovery::scanUf2Volumes()
{
    QList<DeviceDescriptor> devices;
    const QString bootloaderSuffix = QCoreApplication::translate("Devices", "UF2 bootloader");
    const QList<QStorageInfo> volumes = QStorageInfo::mountedVolumes();

    QSet<QString> seenRoots;
    for (const QStorageInfo& volume : volumes) {
        if (!volume.isValid() || !volume.isReady())
            continue;
        const QString root = QDir::cleanPath(volume.rootPath());
        if (root.isEmpty())
            continue;

        // A volume can be mounted through more than one path (for example a
        // symlink alias); only report it once.
        const QString canonical = QFileInfo(root).canonicalFilePath();
        const QString key = canonical.isEmpty() ? root : canonical;
        if (seenRoots.contains(key))
            continue;
        seenRoots.insert(key);

        QString boardId;
        QString model;
        if (!Uf2Backend::readVolumeInfo(root, &boardId, &model))
            continue;

        DeviceDescriptor device;
        device.transport = TransportKind::Uf2Volume;
        device.id = QStringLiteral("uf2:") + root;
        device.volumePath = root;
        device.boardId = boardId;
        device.displayName = model.isEmpty() ? bootloaderSuffix : model;
        if (!boardId.isEmpty())
            device.detail = QStringLiteral("%1 · %2").arg(boardId, bootloaderSuffix);
        else
            device.detail = root;

        const QString label = volume.name();
        if (!label.isEmpty())
            device.metadata.insert(QStringLiteral("volumeLabel"), label);
        device.metadata.insert(QStringLiteral("suggestedProtocol"), QStringLiteral("uf2"));
        device.available = true;
        devices.append(device);
    }

    std::sort(devices.begin(), devices.end(),
              [](const DeviceDescriptor& left, const DeviceDescriptor& right) {
                  const int byPath = left.volumePath.compare(right.volumePath, Qt::CaseInsensitive);
                  if (byPath != 0)
                      return byPath < 0;
                  return left.id.compare(right.id) < 0;
              });
    return devices;
}

QList<DeviceDescriptor> DeviceDiscovery::scanOpenOcd(const QString& executablePath)
{
    const QString resolved = resolveExecutablePath(executablePath);
    if (resolved.isEmpty())
        return {};

    DeviceDescriptor device;
    device.id = QStringLiteral("openocd:default");
    device.displayName = QCoreApplication::translate("Devices", "OpenOCD debug probe");
    device.detail = QCoreApplication::translate("Devices", "Configure adapter and target in connection settings");
    device.transport = TransportKind::OpenOcd;
    device.toolPath = resolved;
    device.metadata.insert(QStringLiteral("suggestedProtocol"), QStringLiteral("openocd"));
    device.available = true;
    return {device};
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

    bool serialBuilt = false;
#if defined(SWP_HAS_SERIALPORT)
    serialBuilt = true;
#endif
    result.serialSupported = serialBuilt && options.includeSerial;

    if (options.includeSerial && serialBuilt) {
        try {
            result.devices.append(scanSerialPorts());
        } catch (const std::exception&) {
            result.warnings.append(
                QCoreApplication::translate("Devices", "Serial ports could not be enumerated."));
        }
    }

    if (options.includeUf2) {
        try {
            result.devices.append(scanUf2Volumes());
        } catch (const std::exception&) {
            result.warnings.append(QCoreApplication::translate(
                "Devices", "Mounted volumes could not be scanned for UF2 bootloaders."));
        }
    }

    if (options.includeOpenOcd) {
        const QString configured = options.openOcdExecutable.trimmed();
        QString resolved;
        if (configured.isEmpty()) {
            resolved = findOpenOcd();
        } else {
            resolved = findOpenOcd(configured);
            if (resolved.isEmpty()) {
                result.warnings.append(QCoreApplication::translate(
                    "Devices", "The configured OpenOCD executable was not found or is not executable."));
            }
        }
        result.openOcdResolvedPath = resolved;
        if (!resolved.isEmpty())
            result.devices.append(scanOpenOcd(resolved));
    }

    // The virtual target is always last so real hardware appears first.
    if (options.includeSimulator)
        result.devices.append(simulatorDevice());

    return result;
}

} // namespace swp
