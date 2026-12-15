// SPDX-License-Identifier: MIT
#include "core/backends/openocdbackend.h"
#include "core/devices/devicediscovery.h"
#include "core/flash/flashengine.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QSignalSpy>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>
#include <QtCore/qtconfigmacros.h>

#include <atomic>
#include <cmath>

using namespace swp;

namespace {

FirmwareImage makeImage(FirmwareFormat format, const QString& sourcePath,
                        quint64 payloadBytes = 1024, quint64 address = 0x08000000ULL)
{
    FirmwareImage image;
    image.format = format;
    image.sourcePath = sourcePath;
    image.sourceData = QByteArray(static_cast<qsizetype>(payloadBytes), '\x5A');
    FirmwareSegment segment;
    segment.address = address;
    segment.data = image.sourceData;
    image.segments.append(segment);
    return image;
}

FlashOptions makeOptions()
{
    FlashOptions options;
    options.adapterConfig = QStringLiteral("interface/cmsis-dap.cfg");
    options.targetConfig = QStringLiteral("target/stm32f4x.cfg");
    options.transport = QStringLiteral("swd");
    options.verify = true;
    options.reset = true;
    return options;
}

bool writeFile(const QString& path, const QByteArray& content)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const bool ok = file.write(content) == content.size();
    file.close();
    return ok;
}

QByteArray readFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

struct Recording {
    QList<FlashProgress> progress;
    QList<LogEntry> logs;
    std::atomic_bool cancelled{false};
};

FlashContext makeContext(const FirmwareImage& image, const FlashOptions& options, Recording* recording)
{
    DeviceDescriptor device = DeviceDiscovery::simulatorDevice();
    device.id = QStringLiteral("openocd:default");
    device.transport = TransportKind::OpenOcd;
    device.toolPath.clear();

    FlashContext context;
    context.device = device;
    context.image = image;
    context.options = options;
    context.isCancelled = [recording]() { return recording->cancelled.load(); };
    context.progress = [recording](const FlashProgress& value) { recording->progress.append(value); };
    context.log = [recording](LogLevel level, const QString& message) {
        LogEntry entry;
        entry.level = level;
        entry.message = message;
        recording->logs.append(entry);
    };
    return context;
}

QStringList phaseTransitions(const QList<FlashProgress>& progress)
{
    QStringList transitions;
    for (const FlashProgress& value : progress) {
        const QString key = flashPhaseKey(value.phase);
        if (transitions.isEmpty() || transitions.last() != key)
            transitions.append(key);
    }
    return transitions;
}

bool overallIsMonotonic(const QList<FlashProgress>& progress)
{
    double last = -1.0;
    for (const FlashProgress& value : progress) {
        if (value.overallFraction < 0.0 || value.overallFraction > 1.0)
            return false;
        if (value.overallFraction + 1e-9 < last)
            return false;
        last = value.overallFraction;
    }
    return true;
}

bool hasLogContaining(const QList<LogEntry>& logs, const QString& needle, LogLevel* level = nullptr)
{
    for (const LogEntry& entry : logs) {
        if (entry.message.contains(needle)) {
            if (level)
                *level = entry.level;
            return true;
        }
    }
    return false;
}

bool hasProgress(const QList<FlashProgress>& progress, FlashPhase phase, double phaseFraction = -1.0,
                 bool requireDefinite = false)
{
    for (const FlashProgress& value : progress) {
        if (value.phase != phase)
            continue;
        if (requireDefinite && value.indeterminate)
            continue;
        if (phaseFraction >= 0.0 && std::abs(value.phaseFraction - phaseFraction) > 1e-9)
            continue;
        return true;
    }
    return false;
}

bool waitForSpyCount(const QSignalSpy& spy, int count, int timeoutMs = 5000)
{
    QElapsedTimer timer;
    timer.start();
    while (spy.count() < count && timer.elapsed() < timeoutMs)
        QTest::qWait(5);
    return spy.count() >= count;
}

bool waitForProgressPhase(const QSignalSpy& spy, FlashPhase phase, int timeoutMs = 5000)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        for (int i = 0; i < spy.count(); ++i) {
            const FlashProgress value = qvariant_cast<FlashProgress>(spy.at(i).at(0));
            if (value.phase == phase)
                return true;
        }
        QTest::qWait(5);
    }
    return false;
}

#if QT_CONFIG(process) && defined(Q_OS_UNIX) && !defined(Q_OS_WASM) && !defined(Q_OS_IOS)
QString shellQuote(const QString& value)
{
    QString quoted = value;
    quoted.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + quoted + QLatin1Char('\'');
}

QString writeScript(const QString& directory, const QString& name, const QString& script)
{
    const QString path = QDir(directory).filePath(name);
    if (!writeFile(path, script.toUtf8()))
        return {};
    const QFileDevice::Permissions permissions =
        QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
        | QFileDevice::ReadGroup | QFileDevice::ExeGroup
        | QFileDevice::ReadOther | QFileDevice::ExeOther;
    if (!QFile::setPermissions(path, permissions))
        return {};
    return path;
}

QString successScript(const QString& argsFile)
{
    QString script = QStringLiteral("#!/bin/sh\n");
    script += QStringLiteral("printf '%s\\n' \"$@\" > %1\n").arg(shellQuote(argsFile));
    script += QStringLiteral("echo 'Open On-Chip Debugger 0.12.0'\n");
    script += QStringLiteral("echo '** Programming Started **'\n");
    script += QStringLiteral("echo 'Info : wrote 1024 bytes' >&2\n");
    script += QStringLiteral("sleep 0.06\n");
    script += QStringLiteral("printf '\\r 50 %%\\r'\n");
    script += QStringLiteral("sleep 0.06\n");
    script += QStringLiteral("echo '** Programming Finished **'\n");
    script += QStringLiteral("echo '** Verify Started **'\n");
    script += QStringLiteral("sleep 0.06\n");
    script += QStringLiteral("printf '100 %%\\n'\n");
    script += QStringLiteral("echo '** Verified OK **'\n");
    script += QStringLiteral("echo '** Resetting Target **'\n");
    script += QStringLiteral("exit 0\n");
    return script;
}

QStringList readArgLines(const QString& path)
{
    QStringList lines;
    const QList<QByteArray> raw = readFile(path).split('\n');
    for (const QByteArray& line : raw) {
        if (!line.isEmpty())
            lines.append(QString::fromUtf8(line));
    }
    return lines;
}
#endif

} // namespace

class TestOpenOcdBackend : public QObject {
    Q_OBJECT

private slots:
    void capabilitiesAndKind();
    void supportsImage();
    void buildArgumentsRaw();
    void buildArgumentsToggles();
    void buildArgumentsPathQuoting();
    void buildArgumentsValidation();
    void stlinkTransportMapping_data();
    void stlinkTransportMapping();
    void flashMissingExecutableFails();
    void flashNonExecutablePathFails();
    void flashMissingFirmwareFileFails();
    void flashInvalidConfigFails();
    void flashPreCancelled();
    void fakeOpenOcdSuccess();
    void fakeOpenOcdWithoutVerifyAndReset();
    void fakeOpenOcdReportsFailure();
    void fakeOpenOcdBannerOnlyFailure();
    void fakeOpenOcdErrorWithZeroExitIsFailure();
    void fakeOpenOcdCancelViaEngine();
};

void TestOpenOcdBackend::capabilitiesAndKind()
{
    OpenOcdBackend backend;
    QCOMPARE(backend.kind(), BackendKind::OpenOcd);
    const BackendCapabilities caps = backend.capabilities();
    QVERIFY(!caps.erase);
    QVERIFY(caps.verify);
    QVERIFY(caps.reset);
    QVERIFY(caps.rawAddress);
    QVERIFY(!caps.requiresUf2);

    const BackendCapabilities expected = backendCapabilities(BackendKind::OpenOcd);
    QCOMPARE(caps.erase, expected.erase);
    QCOMPARE(caps.verify, expected.verify);
    QCOMPARE(caps.reset, expected.reset);
    QCOMPARE(caps.rawAddress, expected.rawAddress);
    QCOMPARE(caps.requiresUf2, expected.requiresUf2);
}

void TestOpenOcdBackend::supportsImage()
{
    OpenOcdBackend backend;

    QString reason;
    QVERIFY(backend.supportsImage(makeImage(FirmwareFormat::Raw, QStringLiteral("/tmp/app.bin")), &reason));
    QVERIFY(backend.supportsImage(makeImage(FirmwareFormat::Elf, QStringLiteral("/tmp/app.elf")), &reason));
    QVERIFY(backend.supportsImage(makeImage(FirmwareFormat::IntelHex, QStringLiteral("/tmp/app.hex")), &reason));
    QVERIFY(backend.supportsImage(makeImage(FirmwareFormat::SRecord, QStringLiteral("/tmp/app.srec")), &reason));

    // OpenOCD's `program` command cannot consume UF2 containers.
    reason.clear();
    QVERIFY(!backend.supportsImage(makeImage(FirmwareFormat::Uf2, QStringLiteral("/tmp/app.uf2")), &reason));
    QVERIFY(!reason.isEmpty());
    QVERIFY(reason.contains(QStringLiteral("UF2")));

    FirmwareImage invalid;
    reason.clear();
    QVERIFY(!backend.supportsImage(invalid, &reason));
    QVERIFY(!reason.isEmpty());
}

void TestOpenOcdBackend::buildArgumentsRaw()
{
    FlashOptions options = makeOptions();
    const FirmwareImage image = makeImage(FirmwareFormat::Raw, QStringLiteral("/tmp/fw/app.bin"), 1024, 0x08000000ULL);

    QString error = QStringLiteral("stale error");
    const QStringList args = OpenOcdBackend::buildArguments(options, image, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    // Transport selection must precede the target config: target configs such
    // as stm32f4x.cfg auto-select the first available transport while loading,
    // after which `transport select` is rejected by OpenOCD.
    QCOMPARE(args,
             QStringList({
                 QStringLiteral("-f"), QStringLiteral("interface/cmsis-dap.cfg"),
                 QStringLiteral("-c"), QStringLiteral("transport select swd"),
                 QStringLiteral("-f"), QStringLiteral("target/stm32f4x.cfg"),
                 QStringLiteral("-c"), QStringLiteral("program /tmp/fw/app.bin 0x08000000 verify reset exit"),
             }));

    // Erase is controlled by OpenOCD itself; the option must not alter the command.
    options.erase = false;
    const QStringList withoutErase = OpenOcdBackend::buildArguments(options, image, nullptr);
    QCOMPARE(withoutErase, args);
}

void TestOpenOcdBackend::buildArgumentsToggles()
{
    const FirmwareImage elf = makeImage(FirmwareFormat::Elf, QStringLiteral("/tmp/fw/app.elf"));
    const FirmwareImage hex = makeImage(FirmwareFormat::IntelHex, QStringLiteral("/tmp/fw/app.hex"));
    const FirmwareImage srec = makeImage(FirmwareFormat::SRecord, QStringLiteral("/tmp/fw/app.srec"));

    {
        FlashOptions options = makeOptions();
        options.verify = false;
        options.reset = false;
        options.transport = QStringLiteral("jtag");
        const QStringList args = OpenOcdBackend::buildArguments(options, elf);
        QCOMPARE(args.at(3), QStringLiteral("transport select jtag"));
        QCOMPARE(args.at(7), QStringLiteral("program /tmp/fw/app.elf exit"));
    }
    {
        FlashOptions options = makeOptions();
        options.verify = true;
        options.reset = false;
        const QStringList args = OpenOcdBackend::buildArguments(options, elf);
        QCOMPARE(args.at(7), QStringLiteral("program /tmp/fw/app.elf verify exit"));
    }
    {
        FlashOptions options = makeOptions();
        options.verify = false;
        options.reset = true;
        const QStringList args = OpenOcdBackend::buildArguments(options, elf);
        QCOMPARE(args.at(7), QStringLiteral("program /tmp/fw/app.elf reset exit"));
    }
    {
        // HEX and SREC carry their own addresses; no address argument is added.
        const QStringList args = OpenOcdBackend::buildArguments(makeOptions(), hex);
        QCOMPARE(args.at(7), QStringLiteral("program /tmp/fw/app.hex verify reset exit"));
        const QStringList srecArgs = OpenOcdBackend::buildArguments(makeOptions(), srec);
        QCOMPARE(srecArgs.at(7), QStringLiteral("program /tmp/fw/app.srec verify reset exit"));
    }
    {
        // Raw base addresses are zero-padded to at least eight hex digits and
        // wider addresses are preserved.
        FlashOptions options = makeOptions();
        const QStringList low = OpenOcdBackend::buildArguments(
            options, makeImage(FirmwareFormat::Raw, QStringLiteral("/tmp/app.bin"), 64, 0x1000ULL));
        QCOMPARE(low.at(7), QStringLiteral("program /tmp/app.bin 0x00001000 verify reset exit"));
        const QStringList wide = OpenOcdBackend::buildArguments(
            options, makeImage(FirmwareFormat::Raw, QStringLiteral("/tmp/app.bin"), 64, 0x100000000ULL));
        QCOMPARE(wide.at(7), QStringLiteral("program /tmp/app.bin 0x100000000 verify reset exit"));
    }
    {
        // Transport is case-insensitive and trimmed; config values are trimmed.
        FlashOptions options = makeOptions();
        options.transport = QStringLiteral("  SWD ");
        options.adapterConfig = QStringLiteral("  interface/cmsis-dap.cfg  ");
        options.targetConfig = QStringLiteral(" target/stm32f4x.cfg ");
        const QStringList args = OpenOcdBackend::buildArguments(options, elf);
        QCOMPARE(args.at(1), QStringLiteral("interface/cmsis-dap.cfg"));
        QCOMPARE(args.at(3), QStringLiteral("transport select swd"));
        QCOMPARE(args.at(5), QStringLiteral("target/stm32f4x.cfg"));
    }
    {
        // Absolute configuration paths, including spaces and a drive letter.
        FlashOptions options = makeOptions();
        options.adapterConfig = QStringLiteral("C:/Program Files/OpenOCD/scripts/interface/cmsis-dap.cfg");
        options.targetConfig = QStringLiteral("/opt/openocd/target/stm32f4x.cfg");
        const QStringList args = OpenOcdBackend::buildArguments(options, elf);
        QCOMPARE(args.at(1), QStringLiteral("C:/Program Files/OpenOCD/scripts/interface/cmsis-dap.cfg"));
        QCOMPARE(args.at(5), QStringLiteral("/opt/openocd/target/stm32f4x.cfg"));
    }
}

void TestOpenOcdBackend::buildArgumentsPathQuoting()
{
    auto programCommand = [](const QString& path, FirmwareFormat format = FirmwareFormat::Elf,
                             bool raw = false) {
        FlashOptions options = makeOptions();
        const FirmwareImage image = makeImage(format, path, 64, 0x08000000ULL);
        QString error;
        const QStringList args = OpenOcdBackend::buildArguments(options, image, &error);
        if (!error.isEmpty() || args.size() != 8)
            return QStringLiteral("<error:%1>").arg(error);
        Q_UNUSED(raw)
        return args.at(7);
    };

    // Plain paths stay readable.
    QCOMPARE(programCommand(QStringLiteral("/tmp/fw/app.elf")),
             QStringLiteral("program /tmp/fw/app.elf verify reset exit"));

    // Spaces and Tcl metacharacters are protected with braces.
    QCOMPARE(programCommand(QStringLiteral("/tmp/My Firmware/app.elf")),
             QStringLiteral("program {/tmp/My Firmware/app.elf} verify reset exit"));
    QCOMPARE(programCommand(QStringLiteral("/tmp/$fw/app.elf")),
             QStringLiteral("program {/tmp/$fw/app.elf} verify reset exit"));
    QCOMPARE(programCommand(QStringLiteral("/tmp/it's/app.elf")),
             QStringLiteral("program {/tmp/it's/app.elf} verify reset exit"));

    // Backslashes must never be exposed to Tcl's bare-word substitution.
    QCOMPARE(programCommand(QStringLiteral("C:\\fw\\app.elf")),
             QStringLiteral("program {C:\\fw\\app.elf} verify reset exit"));
    QCOMPARE(programCommand(QStringLiteral("C:\\My Firmware\\app.elf")),
             QStringLiteral("program {C:\\My Firmware\\app.elf} verify reset exit"));
    QCOMPARE(programCommand(QStringLiteral("C:/Program Files/SWP/app.bin"), FirmwareFormat::Raw),
             QStringLiteral("program {C:/Program Files/SWP/app.bin} 0x08000000 verify reset exit"));

    // A trailing backslash would escape the closing brace, so these paths are
    // backslash-escaped instead: "{C:\dir\}" is not a valid Tcl word.
    QCOMPARE(programCommand(QStringLiteral("C:\\dir\\")),
             QStringLiteral("program C:\\\\dir\\\\ verify reset exit"));
    QCOMPARE(programCommand(QStringLiteral("C:\\My Dir\\")),
             QStringLiteral("program C:\\\\My\\ Dir\\\\ verify reset exit"));

    // Braces in a path cannot be brace-quoted; every special character is
    // backslash-escaped instead.
    QCOMPARE(programCommand(QStringLiteral("/tmp/a{b}/app.elf")),
             QStringLiteral("program /tmp/a\\{b\\}/app.elf verify reset exit"));
    QCOMPARE(programCommand(QStringLiteral("/tmp/a {b}/app.elf")),
             QStringLiteral("program /tmp/a\\ \\{b\\}/app.elf verify reset exit"));

    // Control characters cannot be passed safely and are rejected up front.
    {
        const FirmwareImage image = makeImage(FirmwareFormat::Elf, QStringLiteral("/tmp/a\nb.elf"));
        QString error;
        QVERIFY(OpenOcdBackend::buildArguments(makeOptions(), image, &error).isEmpty());
        QVERIFY(!error.isEmpty());
    }
    {
        const FirmwareImage image = makeImage(FirmwareFormat::Elf, QStringLiteral("/tmp/a\tb.elf"));
        QString error;
        QVERIFY(OpenOcdBackend::buildArguments(makeOptions(), image, &error).isEmpty());
        QVERIFY(!error.isEmpty());
    }
    {
        const FirmwareImage image = makeImage(FirmwareFormat::Elf, QStringLiteral("/tmp/a\rb.elf"));
        QString error;
        QVERIFY(OpenOcdBackend::buildArguments(makeOptions(), image, &error).isEmpty());
        QVERIFY(!error.isEmpty());
    }
}

void TestOpenOcdBackend::buildArgumentsValidation()
{
    const FirmwareImage elf = makeImage(FirmwareFormat::Elf, QStringLiteral("/tmp/fw/app.elf"));

    {
        // Empty source path: in-memory images cannot be programmed by OpenOCD.
        const FirmwareImage noPath = makeImage(FirmwareFormat::Elf, QString());
        QString error;
        QVERIFY(OpenOcdBackend::buildArguments(makeOptions(), noPath, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("The firmware must be loaded from a file for OpenOCD."));
    }
    {
        // UF2 is rejected even when buildArguments is called directly.
        const FirmwareImage uf2 = makeImage(FirmwareFormat::Uf2, QStringLiteral("/tmp/fw/app.uf2"));
        QString error;
        QVERIFY(OpenOcdBackend::buildArguments(makeOptions(), uf2, &error).isEmpty());
        QVERIFY(error.contains(QStringLiteral("UF2")));
    }

    const QStringList badConfigs = {
        QStringLiteral("interface/cmsis-dap.cfg; reset"),
        QStringLiteral("interface/cmsis-dap.cfg\nreset"),
        QStringLiteral("interface/cmsis-dap.cfg\rreset"),
        QStringLiteral("\"interface/cmsis-dap.cfg\""),
        QStringLiteral("interface/cmsis-dap.cfg'"),
        QStringLiteral("$(reboot)"),
        QStringLiteral("`reboot`"),
        QStringLiteral("interface/cmsis-dap.cfg | cat"),
        QStringLiteral("interface/cmsis-dap.cfg && echo"),
        QStringLiteral("interface/cmsis-dap.cfg > /tmp/x"),
        QStringLiteral("interface/{cmsis}.cfg"),
    };
    for (const QString& bad : badConfigs) {
        FlashOptions options = makeOptions();
        options.adapterConfig = bad;
        QString error;
        QVERIFY2(OpenOcdBackend::buildArguments(options, elf, &error).isEmpty(), qPrintable(bad));
        QVERIFY(!error.isEmpty());

        options = makeOptions();
        options.targetConfig = bad;
        error.clear();
        QVERIFY2(OpenOcdBackend::buildArguments(options, elf, &error).isEmpty(), qPrintable(bad));
        QVERIFY(!error.isEmpty());
    }

    {
        FlashOptions options = makeOptions();
        options.adapterConfig = QStringLiteral("   ");
        QString error;
        QVERIFY(OpenOcdBackend::buildArguments(options, elf, &error).isEmpty());
        QVERIFY(error.contains(QStringLiteral("adapter")));
    }
    {
        FlashOptions options = makeOptions();
        options.targetConfig.clear();
        QString error;
        QVERIFY(OpenOcdBackend::buildArguments(options, elf, &error).isEmpty());
        QVERIFY(error.contains(QStringLiteral("target")));
    }
    for (const QString& badTransport : {QString(), QStringLiteral("spi"), QStringLiteral("swd; reset"),
                                        QStringLiteral("swd jtag"), QStringLiteral("jtag\n"),
                                        QStringLiteral("hla_swd"), QStringLiteral("hla_jtag"),
                                        QStringLiteral("dapdirect_swd"), QStringLiteral("dapdirect_jtag")}) {
        FlashOptions options = makeOptions();
        options.transport = badTransport;
        QString error;
        QVERIFY2(OpenOcdBackend::buildArguments(options, elf, &error).isEmpty(), qPrintable(badTransport));
        QVERIFY(error.contains(QStringLiteral("transport")) || error.contains(QStringLiteral("SWD")));
    }

    // A null error pointer is accepted on both success and failure.
    QVERIFY(OpenOcdBackend::buildArguments(makeOptions(), elf, nullptr).size() == 8);
    FlashOptions badOptions = makeOptions();
    badOptions.adapterConfig.clear();
    QVERIFY(OpenOcdBackend::buildArguments(badOptions, elf, nullptr).isEmpty());
}

void TestOpenOcdBackend::stlinkTransportMapping_data()
{
    QTest::addColumn<QString>("adapter");
    QTest::addColumn<QString>("userTransport");
    QTest::addColumn<QString>("expectedTransport");

    // ST-LINK HLA configs: OpenOCD only accepts the hla_* transport names.
    QTest::newRow("stlink swd") << QStringLiteral("interface/stlink.cfg") << QStringLiteral("swd") << QStringLiteral("hla_swd");
    QTest::newRow("stlink jtag") << QStringLiteral("interface/stlink.cfg") << QStringLiteral("jtag") << QStringLiteral("hla_jtag");
    QTest::newRow("stlink-v1 swd") << QStringLiteral("interface/stlink-v1.cfg") << QStringLiteral("swd") << QStringLiteral("hla_swd");
    QTest::newRow("stlink-v1 jtag") << QStringLiteral("interface/stlink-v1.cfg") << QStringLiteral("jtag") << QStringLiteral("hla_jtag");
    QTest::newRow("stlink-v2 swd") << QStringLiteral("interface/stlink-v2.cfg") << QStringLiteral("swd") << QStringLiteral("hla_swd");
    QTest::newRow("stlink-v2 jtag") << QStringLiteral("interface/stlink-v2.cfg") << QStringLiteral("jtag") << QStringLiteral("hla_jtag");
    QTest::newRow("stlink-v2-1 swd") << QStringLiteral("interface/stlink-v2-1.cfg") << QStringLiteral("swd") << QStringLiteral("hla_swd");
    QTest::newRow("stlink-v2-1 jtag") << QStringLiteral("interface/stlink-v2-1.cfg") << QStringLiteral("jtag") << QStringLiteral("hla_jtag");
    QTest::newRow("stlink uppercase") << QStringLiteral("interface/STLINK-V2.CFG") << QStringLiteral("swd") << QStringLiteral("hla_swd");
    QTest::newRow("stlink absolute path") << QStringLiteral("/opt/openocd/scripts/interface/stlink.cfg") << QStringLiteral("jtag") << QStringLiteral("hla_jtag");
    QTest::newRow("stlink windows path") << QStringLiteral("C:/OpenOCD/scripts/interface/stlink-v2.cfg") << QStringLiteral("swd") << QStringLiteral("hla_swd");
    QTest::newRow("stlink backslash path") << QStringLiteral("interface\\stlink.cfg") << QStringLiteral("jtag") << QStringLiteral("hla_jtag");

    // ST-LINK DAP direct config: dapdirect_* transport names.
    QTest::newRow("stlink-dap swd") << QStringLiteral("interface/stlink-dap.cfg") << QStringLiteral("swd") << QStringLiteral("dapdirect_swd");
    QTest::newRow("stlink-dap jtag") << QStringLiteral("interface/stlink-dap.cfg") << QStringLiteral("jtag") << QStringLiteral("dapdirect_jtag");
    QTest::newRow("stlink-dap absolute") << QStringLiteral("/opt/openocd/scripts/interface/stlink-dap.cfg") << QStringLiteral("swd") << QStringLiteral("dapdirect_swd");

    // All other adapter configs keep the standard transport names.
    QTest::newRow("cmsis-dap swd") << QStringLiteral("interface/cmsis-dap.cfg") << QStringLiteral("swd") << QStringLiteral("swd");
    QTest::newRow("cmsis-dap jtag") << QStringLiteral("interface/cmsis-dap.cfg") << QStringLiteral("jtag") << QStringLiteral("jtag");
    QTest::newRow("ftdi swd") << QStringLiteral("interface/ftdi/ft2232h.cfg") << QStringLiteral("swd") << QStringLiteral("swd");
    QTest::newRow("ftdi jtag") << QStringLiteral("interface/ftdi/ft2232h.cfg") << QStringLiteral("jtag") << QStringLiteral("jtag");
    QTest::newRow("jlink swd") << QStringLiteral("interface/jlink.cfg") << QStringLiteral("swd") << QStringLiteral("swd");
    QTest::newRow("similar name unchanged") << QStringLiteral("interface/my-stlink.cfg") << QStringLiteral("swd") << QStringLiteral("swd");
    QTest::newRow("suffix name unchanged") << QStringLiteral("interface/stlink.cfg.bak") << QStringLiteral("swd") << QStringLiteral("swd");
    QTest::newRow("other basename unchanged") << QStringLiteral("interface/stlink-dap.cfg.old") << QStringLiteral("jtag") << QStringLiteral("jtag");
}

void TestOpenOcdBackend::stlinkTransportMapping()
{
    QFETCH(QString, adapter);
    QFETCH(QString, userTransport);
    QFETCH(QString, expectedTransport);

    FlashOptions options = makeOptions();
    options.adapterConfig = adapter;
    options.transport = userTransport;
    const FirmwareImage elf = makeImage(FirmwareFormat::Elf, QStringLiteral("/tmp/fw/app.elf"));

    QString error;
    const QStringList args = OpenOcdBackend::buildArguments(options, elf, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(args.size(), 8);
    QCOMPARE(args.at(0), QStringLiteral("-f"));
    QCOMPARE(args.at(1), adapter);
    QCOMPARE(args.at(2), QStringLiteral("-c"));
    QCOMPARE(args.at(3), QStringLiteral("transport select ") + expectedTransport);
    QCOMPARE(args.at(4), QStringLiteral("-f"));
    QCOMPARE(args.at(5), QStringLiteral("target/stm32f4x.cfg"));
    QCOMPARE(args.at(6), QStringLiteral("-c"));
    QCOMPARE(args.at(7), QStringLiteral("program /tmp/fw/app.elf verify reset exit"));

    // The user-facing option stays strictly swd/jtag: mapped transport names
    // are never accepted as input, even with a matching ST-LINK adapter.
    if (expectedTransport != QStringLiteral("swd") && expectedTransport != QStringLiteral("jtag")) {
        FlashOptions strict = makeOptions();
        strict.adapterConfig = QStringLiteral("interface/stlink.cfg");
        strict.transport = expectedTransport;
        QString strictError;
        QVERIFY(OpenOcdBackend::buildArguments(strict, elf, &strictError).isEmpty());
        QVERIFY(!strictError.isEmpty());
    }
}

void TestOpenOcdBackend::flashMissingExecutableFails()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString firmwarePath = QDir(root.path()).filePath(QStringLiteral("firmware.elf"));
    QVERIFY(writeFile(firmwarePath, QByteArray(1024, '\x7F')));

    Recording recording;
    FlashOptions options = makeOptions();
    options.openOcdPath = QDir(root.path()).filePath(QStringLiteral("no-such-openocd"));
    const FlashResult result = OpenOcdBackend().flash(
        makeContext(makeImage(FirmwareFormat::Elf, firmwarePath), options, &recording));

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QCOMPARE(result.error, QStringLiteral("OpenOCD was not found. Install OpenOCD or set its path in Settings."));
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(result.bytesVerified, quint64(0));
    QCOMPARE(recording.progress.last().phase, FlashPhase::Failed);
    QCOMPARE(recording.progress.last().overallFraction, 0.0);
    QVERIFY(recording.logs.last().level == LogLevel::Error);
    QVERIFY(recording.logs.last().message.contains(QStringLiteral("OpenOCD was not found")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("Starting OpenOCD")));
}

void TestOpenOcdBackend::flashNonExecutablePathFails()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString firmwarePath = QDir(root.path()).filePath(QStringLiteral("firmware.elf"));
    QVERIFY(writeFile(firmwarePath, QByteArray(1024, '\x7F')));
    const QString notExecutable = QDir(root.path()).filePath(QStringLiteral("openocd-not-executable"));
    QVERIFY(writeFile(notExecutable, "just text"));

    Recording recording;
    FlashOptions options = makeOptions();
    options.openOcdPath = notExecutable;
    const FlashResult result = OpenOcdBackend().flash(
        makeContext(makeImage(FirmwareFormat::Elf, firmwarePath), options, &recording));

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QCOMPARE(result.error, QStringLiteral("OpenOCD was not found. Install OpenOCD or set its path in Settings."));
    QCOMPARE(recording.progress.last().phase, FlashPhase::Failed);
}

void TestOpenOcdBackend::flashMissingFirmwareFileFails()
{
    {
        Recording recording;
        FlashOptions options = makeOptions();
        options.openOcdPath = QStringLiteral("/nonexistent/openocd-xyz");
        const FlashResult result = OpenOcdBackend().flash(
            makeContext(makeImage(FirmwareFormat::Elf, QStringLiteral("/nonexistent/fw.elf")), options, &recording));
        QVERIFY(!result.success);
        QVERIFY(!result.cancelled);
        QVERIFY(result.error.contains(QStringLiteral("firmware file could not be found")));
        QCOMPARE(recording.progress.last().phase, FlashPhase::Failed);
        QVERIFY(recording.logs.last().level == LogLevel::Error);
    }
    {
        Recording recording;
        FlashOptions options = makeOptions();
        options.openOcdPath = QStringLiteral("/nonexistent/openocd-xyz");
        const FlashResult result = OpenOcdBackend().flash(
            makeContext(makeImage(FirmwareFormat::Elf, QString()), options, &recording));
        QVERIFY(!result.success);
        QCOMPARE(result.error, QStringLiteral("The firmware must be loaded from a file for OpenOCD."));
        QCOMPARE(recording.progress.last().phase, FlashPhase::Failed);
    }
    {
        // A directory is not a firmware file.
        QTemporaryDir root;
        QVERIFY(root.isValid());
        Recording recording;
        FlashOptions options = makeOptions();
        const FlashResult result = OpenOcdBackend().flash(
            makeContext(makeImage(FirmwareFormat::Elf, root.path()), options, &recording));
        QVERIFY(!result.success);
        QVERIFY(result.error.contains(QStringLiteral("firmware file could not be found")));
    }
}

void TestOpenOcdBackend::flashInvalidConfigFails()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString firmwarePath = QDir(root.path()).filePath(QStringLiteral("firmware.elf"));
    QVERIFY(writeFile(firmwarePath, QByteArray(1024, '\x7F')));

    Recording recording;
    FlashOptions options = makeOptions();
    options.openOcdPath = QDir(root.path()).filePath(QStringLiteral("no-such-openocd"));
    options.adapterConfig = QStringLiteral("interface/cmsis-dap.cfg; reset");
    const FlashResult result = OpenOcdBackend().flash(
        makeContext(makeImage(FirmwareFormat::Elf, firmwarePath), options, &recording));

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("adapter")));
    QCOMPARE(recording.progress.last().phase, FlashPhase::Failed);
    QVERIFY(recording.logs.last().level == LogLevel::Error);

    // The image itself is validated before configuration or tool discovery.
    Recording imageRecording;
    const FlashResult imageResult = OpenOcdBackend().flash(
        makeContext(makeImage(FirmwareFormat::Uf2, firmwarePath), makeOptions(), &imageRecording));
    QVERIFY(!imageResult.success);
    QVERIFY(imageResult.error.contains(QStringLiteral("UF2")));
    QCOMPARE(imageRecording.progress.last().phase, FlashPhase::Failed);
}

void TestOpenOcdBackend::flashPreCancelled()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString firmwarePath = QDir(root.path()).filePath(QStringLiteral("firmware.elf"));
    QVERIFY(writeFile(firmwarePath, QByteArray(1024, '\x7F')));

    Recording recording;
    recording.cancelled.store(true);
    FlashOptions options = makeOptions();
    options.openOcdPath = QStringLiteral("/nonexistent/openocd-xyz");

    QElapsedTimer wall;
    wall.start();
    const FlashResult result = OpenOcdBackend().flash(
        makeContext(makeImage(FirmwareFormat::Elf, firmwarePath), options, &recording));
    const qint64 elapsed = wall.elapsed();

    QVERIFY2(elapsed < 200, qPrintable(QStringLiteral("elapsed %1 ms").arg(elapsed)));
    QVERIFY(result.cancelled);
    QVERIFY(!result.success);
    QVERIFY(result.error.isEmpty());
    QVERIFY(!result.summary.isEmpty());
    QCOMPARE(result.bytesWritten, quint64(0));
    QVERIFY(!recording.progress.isEmpty());
    QCOMPARE(recording.progress.last().phase, FlashPhase::Cancelled);
    QCOMPARE(recording.progress.last().overallFraction, 0.0);
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Transfer cancelled.")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("Starting OpenOCD")));
}

void TestOpenOcdBackend::fakeOpenOcdSuccess()
{
#if QT_CONFIG(process) && defined(Q_OS_UNIX) && !defined(Q_OS_WASM) && !defined(Q_OS_IOS)
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString firmwarePath = QDir(root.path()).filePath(QStringLiteral("firmware.elf"));
    QVERIFY(writeFile(firmwarePath, QByteArray(1024, '\x7F')));
    const QString argsFile = QDir(root.path()).filePath(QStringLiteral("args.txt"));
    const QString scriptPath = writeScript(root.path(), QStringLiteral("fake-openocd"), successScript(argsFile));
    QVERIFY(!scriptPath.isEmpty());

    Recording recording;
    FlashOptions options = makeOptions();
    options.openOcdPath = scriptPath;
    const quint64 payload = 1024;
    const FlashResult result = OpenOcdBackend().flash(
        makeContext(makeImage(FirmwareFormat::Elf, firmwarePath, payload), options, &recording));

    QVERIFY2(result.success, qPrintable(result.error));
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.isEmpty());
    QVERIFY(!result.summary.isEmpty());
    QCOMPARE(result.bytesWritten, payload);
    QCOMPARE(result.bytesVerified, payload);
    QVERIFY(result.elapsedMs > 0);

    // The expected argument vector reached the tool unchanged.
    const QStringList expectedProgram = {
        QStringLiteral("program ") + QFileInfo(firmwarePath).absoluteFilePath() + QStringLiteral(" verify reset exit"),
    };
    const QStringList expectedArgs = {
        QStringLiteral("-f"), QStringLiteral("interface/cmsis-dap.cfg"),
        QStringLiteral("-c"), QStringLiteral("transport select swd"),
        QStringLiteral("-f"), QStringLiteral("target/stm32f4x.cfg"),
        QStringLiteral("-c"), expectedProgram.first(),
    };
    QCOMPARE(readArgLines(argsFile), expectedArgs);

    // Phase ordering and monotonic overall progress.
    QCOMPARE(phaseTransitions(recording.progress),
             QStringList({QStringLiteral("preparing"), QStringLiteral("writing"), QStringLiteral("verifying"),
                          QStringLiteral("resetting"), QStringLiteral("completed")}));
    QVERIFY(overallIsMonotonic(recording.progress));

    const FlashProgress& first = recording.progress.first();
    const FlashProgress& last = recording.progress.last();
    QCOMPARE(first.phase, FlashPhase::Preparing);
    QCOMPARE(first.overallFraction, 0.0);
    QCOMPARE(last.phase, FlashPhase::Completed);
    QCOMPARE(last.overallFraction, 1.0);
    QCOMPARE(last.phaseFraction, 1.0);
    QCOMPARE(last.bytesDone, payload);
    QCOMPARE(last.bytesTotal, payload);
    QCOMPARE(last.etaSeconds, 0);
    QVERIFY(last.bytesPerSecond > 0.0);
    QVERIFY(!last.indeterminate);

    for (const FlashProgress& value : recording.progress) {
        QCOMPARE(value.bytesTotal, payload);
        QVERIFY(value.bytesDone <= payload);
        QVERIFY(value.overallFraction >= 0.0 && value.overallFraction <= 1.0);
        QVERIFY(value.phaseFraction >= 0.0 && value.phaseFraction <= 1.0);
    }

    // Weights: prepare 5, write 60, verify 25, reset 15 (total 105).
    const double prep = 5.0 / 105.0;
    const double writeW = 60.0 / 105.0;
    const double writeBase = prep;
    const double verifyBase = writeBase + writeW;
    const double verifyW = 25.0 / 105.0;
    const double resetBase = verifyBase + verifyW;

    // OpenOCD's indeterminate activity while waiting for markers/percentages.
    QVERIFY(hasProgress(recording.progress, FlashPhase::Writing, 0.0, false));
    bool sawIndeterminateWriting = false;
    for (const FlashProgress& value : recording.progress) {
        if (value.phase == FlashPhase::Writing && value.indeterminate)
            sawIndeterminateWriting = true;
    }
    QVERIFY(sawIndeterminateWriting);

    // "50 %" was parsed as a definite writing fraction within the writing span.
    bool sawWriteHalf = false;
    for (const FlashProgress& value : recording.progress) {
        if (value.phase == FlashPhase::Writing && !value.indeterminate
            && std::abs(value.phaseFraction - 0.5) < 1e-9) {
            sawWriteHalf = true;
            QVERIFY(std::abs(value.overallFraction - (writeBase + writeW * 0.5)) < 1e-9);
        }
    }
    QVERIFY(sawWriteHalf);

    // "100 %" was parsed during verification, and "** Verified OK **" closed it.
    bool sawVerifyPercent = false;
    for (const FlashProgress& value : recording.progress) {
        if (value.phase == FlashPhase::Verifying && !value.indeterminate
            && std::abs(value.phaseFraction - 1.0) < 1e-9) {
            sawVerifyPercent = true;
            QVERIFY(std::abs(value.overallFraction - (verifyBase + verifyW)) < 1e-9);
        }
    }
    QVERIFY(sawVerifyPercent);

    bool sawResetting = false;
    for (const FlashProgress& value : recording.progress) {
        if (value.phase == FlashPhase::Resetting) {
            sawResetting = true;
            QVERIFY(value.overallFraction >= resetBase - 1e-9);
            QCOMPARE(value.bytesDone, payload);
        }
    }
    QVERIFY(sawResetting);

    // Raw output from both stdout and stderr is mirrored to the log.
    LogLevel rawLevel = LogLevel::Error;
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Open On-Chip Debugger 0.12.0"), &rawLevel));
    QCOMPARE(rawLevel, LogLevel::Info);
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Info : wrote 1024 bytes"), &rawLevel));
    QCOMPARE(rawLevel, LogLevel::Info);
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("** Programming Started **"), &rawLevel));
    QCOMPARE(rawLevel, LogLevel::Info);
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("** Programming Finished **")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("** Verify Started **")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("** Verified OK **")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("** Resetting Target **")));

    // Human-readable, translated phase log lines accompany the raw output.
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Programming started.")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Programming finished.")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Verification started.")));
    LogLevel successLevel = LogLevel::Info;
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Verification passed."), &successLevel));
    QCOMPARE(successLevel, LogLevel::Success);
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Resetting target.")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("OpenOCD programming completed successfully."), &successLevel));
    QCOMPARE(successLevel, LogLevel::Success);
#else
    QSKIP("Fake OpenOCD scripts require a POSIX shell");
#endif
}

void TestOpenOcdBackend::fakeOpenOcdWithoutVerifyAndReset()
{
#if QT_CONFIG(process) && defined(Q_OS_UNIX) && !defined(Q_OS_WASM) && !defined(Q_OS_IOS)
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString firmwarePath = QDir(root.path()).filePath(QStringLiteral("firmware.hex"));
    QVERIFY(writeFile(firmwarePath, QByteArray(512, '\x11')));
    const QString argsFile = QDir(root.path()).filePath(QStringLiteral("args.txt"));

    QString script = QStringLiteral("#!/bin/sh\n");
    script += QStringLiteral("printf '%s\\n' \"$@\" > %1\n").arg(shellQuote(argsFile));
    script += QStringLiteral("echo '** Programming Started **'\n");
    script += QStringLiteral("sleep 0.06\n");
    script += QStringLiteral("printf '50 %%\\n'\n");
    script += QStringLiteral("echo '** Programming Finished **'\n");
    script += QStringLiteral("exit 0\n");
    const QString scriptPath = writeScript(root.path(), QStringLiteral("fake-openocd"), script);
    QVERIFY(!scriptPath.isEmpty());

    Recording recording;
    FlashOptions options = makeOptions();
    options.verify = false;
    options.reset = false;
    options.openOcdPath = scriptPath;
    const quint64 payload = 512;
    const FlashResult result = OpenOcdBackend().flash(
        makeContext(makeImage(FirmwareFormat::IntelHex, firmwarePath, payload), options, &recording));

    QVERIFY2(result.success, qPrintable(result.error));
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.bytesWritten, payload);
    QCOMPARE(result.bytesVerified, quint64(0));
    QVERIFY(!result.summary.isEmpty());

    const QStringList expectedArgs = {
        QStringLiteral("-f"), QStringLiteral("interface/cmsis-dap.cfg"),
        QStringLiteral("-c"), QStringLiteral("transport select swd"),
        QStringLiteral("-f"), QStringLiteral("target/stm32f4x.cfg"),
        QStringLiteral("-c"),
        QStringLiteral("program ") + QFileInfo(firmwarePath).absoluteFilePath() + QStringLiteral(" exit"),
    };
    QCOMPARE(readArgLines(argsFile), expectedArgs);

    QCOMPARE(phaseTransitions(recording.progress),
             QStringList({QStringLiteral("preparing"), QStringLiteral("writing"), QStringLiteral("completed")}));
    QVERIFY(overallIsMonotonic(recording.progress));

    // With only write enabled: prepare 5, write 60 (total 65); write spans
    // prepareW..1.0 and 50% sits in the middle of that span.
    const double prep = 5.0 / 65.0;
    const double writeW = 60.0 / 65.0;
    bool sawHalf = false;
    for (const FlashProgress& value : recording.progress) {
        if (value.phase == FlashPhase::Writing && !value.indeterminate
            && std::abs(value.phaseFraction - 0.5) < 1e-9) {
            sawHalf = true;
            QVERIFY(std::abs(value.overallFraction - (prep + writeW * 0.5)) < 1e-9);
        }
        QVERIFY(value.phase != FlashPhase::Verifying);
        QVERIFY(value.phase != FlashPhase::Resetting);
    }
    QVERIFY(sawHalf);
    QCOMPARE(recording.progress.last().phase, FlashPhase::Completed);
    QCOMPARE(recording.progress.last().overallFraction, 1.0);
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("Verification started.")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("Resetting target.")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("Verification passed.")));
#else
    QSKIP("Fake OpenOCD scripts require a POSIX shell");
#endif
}

void TestOpenOcdBackend::fakeOpenOcdReportsFailure()
{
#if QT_CONFIG(process) && defined(Q_OS_UNIX) && !defined(Q_OS_WASM) && !defined(Q_OS_IOS)
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString firmwarePath = QDir(root.path()).filePath(QStringLiteral("firmware.elf"));
    QVERIFY(writeFile(firmwarePath, QByteArray(1024, '\x7F')));

    QString script = QStringLiteral("#!/bin/sh\n");
    script += QStringLiteral("echo 'Open On-Chip Debugger 0.12.0'\n");
    script += QStringLiteral("echo '** Programming Started **'\n");
    script += QStringLiteral("echo \"Error: couldn't open file\" >&2\n");
    script += QStringLiteral("echo \"in procedure 'program'\" >&2\n");
    script += QStringLiteral("echo '** Programming Failed **'\n");
    script += QStringLiteral("exit 1\n");
    const QString scriptPath = writeScript(root.path(), QStringLiteral("fake-openocd"), script);
    QVERIFY(!scriptPath.isEmpty());

    Recording recording;
    FlashOptions options = makeOptions();
    options.openOcdPath = scriptPath;
    const FlashResult result = OpenOcdBackend().flash(
        makeContext(makeImage(FirmwareFormat::Elf, firmwarePath), options, &recording));

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("OpenOCD")));
    QVERIFY(result.error.contains(QStringLiteral("couldn't open file")));
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(result.bytesVerified, quint64(0));
    QVERIFY(result.elapsedMs > 0);

    QVERIFY(overallIsMonotonic(recording.progress));
    const FlashProgress& last = recording.progress.last();
    QCOMPARE(last.phase, FlashPhase::Failed);
    QVERIFY(last.overallFraction < 1.0);
    QCOMPARE(last.etaSeconds, -1);
    QVERIFY(!last.indeterminate);

    LogLevel errorLevel = LogLevel::Info;
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Error: couldn't open file"), &errorLevel));
    QCOMPARE(errorLevel, LogLevel::Error);
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("** Programming Failed **"), &errorLevel));
    QCOMPARE(errorLevel, LogLevel::Error);
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("OpenOCD reported:")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("OpenOCD programming completed successfully.")));
#else
    QSKIP("Fake OpenOCD scripts require a POSIX shell");
#endif
}

void TestOpenOcdBackend::fakeOpenOcdBannerOnlyFailure()
{
#if QT_CONFIG(process) && defined(Q_OS_UNIX) && !defined(Q_OS_WASM) && !defined(Q_OS_IOS)
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString firmwarePath = QDir(root.path()).filePath(QStringLiteral("firmware.elf"));
    QVERIFY(writeFile(firmwarePath, QByteArray(1024, '\x7F')));

    // OpenOCD's program_error helper prints a banner even when the underlying
    // failure produced no "Error:" log line (for example a failed init).
    QString script = QStringLiteral("#!/bin/sh\n");
    script += QStringLiteral("echo 'Open On-Chip Debugger 0.12.0'\n");
    script += QStringLiteral("echo '** OpenOCD init failed **'\n");
    script += QStringLiteral("echo 'shutdown command invoked'\n");
    script += QStringLiteral("exit 1\n");
    const QString scriptPath = writeScript(root.path(), QStringLiteral("fake-openocd"), script);
    QVERIFY(!scriptPath.isEmpty());

    Recording recording;
    FlashOptions options = makeOptions();
    options.openOcdPath = scriptPath;
    const FlashResult result = OpenOcdBackend().flash(
        makeContext(makeImage(FirmwareFormat::Elf, firmwarePath), options, &recording));

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("OpenOCD reported:")));
    QVERIFY(result.error.contains(QStringLiteral("** OpenOCD init failed **")));
    QCOMPARE(recording.progress.last().phase, FlashPhase::Failed);
    LogLevel bannerLevel = LogLevel::Info;
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("** OpenOCD init failed **"), &bannerLevel));
    QCOMPARE(bannerLevel, LogLevel::Error);
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("shutdown command invoked"), &bannerLevel));
    QCOMPARE(bannerLevel, LogLevel::Info);
#else
    QSKIP("Fake OpenOCD scripts require a POSIX shell");
#endif
}

void TestOpenOcdBackend::fakeOpenOcdErrorWithZeroExitIsFailure()
{
#if QT_CONFIG(process) && defined(Q_OS_UNIX) && !defined(Q_OS_WASM) && !defined(Q_OS_IOS)
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString firmwarePath = QDir(root.path()).filePath(QStringLiteral("firmware.elf"));
    QVERIFY(writeFile(firmwarePath, QByteArray(1024, '\x7F')));

    // Some OpenOCD configurations log an error but still exit with status 0.
    QString script = QStringLiteral("#!/bin/sh\n");
    script += QStringLiteral("echo '** Programming Started **'\n");
    script += QStringLiteral("sleep 0.05\n");
    script += QStringLiteral("echo 'Error: flash write failed at 0x08000000' >&2\n");
    script += QStringLiteral("exit 0\n");
    const QString scriptPath = writeScript(root.path(), QStringLiteral("fake-openocd"), script);
    QVERIFY(!scriptPath.isEmpty());

    Recording recording;
    FlashOptions options = makeOptions();
    options.openOcdPath = scriptPath;
    const FlashResult result = OpenOcdBackend().flash(
        makeContext(makeImage(FirmwareFormat::Elf, firmwarePath), options, &recording));

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("OpenOCD reported:")));
    QVERIFY(result.error.contains(QStringLiteral("flash write failed")));
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(recording.progress.last().phase, FlashPhase::Failed);
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("flash write failed")));
#else
    QSKIP("Fake OpenOCD scripts require a POSIX shell");
#endif
}

void TestOpenOcdBackend::fakeOpenOcdCancelViaEngine()
{
#if QT_CONFIG(process) && defined(Q_OS_UNIX) && !defined(Q_OS_WASM) && !defined(Q_OS_IOS)
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString firmwarePath = QDir(root.path()).filePath(QStringLiteral("firmware.elf"));
    QVERIFY(writeFile(firmwarePath, QByteArray(1024, '\x7F')));

    QString script = QStringLiteral("#!/bin/sh\n");
    script += QStringLiteral("trap 'exit 143' TERM INT\n");
    script += QStringLiteral("echo 'Open On-Chip Debugger 0.12.0'\n");
    script += QStringLiteral("echo '** Programming Started **'\n");
    script += QStringLiteral("while :; do sleep 0.1; done\n");
    const QString scriptPath = writeScript(root.path(), QStringLiteral("fake-openocd"), script);
    QVERIFY(!scriptPath.isEmpty());

    FlashEngine engine;
    QSignalSpy progressSpy(&engine, &FlashEngine::progress);
    QSignalSpy logSpy(&engine, &FlashEngine::log);
    QSignalSpy finishedSpy(&engine, &FlashEngine::finished);

    FlashRequest request;
    request.backend = BackendKind::OpenOcd;
    request.device = DeviceDiscovery::simulatorDevice();
    request.device.transport = TransportKind::OpenOcd;
    request.device.toolPath.clear();
    request.image = makeImage(FirmwareFormat::Elf, firmwarePath);
    request.options = makeOptions();
    request.options.openOcdPath = scriptPath;

    QVERIFY(engine.start(request));
    QVERIFY(engine.isRunning());
    QVERIFY(waitForProgressPhase(progressSpy, FlashPhase::Writing, 5000));

    QElapsedTimer cancelTimer;
    cancelTimer.start();
    engine.cancel();
    QVERIFY2(waitForSpyCount(finishedSpy, 1, 5000), "OpenOCD worker did not finish after cancellation");
    QVERIFY2(cancelTimer.elapsed() < 3000, qPrintable(QStringLiteral("cancel took %1 ms").arg(cancelTimer.elapsed())));
    QVERIFY(!engine.isRunning());

    const FlashResult result = qvariant_cast<FlashResult>(finishedSpy.at(0).at(0));
    QVERIFY(result.cancelled);
    QVERIFY(!result.success);
    QVERIFY(result.error.isEmpty());
    QVERIFY(!result.summary.isEmpty());
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(result.bytesVerified, quint64(0));

    // The terminal progress event reports the cancellation.
    bool sawCancelledProgress = false;
    for (int i = 0; i < progressSpy.count(); ++i) {
        const FlashProgress value = qvariant_cast<FlashProgress>(progressSpy.at(i).at(0));
        if (value.phase == FlashPhase::Cancelled) {
            sawCancelledProgress = true;
            QCOMPARE(value.etaSeconds, -1);
            QVERIFY(value.overallFraction < 1.0);
        }
    }
    QVERIFY(sawCancelledProgress);

    // Logs were forwarded from the worker thread before finished().
    bool sawRawOutput = false;
    bool sawCancelLog = false;
    for (int i = 0; i < logSpy.count(); ++i) {
        const LogEntry entry = qvariant_cast<LogEntry>(logSpy.at(i).at(0));
        QVERIFY(entry.timestampMs > 0);
        if (entry.message.contains(QStringLiteral("Open On-Chip Debugger 0.12.0")))
            sawRawOutput = true;
        if (entry.message.contains(QStringLiteral("Transfer cancelled.")))
            sawCancelLog = true;
    }
    QVERIFY(sawRawOutput);
    QVERIFY(sawCancelLog);
    QVERIFY(!engine.isRunning());
#else
    QSKIP("Fake OpenOCD scripts require a POSIX shell");
#endif
}

QTEST_GUILESS_MAIN(TestOpenOcdBackend)
#include "tst_openocdbackend.moc"
