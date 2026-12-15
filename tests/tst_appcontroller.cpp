// SPDX-License-Identifier: MIT
#include "app/appcontroller.h"
#include "app/historystore.h"
#include "app/languagemanager.h"
#include "app/logmodel.h"
#include "app/settings.h"
#include "app/thememanager.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMap>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUrl>
#include <QtEndian>
#include <QtTest>

#include <cstring>
#include <memory>

namespace {

const QString kSimulatorId = QStringLiteral("simulator:virtual");

QByteArray patternData(int size, int seed = 0)
{
    QByteArray data;
    data.resize(size);
    for (int i = 0; i < size; ++i)
        data[i] = static_cast<char>((i * 37 + seed * 11 + 5) & 0xFF);
    return data;
}

QString sha256Hex(const QByteArray& data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

// Independent ISO-HDLC CRC-32 reference implementation.
quint32 crc32IsoHdlc(const QByteArray& data)
{
    quint32 crc = 0xFFFFFFFFu;
    for (int i = 0; i < data.size(); ++i) {
        crc ^= static_cast<unsigned char>(data.at(i));
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
    }
    return ~crc;
}

QByteArray hexRecord(quint8 type, quint16 address, const QByteArray& payload)
{
    static const char* digits = "0123456789ABCDEF";
    const auto hexByte = [](int value) {
        QByteArray out;
        out.append(digits[(value >> 4) & 0xF]);
        out.append(digits[value & 0xF]);
        return out;
    };
    QByteArray record;
    record.append(':');
    int sum = payload.size() + ((address >> 8) & 0xFF) + (address & 0xFF) + type;
    record.append(hexByte(payload.size()));
    record.append(hexByte((address >> 8) & 0xFF));
    record.append(hexByte(address & 0xFF));
    record.append(hexByte(type));
    for (int i = 0; i < payload.size(); ++i) {
        const unsigned char byte = static_cast<unsigned char>(payload.at(i));
        record.append(hexByte(byte));
        sum += byte;
    }
    record.append(hexByte((256 - (sum & 0xFF)) & 0xFF));
    record.append('\n');
    return record;
}

struct HexFixture {
    QByteArray file;
    QByteArray payload;
    QByteArray segment1; // 0x08000000, 24 bytes (two contiguous records)
    QByteArray segment2; // 0x08001000, 4 bytes
};

HexFixture buildHexFixture()
{
    HexFixture fixture;
    fixture.segment1 = patternData(16, 1) + patternData(8, 2);
    fixture.segment2 = patternData(4, 3);
    fixture.payload = fixture.segment1 + fixture.segment2;

    QByteArray hex;
    hex += hexRecord(0x04, 0x0000, QByteArray::fromHex("0800")); // extended linear base 0x08000000
    hex += hexRecord(0x00, 0x0000, fixture.segment1.left(16));
    hex += hexRecord(0x00, 0x0010, fixture.segment1.mid(16)); // contiguous -> merged
    hex += hexRecord(0x00, 0x1000, fixture.segment2);
    hex += hexRecord(0x05, 0x0000, QByteArray::fromHex("08000101")); // start linear address
    hex += hexRecord(0x01, 0x0000, {});
    fixture.file = hex;
    return fixture;
}

// One-block UF2 container with 256 payload bytes at `targetAddress`.
QByteArray buildUf2(const QByteArray& payload, quint32 targetAddress)
{
    QByteArray block(512, '\0');
    const auto put = [&block](int offset, quint32 value) {
        qToLittleEndian<quint32>(value, block.data() + offset);
    };
    put(0, 0x0A324655u);
    put(4, 0x9E5D5157u);
    put(8, 0u);
    put(12, targetAddress);
    put(16, static_cast<quint32>(payload.size()));
    put(20, 0u);
    put(24, 1u);
    put(28, 0xE48BFF56u);
    std::memcpy(block.data() + 32, payload.constData(), static_cast<size_t>(payload.size()));
    put(508, 0x0AB16F30u);
    return block;
}

QString absoluteToolPath(const QString& executable)
{
    const QString found = QStandardPaths::findExecutable(executable);
    return found.isEmpty() ? QString() : QFileInfo(found).absoluteFilePath();
}

struct AppFixture {
    QTemporaryDir dir;
    std::unique_ptr<Settings> settings;
    std::unique_ptr<ThemeManager> theme;
    std::unique_ptr<LanguageManager> language;
    std::unique_ptr<HistoryStore> history;
    std::unique_ptr<AppController> app;

    explicit AppFixture(bool seedEnglish = true, const QMap<QString, QVariant>& preload = {})
    {
        Q_ASSERT(dir.isValid());
        const QString settingsPath = dir.filePath(QStringLiteral("settings.ini"));
        if (seedEnglish || !preload.isEmpty()) {
            QSettings raw(settingsPath, QSettings::IniFormat);
            if (seedEnglish)
                raw.setValue(QStringLiteral("ui/language"), QStringLiteral("en"));
            for (auto it = preload.constBegin(); it != preload.constEnd(); ++it)
                raw.setValue(it.key(), it.value());
            raw.sync();
        }
        settings = std::make_unique<Settings>(settingsPath, QSettings::IniFormat);
        theme = std::make_unique<ThemeManager>(settings.get());
        language = std::make_unique<LanguageManager>(settings.get());
        history = std::make_unique<HistoryStore>(dir.filePath(QStringLiteral("history.json")));
        app = std::make_unique<AppController>(settings.get(), theme.get(), language.get(), history.get());
    }

    ~AppFixture()
    {
        app.reset();
        history.reset();
        language.reset();
        theme.reset();
        settings.reset();
    }

    QString path(const QString& name) const { return dir.filePath(name); }

    QString writeFile(const QString& name, const QByteArray& data)
    {
        const QString filePath = dir.filePath(name);
        QDir().mkpath(QFileInfo(filePath).absolutePath());
        QFile file(filePath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return {};
        file.write(data);
        file.close();
        return filePath;
    }
};

void waitForScan(AppController& app)
{
    QTRY_VERIFY_WITH_TIMEOUT(!app.scanning(), 15000);
}

void waitForFirmware(AppController& app)
{
    QTRY_VERIFY_WITH_TIMEOUT(!app.firmwareLoading(), 20000);
}

void waitForFlashState(AppController& app, const QString& state, int timeoutMs = 20000)
{
    QTRY_COMPARE_WITH_TIMEOUT(app.flashState(), state, timeoutMs);
}

bool hasTransport(const AppController& app, const QString& transport)
{
    for (const QVariant& value : app.devices()) {
        if (value.toMap().value(QStringLiteral("transport")).toString() == transport)
            return true;
    }
    return false;
}

QString firstDeviceWithTransport(const AppController& app, const QString& transport)
{
    for (const QVariant& value : app.devices()) {
        const QVariantMap map = value.toMap();
        if (map.value(QStringLiteral("transport")).toString() == transport)
            return map.value(QStringLiteral("id")).toString();
    }
    return {};
}

QString firstDeviceWithTransportOtherThan(const AppController& app, const QString& transport)
{
    for (const QVariant& value : app.devices()) {
        const QVariantMap map = value.toMap();
        if (map.value(QStringLiteral("transport")).toString() != transport)
            return map.value(QStringLiteral("id")).toString();
    }
    return {};
}

QVariantMap deviceMapById(const AppController& app, const QString& id)
{
    for (const QVariant& value : app.devices()) {
        const QVariantMap map = value.toMap();
        if (map.value(QStringLiteral("id")).toString() == id)
            return map;
    }
    return {};
}

QString simulatorAutoBase()
{
    return QStringLiteral("0x08000000");
}

QString autoBaseForProtocol(const QString& protocol)
{
    return protocol == QStringLiteral("stk500") ? QStringLiteral("0x00000000") : QStringLiteral("0x08000000");
}

} // namespace

class TestAppController : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanup();
    void cleanupTestCase();

    void initialStateAndInitialScan();
    void scanningAndSelection();
    void capabilitiesAndProtocols();
    void loadRawFirmwareAndMetadata();
    void loadIntelHexImage();
    void firmwareLoadErrorsAndUrls();
    void rawBaseAddressParsingAndCustomReload();
    void rawBaseAutoTracksSerialProtocol();
    void uf2ImageCompatibilityDependsOnTarget();
    void simulatorFlashSuccessHistoryAndStateReset();
    void simulatorFlashCancel();
    void openOcdFailureRecordsHistory();
    void optionsPersistenceAndCorruptFallback();
    void resetSettingsRestoresDefaultsAndKeepsUserData();
    void resetSettingsWhileFlashingIsRefused();
    void copyLogAndCopyText();
    void languageChangeRescansAndRefreshesHistory();
    void historyLoadedFromDiskOnConstruction();
    void platformInfoAndLanguageList();
    void worksWithNullDependencies();

private:
    QLocale m_originalLocale;
};

void TestAppController::initTestCase()
{
    QCoreApplication::setOrganizationName(QStringLiteral("SWProgrammerTests"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_appcontroller"));
    QStandardPaths::setTestModeEnabled(true);
    m_originalLocale = QLocale();
    QLocale::setDefault(QLocale(QStringLiteral("en_US")));
}

void TestAppController::cleanup()
{
    QLocale::setDefault(QLocale(QStringLiteral("en_US")));
}

void TestAppController::cleanupTestCase()
{
    QLocale::setDefault(m_originalLocale);
    QStandardPaths::setTestModeEnabled(false);
}

void TestAppController::initialStateAndInitialScan()
{
    AppFixture f;
    AppController& app = *f.app;

    // The virtual target is available synchronously, before the scan finishes.
    QVERIFY(!app.devices().isEmpty());
    QVERIFY(hasTransport(app, QStringLiteral("simulator")));
    QCOMPARE(app.selectedDeviceId(), kSimulatorId);
    QCOMPARE(app.protocol(), QStringLiteral("simulator"));
    QCOMPARE(app.protocolOptions().join(QLatin1Char(',')), QStringLiteral("simulator"));
    QCOMPARE(app.selectedDevice().value(QStringLiteral("id")).toString(), kSimulatorId);

    // Firmware state starts empty.
    QVERIFY(!app.firmwareLoaded());
    QVERIFY(!app.firmwareLoading());
    QCOMPARE(app.firmwareName(), QString());
    QCOMPARE(app.firmwarePath(), QString());
    QCOMPARE(app.firmwareFormat(), QStringLiteral("unknown"));
    QCOMPARE(app.firmwareSize(), static_cast<qulonglong>(0));
    QCOMPARE(app.firmwareSha256(), QString());
    QCOMPARE(app.firmwareCrc32(), QString());
    QCOMPARE(app.firmwareEntryPoint(), QString());
    QVERIFY(app.firmwareSegments().isEmpty());
    QVERIFY(!app.firmwareIsRaw());
    QCOMPARE(app.firmwareError(), QString());
    QCOMPARE(app.rawBaseAddressText(), simulatorAutoBase());

    // Validation / capabilities default to the virtual target.
    QVERIFY(!app.readyToFlash());
    QVERIFY(!app.firmwareCompatible());
    QCOMPARE(app.validationMessage(), QStringLiteral("Load a firmware image to continue."));
    QVERIFY(app.canErase());
    QVERIFY(app.canVerify());
    QVERIFY(app.canReset());

    // Option defaults.
    QCOMPARE(app.eraseBeforeWrite(), true);
    QCOMPARE(app.verifyAfterWrite(), true);
    QCOMPARE(app.resetAfterFlash(), true);
    QCOMPARE(app.baudRate(), 115200);
    QStringList baudText;
    for (const QVariant& value : app.baudRates())
        baudText.append(QString::number(value.toInt()));
    QCOMPARE(baudText.join(QLatin1Char(',')), QStringLiteral("115200,230400,460800,921600,57600,38400,19200,9600"));
    QCOMPARE(app.openOcdAdapter(), QStringLiteral("interface/cmsis-dap.cfg"));
    QCOMPARE(app.openOcdTarget(), QStringLiteral("target/stm32f4x.cfg"));
    QCOMPARE(app.openOcdTransport(), QStringLiteral("swd"));
    QCOMPARE(app.openOcdTransports().join(QLatin1Char(',')), QStringLiteral("swd,jtag"));
    QCOMPARE(app.openOcdExecutable(), QString());

    // Session, log, history, and localization defaults.
    QCOMPARE(app.flashState(), QStringLiteral("idle"));
    QCOMPARE(app.phase(), QStringLiteral("idle"));
    QCOMPARE(app.progress(), 0.0);
    QCOMPARE(app.phaseProgress(), 0.0);
    QCOMPARE(app.indeterminate(), false);
    QCOMPARE(app.bytesDone(), static_cast<qulonglong>(0));
    QCOMPARE(app.bytesTotal(), static_cast<qulonglong>(0));
    QCOMPARE(app.speedBytesPerSecond(), 0.0);
    QCOMPARE(app.etaSeconds(), static_cast<qint64>(-1));
    QVERIFY(app.speedHistory().isEmpty());
    QCOMPARE(app.flashError(), QString());
    QCOMPARE(app.flashDurationMs(), static_cast<qint64>(0));
    QCOMPARE(app.lastBytesWritten(), static_cast<qulonglong>(0));
    QCOMPARE(app.logCount(), 0);
    QVERIFY(app.logModel() != nullptr);
    QVERIFY(app.historyModel() != nullptr);
    QCOMPARE(app.historyCount(), 0);
    QCOMPARE(app.language(), QStringLiteral("en"));
    QCOMPARE(app.languageRevision(), 0);
    QCOMPARE(app.languages().size(), 32);
    QCOMPARE(f.settings->language(), QStringLiteral("en"));

    // Platform/build info.
    QVERIFY(!app.appVersion().isEmpty());
    QVERIFY(QRegularExpression(QStringLiteral("^\\d+\\.\\d+\\.\\d+")).match(app.appVersion()).hasMatch());
    QVERIFY(app.qtVersion().startsWith(QStringLiteral("6.")));
    QVERIFY(!app.buildArch().isEmpty());
    QVERIFY(!app.platformName().isEmpty());
#if defined(Q_OS_MACOS) || defined(Q_OS_IOS)
    QVERIFY(app.isMac());
    QCOMPARE(app.shortcutModifier(), QStringLiteral("⌘"));
#else
    QVERIFY(!app.isMac());
    QCOMPARE(app.shortcutModifier(), QStringLiteral("Ctrl"));
#endif
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS) || defined(Q_OS_HARMONYOS)
    QVERIFY(app.isMobile());
#else
    QVERIFY(!app.isMobile());
#endif

    // Wait for the background scan; the virtual target stays selected and the
    // device maps expose the documented keys.
    waitForScan(app);
    QVERIFY(hasTransport(app, QStringLiteral("simulator")));
    QCOMPARE(app.selectedDeviceId(), kSimulatorId);
    QCOMPARE(app.protocol(), QStringLiteral("simulator"));

    const QStringList requiredKeys = {
        QStringLiteral("id"), QStringLiteral("name"), QStringLiteral("detail"), QStringLiteral("transport"),
        QStringLiteral("portName"), QStringLiteral("boardId"), QStringLiteral("vendorId"),
        QStringLiteral("productId"), QStringLiteral("available"), QStringLiteral("suggestedProtocol"),
        QStringLiteral("toolPath"),
    };
    for (const QVariant& value : app.devices()) {
        const QVariantMap map = value.toMap();
        for (const QString& key : requiredKeys)
            QVERIFY2(map.contains(key), qPrintable(key));
        QVERIFY(!map.value(QStringLiteral("id")).toString().isEmpty());
        QVERIFY(!map.value(QStringLiteral("name")).toString().isEmpty());
        const QString transport = map.value(QStringLiteral("transport")).toString();
        QVERIFY(transport == QStringLiteral("serial") || transport == QStringLiteral("uf2")
                || transport == QStringLiteral("openocd") || transport == QStringLiteral("simulator"));
        QVERIFY(map.value(QStringLiteral("available")).typeId() == QMetaType::Bool);
        QVERIFY(!map.value(QStringLiteral("suggestedProtocol")).toString().isEmpty());
    }

    const QVariantMap simulator = deviceMapById(app, kSimulatorId);
    QCOMPARE(simulator.value(QStringLiteral("name")).toString(), QStringLiteral("Virtual target"));
    QVERIFY(!simulator.value(QStringLiteral("detail")).toString().isEmpty());
    QCOMPARE(simulator.value(QStringLiteral("transport")).toString(), QStringLiteral("simulator"));
    QCOMPARE(simulator.value(QStringLiteral("suggestedProtocol")).toString(), QStringLiteral("simulator"));
    QCOMPARE(simulator.value(QStringLiteral("boardId")).toString(), QStringLiteral("SWP-VIRTUAL"));
    QCOMPARE(simulator.value(QStringLiteral("available")).toBool(), true);
    QCOMPARE(simulator.value(QStringLiteral("vendorId")).toString(), QString());
    QCOMPARE(simulator.value(QStringLiteral("productId")).toString(), QString());
    QCOMPARE(app.selectedDevice().value(QStringLiteral("name")).toString(), QStringLiteral("Virtual target"));
}

void TestAppController::scanningAndSelection()
{
    AppFixture f;
    AppController& app = *f.app;
    waitForScan(app);

    QSignalSpy devicesSpy(&app, &AppController::devicesChanged);
    QSignalSpy scanningSpy(&app, &AppController::scanningChanged);
    QSignalSpy selectionSpy(&app, &AppController::selectionChanged);
    QSignalSpy validationSpy(&app, &AppController::validationChanged);
    QCOMPARE(app.scanning(), false);

    app.scanDevices();
    QVERIFY(app.scanning());
    waitForScan(app);
    QVERIFY(scanningSpy.count() >= 2);
    QVERIFY(devicesSpy.count() >= 1);
    QCOMPARE(app.selectedDeviceId(), kSimulatorId);
    QCOMPARE(app.protocol(), QStringLiteral("simulator"));

    // Overlapping requests are coalesced; the last one still completes.
    app.scanDevices();
    app.scanDevices();
    app.scanDevices();
    waitForScan(app);
    QCOMPARE(app.selectedDeviceId(), kSimulatorId);

    // Invalid selection and protocol requests are ignored.
    QVERIFY(!app.selectDevice(QStringLiteral("does-not-exist")));
    app.setSelectedDeviceId(QStringLiteral("does-not-exist"));
    QCOMPARE(app.selectedDeviceId(), kSimulatorId);
    app.setProtocol(QStringLiteral("stm32"));
    app.setProtocol(QStringLiteral("openocd"));
    app.setProtocol(QStringLiteral("bogus"));
    app.setProtocol(QString());
    QCOMPARE(app.protocol(), QStringLiteral("simulator"));
    QVERIFY(app.selectDevice(kSimulatorId));
    QCOMPARE(app.selectedDeviceId(), kSimulatorId);

    // Selecting a real target applies its suggested protocol and exposes only
    // the protocols valid for its transport.
    const QString otherId = firstDeviceWithTransportOtherThan(app, QStringLiteral("simulator"));
    if (!otherId.isEmpty()) {
        selectionSpy.clear();
        QVERIFY(app.selectDevice(otherId));
        QCOMPARE(app.selectedDeviceId(), otherId);
        const QVariantMap selected = app.selectedDevice();
        QCOMPARE(selected.value(QStringLiteral("id")).toString(), otherId);
        const QString suggested = selected.value(QStringLiteral("suggestedProtocol")).toString();
        QCOMPARE(app.protocol(), suggested);
        QVERIFY(selectionSpy.count() >= 1);
        QVERIFY(!app.protocolOptions().isEmpty());
        QVERIFY(app.protocolOptions().contains(suggested));
        const QString transport = selected.value(QStringLiteral("transport")).toString();
        if (transport == QStringLiteral("serial"))
            QCOMPARE(app.protocolOptions().join(QLatin1Char(',')), QStringLiteral("stm32,stk500"));
        else
            QCOMPARE(app.protocolOptions().size(), 1);

        // Protocols from another transport are rejected.
        app.setProtocol(QStringLiteral("simulator"));
        QCOMPARE(app.protocol(), suggested);
        app.setProtocol(QStringLiteral("uf2"));
        QCOMPARE(app.protocol(), suggested);

        // The property setter behaves like selectDevice().
        app.setSelectedDeviceId(kSimulatorId);
        QCOMPARE(app.selectedDeviceId(), kSimulatorId);
        QCOMPARE(app.protocol(), QStringLiteral("simulator"));
        app.setSelectedDeviceId(otherId);
        QCOMPARE(app.selectedDeviceId(), otherId);
        QCOMPARE(app.protocol(), suggested);

        // A rescan preserves the selected target and the user's protocol.
        if (transport == QStringLiteral("serial")) {
            const QString otherProtocol = suggested == QStringLiteral("stm32") ? QStringLiteral("stk500")
                                                                                 : QStringLiteral("stm32");
            app.setProtocol(otherProtocol);
            QCOMPARE(app.protocol(), otherProtocol);
            app.scanDevices();
            waitForScan(app);
            QCOMPARE(app.selectedDeviceId(), otherId);
            QCOMPARE(app.protocol(), otherProtocol);
        }

        // Selecting the simulator restores the simulator protocol.
        selectionSpy.clear();
        QVERIFY(app.selectDevice(kSimulatorId));
        QCOMPARE(app.selectedDeviceId(), kSimulatorId);
        QCOMPARE(app.protocol(), QStringLiteral("simulator"));
        QCOMPARE(app.protocolOptions().join(QLatin1Char(',')), QStringLiteral("simulator"));
        QVERIFY(selectionSpy.count() >= 1);
    }

    QVERIFY(validationSpy.count() >= 1);
}

void TestAppController::capabilitiesAndProtocols()
{
    AppFixture f;
    AppController& app = *f.app;
    waitForScan(app);

    // Virtual target: erase, verify, and reset are all supported.
    QVERIFY(app.selectDevice(kSimulatorId));
    QVERIFY(app.canErase());
    QVERIFY(app.canVerify());
    QVERIFY(app.canReset());

    // Serial target (when the host exposes a serial port): STM32/STK500 protocols.
    const QString serialId = firstDeviceWithTransport(app, QStringLiteral("serial"));
    if (!serialId.isEmpty()) {
        QVERIFY(app.selectDevice(serialId));
        QCOMPARE(app.protocolOptions().join(QLatin1Char(',')), QStringLiteral("stm32,stk500"));
        QVERIFY(app.canErase());
        QVERIFY(app.canVerify());
        QVERIFY(app.canReset());
        const QString suggested = app.protocol();
        const QString other = suggested == QStringLiteral("stm32") ? QStringLiteral("stk500") : QStringLiteral("stm32");
        app.setProtocol(other);
        QCOMPARE(app.protocol(), other);
        QCOMPARE(app.protocolOptions().join(QLatin1Char(',')), QStringLiteral("stm32,stk500"));
        app.setProtocol(suggested);
        QCOMPARE(app.protocol(), suggested);
    }

    // OpenOCD target: use a real executable as the configured tool so the
    // target is discovered deterministically whether or not OpenOCD is on PATH.
    const QString tool = QFileInfo(QCoreApplication::applicationFilePath()).absoluteFilePath();
    app.setOpenOcdExecutable(tool);
    QTRY_VERIFY_WITH_TIMEOUT(app.openOcdDetectedPath() == tool, 10000);
    QVERIFY(app.openOcdAvailable());
    const QString openOcdId = firstDeviceWithTransport(app, QStringLiteral("openocd"));
    QVERIFY(!openOcdId.isEmpty());
    QCOMPARE(deviceMapById(app, openOcdId).value(QStringLiteral("toolPath")).toString(), tool);
    QCOMPARE(deviceMapById(app, openOcdId).value(QStringLiteral("suggestedProtocol")).toString(),
             QStringLiteral("openocd"));

    QVERIFY(app.selectDevice(openOcdId));
    QCOMPARE(app.selectedDeviceId(), openOcdId);
    QCOMPARE(app.protocol(), QStringLiteral("openocd"));
    QCOMPARE(app.protocolOptions().join(QLatin1Char(',')), QStringLiteral("openocd"));
    // OpenOCD manages erase itself and cannot reset/verify? It exposes verify
    // and reset, but not a separate erase toggle.
    QVERIFY(!app.canErase());
    QVERIFY(app.canVerify());
    QVERIFY(app.canReset());
    app.setProtocol(QStringLiteral("stm32"));
    QCOMPARE(app.protocol(), QStringLiteral("openocd"));

    // Back to the virtual target restores its capabilities.
    QVERIFY(app.selectDevice(kSimulatorId));
    QVERIFY(app.canErase());
    QVERIFY(app.canVerify());
    QVERIFY(app.canReset());
}

void TestAppController::loadRawFirmwareAndMetadata()
{
    AppFixture f;
    AppController& app = *f.app;
    waitForScan(app);
    QVERIFY(app.selectDevice(kSimulatorId));

    const QByteArray payload = patternData(32768);
    const QString path = f.writeFile(QStringLiteral("firmware.bin"), payload);
    QVERIFY(!path.isEmpty());
    const QString expectedSha = sha256Hex(payload);
    const QString expectedCrc = QStringLiteral("0x")
        + QString::number(crc32IsoHdlc(payload), 16).toUpper().rightJustified(8, QLatin1Char('0'));
    // Sanity check the reference CRC implementation itself.
    QCOMPARE(crc32IsoHdlc(QByteArray("123456789")), 0xCBF43926u);

    QSignalSpy firmwareSpy(&app, &AppController::firmwareChanged);
    QSignalSpy validationSpy(&app, &AppController::validationChanged);

    app.loadFirmware(path);
    QVERIFY(app.firmwareLoading());
    QVERIFY(!app.firmwareLoaded());
    QVERIFY(!app.readyToFlash());
    QCOMPARE(app.validationMessage(), QStringLiteral("Loading firmware..."));
    QCOMPARE(app.firmwareError(), QString());
    QVERIFY(firmwareSpy.count() >= 1);

    waitForFirmware(app);
    QVERIFY(app.firmwareLoaded());
    QVERIFY(!app.firmwareLoading());
    QCOMPARE(app.firmwareName(), QStringLiteral("firmware.bin"));
    QCOMPARE(app.firmwarePath(), QFileInfo(path).absoluteFilePath());
    QCOMPARE(app.firmwareFormat(), QStringLiteral("raw"));
    QCOMPARE(app.firmwareSize(), static_cast<qulonglong>(32768));
    QCOMPARE(app.firmwareSha256(), expectedSha);
    QVERIFY(QRegularExpression(QStringLiteral("^0x[0-9A-F]{8}$")).match(app.firmwareCrc32()).hasMatch());
    QCOMPARE(app.firmwareCrc32(), expectedCrc);
    QCOMPARE(app.firmwareEntryPoint(), QString());
    QCOMPARE(app.firmwareIsRaw(), true);
    QCOMPARE(app.firmwareError(), QString());
    QCOMPARE(app.rawBaseAddressText(), simulatorAutoBase());

    const QVariantList segments = app.firmwareSegments();
    QCOMPARE(segments.size(), 1);
    const QVariantMap segment = segments.at(0).toMap();
    QCOMPARE(segment.value(QStringLiteral("addressHex")).toString(), QStringLiteral("0x08000000"));
    QCOMPARE(segment.value(QStringLiteral("endHex")).toString(), QStringLiteral("0x08008000"));
    QCOMPARE(segment.value(QStringLiteral("size")).toULongLong(), static_cast<qulonglong>(32768));

    QVERIFY(app.firmwareCompatible());
    QVERIFY(app.readyToFlash());
    QCOMPARE(app.validationMessage(), QString());
    QVERIFY(app.canErase());
    QVERIFY(firmwareSpy.count() >= 2);
    QVERIFY(validationSpy.count() >= 2);

    // Clearing removes metadata and validation returns to the empty hint.
    firmwareSpy.clear();
    app.clearFirmware();
    QVERIFY(!app.firmwareLoaded());
    QVERIFY(!app.firmwareLoading());
    QCOMPARE(app.firmwareName(), QString());
    QCOMPARE(app.firmwarePath(), QString());
    QCOMPARE(app.firmwareFormat(), QStringLiteral("unknown"));
    QCOMPARE(app.firmwareSize(), static_cast<qulonglong>(0));
    QCOMPARE(app.firmwareSha256(), QString());
    QCOMPARE(app.firmwareCrc32(), QString());
    QCOMPARE(app.firmwareEntryPoint(), QString());
    QVERIFY(app.firmwareSegments().isEmpty());
    QCOMPARE(app.firmwareIsRaw(), false);
    QCOMPARE(app.firmwareError(), QString());
    QCOMPARE(app.rawBaseAddressText(), simulatorAutoBase());
    QVERIFY(!app.firmwareCompatible());
    QVERIFY(!app.readyToFlash());
    QCOMPARE(app.validationMessage(), QStringLiteral("Load a firmware image to continue."));
    QVERIFY(firmwareSpy.count() >= 1);
}

void TestAppController::loadIntelHexImage()
{
    AppFixture f;
    AppController& app = *f.app;
    waitForScan(app);
    QVERIFY(app.selectDevice(kSimulatorId));

    const HexFixture hex = buildHexFixture();
    const QString path = f.writeFile(QStringLiteral("multi.hex"), hex.file);
    QVERIFY(!path.isEmpty());

    app.loadFirmware(path);
    waitForFirmware(app);
    QVERIFY(app.firmwareLoaded());
    QCOMPARE(app.firmwareName(), QStringLiteral("multi.hex"));
    QCOMPARE(app.firmwareFormat(), QStringLiteral("intel-hex"));
    QCOMPARE(app.firmwareSize(), static_cast<qulonglong>(hex.payload.size()));
    // Hashes cover the original file bytes for container formats, so a HEX
    // file's checksum identifies the file itself while firmwareSize counts the
    // payload bytes across segments.
    QCOMPARE(app.firmwareSha256(), sha256Hex(hex.file));
    QCOMPARE(app.firmwareCrc32(), QStringLiteral("0x")
                                      + QString::number(crc32IsoHdlc(hex.file), 16)
                                            .toUpper()
                                            .rightJustified(8, QLatin1Char('0')));
    QCOMPARE(app.firmwareEntryPoint(), QStringLiteral("0x08000101"));
    QCOMPARE(app.firmwareIsRaw(), false);
    QVERIFY(app.firmwareCompatible());
    QVERIFY(app.readyToFlash());
    QCOMPARE(app.validationMessage(), QString());
    QCOMPARE(app.firmwareError(), QString());

    const QVariantList segments = app.firmwareSegments();
    QCOMPARE(segments.size(), 2);
    const QVariantMap first = segments.at(0).toMap();
    QCOMPARE(first.value(QStringLiteral("addressHex")).toString(), QStringLiteral("0x08000000"));
    QCOMPARE(first.value(QStringLiteral("endHex")).toString(), QStringLiteral("0x08000018")); // exclusive end
    QCOMPARE(first.value(QStringLiteral("size")).toULongLong(), static_cast<qulonglong>(24));
    const QVariantMap second = segments.at(1).toMap();
    QCOMPARE(second.value(QStringLiteral("addressHex")).toString(), QStringLiteral("0x08001000"));
    QCOMPARE(second.value(QStringLiteral("endHex")).toString(), QStringLiteral("0x08001004"));
    QCOMPARE(second.value(QStringLiteral("size")).toULongLong(), static_cast<qulonglong>(4));

    // Raw load address is irrelevant to non-raw images: it can be edited and
    // is normalized without reloading the image.
    QSignalSpy firmwareSpy(&app, &AppController::firmwareChanged);
    QVERIFY(app.setRawBaseAddress(QStringLiteral("0x08020000")));
    QCOMPARE(app.rawBaseAddressText(), QStringLiteral("0x08020000"));
    QCOMPARE(app.firmwareLoading(), false);
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("addressHex")).toString(),
             QStringLiteral("0x08000000"));
    QCOMPARE(app.firmwareSha256(), sha256Hex(hex.file));
    QVERIFY(firmwareSpy.count() >= 1);

    // Clearing the image restores the automatic base for the protocol.
    app.clearFirmware();
    QCOMPARE(app.rawBaseAddressText(), simulatorAutoBase());
    QVERIFY(!app.firmwareLoaded());
}

void TestAppController::firmwareLoadErrorsAndUrls()
{
    AppFixture f;
    AppController& app = *f.app;
    waitForScan(app);
    QVERIFY(app.selectDevice(kSimulatorId));

    // Non-file URLs are rejected inline; the error is localized and actionable.
    app.loadFirmwareFromUrl(QUrl(QStringLiteral("https://example.com/firmware.bin")));
    QVERIFY(!app.firmwareLoading());
    QVERIFY(!app.firmwareLoaded());
    QVERIFY(!app.firmwareError().isEmpty());
    QCOMPARE(app.validationMessage(), QStringLiteral("Firmware could not be loaded."));
    QVERIFY(!app.readyToFlash());
    app.loadFirmwareFromUrl(QUrl());
    QVERIFY(!app.firmwareLoading());
    QVERIFY(!app.firmwareLoaded());
    QVERIFY(!app.firmwareError().isEmpty());

    // File URLs from FileDialog/DropArea load like plain paths.
    const QByteArray payload = patternData(1024, 4);
    const QString rawPath = f.writeFile(QStringLiteral("from-url.bin"), payload);
    app.loadFirmwareFromUrl(QUrl::fromLocalFile(rawPath));
    QVERIFY(app.firmwareLoading());
    waitForFirmware(app);
    QVERIFY(app.firmwareLoaded());
    QCOMPARE(app.firmwareName(), QStringLiteral("from-url.bin"));
    QCOMPARE(app.firmwareSize(), static_cast<qulonglong>(1024));
    QCOMPARE(app.firmwareError(), QString());
    QVERIFY(app.readyToFlash());

    // Missing files surface the loader's error without crashing.
    app.loadFirmware(f.path(QStringLiteral("missing.bin")));
    QVERIFY(app.firmwareLoading());
    waitForFirmware(app);
    QVERIFY(!app.firmwareLoaded());
    QVERIFY(!app.firmwareError().isEmpty());
    QCOMPARE(app.firmwareName(), QString());
    QCOMPARE(app.validationMessage(), QStringLiteral("Firmware could not be loaded."));
    QVERIFY(!app.readyToFlash());

    // Empty path is rejected immediately.
    app.loadFirmware(QStringLiteral("   "));
    QVERIFY(!app.firmwareLoading());
    QVERIFY(!app.firmwareLoaded());
    QVERIFY(!app.firmwareError().isEmpty());
    QCOMPARE(app.validationMessage(), QStringLiteral("Firmware could not be loaded."));

    // Corrupt Intel HEX (bad checksum) fails and clears the image.
    const QString badHexPath = f.writeFile(QStringLiteral("bad.hex"),
                                           QByteArray(":04000000DEADBEEF00\n:00000001FF\n"));
    app.loadFirmware(badHexPath);
    waitForFirmware(app);
    QVERIFY(!app.firmwareLoaded());
    QVERIFY(!app.firmwareError().isEmpty());
    QCOMPARE(app.firmwareError(), app.firmwareError().trimmed());
    QCOMPARE(app.validationMessage(), QStringLiteral("Firmware could not be loaded."));
    QCOMPARE(app.firmwareFormat(), QStringLiteral("unknown"));

    // A subsequent valid load clears the error.
    app.loadFirmware(rawPath);
    waitForFirmware(app);
    QVERIFY(app.firmwareLoaded());
    QCOMPARE(app.firmwareError(), QString());
    QVERIFY(app.readyToFlash());

    // clearFirmware cancels a pending load; the stale result is discarded.
    const QByteArray largePayload = patternData(4 * 1024 * 1024, 5);
    const QString largePath = f.writeFile(QStringLiteral("large.bin"), largePayload);
    app.loadFirmware(largePath);
    QVERIFY(app.firmwareLoading());
    app.clearFirmware();
    QVERIFY(!app.firmwareLoading());
    QVERIFY(!app.firmwareLoaded());
    QCOMPARE(app.firmwareError(), QString());
    QTest::qWait(120);
    QVERIFY(!app.firmwareLoading());
    QVERIFY(!app.firmwareLoaded());
    QCOMPARE(app.firmwareName(), QString());

    // Rapidly replacing a load keeps only the newest generation.
    const QString smallPath = f.writeFile(QStringLiteral("small.bin"), patternData(64, 6));
    app.loadFirmware(largePath);
    app.loadFirmware(smallPath);
    QVERIFY(app.firmwareLoading());
    waitForFirmware(app);
    QCOMPARE(app.firmwareName(), QStringLiteral("small.bin"));
    QCOMPARE(app.firmwareSize(), static_cast<qulonglong>(64));
    QTest::qWait(150);
    QCOMPARE(app.firmwareName(), QStringLiteral("small.bin"));
    QCOMPARE(app.firmwareSize(), static_cast<qulonglong>(64));
    QVERIFY(app.firmwareLoaded());

    // Loading new firmware resets a completed session back to idle.
    const QString flashPath = f.writeFile(QStringLiteral("flash.bin"), patternData(1024, 7));
    app.loadFirmware(flashPath);
    waitForFirmware(app);
    QVERIFY(app.startFlash());
    waitForFlashState(app, QStringLiteral("success"));
    app.loadFirmware(smallPath);
    QCOMPARE(app.flashState(), QStringLiteral("idle"));
    QCOMPARE(app.phase(), QStringLiteral("idle"));
    QCOMPARE(app.flashError(), QString());
    waitForFirmware(app);
    QCOMPARE(app.firmwareName(), QStringLiteral("small.bin"));
}

void TestAppController::rawBaseAddressParsingAndCustomReload()
{
    AppFixture f;
    AppController& app = *f.app;
    waitForScan(app);
    QVERIFY(app.selectDevice(kSimulatorId));

    QSignalSpy toastSpy(&app, &AppController::toastRequested);
    const QStringList invalidInputs = {
        QString(), QStringLiteral("0x"), QStringLiteral("0x12345678901234567"), QStringLiteral("0xGG"),
        QStringLiteral("12 34"), QStringLiteral("-1"), QStringLiteral("0x+1"), QStringLiteral("0x0800000Z"),
        QStringLiteral("  "),
    };
    for (const QString& invalid : invalidInputs) {
        QVERIFY2(!app.setRawBaseAddress(invalid), qPrintable(invalid));
        QCOMPARE(app.rawBaseAddressText(), simulatorAutoBase());
    }
    QCOMPARE(toastSpy.count(), invalidInputs.size());
    QCOMPARE(toastSpy.last().at(0).toString(), QStringLiteral("Enter a valid hexadecimal load address."));
    QCOMPARE(app.firmwareLoading(), false);
    QVERIFY(!app.firmwareLoaded());

    // A valid address is remembered before any image is loaded.
    toastSpy.clear();
    QVERIFY(app.setRawBaseAddress(QStringLiteral("08004000")));
    QCOMPARE(app.rawBaseAddressText(), QStringLiteral("0x08004000"));
    QCOMPARE(toastSpy.count(), 0);
    QCOMPARE(app.firmwareLoading(), false);

    const QByteArray payload = patternData(4096, 8);
    const QString rawPath = f.writeFile(QStringLiteral("raw.bin"), payload);
    const QString expectedSha = sha256Hex(payload);
    app.loadFirmware(rawPath);
    waitForFirmware(app);
    QVERIFY(app.firmwareLoaded());
    QCOMPARE(app.firmwareName(), QStringLiteral("raw.bin"));
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("addressHex")).toString(),
             QStringLiteral("0x08004000"));
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("endHex")).toString(),
             QStringLiteral("0x08005000"));

    // Editing the base of a loaded raw image updates the text immediately and
    // reloads the image asynchronously against the new base.
    QVERIFY(app.setRawBaseAddress(QStringLiteral("0x08010000")));
    QCOMPARE(app.rawBaseAddressText(), QStringLiteral("0x08010000"));
    QVERIFY(app.firmwareLoading());
    QVERIFY(!app.readyToFlash());
    QCOMPARE(app.validationMessage(), QStringLiteral("Loading firmware..."));
    waitForFirmware(app);
    QVERIFY(app.firmwareLoaded());
    QCOMPARE(app.firmwareSha256(), expectedSha);
    QCOMPARE(app.firmwareSize(), static_cast<qulonglong>(4096));
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("addressHex")).toString(),
             QStringLiteral("0x08010000"));
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("endHex")).toString(),
             QStringLiteral("0x08011000"));
    QVERIFY(app.readyToFlash());

    // Re-applying the current base is a no-op reload-wise.
    QVERIFY(app.setRawBaseAddress(QStringLiteral("0x08010000")));
    QCOMPARE(app.firmwareLoading(), false);
    QCOMPARE(app.rawBaseAddressText(), QStringLiteral("0x08010000"));

    // Leading zeros are normalized to the 8-digit form.
    QVERIFY(app.setRawBaseAddress(QStringLiteral("0x0000000008000000")));
    QCOMPARE(app.rawBaseAddressText(), simulatorAutoBase());
    QVERIFY(app.firmwareLoading());
    waitForFirmware(app);
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("addressHex")).toString(),
             simulatorAutoBase());
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("endHex")).toString(),
             QStringLiteral("0x08001000"));

    // 64-bit addresses are accepted and formatted with 16 hex digits.
    QVERIFY(app.setRawBaseAddress(QStringLiteral("0x0000000100000000")));
    QCOMPARE(app.rawBaseAddressText(), QStringLiteral("0x0000000100000000"));
    QVERIFY(app.firmwareLoading());
    waitForFirmware(app);
    QVERIFY(app.firmwareLoaded());
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("addressHex")).toString(),
             QStringLiteral("0x0000000100000000"));
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("endHex")).toString(),
             QStringLiteral("0x0000000100001000"));
    QCOMPARE(app.firmwareSize(), static_cast<qulonglong>(4096));
    QCOMPARE(app.firmwareSha256(), expectedSha);
    QVERIFY(app.readyToFlash());

    // clearFirmware resets custom mode and returns to the protocol default.
    app.clearFirmware();
    QCOMPARE(app.rawBaseAddressText(), simulatorAutoBase());
    QVERIFY(!app.firmwareLoading());
    app.loadFirmware(rawPath);
    waitForFirmware(app);
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("addressHex")).toString(),
             simulatorAutoBase());
    QCOMPARE(app.rawBaseAddressText(), simulatorAutoBase());
}

void TestAppController::rawBaseAutoTracksSerialProtocol()
{
    AppFixture f;
    AppController& app = *f.app;
    waitForScan(app);
    QVERIFY(app.selectDevice(kSimulatorId));

    const QString serialId = firstDeviceWithTransport(app, QStringLiteral("serial"));
    if (serialId.isEmpty())
        QSKIP("No serial ports available to exercise STM32/STK500 raw base defaults");

    const QByteArray payload = patternData(4096, 9);
    const QString rawPath = f.writeFile(QStringLiteral("auto.bin"), payload);
    app.loadFirmware(rawPath);
    waitForFirmware(app);
    QVERIFY(app.firmwareLoaded());
    QCOMPARE(app.rawBaseAddressText(), simulatorAutoBase());
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("addressHex")).toString(),
             simulatorAutoBase());

    // Selecting a serial target keeps or moves the automatic base according to
    // the suggested protocol.
    QVERIFY(app.selectDevice(serialId));
    const QString firstProtocol = app.protocol();
    QVERIFY(firstProtocol == QStringLiteral("stm32") || firstProtocol == QStringLiteral("stk500"));
    const QString secondProtocol = firstProtocol == QStringLiteral("stm32") ? QStringLiteral("stk500")
                                                                             : QStringLiteral("stm32");
    waitForFirmware(app);
    QCOMPARE(app.rawBaseAddressText(), autoBaseForProtocol(firstProtocol));
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("addressHex")).toString(),
             autoBaseForProtocol(firstProtocol));
    QVERIFY(app.firmwareLoaded());

    // Switching between STM32 and STK500 re-bases the raw image automatically.
    app.setProtocol(secondProtocol);
    QVERIFY(app.firmwareLoading());
    waitForFirmware(app);
    QCOMPARE(app.protocol(), secondProtocol);
    QCOMPARE(app.rawBaseAddressText(), autoBaseForProtocol(secondProtocol));
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("addressHex")).toString(),
             autoBaseForProtocol(secondProtocol));
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("endHex")).toString(),
             autoBaseForProtocol(secondProtocol) == QStringLiteral("0x00000000")
                 ? QStringLiteral("0x00001000")
                 : QStringLiteral("0x08001000"));
    QCOMPARE(app.firmwareSize(), static_cast<qulonglong>(4096));
    QVERIFY(app.readyToFlash());

    // An explicit custom base survives protocol switches and skips reloading.
    QVERIFY(app.setRawBaseAddress(QStringLiteral("0x08020000")));
    QVERIFY(app.firmwareLoading());
    waitForFirmware(app);
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("addressHex")).toString(),
             QStringLiteral("0x08020000"));
    app.setProtocol(firstProtocol);
    QCOMPARE(app.rawBaseAddressText(), QStringLiteral("0x08020000"));
    QCOMPARE(app.firmwareLoading(), false);
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("addressHex")).toString(),
             QStringLiteral("0x08020000"));
    QVERIFY(app.firmwareLoaded());

    // Clearing the image drops the custom base and uses the current protocol's
    // default for the next raw load.
    app.clearFirmware();
    QCOMPARE(app.rawBaseAddressText(), autoBaseForProtocol(firstProtocol));
    app.loadFirmware(rawPath);
    waitForFirmware(app);
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("addressHex")).toString(),
             autoBaseForProtocol(firstProtocol));
    QVERIFY(app.firmwareLoaded());
}

void TestAppController::uf2ImageCompatibilityDependsOnTarget()
{
    AppFixture f;
    AppController& app = *f.app;
    waitForScan(app);
    QVERIFY(app.selectDevice(kSimulatorId));

    const QByteArray payload = patternData(256, 10);
    const QByteArray uf2 = buildUf2(payload, 0x10000000u);
    const QString path = f.writeFile(QStringLiteral("firmware.uf2"), uf2);
    QVERIFY(!path.isEmpty());

    app.loadFirmware(path);
    waitForFirmware(app);
    QVERIFY(app.firmwareLoaded());
    QCOMPARE(app.firmwareFormat(), QStringLiteral("uf2"));
    QCOMPARE(app.firmwareSize(), static_cast<qulonglong>(256));
    QCOMPARE(app.firmwareIsRaw(), false);
    QCOMPARE(app.firmwareEntryPoint(), QString());
    QCOMPARE(app.firmwareSha256(), sha256Hex(uf2));
    const QVariantList segments = app.firmwareSegments();
    QCOMPARE(segments.size(), 1);
    QCOMPARE(segments.at(0).toMap().value(QStringLiteral("addressHex")).toString(), QStringLiteral("0x10000000"));
    QCOMPARE(segments.at(0).toMap().value(QStringLiteral("endHex")).toString(), QStringLiteral("0x10000100"));
    QCOMPARE(segments.at(0).toMap().value(QStringLiteral("size")).toULongLong(), static_cast<qulonglong>(256));

    // The virtual target accepts every valid image.
    QVERIFY(app.firmwareCompatible());
    QVERIFY(app.readyToFlash());
    QCOMPARE(app.validationMessage(), QString());

    // OpenOCD rejects UF2 containers with an actionable reason.
    const QString tool = QFileInfo(QCoreApplication::applicationFilePath()).absoluteFilePath();
    app.setOpenOcdExecutable(tool);
    QTRY_VERIFY_WITH_TIMEOUT(app.openOcdDetectedPath() == tool, 10000);
    const QString openOcdId = firstDeviceWithTransport(app, QStringLiteral("openocd"));
    QVERIFY(!openOcdId.isEmpty());
    QVERIFY(app.selectDevice(openOcdId));
    QCOMPARE(app.protocol(), QStringLiteral("openocd"));
    QVERIFY(app.firmwareLoaded());
    QVERIFY(!app.firmwareCompatible());
    QVERIFY(!app.readyToFlash());
    QVERIFY(!app.validationMessage().isEmpty());
    QVERIFY(app.validationMessage().contains(QStringLiteral("UF2"), Qt::CaseInsensitive));
    QVERIFY(!app.startFlash());
    QCOMPARE(app.flashState(), QStringLiteral("idle"));
    QCOMPARE(app.historyCount(), 0);

    // Returning to the virtual target makes the same image ready again.
    QVERIFY(app.selectDevice(kSimulatorId));
    QVERIFY(app.firmwareCompatible());
    QVERIFY(app.readyToFlash());
    QCOMPARE(app.validationMessage(), QString());
}

void TestAppController::simulatorFlashSuccessHistoryAndStateReset()
{
    AppFixture f;
    AppController& app = *f.app;
    waitForScan(app);
    QVERIFY(app.selectDevice(kSimulatorId));

    const QByteArray payload = patternData(32768, 11);
    const QString firmwarePath = f.writeFile(QStringLiteral("firmware.bin"), payload);
    const QString otherPath = f.writeFile(QStringLiteral("other.bin"), patternData(2048, 12));
    const QString expectedSha = sha256Hex(payload);
    app.loadFirmware(firmwarePath);
    waitForFirmware(app);
    QVERIFY(app.readyToFlash());

    QSignalSpy stateSpy(&app, &AppController::flashStateChanged);
    QSignalSpy progressSpy(&app, &AppController::progressChanged);
    QSignalSpy logSpy(&app, &AppController::logCountChanged);
    QSignalSpy historySpy(&app, &AppController::historyCountChanged);
    QSignalSpy validationSpy(&app, &AppController::validationChanged);

    QVERIFY(app.startFlash());
    QCOMPARE(app.flashState(), QStringLiteral("running"));
    QCOMPARE(app.phase(), QStringLiteral("preparing"));
    QCOMPARE(app.progress(), 0.0);
    QCOMPARE(app.speedBytesPerSecond(), 0.0);
    QCOMPARE(app.etaSeconds(), static_cast<qint64>(-1));
    QVERIFY(app.speedHistory().isEmpty());
    QVERIFY(!app.readyToFlash());
    QCOMPARE(app.validationMessage(), QStringLiteral("Flashing in progress..."));
    QCOMPARE(app.logCount(), 0);
    QVERIFY(!app.startFlash());

    // Every mutating setter and action is ignored while a session is running.
    app.setEraseBeforeWrite(false);
    app.setVerifyAfterWrite(false);
    app.setResetAfterFlash(false);
    app.setBaudRate(9600);
    app.setOpenOcdAdapter(QStringLiteral("interface/ftdi/ft232h.cfg"));
    app.setOpenOcdTarget(QStringLiteral("target/stm32h7x.cfg"));
    app.setOpenOcdTransport(QStringLiteral("jtag"));
    app.setOpenOcdExecutable(QStringLiteral("/tmp/custom-openocd"));
    app.setProtocol(QStringLiteral("stm32"));
    app.setSelectedDeviceId(kSimulatorId);
    QVERIFY(!app.selectDevice(kSimulatorId));
    app.clearFirmware();
    app.loadFirmware(otherPath);
    QVERIFY(!app.setRawBaseAddress(QStringLiteral("0x08010000")));
    QCOMPARE(app.eraseBeforeWrite(), true);
    QCOMPARE(app.verifyAfterWrite(), true);
    QCOMPARE(app.resetAfterFlash(), true);
    QCOMPARE(app.baudRate(), 115200);
    QCOMPARE(app.openOcdAdapter(), QStringLiteral("interface/cmsis-dap.cfg"));
    QCOMPARE(app.openOcdTarget(), QStringLiteral("target/stm32f4x.cfg"));
    QCOMPARE(app.openOcdTransport(), QStringLiteral("swd"));
    QCOMPARE(app.openOcdExecutable(), QString());
    QCOMPARE(app.protocol(), QStringLiteral("simulator"));
    QCOMPARE(app.selectedDeviceId(), kSimulatorId);
    QCOMPARE(app.rawBaseAddressText(), simulatorAutoBase());
    QVERIFY(app.firmwareLoaded());
    QCOMPARE(app.firmwareName(), QStringLiteral("firmware.bin"));

    // A rescan is allowed while flashing but must not touch the selection.
    app.scanDevices();
    QTRY_VERIFY_WITH_TIMEOUT(!app.scanning(), 10000);
    QCOMPARE(app.selectedDeviceId(), kSimulatorId);
    QCOMPARE(app.protocol(), QStringLiteral("simulator"));
    QCOMPARE(app.flashState(), QStringLiteral("running"));

    waitForFlashState(app, QStringLiteral("success"));
    QCOMPARE(app.phase(), QStringLiteral("completed"));
    QCOMPARE(app.progress(), 1.0);
    QCOMPARE(app.phaseProgress(), 1.0);
    QCOMPARE(app.indeterminate(), false);
    QCOMPARE(app.flashError(), QString());
    QCOMPARE(app.lastBytesWritten(), static_cast<qulonglong>(32768));
    QCOMPARE(app.bytesTotal(), static_cast<qulonglong>(32768));
    QCOMPARE(app.bytesDone(), static_cast<qulonglong>(32768));
    QVERIFY(app.flashDurationMs() > 0);
    QCOMPARE(app.speedBytesPerSecond(), 0.0);
    QCOMPARE(app.etaSeconds(), static_cast<qint64>(-1));
    QVERIFY(app.speedHistory().size() <= 40);
    QVERIFY(app.readyToFlash());
    QCOMPARE(app.validationMessage(), QString());
    QVERIFY(app.canErase());
    QVERIFY(stateSpy.count() >= 2);
    QVERIFY(progressSpy.count() >= 2);
    QVERIFY(validationSpy.count() >= 1);

    // Session log: cleared at start, engine messages, controller summary last.
    LogModel* log = qobject_cast<LogModel*>(app.logModel());
    QVERIFY(log != nullptr);
    QCOMPARE(log->count(), app.logCount());
    QVERIFY(app.logCount() >= 2);
    QVERIFY(logSpy.count() >= 1);
    const QString logText = log->toPlainText();
    QVERIFY(logText.contains(QStringLiteral("Flash completed successfully.")));
    QVERIFY(logText.contains(QStringLiteral("Preparing virtual target")));
    const QModelIndex lastLog = log->index(log->count() - 1, 0);
    QCOMPARE(log->data(lastLog, LogModel::LevelRole).toString(), QStringLiteral("success"));
    QCOMPARE(log->data(lastLog, LogModel::MessageRole).toString(),
             QStringLiteral("Flash completed successfully."));
    QVERIFY(QRegularExpression(QStringLiteral("^\\d{2}:\\d{2}:\\d{2}$"))
                .match(log->data(lastLog, LogModel::TimeTextRole).toString())
                .hasMatch());

    // History: one persisted, fully populated success entry.
    QCOMPARE(app.historyCount(), 1);
    QCOMPARE(historySpy.count(), 1);
    HistoryStore* history = qobject_cast<HistoryStore*>(app.historyModel());
    QVERIFY(history != nullptr);
    QCOMPARE(history->count(), 1);
    const QModelIndex row = history->index(0, 0);
    const QString entryId = history->data(row, HistoryStore::EntryIdRole).toString();
    QVERIFY(!entryId.isEmpty());
    QVERIFY(!entryId.contains(QLatin1Char('{')));
    QCOMPARE(history->data(row, HistoryStore::FirmwareNameRole).toString(), QStringLiteral("firmware.bin"));
    QCOMPARE(history->data(row, HistoryStore::TargetNameRole).toString(), QStringLiteral("Virtual target"));
    QCOMPARE(history->data(row, HistoryStore::BackendRole).toString(), QStringLiteral("simulator"));
    QCOMPARE(history->data(row, HistoryStore::StatusRole).toString(), QStringLiteral("success"));
    QCOMPARE(history->data(row, HistoryStore::FormatRole).toString(), QStringLiteral("raw"));
    QCOMPARE(history->data(row, HistoryStore::Sha256Role).toString(), expectedSha);
    QCOMPARE(history->data(row, HistoryStore::Sha256ShortRole).toString(), expectedSha.left(12));
    QCOMPARE(history->data(row, HistoryStore::DurationMsRole).toLongLong(), app.flashDurationMs());
    QVERIFY(!history->data(row, HistoryStore::DurationTextRole).toString().isEmpty());
    QCOMPARE(history->data(row, HistoryStore::SizeTextRole).toString(), QStringLiteral("32.0 KB"));
    QCOMPARE(history->data(row, HistoryStore::ErrorRole).toString(), QString());
    QCOMPARE(history->data(row, HistoryStore::EraseRole).toBool(), true);
    QCOMPARE(history->data(row, HistoryStore::VerifyRole).toBool(), true);
    QCOMPARE(history->data(row, HistoryStore::ResetRole).toBool(), true);
    QCOMPARE(history->data(row, HistoryStore::BaudRateRole).toInt(), 115200);
    const QString whenText = history->data(row, HistoryStore::WhenTextRole).toString();
    QVERIFY(!whenText.isEmpty());
    const QString iso = history->data(row, HistoryStore::TimestampIsoRole).toString();
    QVERIFY(iso.endsWith(QLatin1Char('Z')));
    QVERIFY(QDateTime::fromString(iso, Qt::ISODate).isValid());

    // Persisted history reloads from disk with the same metadata.
    HistoryStore reloaded(f.path(QStringLiteral("history.json")));
    QCOMPARE(reloaded.count(), 1);
    const HistoryEntry stored = reloaded.entries().first();
    QCOMPARE(stored.id, entryId);
    QCOMPARE(stored.status, QStringLiteral("success"));
    QCOMPARE(stored.firmwareName, QStringLiteral("firmware.bin"));
    QCOMPARE(stored.targetName, QStringLiteral("Virtual target"));
    QCOMPARE(stored.backend, QStringLiteral("simulator"));
    QCOMPARE(stored.format, QStringLiteral("raw"));
    QCOMPARE(stored.sha256, expectedSha);
    QCOMPARE(stored.sizeBytes, static_cast<qint64>(32768));
    QCOMPARE(stored.bytesWritten, static_cast<qint64>(32768));
    QCOMPARE(stored.durationMs, app.flashDurationMs());
    QVERIFY(stored.timestampMs > 0);
    QCOMPARE(stored.error, QString());
    QCOMPARE(stored.erase, true);
    QCOMPARE(stored.verify, true);
    QCOMPARE(stored.reset, true);
    QCOMPARE(stored.baudRate, 115200);

    // Changing an option after a completed session resets to idle, clears the
    // error/progress, keeps last-session stats, and persists the new option.
    const qint64 keptDuration = app.flashDurationMs();
    const qulonglong keptBytes = app.lastBytesWritten();
    stateSpy.clear();
    progressSpy.clear();
    app.setEraseBeforeWrite(false);
    QCOMPARE(app.flashState(), QStringLiteral("idle"));
    QCOMPARE(app.phase(), QStringLiteral("idle"));
    QCOMPARE(app.progress(), 0.0);
    QCOMPARE(app.flashError(), QString());
    QCOMPARE(app.bytesDone(), static_cast<qulonglong>(0));
    QVERIFY(app.speedHistory().isEmpty());
    QVERIFY(stateSpy.count() >= 1);
    QVERIFY(progressSpy.count() >= 1);
    QCOMPARE(app.lastBytesWritten(), keptBytes);
    QCOMPARE(app.flashDurationMs(), keptDuration);
    QVERIFY(app.readyToFlash());
    QCOMPARE(app.validationMessage(), QString());
    QVERIFY(app.logCount() > 0); // log stays visible until the next session
    QCOMPARE(f.settings->flashErase(), false);
    app.setEraseBeforeWrite(true);
    QCOMPARE(app.flashState(), QStringLiteral("idle"));

    // "Flash again" from a completed session starts a fresh session with the
    // current selections and clears the log.
    QVERIFY(app.startFlash());
    QCOMPARE(app.flashState(), QStringLiteral("running"));
    QCOMPARE(app.logCount(), 0);
    waitForFlashState(app, QStringLiteral("success"));
    QCOMPARE(app.historyCount(), 2);
    QVERIFY(app.logCount() >= 2);

    // Changing the target after a completed session also resets to idle.
    const QString otherTarget = firstDeviceWithTransportOtherThan(app, QStringLiteral("simulator"));
    if (!otherTarget.isEmpty()) {
        QVERIFY(app.selectDevice(otherTarget));
        QCOMPARE(app.flashState(), QStringLiteral("idle"));
        QCOMPARE(app.flashError(), QString());
        QCOMPARE(app.progress(), 0.0);
        QVERIFY(app.selectDevice(kSimulatorId));
        QCOMPARE(app.flashState(), QStringLiteral("idle"));
    }

    // Clearing history empties the model, persists, and emits a toast.
    QSignalSpy toastSpy(&app, &AppController::toastRequested);
    historySpy.clear();
    app.clearHistory();
    QCOMPARE(app.historyCount(), 0);
    QCOMPARE(history->count(), 0);
    QCOMPARE(historySpy.count(), 1);
    QCOMPARE(toastSpy.count(), 1);
    QCOMPARE(toastSpy.at(0).at(0).toString(), QStringLiteral("History cleared"));
    HistoryStore cleared(f.path(QStringLiteral("history.json")));
    QCOMPARE(cleared.count(), 0);
    app.clearHistory();
    QCOMPARE(app.historyCount(), 0);
    QCOMPARE(toastSpy.count(), 2);
}

void TestAppController::simulatorFlashCancel()
{
    AppFixture f;
    AppController& app = *f.app;
    waitForScan(app);
    QVERIFY(app.selectDevice(kSimulatorId));

    const QByteArray payload = patternData(256 * 1024, 13);
    const QString firmwarePath = f.writeFile(QStringLiteral("big.bin"), payload);
    app.loadFirmware(firmwarePath);
    waitForFirmware(app);
    QVERIFY(app.readyToFlash());

    QSignalSpy stateSpy(&app, &AppController::flashStateChanged);
    QVERIFY(app.startFlash());
    QTRY_VERIFY_WITH_TIMEOUT(app.flashState() == QStringLiteral("running") && app.progress() > 0.04, 10000);
    QVERIFY(app.phase() != QStringLiteral("idle"));

    // Double-clicking Cancel must not duplicate the request log line.
    app.cancelFlash();
    app.cancelFlash();
    QCOMPARE(app.flashState(), QStringLiteral("running")); // state only changes when the engine finishes

    waitForFlashState(app, QStringLiteral("cancelled"), 20000);
    QCOMPARE(app.phase(), QStringLiteral("cancelled"));
    QCOMPARE(app.flashError(), QString());
    QVERIFY(app.progress() < 1.0);
    QVERIFY(app.readyToFlash());
    QCOMPARE(app.validationMessage(), QString());
    QVERIFY(stateSpy.count() >= 2);
    const qint64 duration = app.flashDurationMs();
    const qulonglong lastBytes = app.lastBytesWritten();
    QVERIFY(duration > 0);
    QVERIFY(lastBytes < static_cast<qulonglong>(256 * 1024));

    LogModel* log = qobject_cast<LogModel*>(app.logModel());
    QVERIFY(log != nullptr);
    const QString logText = log->toPlainText();
    QCOMPARE(logText.count(QStringLiteral("Cancellation requested.")), 1);
    QVERIFY(logText.contains(QStringLiteral("Flashing cancelled.")));
    const QModelIndex lastLog = log->index(log->count() - 1, 0);
    QCOMPARE(log->data(lastLog, LogModel::LevelRole).toString(), QStringLiteral("warning"));
    QCOMPARE(log->data(lastLog, LogModel::MessageRole).toString(), QStringLiteral("Flashing cancelled."));

    QCOMPARE(app.historyCount(), 1);
    HistoryStore* history = qobject_cast<HistoryStore*>(app.historyModel());
    QVERIFY(history != nullptr);
    const QModelIndex row = history->index(0, 0);
    QCOMPARE(history->data(row, HistoryStore::StatusRole).toString(), QStringLiteral("cancelled"));
    QCOMPARE(history->data(row, HistoryStore::ErrorRole).toString(), QString());
    QCOMPARE(history->data(row, HistoryStore::FirmwareNameRole).toString(), QStringLiteral("big.bin"));
    QCOMPARE(history->data(row, HistoryStore::BackendRole).toString(), QStringLiteral("simulator"));
    QCOMPARE(history->data(row, HistoryStore::DurationMsRole).toLongLong(), duration);
    HistoryStore reloaded(f.path(QStringLiteral("history.json")));
    QCOMPARE(reloaded.count(), 1);
    QCOMPARE(reloaded.entries().first().status, QStringLiteral("cancelled"));
    QCOMPARE(reloaded.entries().first().bytesWritten, static_cast<qint64>(lastBytes));
    QCOMPARE(reloaded.entries().first().durationMs, duration);
    QCOMPARE(reloaded.entries().first().error, QString());

    // Cancelling when idle does nothing and does not append to the log.
    const int logBefore = app.logCount();
    app.cancelFlash();
    QCOMPARE(app.flashState(), QStringLiteral("cancelled"));
    QCOMPARE(app.logCount(), logBefore);

    // Changing firmware after a cancelled session resets it to idle.
    const QString smallPath = f.writeFile(QStringLiteral("small.bin"), patternData(1024, 14));
    app.loadFirmware(smallPath);
    QCOMPARE(app.flashState(), QStringLiteral("idle"));
    QCOMPARE(app.phase(), QStringLiteral("idle"));
    QCOMPARE(app.flashError(), QString());
    waitForFirmware(app);
    QCOMPARE(app.firmwareName(), QStringLiteral("small.bin"));
}

void TestAppController::openOcdFailureRecordsHistory()
{
    const QString failingTool = absoluteToolPath(QStringLiteral("false"));
    if (failingTool.isEmpty())
        QSKIP("No 'false' utility available to simulate a failing external tool");

    AppFixture f;
    AppController& app = *f.app;
    waitForScan(app);
    QVERIFY(app.selectDevice(kSimulatorId));

    const QByteArray payload = patternData(2048, 15);
    const QString firmwarePath = f.writeFile(QStringLiteral("fail.bin"), payload);
    app.loadFirmware(firmwarePath);
    waitForFirmware(app);
    QVERIFY(app.readyToFlash());

    app.setOpenOcdExecutable(failingTool);
    QTRY_VERIFY_WITH_TIMEOUT(app.openOcdDetectedPath() == failingTool, 10000);
    QVERIFY(app.openOcdAvailable());
    const QString openOcdId = firstDeviceWithTransport(app, QStringLiteral("openocd"));
    QVERIFY(!openOcdId.isEmpty());
    QVERIFY(app.selectDevice(openOcdId));
    QCOMPARE(app.protocol(), QStringLiteral("openocd"));
    QVERIFY(app.firmwareLoaded());
    QVERIFY(app.firmwareCompatible());
    QVERIFY(app.readyToFlash());

    QSignalSpy historySpy(&app, &AppController::historyCountChanged);
    QVERIFY(app.startFlash());
    QCOMPARE(app.flashState(), QStringLiteral("running"));
    waitForFlashState(app, QStringLiteral("failed"), 20000);

    QCOMPARE(app.phase(), QStringLiteral("failed"));
    QVERIFY(!app.flashError().isEmpty());
    QCOMPARE(app.flashError(), app.flashError().trimmed());
    QCOMPARE(app.lastBytesWritten(), static_cast<qulonglong>(0));
    QVERIFY(app.flashDurationMs() >= 0);
    QCOMPARE(app.historyCount(), 1);
    QCOMPARE(historySpy.count(), 1);
    // The image and target are still valid for a retry.
    QVERIFY(app.readyToFlash());
    QCOMPARE(app.validationMessage(), QString());

    LogModel* log = qobject_cast<LogModel*>(app.logModel());
    QVERIFY(log != nullptr);
    const QString logText = log->toPlainText();
    QVERIFY(logText.contains(QStringLiteral("Flashing failed:")));
    QVERIFY(logText.contains(app.flashError()));
    const QModelIndex lastLog = log->index(log->count() - 1, 0);
    QCOMPARE(log->data(lastLog, LogModel::LevelRole).toString(), QStringLiteral("error"));
    QVERIFY(log->data(lastLog, LogModel::MessageRole).toString().startsWith(QStringLiteral("Flashing failed: ")));

    HistoryStore* history = qobject_cast<HistoryStore*>(app.historyModel());
    QVERIFY(history != nullptr);
    const QModelIndex row = history->index(0, 0);
    QCOMPARE(history->data(row, HistoryStore::StatusRole).toString(), QStringLiteral("failed"));
    QCOMPARE(history->data(row, HistoryStore::ErrorRole).toString(), app.flashError());
    QCOMPARE(history->data(row, HistoryStore::FirmwareNameRole).toString(), QStringLiteral("fail.bin"));
    QCOMPARE(history->data(row, HistoryStore::TargetNameRole).toString(), QStringLiteral("OpenOCD debug probe"));
    QCOMPARE(history->data(row, HistoryStore::BackendRole).toString(), QStringLiteral("openocd"));
    QCOMPARE(history->data(row, HistoryStore::FormatRole).toString(), QStringLiteral("raw"));
    QCOMPARE(history->data(row, HistoryStore::EraseRole).toBool(), true);
    QCOMPARE(history->data(row, HistoryStore::VerifyRole).toBool(), true);
    QCOMPARE(history->data(row, HistoryStore::ResetRole).toBool(), true);

    HistoryStore reloaded(f.path(QStringLiteral("history.json")));
    QCOMPARE(reloaded.count(), 1);
    QCOMPARE(reloaded.entries().first().status, QStringLiteral("failed"));
    QCOMPARE(reloaded.entries().first().error, app.flashError());
    QCOMPARE(reloaded.entries().first().bytesWritten, static_cast<qint64>(0));
    QCOMPARE(reloaded.entries().first().targetName, QStringLiteral("OpenOCD debug probe"));
    QCOMPARE(reloaded.entries().first().backend, QStringLiteral("openocd"));

    // Changing an option after a failed session resets it to idle and clears
    // the error while keeping the last-session statistics.
    const qint64 failedDuration = app.flashDurationMs();
    app.setBaudRate(9600);
    QCOMPARE(app.flashState(), QStringLiteral("idle"));
    QCOMPARE(app.phase(), QStringLiteral("idle"));
    QCOMPARE(app.progress(), 0.0);
    QCOMPARE(app.flashError(), QString());
    QCOMPARE(app.flashDurationMs(), failedDuration);
    QVERIFY(app.readyToFlash());
}

void TestAppController::optionsPersistenceAndCorruptFallback()
{
    // --- Persistence and validation through the controller --------------------
    {
        AppFixture f;
        AppController& app = *f.app;
        waitForScan(app);

        QSignalSpy optionsSpy(&app, &AppController::optionsChanged);
        QSignalSpy validationSpy(&app, &AppController::validationChanged);

        app.setEraseBeforeWrite(false);
        QCOMPARE(app.eraseBeforeWrite(), false);
        QCOMPARE(f.settings->flashErase(), false);
        app.setVerifyAfterWrite(false);
        app.setResetAfterFlash(false);
        QCOMPARE(app.verifyAfterWrite(), false);
        QCOMPARE(app.resetAfterFlash(), false);
        QCOMPARE(f.settings->flashVerify(), false);
        QCOMPARE(f.settings->flashReset(), false);

        app.setBaudRate(921600);
        QCOMPARE(app.baudRate(), 921600);
        QCOMPARE(f.settings->flashBaud(), 921600);
        app.setBaudRate(12345);
        app.setBaudRate(0);
        app.setBaudRate(-1);
        QCOMPARE(app.baudRate(), 921600);
        QCOMPARE(f.settings->flashBaud(), 921600);

        app.setOpenOcdAdapter(QStringLiteral("interface/ftdi/ft232h.cfg"));
        QCOMPARE(app.openOcdAdapter(), QStringLiteral("interface/ftdi/ft232h.cfg"));
        QCOMPARE(f.settings->openOcdAdapter(), QStringLiteral("interface/ftdi/ft232h.cfg"));
        app.setOpenOcdAdapter(QString());
        app.setOpenOcdAdapter(QStringLiteral("   "));
        app.setOpenOcdAdapter(QStringLiteral("bad\nname"));
        QCOMPARE(app.openOcdAdapter(), QStringLiteral("interface/ftdi/ft232h.cfg"));

        app.setOpenOcdTarget(QStringLiteral("target/stm32h7x.cfg"));
        QCOMPARE(app.openOcdTarget(), QStringLiteral("target/stm32h7x.cfg"));
        QCOMPARE(f.settings->openOcdTarget(), QStringLiteral("target/stm32h7x.cfg"));
        app.setOpenOcdTarget(QString());
        QCOMPARE(app.openOcdTarget(), QStringLiteral("target/stm32h7x.cfg"));

        app.setOpenOcdTransport(QStringLiteral("jtag"));
        QCOMPARE(app.openOcdTransport(), QStringLiteral("jtag"));
        QCOMPARE(f.settings->openOcdTransport(), QStringLiteral("jtag"));
        app.setOpenOcdTransport(QStringLiteral("spi"));
        QCOMPARE(app.openOcdTransport(), QStringLiteral("jtag"));
        app.setOpenOcdTransport(QStringLiteral("SWD"));
        QCOMPARE(app.openOcdTransport(), QStringLiteral("swd"));
        app.setOpenOcdTransport(QStringLiteral("jtag"));
        QCOMPARE(app.openOcdTransport(), QStringLiteral("jtag"));

        QVERIFY(optionsSpy.count() >= 8);
        QVERIFY(validationSpy.count() >= 8);

        // Configuring a tool path triggers a debounced rescan and updates the
        // detected path and OpenOCD availability.
        const QString tool = QFileInfo(QCoreApplication::applicationFilePath()).absoluteFilePath();
        app.setOpenOcdExecutable(tool);
        QCOMPARE(app.openOcdExecutable(), tool);
        QCOMPARE(f.settings->openOcdExecutable(), tool);
        QTRY_VERIFY_WITH_TIMEOUT(app.openOcdDetectedPath() == tool, 10000);
        QVERIFY(app.openOcdAvailable());
        QVERIFY(hasTransport(app, QStringLiteral("openocd")));
        QCOMPARE(deviceMapById(app, firstDeviceWithTransport(app, QStringLiteral("openocd")))
                     .value(QStringLiteral("toolPath"))
                     .toString(),
                 tool);

        // Clearing the path means auto-detect; the empty value is not persisted.
        app.setOpenOcdExecutable(QString());
        QCOMPARE(app.openOcdExecutable(), QString());
        QVERIFY(f.settings->openOcdExecutable().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(app.openOcdDetectedPath() != tool, 10000);
        QCOMPARE(app.openOcdAvailable(), !app.openOcdDetectedPath().isEmpty());
        const QString autoDetected = absoluteToolPath(QStringLiteral("openocd"));
        if (autoDetected.isEmpty()) {
            QVERIFY(app.openOcdDetectedPath().isEmpty());
            QVERIFY(!app.openOcdAvailable());
        } else {
            QCOMPARE(QFileInfo(app.openOcdDetectedPath()).canonicalFilePath(),
                     QFileInfo(autoDetected).canonicalFilePath());
            QVERIFY(app.openOcdAvailable());
        }
    }

    // --- Corrupt persisted values fall back to documented defaults -----------
    {
        QMap<QString, QVariant> preload;
        preload.insert(QStringLiteral("flash/erase"), QStringLiteral("maybe"));
        preload.insert(QStringLiteral("flash/verify"), 7);
        preload.insert(QStringLiteral("flash/reset"), QStringLiteral("false"));
        preload.insert(QStringLiteral("flash/baud"), 12345);
        preload.insert(QStringLiteral("openocd/adapter"), QString());
        preload.insert(QStringLiteral("openocd/target"), QStringLiteral("   "));
        preload.insert(QStringLiteral("openocd/transport"), QStringLiteral("spi"));
        preload.insert(QStringLiteral("openocd/executable"), QStringList{QStringLiteral("a"), QStringLiteral("b")});
        // Seed English explicitly so the language does not depend on the host.
        preload.insert(QStringLiteral("ui/language"), QStringLiteral("en"));

        AppFixture f(false, preload);
        AppController& app = *f.app;
        waitForScan(app);
        QCOMPARE(app.eraseBeforeWrite(), true);  // corrupt -> default true
        QCOMPARE(app.verifyAfterWrite(), true);  // out-of-range integer -> default true
        QCOMPARE(app.resetAfterFlash(), false);  // "false" is a valid persisted bool
        QCOMPARE(app.baudRate(), 115200);
        QCOMPARE(app.openOcdAdapter(), QStringLiteral("interface/cmsis-dap.cfg"));
        QCOMPARE(app.openOcdTarget(), QStringLiteral("target/stm32f4x.cfg"));
        QCOMPARE(app.openOcdTransport(), QStringLiteral("swd"));
        QCOMPARE(app.openOcdExecutable(), QString());
        QCOMPARE(app.language(), QStringLiteral("en"));
    }

    // --- Options survive a full controller restart ----------------------------
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString settingsPath = dir.filePath(QStringLiteral("settings.ini"));
        {
            QSettings raw(settingsPath, QSettings::IniFormat);
            raw.setValue(QStringLiteral("ui/language"), QStringLiteral("en"));
            raw.sync();
        }
        const QString historyPath = dir.filePath(QStringLiteral("history.json"));
        {
            Settings settings(settingsPath, QSettings::IniFormat);
            ThemeManager theme(&settings);
            LanguageManager language(&settings);
            HistoryStore history(historyPath);
            AppController app(&settings, &theme, &language, &history);
            app.setEraseBeforeWrite(false);
            app.setVerifyAfterWrite(false);
            app.setResetAfterFlash(false);
            app.setBaudRate(9600);
            app.setOpenOcdAdapter(QStringLiteral("interface/ftdi/ft232h.cfg"));
            app.setOpenOcdTarget(QStringLiteral("target/stm32h7x.cfg"));
            app.setOpenOcdTransport(QStringLiteral("jtag"));
            app.setOpenOcdExecutable(QStringLiteral("/opt/custom/openocd"));
            QTRY_VERIFY_WITH_TIMEOUT(!app.scanning(), 10000);
            QCOMPARE(app.baudRate(), 9600);
            settings.sync();
        }
        {
            Settings settings(settingsPath, QSettings::IniFormat);
            ThemeManager theme(&settings);
            LanguageManager language(&settings);
            HistoryStore history(historyPath);
            AppController app(&settings, &theme, &language, &history);
            QCOMPARE(app.eraseBeforeWrite(), false);
            QCOMPARE(app.verifyAfterWrite(), false);
            QCOMPARE(app.resetAfterFlash(), false);
            QCOMPARE(app.baudRate(), 9600);
            QCOMPARE(app.openOcdAdapter(), QStringLiteral("interface/ftdi/ft232h.cfg"));
            QCOMPARE(app.openOcdTarget(), QStringLiteral("target/stm32h7x.cfg"));
            QCOMPARE(app.openOcdTransport(), QStringLiteral("jtag"));
            QCOMPARE(app.openOcdExecutable(), QStringLiteral("/opt/custom/openocd"));
            QTRY_VERIFY_WITH_TIMEOUT(!app.scanning(), 10000);
        }
    }
}

void TestAppController::resetSettingsRestoresDefaultsAndKeepsUserData()
{
    AppFixture f;
    AppController& app = *f.app;
    waitForScan(app);
    QVERIFY(app.selectDevice(kSimulatorId));

    // Record one history entry.
    const QString historyRawPath = f.writeFile(QStringLiteral("history-raw.bin"), patternData(2048, 16));
    app.loadFirmware(historyRawPath);
    waitForFirmware(app);
    QVERIFY(app.startFlash());
    waitForFlashState(app, QStringLiteral("success"));
    QCOMPARE(app.historyCount(), 1);

    // Load non-raw firmware that must survive the reset.
    const HexFixture hex = buildHexFixture();
    const QString hexPath = f.writeFile(QStringLiteral("preserve.hex"), hex.file);
    const QString hexSha = sha256Hex(hex.file);
    app.loadFirmware(hexPath);
    waitForFirmware(app);
    QVERIFY(app.firmwareLoaded());
    QCOMPARE(app.firmwareName(), QStringLiteral("preserve.hex"));
    QCOMPARE(app.flashState(), QStringLiteral("idle"));

    // Change every persisted preference away from its default.
    const QString tool = absoluteToolPath(QStringLiteral("false"));
    if (!tool.isEmpty()) {
        app.setOpenOcdExecutable(QStandardPaths::findExecutable(QStringLiteral("false")));
        QTRY_VERIFY_WITH_TIMEOUT(app.openOcdDetectedPath() == tool, 10000);
    }
    app.setEraseBeforeWrite(false);
    app.setVerifyAfterWrite(false);
    app.setResetAfterFlash(false);
    app.setBaudRate(9600);
    app.setOpenOcdAdapter(QStringLiteral("interface/ftdi/ft232h.cfg"));
    app.setOpenOcdTarget(QStringLiteral("target/stm32h7x.cfg"));
    app.setOpenOcdTransport(QStringLiteral("jtag"));
    f.theme->setMode(QStringLiteral("dark"));
    f.theme->setAccentName(QStringLiteral("teal"));
    f.theme->setDensity(QStringLiteral("compact"));
    f.theme->setTextSize(QStringLiteral("large"));
    f.theme->setReduceMotion(true);
    app.setLanguage(QStringLiteral("fr"));
    QCOMPARE(app.language(), QStringLiteral("fr"));
    QTRY_VERIFY_WITH_TIMEOUT(!app.scanning(), 10000);

    QSignalSpy toastSpy(&app, &AppController::toastRequested);
    app.resetSettings();
    QCOMPARE(toastSpy.count(), 1);
    QCOMPARE(toastSpy.at(0).at(0).toString(),
             QCoreApplication::translate("AppController", "Settings restored to defaults"));

    // Flashing defaults and OpenOCD configuration return to defaults.
    QCOMPARE(app.eraseBeforeWrite(), true);
    QCOMPARE(app.verifyAfterWrite(), true);
    QCOMPARE(app.resetAfterFlash(), true);
    QCOMPARE(app.baudRate(), 115200);
    QCOMPARE(app.openOcdAdapter(), QStringLiteral("interface/cmsis-dap.cfg"));
    QCOMPARE(app.openOcdTarget(), QStringLiteral("target/stm32f4x.cfg"));
    QCOMPARE(app.openOcdTransport(), QStringLiteral("swd"));
    QCOMPARE(app.openOcdExecutable(), QString());
    QCOMPARE(f.settings->flashErase(), true);
    QCOMPARE(f.settings->flashVerify(), true);
    QCOMPARE(f.settings->flashReset(), true);
    QCOMPARE(f.settings->flashBaud(), 115200);
    QCOMPARE(f.settings->openOcdAdapter(), QStringLiteral("interface/cmsis-dap.cfg"));
    QCOMPARE(f.settings->openOcdTarget(), QStringLiteral("target/stm32f4x.cfg"));
    QCOMPARE(f.settings->openOcdTransport(), QStringLiteral("swd"));
    QVERIFY(f.settings->openOcdExecutable().isEmpty());

    // Appearance returns to defaults.
    QCOMPARE(f.theme->mode(), QStringLiteral("auto"));
    QCOMPARE(f.theme->accentName(), QStringLiteral("blue"));
    QCOMPARE(f.theme->density(), QStringLiteral("comfortable"));
    QCOMPARE(f.theme->textSize(), QStringLiteral("normal"));
    QCOMPARE(f.theme->reduceMotion(), false);
    QCOMPARE(f.theme->motionDuration(), 160);
    QCOMPARE(f.theme->pagePadding(), 28);

    // Language resets to the system language (persisted when it differs from
    // the previous choice).
    const QString expectedLanguage = LanguageManager::resolveSystemLanguage();
    QCOMPARE(app.language(), expectedLanguage);
    QCOMPARE(QLocale().language(), QLocale(expectedLanguage).language());
    if (expectedLanguage == QStringLiteral("fr")) {
        // The previous choice already matched the system language; resetting
        // removes the stored key rather than writing a duplicate value.
        QVERIFY(f.settings->language().isEmpty());
    } else {
        QCOMPARE(f.settings->language(), expectedLanguage);
    }

    // Firmware, raw base, and history are kept.
    QVERIFY(app.firmwareLoaded());
    QCOMPARE(app.firmwareName(), QStringLiteral("preserve.hex"));
    QCOMPARE(app.firmwareSha256(), hexSha);
    QCOMPARE(app.rawBaseAddressText(), simulatorAutoBase());
    QCOMPARE(app.historyCount(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(!app.scanning(), 10000);

    // A custom raw base is reset to the protocol default and the image is
    // reloaded against it.
    const QString rawPath = f.writeFile(QStringLiteral("raw-reset.bin"), patternData(4096, 17));
    const QString rawSha = sha256Hex(patternData(4096, 17));
    app.loadFirmware(rawPath);
    waitForFirmware(app);
    QVERIFY(app.setRawBaseAddress(QStringLiteral("0x08010000")));
    waitForFirmware(app);
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("addressHex")).toString(),
             QStringLiteral("0x08010000"));
    QTRY_VERIFY_WITH_TIMEOUT(!app.scanning(), 10000);

    toastSpy.clear();
    app.resetSettings();
    QCOMPARE(toastSpy.count(), 1);
    QCOMPARE(toastSpy.at(0).at(0).toString(),
             QCoreApplication::translate("AppController", "Settings restored to defaults"));
    QCOMPARE(app.rawBaseAddressText(), simulatorAutoBase());
    QTRY_VERIFY_WITH_TIMEOUT(!app.firmwareLoading(), 10000);
    QVERIFY(app.firmwareLoaded());
    QCOMPARE(app.firmwareName(), QStringLiteral("raw-reset.bin"));
    QCOMPARE(app.firmwareSha256(), rawSha);
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("addressHex")).toString(),
             simulatorAutoBase());
    QCOMPARE(app.firmwareSegments().at(0).toMap().value(QStringLiteral("endHex")).toString(),
             QStringLiteral("0x08001000"));
    QCOMPARE(app.historyCount(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(!app.scanning(), 10000);
}

void TestAppController::resetSettingsWhileFlashingIsRefused()
{
    AppFixture f;
    AppController& app = *f.app;
    waitForScan(app);
    QVERIFY(app.selectDevice(kSimulatorId));

    const QString firmwarePath = f.writeFile(QStringLiteral("busy.bin"), patternData(256 * 1024, 18));
    app.loadFirmware(firmwarePath);
    waitForFirmware(app);
    f.theme->setMode(QStringLiteral("dark"));
    app.setEraseBeforeWrite(false);
    QVERIFY(app.startFlash());
    QTRY_VERIFY_WITH_TIMEOUT(app.flashState() == QStringLiteral("running") && app.progress() > 0.03, 10000);

    QSignalSpy toastSpy(&app, &AppController::toastRequested);
    app.resetSettings();
    QCOMPARE(toastSpy.count(), 1);
    QCOMPARE(toastSpy.at(0).at(0).toString(), QStringLiteral("Settings cannot be reset while flashing."));
    QCOMPARE(app.flashState(), QStringLiteral("running"));
    QCOMPARE(app.eraseBeforeWrite(), false);
    QCOMPARE(app.baudRate(), 115200);
    QCOMPARE(app.openOcdAdapter(), QStringLiteral("interface/cmsis-dap.cfg"));
    QCOMPARE(f.theme->mode(), QStringLiteral("dark"));
    QCOMPARE(app.language(), QStringLiteral("en"));
    QVERIFY(app.firmwareLoaded());
    QCOMPARE(app.flashState(), QStringLiteral("running"));

    app.cancelFlash();
    waitForFlashState(app, QStringLiteral("cancelled"), 20000);
    QCOMPARE(app.flashError(), QString());
}

void TestAppController::copyLogAndCopyText()
{
    AppFixture f;
    AppController& app = *f.app;
    waitForScan(app);
    QVERIFY(app.selectDevice(kSimulatorId));

    QClipboard* clipboard = QGuiApplication::clipboard();
    QVERIFY(clipboard != nullptr);
    QSignalSpy toastSpy(&app, &AppController::toastRequested);

    app.copyText(QStringLiteral("hello world"));
    QCOMPARE(clipboard->text(), QStringLiteral("hello world"));
    QCOMPARE(toastSpy.count(), 1);
    QCOMPARE(toastSpy.at(0).at(0).toString(), QStringLiteral("Copied to clipboard"));

    const QString firmwarePath = f.writeFile(QStringLiteral("copy.bin"), patternData(4096, 19));
    app.loadFirmware(firmwarePath);
    waitForFirmware(app);
    QVERIFY(app.startFlash());
    waitForFlashState(app, QStringLiteral("success"));

    LogModel* log = qobject_cast<LogModel*>(app.logModel());
    QVERIFY(log != nullptr);
    QVERIFY(log->count() > 0);
    toastSpy.clear();
    app.copyLog();
    QCOMPARE(clipboard->text(), log->toPlainText());
    QCOMPARE(toastSpy.count(), 1);
    QCOMPARE(toastSpy.at(0).at(0).toString(), QStringLiteral("Log copied to clipboard"));
    QVERIFY(clipboard->text().contains(QStringLiteral("Flash completed successfully.")));

    app.copyText(QString());
    QCOMPARE(clipboard->text(), QString());
    QCOMPARE(toastSpy.count(), 2);
    QCOMPARE(toastSpy.at(1).at(0).toString(), QStringLiteral("Copied to clipboard"));
}

void TestAppController::languageChangeRescansAndRefreshesHistory()
{
    AppFixture f;
    AppController& app = *f.app;
    waitForScan(app);
    QVERIFY(app.selectDevice(kSimulatorId));
    QCOMPARE(app.validationMessage(), QStringLiteral("Load a firmware image to continue."));

    QSignalSpy langSpy(&app, &AppController::languageChanged);
    QSignalSpy validationSpy(&app, &AppController::validationChanged);
    QSignalSpy historySpy(&app, &AppController::historyCountChanged);
    QSignalSpy devicesSpy(&app, &AppController::devicesChanged);

    app.setLanguage(QStringLiteral("de"));
    QCOMPARE(app.language(), QStringLiteral("de"));
    QCOMPARE(app.languageRevision(), 1);
    QCOMPARE(langSpy.count(), 1);
    QCOMPARE(f.settings->language(), QStringLiteral("de"));
    QCOMPARE(QLocale().language(), QLocale::German);
    QVERIFY(validationSpy.count() >= 1);
    QVERIFY(!app.validationMessage().isEmpty());
    QVERIFY(historySpy.count() >= 1);
    QVERIFY(app.scanning()); // language change triggers a rescan for localized names
    waitForScan(app);
    QVERIFY(devicesSpy.count() >= 1);
    QCOMPARE(app.selectedDeviceId(), kSimulatorId);
    QCOMPARE(app.protocol(), QStringLiteral("simulator"));

    // Flash a small image while the locale is German: history size text uses a
    // decimal comma.
    const QString firmwarePath = f.writeFile(QStringLiteral("locale.bin"), patternData(2048, 20));
    app.loadFirmware(firmwarePath);
    waitForFirmware(app);
    QVERIFY(app.startFlash());
    waitForFlashState(app, QStringLiteral("success"));
    QCOMPARE(app.historyCount(), 1);
    HistoryStore* history = qobject_cast<HistoryStore*>(app.historyModel());
    QVERIFY(history != nullptr);
    const QString germanSize = history->data(history->index(0, 0), HistoryStore::SizeTextRole).toString();
    QVERIFY2(germanSize.contains(QStringLiteral("2,0")), qPrintable(germanSize));
    const HistoryEntry germanEntry = history->entries().first();
    const QString germanWhen = history->data(history->index(0, 0), HistoryStore::WhenTextRole).toString();
    QVERIFY(!germanWhen.isEmpty());
    QCOMPARE(germanWhen,
             [&germanEntry]() {
                 const QLocale locale(QStringLiteral("de_DE"));
                 const QDateTime local = QDateTime::fromMSecsSinceEpoch(germanEntry.timestampMs).toLocalTime();
                 return locale.toString(local.date(), QLocale::ShortFormat) + QLatin1Char(' ')
                     + locale.toString(local.time(), QLocale::ShortFormat);
             }());

    // Switching back to English refreshes the history model in place without
    // resetting the completed session or moving the selection.
    QSignalSpy resetSpy(history, &QAbstractItemModel::modelReset);
    langSpy.clear();
    app.setLanguage(QStringLiteral("en"));
    QCOMPARE(app.language(), QStringLiteral("en"));
    QCOMPARE(app.languageRevision(), 2);
    QCOMPARE(langSpy.count(), 1);
    QCOMPARE(f.settings->language(), QStringLiteral("en"));
    QCOMPARE(QLocale().language(), QLocale::English);
    QVERIFY(historySpy.count() >= 2);
    QVERIFY(resetSpy.count() >= 1);
    waitForScan(app);
    QCOMPARE(app.flashState(), QStringLiteral("success"));
    QCOMPARE(app.historyCount(), 1);
    const QString englishSize = history->data(history->index(0, 0), HistoryStore::SizeTextRole).toString();
    QVERIFY2(englishSize.contains(QStringLiteral("2.0")), qPrintable(englishSize));
    QVERIFY(englishSize != germanSize);
    const QString englishWhen = history->data(history->index(0, 0), HistoryStore::WhenTextRole).toString();
    QVERIFY(englishWhen != germanWhen);
    QCOMPARE(englishWhen,
             [&germanEntry]() {
                 const QLocale locale(QStringLiteral("en_US"));
                 const QDateTime local = QDateTime::fromMSecsSinceEpoch(germanEntry.timestampMs).toLocalTime();
                 return locale.toString(local.date(), QLocale::ShortFormat) + QLatin1Char(' ')
                     + locale.toString(local.time(), QLocale::ShortFormat);
             }());

    // Invalid codes are ignored and do not bump the revision.
    langSpy.clear();
    app.setLanguage(QStringLiteral("zz"));
    QCOMPARE(app.language(), QStringLiteral("en"));
    QCOMPARE(app.languageRevision(), 2);
    QCOMPARE(langSpy.count(), 0);
    QCOMPARE(app.selectedDeviceId(), kSimulatorId);
}

void TestAppController::historyLoadedFromDiskOnConstruction()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString historyPath = dir.filePath(QStringLiteral("history.json"));
    {
        HistoryStore store(historyPath);
        HistoryEntry entry;
        entry.id = QStringLiteral("existing-entry");
        entry.timestampMs = QDateTime::fromString(QStringLiteral("2026-12-15T11:45:00Z"), Qt::ISODate).toMSecsSinceEpoch();
        entry.firmwareName = QStringLiteral("previous.bin");
        entry.targetName = QStringLiteral("Virtual target");
        entry.backend = QStringLiteral("simulator");
        entry.status = QStringLiteral("failed");
        entry.format = QStringLiteral("raw");
        entry.sizeBytes = 2048;
        entry.sha256 = QString(64, QLatin1Char('a'));
        entry.durationMs = 2400;
        entry.error = QStringLiteral("Boom.");
        store.addEntry(entry);
    }

    const QString settingsPath = dir.filePath(QStringLiteral("settings.ini"));
    {
        QSettings raw(settingsPath, QSettings::IniFormat);
        raw.setValue(QStringLiteral("ui/language"), QStringLiteral("en"));
        raw.sync();
    }
    Settings settings(settingsPath, QSettings::IniFormat);
    ThemeManager theme(&settings);
    LanguageManager language(&settings);
    HistoryStore history(historyPath);
    AppController app(&settings, &theme, &language, &history);
    QCOMPARE(app.historyCount(), 1);
    QCOMPARE(history.count(), 1);
    QCOMPARE(history.data(history.index(0, 0), HistoryStore::FirmwareNameRole).toString(),
             QStringLiteral("previous.bin"));
    QCOMPARE(history.data(history.index(0, 0), HistoryStore::ErrorRole).toString(), QStringLiteral("Boom."));

    QSignalSpy historySpy(&app, &AppController::historyCountChanged);
    QSignalSpy toastSpy(&app, &AppController::toastRequested);
    app.clearHistory();
    QCOMPARE(app.historyCount(), 0);
    QCOMPARE(historySpy.count(), 1);
    QCOMPARE(toastSpy.last().at(0).toString(), QStringLiteral("History cleared"));
    QTRY_VERIFY_WITH_TIMEOUT(!app.scanning(), 10000);
}

void TestAppController::platformInfoAndLanguageList()
{
    AppFixture f;
    AppController& app = *f.app;
    waitForScan(app);

    // Language list shape and ordering are part of the QML contract.
    const QVariantList languages = app.languages();
    QCOMPARE(languages.size(), 32);
    QString previousEnglish;
    for (const QVariant& value : languages) {
        const QVariantMap entry = value.toMap();
        const QString code = entry.value(QStringLiteral("code")).toString();
        const QString nativeName = entry.value(QStringLiteral("nativeName")).toString();
        const QString englishName = entry.value(QStringLiteral("englishName")).toString();
        QVERIFY(!code.isEmpty());
        QVERIFY(!nativeName.isEmpty());
        QVERIFY(!englishName.isEmpty());
        if (!previousEnglish.isEmpty())
            QVERIFY(QString::compare(previousEnglish, englishName, Qt::CaseInsensitive) < 0);
        previousEnglish = englishName;
    }

    // Revision increments only when the language actually changes.
    QSignalSpy langSpy(&app, &AppController::languageChanged);
    QCOMPARE(app.languageRevision(), 0);
    app.setLanguage(QStringLiteral("en"));
    QCOMPARE(app.languageRevision(), 0);
    QCOMPARE(langSpy.count(), 0);
    app.setLanguage(QStringLiteral("es"));
    QCOMPARE(app.language(), QStringLiteral("es"));
    QCOMPARE(app.languageRevision(), 1);
    QCOMPARE(langSpy.count(), 1);
    app.setLanguage(QStringLiteral("es"));
    QCOMPARE(app.languageRevision(), 1);
    app.setLanguage(QStringLiteral("not-a-language"));
    QCOMPARE(app.language(), QStringLiteral("es"));
    QCOMPARE(app.languageRevision(), 1);
    app.setLanguage(QStringLiteral("en"));
    QCOMPARE(app.languageRevision(), 2);
    QCOMPARE(langSpy.count(), 2);
    waitForScan(app);

    // Language change is allowed while flashing; the selection is preserved.
    QVERIFY(app.selectDevice(kSimulatorId));
    const QString path = f.writeFile(QStringLiteral("busy-language.bin"), patternData(256 * 1024, 21));
    app.loadFirmware(path);
    waitForFirmware(app);
    QVERIFY(app.startFlash());
    QTRY_VERIFY_WITH_TIMEOUT(app.flashState() == QStringLiteral("running") && app.progress() > 0.02, 10000);
    app.setLanguage(QStringLiteral("de"));
    QCOMPARE(app.language(), QStringLiteral("de"));
    QCOMPARE(app.flashState(), QStringLiteral("running"));
    QCOMPARE(app.selectedDeviceId(), kSimulatorId);
    QCOMPARE(app.protocol(), QStringLiteral("simulator"));
    app.cancelFlash();
    waitForFlashState(app, QStringLiteral("cancelled"), 20000);
    QTRY_VERIFY_WITH_TIMEOUT(!app.scanning(), 10000);
    QCOMPARE(app.selectedDeviceId(), kSimulatorId);
    QCOMPARE(app.flashState(), QStringLiteral("cancelled"));
}

void TestAppController::worksWithNullDependencies()
{
    // The controller tolerates missing application services (used by focused
    // tests and tools): defaults apply and no operation crashes.
    AppController app(nullptr, nullptr, nullptr, nullptr);
    QVERIFY(!app.devices().isEmpty());
    QCOMPARE(app.selectedDeviceId(), kSimulatorId);
    QCOMPARE(app.protocol(), QStringLiteral("simulator"));
    QCOMPARE(app.eraseBeforeWrite(), true);
    QCOMPARE(app.baudRate(), 115200);
    QCOMPARE(app.openOcdAdapter(), QStringLiteral("interface/cmsis-dap.cfg"));
    QCOMPARE(app.openOcdTarget(), QStringLiteral("target/stm32f4x.cfg"));
    QCOMPARE(app.openOcdTransport(), QStringLiteral("swd"));
    QCOMPARE(app.openOcdExecutable(), QString());
    QCOMPARE(app.language(), QStringLiteral("en"));
    QVERIFY(app.languages().isEmpty());
    QCOMPARE(app.languageRevision(), 0);
    QVERIFY(app.historyModel() == nullptr);
    QCOMPARE(app.historyCount(), 0);
    QVERIFY(app.logModel() != nullptr);
    QCOMPARE(app.rawBaseAddressText(), simulatorAutoBase());
    waitForScan(app);
    QVERIFY(hasTransport(app, QStringLiteral("simulator")));

    // Language and settings actions are safe no-ops without their managers.
    app.setLanguage(QStringLiteral("de"));
    QCOMPARE(app.language(), QStringLiteral("en"));
    QSignalSpy toastSpy(&app, &AppController::toastRequested);
    app.clearHistory();
    QCOMPARE(toastSpy.count(), 1);
    QCOMPARE(toastSpy.at(0).at(0).toString(), QStringLiteral("History cleared"));
    app.resetSettings();
    QCOMPARE(toastSpy.count(), 2);
    QCOMPARE(toastSpy.at(1).at(0).toString(), QStringLiteral("Settings restored to defaults"));
    QCOMPARE(app.baudRate(), 115200);

    // Flashing still works end to end; history is simply not persisted.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("no-services.bin"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(patternData(1024, 22));
    }
    app.loadFirmware(path);
    waitForFirmware(app);
    QVERIFY(app.firmwareLoaded());
    QVERIFY(app.readyToFlash());
    QVERIFY(app.startFlash());
    waitForFlashState(app, QStringLiteral("success"));
    QCOMPARE(app.historyCount(), 0);
    QVERIFY(app.logCount() >= 2);
    QVERIFY(app.lastBytesWritten() == static_cast<qulonglong>(1024));
}

QTEST_MAIN(TestAppController)
#include "tst_appcontroller.moc"
