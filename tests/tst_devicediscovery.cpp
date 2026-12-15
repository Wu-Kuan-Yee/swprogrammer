// SPDX-License-Identifier: MIT
#include "core/backends/backendkind.h"
#include "core/devices/devicediscovery.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QSet>
#include <QStandardPaths>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>

using namespace swp;

namespace {

bool writeFile(const QString& path, const QByteArray& content)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const bool ok = file.write(content) == content.size();
    file.close();
    return ok;
}

QString canonicalPath(const QString& path)
{
    const QString canonical = QFileInfo(path).canonicalFilePath();
    return canonical.isEmpty() ? QDir::cleanPath(path) : canonical;
}

// Creates an executable file that looks like an OpenOCD binary to the
// discovery helpers. On Windows the executable extension is required.
QString createFakeOpenOcd(const QString& directory, const QString& baseName)
{
#if defined(Q_OS_WIN)
    const QString path = QDir(directory).filePath(baseName + QStringLiteral(".exe"));
#else
    const QString path = QDir(directory).filePath(baseName);
#endif
    if (!writeFile(path, "#!/bin/sh\nexit 0\n"))
        return {};
#if !defined(Q_OS_WIN)
    const QFileDevice::Permissions permissions =
        QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
        | QFileDevice::ReadGroup | QFileDevice::ExeGroup
        | QFileDevice::ReadOther | QFileDevice::ExeOther;
    if (!QFile::setPermissions(path, permissions))
        return {};
#endif
    return path;
}

bool isPseudoSerialName(const QString& value)
{
    const QString lower = value.toLower();
    return lower.contains(QStringLiteral("bluetooth-incoming-port"))
        || lower.contains(QStringLiteral("debug-console"));
}

int transportRank(TransportKind kind)
{
    switch (kind) {
    case TransportKind::Serial:
        return 0;
    case TransportKind::Uf2Volume:
        return 1;
    case TransportKind::OpenOcd:
        return 2;
    case TransportKind::Simulator:
        return 3;
    }
    return 4;
}

void verifySimulatorDescriptor(const DeviceDescriptor& device)
{
    QCOMPARE(device.id, QString::fromLatin1(DeviceDiscovery::kSimulatorId));
    QCOMPARE(device.id, QStringLiteral("simulator:virtual"));
    QCOMPARE(device.displayName, QStringLiteral("Virtual target"));
    QCOMPARE(device.detail, QStringLiteral("Simulated 2 MiB flash - no hardware required"));
    QCOMPARE(device.transport, TransportKind::Simulator);
    QCOMPARE(device.boardId, QStringLiteral("SWP-VIRTUAL"));
    QCOMPARE(device.metadata.value(QStringLiteral("suggestedProtocol")).toString(), QStringLiteral("simulator"));
    QVERIFY(device.available);
    QVERIFY(device.unavailableReason.isEmpty());
    QVERIFY(device.openPath.isEmpty());
    QVERIFY(device.volumePath.isEmpty());
    QVERIFY(device.toolPath.isEmpty());
    QVERIFY(!device.hasVendorIds);
}

// Verifies the invariants every scan result must satisfy, independent of the
// hardware attached to the machine running the tests.
void verifyScanInvariants(const DiscoveryResult& result)
{
    QSet<QString> ids;
    int previousRank = -1;
    for (const DeviceDescriptor& device : result.devices) {
        QVERIFY(!device.id.isEmpty());
        QVERIFY(!ids.contains(device.id));
        ids.insert(device.id);
        QVERIFY(!device.displayName.isEmpty());
        QVERIFY(device.available);

        const int rank = transportRank(device.transport);
        QVERIFY(rank >= previousRank);
        previousRank = rank;

        const QString protocol = device.metadata.value(QStringLiteral("suggestedProtocol")).toString();
        QVERIFY(!protocol.isEmpty());

        switch (device.transport) {
        case TransportKind::Serial:
            QVERIFY(!device.openPath.isEmpty());
            QCOMPARE(device.id, QStringLiteral("serial:") + device.openPath);
            QVERIFY(!isPseudoSerialName(device.portName));
            QVERIFY(!isPseudoSerialName(device.openPath));
            QVERIFY(!isPseudoSerialName(device.displayName));
            QVERIFY(!isPseudoSerialName(device.detail));
            QVERIFY(protocol == QStringLiteral("stm32") || protocol == QStringLiteral("stk500"));
            if (device.hasVendorIds) {
                const QString idsText = QStringLiteral("%1:%2")
                    .arg(device.vendorId, 4, 16, QLatin1Char('0'))
                    .arg(device.productId, 4, 16, QLatin1Char('0'))
                    .toUpper();
                QVERIFY2(device.detail.contains(idsText), qPrintable(device.detail));
            }
            break;
        case TransportKind::Uf2Volume:
            QVERIFY(!device.volumePath.isEmpty());
            QCOMPARE(device.id, QStringLiteral("uf2:") + device.volumePath);
            QCOMPARE(protocol, QStringLiteral("uf2"));
            QVERIFY(!device.detail.isEmpty());
            if (!device.boardId.isEmpty())
                QVERIFY(device.detail.contains(device.boardId));
            break;
        case TransportKind::OpenOcd:
            QVERIFY(!device.toolPath.isEmpty());
            QCOMPARE(device.id, QStringLiteral("openocd:default"));
            QCOMPARE(protocol, QStringLiteral("openocd"));
            QVERIFY(QFileInfo(device.toolPath).isFile());
            QCOMPARE(canonicalPath(device.toolPath), canonicalPath(result.openOcdResolvedPath));
            break;
        case TransportKind::Simulator:
            verifySimulatorDescriptor(device);
            // The virtual target is always offered last.
            QCOMPARE(device.id, result.devices.last().id);
            break;
        }
    }
}

struct ScopedPath {
    QByteArray old;
    bool had = false;
    ScopedPath()
    {
        had = qEnvironmentVariableIsSet("PATH");
        old = qgetenv("PATH");
    }
    ~ScopedPath()
    {
        if (had)
            qputenv("PATH", old);
        else
            qunsetenv("PATH");
    }
};

} // namespace

class TestDeviceDiscovery : public QObject {
    Q_OBJECT

private slots:
    void transportKindKeys();
    void simulatorDeviceFields();
    void scanOnlySimulator();
    void scanRespectsToggles();
    void fullScanInvariants();
    void serialPortInvariants();
    void serialPortFiltering_data();
    void serialPortFiltering();
    void uf2VolumeInvariants();
    void findOpenOcdWithConfiguredPath();
    void findOpenOcdRejectsInvalidPaths();
    void findOpenOcdSearchesPathWhenUnconfigured();
    void scanOpenOcdDescriptor();
    void scanWithConfiguredOpenOcd();
    void scanWithInvalidConfiguredOpenOcdWarns();
};

void TestDeviceDiscovery::transportKindKeys()
{
    QCOMPARE(transportKindKey(TransportKind::Serial), QStringLiteral("serial"));
    QCOMPARE(transportKindKey(TransportKind::Uf2Volume), QStringLiteral("uf2"));
    QCOMPARE(transportKindKey(TransportKind::OpenOcd), QStringLiteral("openocd"));
    QCOMPARE(transportKindKey(TransportKind::Simulator), QStringLiteral("simulator"));
}

void TestDeviceDiscovery::simulatorDeviceFields()
{
    const DeviceDescriptor device = DeviceDiscovery::simulatorDevice();
    verifySimulatorDescriptor(device);
    QVERIFY(device.serialNumber.isEmpty());
    QVERIFY(device.manufacturer.isEmpty());
    QVERIFY(device.product.isEmpty());
}

void TestDeviceDiscovery::scanOnlySimulator()
{
    DiscoveryOptions options;
    options.includeSerial = false;
    options.includeUf2 = false;
    options.includeOpenOcd = false;
    options.includeSimulator = true;

    const DiscoveryResult result = DeviceDiscovery::scan(options);
    QCOMPARE(result.devices.size(), 1);
    verifySimulatorDescriptor(result.devices.first());
    QVERIFY(result.openOcdResolvedPath.isEmpty());
    QVERIFY(!result.serialSupported);
    QVERIFY(result.warnings.isEmpty());

    // A scan with everything disabled returns an empty, valid result.
    options.includeSimulator = false;
    const DiscoveryResult empty = DeviceDiscovery::scan(options);
    QVERIFY(empty.devices.isEmpty());
    QVERIFY(empty.openOcdResolvedPath.isEmpty());
    QVERIFY(!empty.serialSupported);
    QVERIFY(empty.warnings.isEmpty());
}

void TestDeviceDiscovery::scanRespectsToggles()
{
    // Serial requested, everything else off.
    {
        DiscoveryOptions options;
        options.includeSerial = true;
        options.includeUf2 = false;
        options.includeOpenOcd = false;
        options.includeSimulator = false;
        const DiscoveryResult result = DeviceDiscovery::scan(options);
#if defined(SWP_HAS_SERIALPORT)
        QVERIFY(result.serialSupported);
#else
        QVERIFY(!result.serialSupported);
#endif
        QVERIFY(result.openOcdResolvedPath.isEmpty());
        QVERIFY(result.warnings.isEmpty());
        for (const DeviceDescriptor& device : result.devices)
            QCOMPARE(device.transport, TransportKind::Serial);
        verifyScanInvariants(result);
    }

    // Serial disabled: serialSupported must be false even in a SerialPort build.
    {
        DiscoveryOptions options;
        options.includeSerial = false;
        options.includeUf2 = false;
        options.includeOpenOcd = false;
        options.includeSimulator = true;
        const DiscoveryResult result = DeviceDiscovery::scan(options);
        QVERIFY(!result.serialSupported);
    }

    // UF2 requested, everything else off.
    {
        DiscoveryOptions options;
        options.includeSerial = false;
        options.includeUf2 = true;
        options.includeOpenOcd = false;
        options.includeSimulator = false;
        const DiscoveryResult result = DeviceDiscovery::scan(options);
        QVERIFY(!result.serialSupported);
        QVERIFY(result.openOcdResolvedPath.isEmpty());
        QVERIFY(result.warnings.isEmpty());
        for (const DeviceDescriptor& device : result.devices)
            QCOMPARE(device.transport, TransportKind::Uf2Volume);
        verifyScanInvariants(result);
    }

    // OpenOCD explicitly disabled: no PATH lookup and no warning.
    {
        DiscoveryOptions options;
        options.includeSerial = false;
        options.includeUf2 = false;
        options.includeOpenOcd = false;
        options.includeSimulator = true;
        options.openOcdExecutable = QStringLiteral("/nonexistent/openocd-xyz");
        const DiscoveryResult result = DeviceDiscovery::scan(options);
        QVERIFY(result.openOcdResolvedPath.isEmpty());
        QVERIFY(result.warnings.isEmpty());
        QCOMPARE(result.devices.size(), 1);
        verifySimulatorDescriptor(result.devices.first());
    }
}

void TestDeviceDiscovery::fullScanInvariants()
{
    // The host may expose real serial ports, mounted volumes, and OpenOCD. Only
    // platform-independent invariants are asserted here.
    const DiscoveryResult result = DeviceDiscovery::scan();
    verifyScanInvariants(result);

    QVERIFY(!result.devices.isEmpty());
    QCOMPARE(result.devices.last().transport, TransportKind::Simulator);
    verifySimulatorDescriptor(result.devices.last());

    int simulatorCount = 0;
    int openOcdCount = 0;
    for (const DeviceDescriptor& device : result.devices) {
        if (device.transport == TransportKind::Simulator)
            ++simulatorCount;
        if (device.transport == TransportKind::OpenOcd)
            ++openOcdCount;
    }
    QCOMPARE(simulatorCount, 1);
    QVERIFY(openOcdCount <= 1);

    // The OpenOCD descriptor, when present, corresponds to the resolved path.
    if (result.openOcdResolvedPath.isEmpty()) {
        QCOMPARE(openOcdCount, 0);
    } else {
        QCOMPARE(openOcdCount, 1);
        QVERIFY(QFileInfo(result.openOcdResolvedPath).isAbsolute());
        QVERIFY(QFileInfo(result.openOcdResolvedPath).isFile());
        QVERIFY(QFileInfo(result.openOcdResolvedPath).isExecutable()
                || result.openOcdResolvedPath.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive));
    }

#if defined(SWP_HAS_SERIALPORT)
    QVERIFY(result.serialSupported);
#else
    QVERIFY(!result.serialSupported);
#endif
    QVERIFY(result.warnings.isEmpty());
}

void TestDeviceDiscovery::serialPortInvariants()
{
    const QList<DeviceDescriptor> ports = DeviceDiscovery::scanSerialPorts();
#if !defined(SWP_HAS_SERIALPORT)
    QVERIFY(ports.isEmpty());
#else
    QSet<QString> ids;
    QString previousPort;
    QString previousPath;
    bool first = true;
    for (const DeviceDescriptor& device : ports) {
        QCOMPARE(device.transport, TransportKind::Serial);
        QVERIFY(!device.id.isEmpty());
        QVERIFY(!ids.contains(device.id));
        ids.insert(device.id);
        QCOMPARE(device.id, QStringLiteral("serial:") + device.openPath);
        QVERIFY(!device.openPath.isEmpty());
        QVERIFY(!device.displayName.isEmpty());
        QVERIFY(!device.detail.isEmpty());
        QVERIFY(device.detail.contains(device.portName.isEmpty() ? device.openPath : device.portName));
        QVERIFY(device.available);

        const QString protocol = device.metadata.value(QStringLiteral("suggestedProtocol")).toString();
        QVERIFY(protocol == QStringLiteral("stm32") || protocol == QStringLiteral("stk500"));
        if (device.hasVendorIds) {
            QVERIFY(device.detail.contains(
                QStringLiteral("%1:%2")
                    .arg(device.vendorId, 4, 16, QLatin1Char('0'))
                    .arg(device.productId, 4, 16, QLatin1Char('0'))
                    .toUpper()));
        }

        // Sorted by port name, then by open path.
        if (!first) {
            const int byPort = device.portName.compare(previousPort, Qt::CaseInsensitive);
            const bool ordered = byPort > 0
                || (byPort == 0 && device.openPath.compare(previousPath, Qt::CaseInsensitive) > 0);
            QVERIFY2(ordered, qPrintable(device.portName + QStringLiteral(" after ") + previousPort));
        }
        first = false;
        previousPort = device.portName;
        previousPath = device.openPath;
    }

    // macOS pseudo-ports and the tty.* duplicate of a cu.* device must never be
    // offered as targets.
    QSet<QString> reportedNames;
    for (const DeviceDescriptor& device : ports) {
        if (!device.portName.isEmpty())
            reportedNames.insert(device.portName.toLower());
        const QString locationName = QFileInfo(device.openPath).fileName().toLower();
        if (!locationName.isEmpty())
            reportedNames.insert(locationName);
        QVERIFY(!isPseudoSerialName(device.portName));
        QVERIFY(!isPseudoSerialName(device.openPath));
        QVERIFY(!isPseudoSerialName(device.displayName));
    }
#if defined(Q_OS_MACOS)
    for (const DeviceDescriptor& device : ports) {
        if (device.portName.startsWith(QStringLiteral("tty."), Qt::CaseInsensitive)) {
            const QString cuName = QStringLiteral("cu.") + device.portName.mid(4).toLower();
            QVERIFY2(!reportedNames.contains(cuName),
                     qPrintable(device.portName + QStringLiteral(" duplicates ") + cuName));
        }
    }
#endif
#endif
}

void TestDeviceDiscovery::serialPortFiltering_data()
{
    QTest::addColumn<QString>("portName");
    QTest::addColumn<QString>("systemLocation");
    QTest::addColumn<QString>("description");
    QTest::addColumn<QStringList>("allPortNames");
    QTest::addColumn<bool>("expectedSkip");

    // macOS pseudo-ports are filtered on every platform.
    QTest::newRow("bluetooth cu") << QStringLiteral("cu.Bluetooth-Incoming-Port")
                                  << QStringLiteral("/dev/cu.Bluetooth-Incoming-Port")
                                  << QStringLiteral("n/a") << QStringList() << true;
    QTest::newRow("bluetooth tty") << QStringLiteral("tty.Bluetooth-Incoming-Port")
                                   << QStringLiteral("/dev/tty.Bluetooth-Incoming-Port")
                                   << QStringLiteral("n/a") << QStringList() << true;
    QTest::newRow("bluetooth name only") << QStringLiteral("Bluetooth-Incoming-Port")
                                         << QString() << QString() << QStringList() << true;
    QTest::newRow("bluetooth description") << QStringLiteral("usbserial-110")
                                            << QStringLiteral("/dev/cu.usbserial-110")
                                            << QStringLiteral("Bluetooth-Incoming-Port bridge")
                                            << QStringList() << true;
    QTest::newRow("bluetooth lower case") << QStringLiteral("cu.bluetooth-incoming-port")
                                          << QStringLiteral("/dev/cu.bluetooth-incoming-port")
                                          << QString() << QStringList() << true;
    QTest::newRow("debug console cu") << QStringLiteral("cu.debug-console")
                                      << QStringLiteral("/dev/cu.debug-console")
                                      << QString() << QStringList() << true;
    QTest::newRow("debug console tty") << QStringLiteral("tty.debug-console")
                                       << QStringLiteral("/dev/tty.debug-console")
                                       << QString() << QStringList() << true;
    QTest::newRow("debug console mixed case") << QStringLiteral("DEBUG-CONSOLE")
                                              << QString() << QString() << QStringList() << true;
    QTest::newRow("debug console path only") << QString()
                                             << QStringLiteral("/dev/cu.debug-console")
                                             << QStringLiteral("n/a") << QStringList() << true;

    // Ordinary targets are kept unchanged.
    QTest::newRow("cu usb serial") << QStringLiteral("cu.usbserial-110")
                                   << QStringLiteral("/dev/cu.usbserial-110")
                                   << QStringLiteral("USB Serial")
                                   << QStringList{QStringLiteral("cu.usbserial-110"), QStringLiteral("tty.usbserial-110")}
                                   << false;
    QTest::newRow("tty without cu") << QStringLiteral("tty.usbserial-110")
                                    << QStringLiteral("/dev/tty.usbserial-110")
                                    << QStringLiteral("USB Serial")
                                    << QStringList{QStringLiteral("tty.usbserial-110")} << false;
    QTest::newRow("windows com port") << QStringLiteral("COM3") << QStringLiteral("COM3")
                                      << QStringLiteral("USB Serial Port (COM3)")
                                      << QStringList{QStringLiteral("COM3")} << false;
    QTest::newRow("linux ttyUSB") << QStringLiteral("ttyUSB0") << QStringLiteral("/dev/ttyUSB0")
                                  << QStringLiteral("USB Serial")
                                  << QStringList{QStringLiteral("ttyUSB0")} << false;
    QTest::newRow("tty with unrelated cu") << QStringLiteral("tty.usbserial-110")
                                           << QStringLiteral("/dev/tty.usbserial-110")
                                           << QString()
                                           << QStringList{QStringLiteral("cu.other-device")} << false;
    QTest::newRow("unrelated adapter") << QStringLiteral("cu.usbmodem1101")
                                       << QStringLiteral("/dev/cu.usbmodem1101")
                                       << QStringLiteral("STM32 STLink")
                                       << QStringList{QStringLiteral("cu.usbmodem1101")} << false;

    // On macOS a tty.* node is hidden when its cu.* peer is present.
#if defined(Q_OS_MACOS)
    QTest::newRow("macos tty duplicate") << QStringLiteral("tty.usbserial-110")
                                         << QStringLiteral("/dev/tty.usbserial-110")
                                         << QStringLiteral("USB Serial")
                                         << QStringList{QStringLiteral("cu.usbserial-110"), QStringLiteral("tty.usbserial-110")}
                                         << true;
    QTest::newRow("macos tty duplicate path only") << QString()
                                                   << QStringLiteral("/dev/tty.usbserial-110")
                                                   << QString()
                                                   << QStringList{QStringLiteral("cu.usbserial-110")} << true;
    QTest::newRow("macos tty duplicate case") << QStringLiteral("tty.UsbSerial-110")
                                              << QStringLiteral("/dev/tty.UsbSerial-110")
                                              << QString()
                                              << QStringList{QStringLiteral("cu.usbserial-110")} << true;
#else
    QTest::newRow("macos tty duplicate") << QStringLiteral("tty.usbserial-110")
                                         << QStringLiteral("/dev/tty.usbserial-110")
                                         << QStringLiteral("USB Serial")
                                         << QStringList{QStringLiteral("cu.usbserial-110"), QStringLiteral("tty.usbserial-110")}
                                         << false;
    QTest::newRow("macos tty duplicate path only") << QString()
                                                   << QStringLiteral("/dev/tty.usbserial-110")
                                                   << QString()
                                                   << QStringList{QStringLiteral("cu.usbserial-110")} << false;
    QTest::newRow("macos tty duplicate case") << QStringLiteral("tty.UsbSerial-110")
                                              << QStringLiteral("/dev/tty.UsbSerial-110")
                                              << QString()
                                              << QStringList{QStringLiteral("cu.usbserial-110")} << false;
#endif
}

void TestDeviceDiscovery::serialPortFiltering()
{
    QFETCH(QString, portName);
    QFETCH(QString, systemLocation);
    QFETCH(QString, description);
    QFETCH(QStringList, allPortNames);
    QFETCH(bool, expectedSkip);

    QCOMPARE(DeviceDiscovery::shouldSkipSerialPort(portName, systemLocation, description, allPortNames),
             expectedSkip);
}

void TestDeviceDiscovery::uf2VolumeInvariants()
{
    const QList<DeviceDescriptor> volumes = DeviceDiscovery::scanUf2Volumes();
    QSet<QString> ids;
    QString previousPath;
    bool first = true;
    for (const DeviceDescriptor& device : volumes) {
        QCOMPARE(device.transport, TransportKind::Uf2Volume);
        QVERIFY(!device.volumePath.isEmpty());
        QCOMPARE(device.id, QStringLiteral("uf2:") + device.volumePath);
        QVERIFY(!ids.contains(device.id));
        ids.insert(device.id);
        QVERIFY(QFileInfo(device.volumePath).isDir());
        QVERIFY(!device.displayName.isEmpty());
        QVERIFY(!device.detail.isEmpty());
        QCOMPARE(device.metadata.value(QStringLiteral("suggestedProtocol")).toString(), QStringLiteral("uf2"));
        QVERIFY(device.available);
        if (!first)
            QVERIFY(device.volumePath.compare(previousPath, Qt::CaseInsensitive) >= 0);
        first = false;
        previousPath = device.volumePath;
    }
}

void TestDeviceDiscovery::findOpenOcdWithConfiguredPath()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString fake = createFakeOpenOcd(root.path(), QStringLiteral("fake-openocd"));
    QVERIFY(!fake.isEmpty());

    const QString resolved = DeviceDiscovery::findOpenOcd(fake);
    QVERIFY(!resolved.isEmpty());
    QVERIFY(QFileInfo(resolved).isAbsolute());
    QCOMPARE(canonicalPath(resolved), canonicalPath(fake));

    // Leading/trailing whitespace in a configured path is tolerated.
    QCOMPARE(canonicalPath(DeviceDiscovery::findOpenOcd(QStringLiteral("  ") + fake + QStringLiteral("  "))),
             canonicalPath(fake));
}

void TestDeviceDiscovery::findOpenOcdRejectsInvalidPaths()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());

    // Missing file.
    QVERIFY(DeviceDiscovery::findOpenOcd(QDir(root.path()).filePath(QStringLiteral("missing-openocd"))).isEmpty());

    // Directory instead of a file.
    QVERIFY(DeviceDiscovery::findOpenOcd(root.path()).isEmpty());

    // Existing file without execute permission / executable extension.
    const QString notExecutable = QDir(root.path()).filePath(QStringLiteral("not-exec.txt"));
    QVERIFY(writeFile(notExecutable, "plain text"));
    QVERIFY(DeviceDiscovery::findOpenOcd(notExecutable).isEmpty());

    // An explicitly configured, invalid path must not silently fall back to PATH.
    const QString fake = createFakeOpenOcd(root.path(), QStringLiteral("openocd"));
    QVERIFY(!fake.isEmpty());
    ScopedPath guard;
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", QFile::encodeName(root.path()) + QByteArray(1, QDir::listSeparator().toLatin1()) + oldPath);
    QVERIFY(!DeviceDiscovery::findOpenOcd().isEmpty());
    QVERIFY(DeviceDiscovery::findOpenOcd(QDir(root.path()).filePath(QStringLiteral("missing-openocd"))).isEmpty());
}

void TestDeviceDiscovery::findOpenOcdSearchesPathWhenUnconfigured()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString fake = createFakeOpenOcd(root.path(), QStringLiteral("openocd"));
    QVERIFY(!fake.isEmpty());

    ScopedPath guard;
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", QFile::encodeName(root.path()) + QByteArray(1, QDir::listSeparator().toLatin1()) + oldPath);

    const QString resolved = DeviceDiscovery::findOpenOcd();
    QVERIFY(!resolved.isEmpty());
    QCOMPARE(canonicalPath(resolved), canonicalPath(fake));

    // An empty configured path and a bare command name both search PATH.
    QCOMPARE(canonicalPath(DeviceDiscovery::findOpenOcd(QString())), canonicalPath(fake));
    QCOMPARE(canonicalPath(DeviceDiscovery::findOpenOcd(QStringLiteral("openocd"))), canonicalPath(fake));
}

void TestDeviceDiscovery::scanOpenOcdDescriptor()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString fake = createFakeOpenOcd(root.path(), QStringLiteral("fake-openocd"));
    QVERIFY(!fake.isEmpty());

    const QList<DeviceDescriptor> devices = DeviceDiscovery::scanOpenOcd(fake);
    QCOMPARE(devices.size(), 1);
    const DeviceDescriptor& device = devices.first();
    QCOMPARE(device.id, QStringLiteral("openocd:default"));
    QCOMPARE(device.transport, TransportKind::OpenOcd);
    QCOMPARE(device.displayName, QStringLiteral("OpenOCD debug probe"));
    QVERIFY(!device.detail.isEmpty());
    QCOMPARE(device.metadata.value(QStringLiteral("suggestedProtocol")).toString(), QStringLiteral("openocd"));
    QCOMPARE(canonicalPath(device.toolPath), canonicalPath(fake));
    QVERIFY(device.available);
    QVERIFY(device.boardId.isEmpty());
    QVERIFY(device.volumePath.isEmpty());

    // Empty, missing, and non-executable paths yield no OpenOCD target.
    QVERIFY(DeviceDiscovery::scanOpenOcd(QString()).isEmpty());
    QVERIFY(DeviceDiscovery::scanOpenOcd(QStringLiteral("   ")).isEmpty());
    QVERIFY(DeviceDiscovery::scanOpenOcd(QDir(root.path()).filePath(QStringLiteral("missing"))).isEmpty());
    const QString notExecutable = QDir(root.path()).filePath(QStringLiteral("not-exec.txt"));
    QVERIFY(writeFile(notExecutable, "plain text"));
    QVERIFY(DeviceDiscovery::scanOpenOcd(notExecutable).isEmpty());
}

void TestDeviceDiscovery::scanWithConfiguredOpenOcd()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString fake = createFakeOpenOcd(root.path(), QStringLiteral("fake-openocd"));
    QVERIFY(!fake.isEmpty());

    DiscoveryOptions options;
    options.includeSerial = false;
    options.includeUf2 = false;
    options.includeOpenOcd = true;
    options.includeSimulator = false;
    options.openOcdExecutable = fake;

    const DiscoveryResult result = DeviceDiscovery::scan(options);
    QVERIFY(result.warnings.isEmpty());
    QCOMPARE(result.devices.size(), 1);
    const DeviceDescriptor& device = result.devices.first();
    QCOMPARE(device.transport, TransportKind::OpenOcd);
    QCOMPARE(device.id, QStringLiteral("openocd:default"));
    QCOMPARE(canonicalPath(result.openOcdResolvedPath), canonicalPath(fake));
    QCOMPARE(canonicalPath(device.toolPath), canonicalPath(fake));
    QVERIFY(!result.serialSupported);
    verifyScanInvariants(result);

    // With the simulator also enabled, OpenOCD comes before the virtual target.
    options.includeSimulator = true;
    const DiscoveryResult withSimulator = DeviceDiscovery::scan(options);
    QCOMPARE(withSimulator.devices.size(), 2);
    QCOMPARE(withSimulator.devices.at(0).transport, TransportKind::OpenOcd);
    QCOMPARE(withSimulator.devices.at(1).transport, TransportKind::Simulator);
    verifyScanInvariants(withSimulator);
}

void TestDeviceDiscovery::scanWithInvalidConfiguredOpenOcdWarns()
{
    DiscoveryOptions options;
    options.includeSerial = false;
    options.includeUf2 = false;
    options.includeOpenOcd = true;
    options.includeSimulator = true;
    options.openOcdExecutable = QStringLiteral("/nonexistent/openocd-xyz");

    const DiscoveryResult result = DeviceDiscovery::scan(options);
    QVERIFY(result.openOcdResolvedPath.isEmpty());
    QCOMPARE(result.devices.size(), 1);
    verifySimulatorDescriptor(result.devices.first());
    QCOMPARE(result.warnings.size(), 1);
    QVERIFY(result.warnings.first().contains(QStringLiteral("OpenOCD")));
    QVERIFY(!result.serialSupported);

    // An existing but non-executable configured path is reported the same way.
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString notExecutable = QDir(root.path()).filePath(QStringLiteral("openocd.txt"));
    QVERIFY(writeFile(notExecutable, "plain text"));
    options.openOcdExecutable = notExecutable;
    const DiscoveryResult second = DeviceDiscovery::scan(options);
    QVERIFY(second.openOcdResolvedPath.isEmpty());
    QCOMPARE(second.warnings.size(), 1);
    QCOMPARE(second.devices.size(), 1);
    QCOMPARE(second.devices.first().transport, TransportKind::Simulator);
}

QTEST_GUILESS_MAIN(TestDeviceDiscovery)
#include "tst_devicediscovery.moc"
