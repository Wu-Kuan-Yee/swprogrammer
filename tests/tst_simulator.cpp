// SPDX-License-Identifier: MIT
#include "core/backends/simulatorbackend.h"
#include "core/devices/devicediscovery.h"

#include <QElapsedTimer>
#include <QList>
#include <QStringList>
#include <QTest>

#include <atomic>

using namespace swp;

namespace {

FirmwareImage makeImage(quint64 payloadBytes, FirmwareFormat format = FirmwareFormat::Raw,
                        quint64 address = 0x08000000ULL)
{
    FirmwareImage image;
    image.format = format;
    image.sourcePath = QStringLiteral("/tmp/firmware.bin");
    FirmwareSegment segment;
    segment.address = address;
    segment.data = QByteArray(static_cast<qsizetype>(payloadBytes), '\xA5');
    image.segments.append(segment);
    image.sha256 = QByteArray(32, '\0');
    image.crc32 = 0x12345678u;
    return image;
}

struct Recording {
    QList<FlashProgress> progress;
    QList<LogEntry> logs;
    std::atomic_bool cancelled{false};
};

FlashContext makeContext(const FirmwareImage& image, const FlashOptions& options, Recording* recording)
{
    FlashContext context;
    context.device = DeviceDiscovery::simulatorDevice();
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

QList<FlashProgress> progressInPhase(const QList<FlashProgress>& progress, FlashPhase phase)
{
    QList<FlashProgress> result;
    for (const FlashProgress& value : progress) {
        if (value.phase == phase)
            result.append(value);
    }
    return result;
}

} // namespace

class TestSimulator : public QObject {
    Q_OBJECT

private slots:
    void capabilitiesAndKind();
    void supportsImage();
    void defaultSpeedFullRun();
    void skippedPhasesAreRenormalized();
    void eraseSkippedKeepsVerifyAndResetOff();
    void invalidImagesFail();
    void cancelledBeforeStart();
    void cancelDuringErase();
    void cancelDuringWrite();
    void nonPositiveSpeedUsesDefault();
};

void TestSimulator::capabilitiesAndKind()
{
    SimulatorBackend backend;
    QCOMPARE(backend.kind(), BackendKind::Simulator);
    const BackendCapabilities caps = backend.capabilities();
    QVERIFY(caps.erase);
    QVERIFY(caps.verify);
    QVERIFY(caps.reset);
    QVERIFY(caps.rawAddress);
    QVERIFY(!caps.requiresUf2);

    const BackendCapabilities expected = backendCapabilities(BackendKind::Simulator);
    QCOMPARE(caps.erase, expected.erase);
    QCOMPARE(caps.verify, expected.verify);
    QCOMPARE(caps.reset, expected.reset);
}

void TestSimulator::supportsImage()
{
    SimulatorBackend backend;

    QString reason;
    QVERIFY(backend.supportsImage(makeImage(1024), &reason));
    QVERIFY(backend.supportsImage(makeImage(4096, FirmwareFormat::Elf), &reason));
    QVERIFY(backend.supportsImage(makeImage(4096, FirmwareFormat::IntelHex), &reason));
    QVERIFY(backend.supportsImage(makeImage(4096, FirmwareFormat::Uf2), &reason));

    // Any valid image is accepted, regardless of format.
    FirmwareImage invalid;
    reason.clear();
    QVERIFY(!backend.supportsImage(invalid, &reason));
    QVERIFY(!reason.isEmpty());

    FirmwareImage noData = makeImage(0);
    QVERIFY(noData.isValid());
    reason.clear();
    QVERIFY(!backend.supportsImage(noData, &reason));
    QVERIFY(!reason.isEmpty());
}

void TestSimulator::defaultSpeedFullRun()
{
    const quint64 payload = 256 * 1024;
    const FirmwareImage image = makeImage(payload);
    FlashOptions options; // defaults: 160 KB/s, erase + verify + reset
    Recording recording;

    SimulatorBackend backend;
    QElapsedTimer wall;
    wall.start();
    const FlashResult result = backend.flash(makeContext(image, options, &recording));
    const qint64 elapsed = wall.elapsed();

    QVERIFY(result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.isEmpty());
    QVERIFY(!result.summary.isEmpty());
    QCOMPARE(result.bytesWritten, payload);
    QCOMPARE(result.bytesVerified, payload);
    QVERIFY(result.elapsedMs > 0);

    // 0.30 s erase + 1.60 s write + 0.80 s verify + 0.15 s reset at 160 KB/s.
    QVERIFY2(elapsed >= 2400, qPrintable(QStringLiteral("elapsed %1 ms").arg(elapsed)));
    QVERIFY2(elapsed <= 4500, qPrintable(QStringLiteral("elapsed %1 ms").arg(elapsed)));
    QVERIFY(result.elapsedMs >= 2400);

    QCOMPARE(phaseTransitions(recording.progress),
             QStringList({QStringLiteral("preparing"), QStringLiteral("erasing"), QStringLiteral("writing"),
                          QStringLiteral("verifying"), QStringLiteral("resetting"), QStringLiteral("completed")}));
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

    bool sawPositiveWriteSpeed = false;
    bool sawPositiveEta = false;
    for (const FlashProgress& value : recording.progress) {
        QVERIFY(value.overallFraction >= 0.0 && value.overallFraction <= 1.0);
        QVERIFY(value.phaseFraction >= 0.0 && value.phaseFraction <= 1.0);
        QCOMPARE(value.bytesTotal, payload);
        QVERIFY(value.bytesDone <= payload);
        QVERIFY(!value.indeterminate);
        QVERIFY(value.etaSeconds >= 0);
        if (value.phase == FlashPhase::Writing && value.bytesDone > 0 && value.bytesPerSecond > 0.0)
            sawPositiveWriteSpeed = true;
        if (value.etaSeconds > 0)
            sawPositiveEta = true;
    }
    QVERIFY(sawPositiveWriteSpeed);
    QVERIFY(sawPositiveEta);

    // Writing spans 0..payload and starts after erase (roughly 15% overall).
    const QList<FlashProgress> writing = progressInPhase(recording.progress, FlashPhase::Writing);
    QVERIFY(writing.size() >= 2);
    QCOMPARE(writing.first().overallFraction, 0.15);
    QCOMPARE(writing.first().bytesDone, quint64(0));
    QCOMPARE(writing.last().overallFraction, 0.75);
    QCOMPARE(writing.last().bytesDone, payload);
    bool writeBytesIncrease = true;
    quint64 previousWriteBytes = 0;
    for (const FlashProgress& value : writing) {
        if (value.bytesDone < previousWriteBytes)
            writeBytesIncrease = false;
        previousWriteBytes = value.bytesDone;
    }
    QVERIFY(writeBytesIncrease);

    // Verification progress is reported as verified bytes over the payload.
    const QList<FlashProgress> verifying = progressInPhase(recording.progress, FlashPhase::Verifying);
    QVERIFY(verifying.size() >= 2);
    QCOMPARE(verifying.first().overallFraction, 0.75);
    QCOMPARE(verifying.first().bytesDone, quint64(0));
    QCOMPARE(verifying.last().overallFraction, 0.95);
    QCOMPARE(verifying.last().bytesDone, payload);
    for (const FlashProgress& value : verifying)
        QVERIFY(value.bytesDone <= payload);

    // Progress is throttled: ~30 Hz over a ~2.9 s run plus phase boundaries.
    QVERIFY2(recording.progress.size() >= 20, qPrintable(QString::number(recording.progress.size())));
    QVERIFY2(recording.progress.size() <= 130, qPrintable(QString::number(recording.progress.size())));

    QVERIFY(recording.logs.size() <= 20);
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("skipped")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Erasing virtual flash.")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Writing 262144 bytes")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Write complete.")));
    LogLevel successLevel = LogLevel::Info;
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Verification passed."), &successLevel));
    QCOMPARE(successLevel, LogLevel::Success);
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Virtual target programmed successfully."), &successLevel));
    QCOMPARE(successLevel, LogLevel::Success);
    QVERIFY(recording.logs.first().level == LogLevel::Info);
}

void TestSimulator::skippedPhasesAreRenormalized()
{
    const quint64 payload = 64 * 1024;
    const FirmwareImage image = makeImage(payload);
    FlashOptions options;
    options.erase = false;
    options.verify = false;
    options.reset = false;
    options.simulatorSpeedKBps = 100000;
    Recording recording;

    SimulatorBackend backend;
    QElapsedTimer wall;
    wall.start();
    const FlashResult result = backend.flash(makeContext(image, options, &recording));
    const qint64 elapsed = wall.elapsed();

    QVERIFY(result.success);
    QCOMPARE(result.bytesWritten, payload);
    QCOMPARE(result.bytesVerified, quint64(0));
    QVERIFY(!result.summary.isEmpty());
    QVERIFY2(elapsed < 1000, qPrintable(QStringLiteral("elapsed %1 ms").arg(elapsed)));

    QCOMPARE(phaseTransitions(recording.progress),
             QStringList({QStringLiteral("preparing"), QStringLiteral("writing"), QStringLiteral("completed")}));
    QVERIFY(overallIsMonotonic(recording.progress));

    const QList<FlashProgress> writing = progressInPhase(recording.progress, FlashPhase::Writing);
    QVERIFY(!writing.isEmpty());
    // Write is the only weighted phase, so it spans the whole bar.
    QCOMPARE(writing.first().overallFraction, 0.0);
    QCOMPARE(writing.last().overallFraction, 1.0);
    QCOMPARE(writing.last().bytesDone, payload);
    QCOMPARE(recording.progress.last().phase, FlashPhase::Completed);
    QCOMPARE(recording.progress.last().overallFraction, 1.0);

    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Erase skipped.")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Verification skipped.")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Reset skipped.")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("Erasing virtual flash.")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("Verifying written data.")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("Resetting virtual target.")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("Verification passed.")));
}

void TestSimulator::eraseSkippedKeepsVerifyAndResetOff()
{
    const quint64 payload = 128 * 1024;
    const FirmwareImage image = makeImage(payload);
    FlashOptions options;
    options.erase = false;
    options.verify = true;
    options.reset = false;
    options.simulatorSpeedKBps = 100000;
    Recording recording;

    SimulatorBackend backend;
    QElapsedTimer wall;
    wall.start();
    const FlashResult result = backend.flash(makeContext(image, options, &recording));
    const qint64 elapsed = wall.elapsed();

    QVERIFY(result.success);
    QCOMPARE(result.bytesWritten, payload);
    QCOMPARE(result.bytesVerified, payload);
    QVERIFY2(elapsed < 1000, qPrintable(QStringLiteral("elapsed %1 ms").arg(elapsed)));

    QCOMPARE(phaseTransitions(recording.progress),
             QStringList({QStringLiteral("preparing"), QStringLiteral("writing"), QStringLiteral("verifying"),
                          QStringLiteral("completed")}));
    QVERIFY(overallIsMonotonic(recording.progress));

    const QList<FlashProgress> writing = progressInPhase(recording.progress, FlashPhase::Writing);
    const QList<FlashProgress> verifying = progressInPhase(recording.progress, FlashPhase::Verifying);
    QVERIFY(!writing.isEmpty());
    QVERIFY(verifying.size() >= 2);

    // Erase skipped: write starts at 0; verify then runs from 60/80 to 100%.
    QCOMPARE(writing.first().overallFraction, 0.0);
    QCOMPARE(writing.last().overallFraction, 0.75);
    QCOMPARE(verifying.first().overallFraction, 0.75);
    QCOMPARE(verifying.first().bytesDone, quint64(0));
    QCOMPARE(verifying.last().overallFraction, 1.0);
    QCOMPARE(verifying.last().bytesDone, payload);
    QCOMPARE(recording.progress.last().phase, FlashPhase::Completed);
    QCOMPARE(recording.progress.last().overallFraction, 1.0);
    QCOMPARE(recording.progress.last().bytesDone, payload);

    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Erase skipped.")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Reset skipped.")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Verification passed.")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("Erasing virtual flash.")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("Resetting virtual target.")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("Verification skipped.")));
}

void TestSimulator::invalidImagesFail()
{
    SimulatorBackend backend;

    {
        FirmwareImage invalid;
        Recording recording;
        FlashOptions options;
        options.simulatorSpeedKBps = 100000;
        const FlashResult result = backend.flash(makeContext(invalid, options, &recording));
        QVERIFY(!result.success);
        QVERIFY(!result.cancelled);
        QVERIFY(!result.error.isEmpty());
        QCOMPARE(result.bytesWritten, quint64(0));
        QVERIFY(!recording.progress.isEmpty());
        QCOMPARE(recording.progress.last().phase, FlashPhase::Failed);
        QVERIFY(hasLogContaining(recording.logs, result.error, nullptr));
        QVERIFY(recording.logs.last().level == LogLevel::Error);
        QVERIFY(recording.logs.last().message.contains(result.error));
    }

    {
        FirmwareImage emptyPayload = makeImage(0);
        QVERIFY(emptyPayload.isValid());
        Recording recording;
        FlashOptions options;
        options.simulatorSpeedKBps = 100000;
        const FlashResult result = backend.flash(makeContext(emptyPayload, options, &recording));
        QVERIFY(!result.success);
        QVERIFY(!result.cancelled);
        QVERIFY(!result.error.isEmpty());
        QCOMPARE(recording.progress.last().phase, FlashPhase::Failed);
        QCOMPARE(recording.progress.last().bytesTotal, quint64(0));
    }
}

void TestSimulator::cancelledBeforeStart()
{
    const FirmwareImage image = makeImage(256 * 1024);
    FlashOptions options;
    options.simulatorSpeedKBps = 20;
    Recording recording;
    recording.cancelled.store(true);

    SimulatorBackend backend;
    QElapsedTimer wall;
    wall.start();
    const FlashResult result = backend.flash(makeContext(image, options, &recording));
    const qint64 elapsed = wall.elapsed();

    QVERIFY2(elapsed < 200, qPrintable(QStringLiteral("elapsed %1 ms").arg(elapsed)));
    QVERIFY(result.cancelled);
    QVERIFY(!result.success);
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(result.bytesVerified, quint64(0));
    QVERIFY(!result.summary.isEmpty());
    QVERIFY(!recording.progress.isEmpty());
    QCOMPARE(recording.progress.last().phase, FlashPhase::Cancelled);
    QCOMPARE(recording.progress.last().overallFraction, 0.0);
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Transfer cancelled.")));
}

void TestSimulator::cancelDuringErase()
{
    const FirmwareImage image = makeImage(256 * 1024);
    FlashOptions options;
    options.simulatorSpeedKBps = 20;
    Recording recording;

    QElapsedTimer cancelTimer;
    FlashContext context = makeContext(image, options, &recording);
    context.progress = [&recording, &cancelTimer](const FlashProgress& value) {
        recording.progress.append(value);
        if (value.phase == FlashPhase::Erasing && !recording.cancelled.load()) {
            cancelTimer.start();
            recording.cancelled.store(true);
        }
    };

    SimulatorBackend backend;
    QElapsedTimer wall;
    wall.start();
    const FlashResult result = backend.flash(context);
    const qint64 elapsed = wall.elapsed();

    QVERIFY(result.cancelled);
    QVERIFY(!result.success);
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(result.bytesVerified, quint64(0));
    QVERIFY2(cancelTimer.isValid(), "expected an erase progress update");
    QVERIFY2(cancelTimer.elapsed() < 250, qPrintable(QStringLiteral("cancel took %1 ms").arg(cancelTimer.elapsed())));
    QVERIFY2(elapsed < 1200, qPrintable(QStringLiteral("elapsed %1 ms").arg(elapsed)));
    QCOMPARE(recording.progress.last().phase, FlashPhase::Cancelled);
    QVERIFY(recording.progress.last().overallFraction < 0.2);
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Transfer cancelled.")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("Write complete.")));
}

void TestSimulator::cancelDuringWrite()
{
    const quint64 payload = 256 * 1024;
    const FirmwareImage image = makeImage(payload);
    FlashOptions options;
    options.simulatorSpeedKBps = 20; // 12.8 s write, so cancellation must interrupt it
    Recording recording;

    QElapsedTimer cancelTimer;
    FlashContext context = makeContext(image, options, &recording);
    context.progress = [&recording, &cancelTimer](const FlashProgress& value) {
        recording.progress.append(value);
        if (value.phase == FlashPhase::Writing && value.bytesDone > 0 && !recording.cancelled.load()) {
            cancelTimer.start();
            recording.cancelled.store(true);
        }
    };

    SimulatorBackend backend;
    QElapsedTimer wall;
    wall.start();
    const FlashResult result = backend.flash(context);
    const qint64 elapsed = wall.elapsed();

    QVERIFY(result.cancelled);
    QVERIFY(!result.success);
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(result.bytesVerified, quint64(0));
    QVERIFY(!result.summary.isEmpty());

    QVERIFY2(cancelTimer.isValid(), "expected a writing progress update with bytes");
    QVERIFY2(cancelTimer.elapsed() < 250, qPrintable(QStringLiteral("cancel took %1 ms").arg(cancelTimer.elapsed())));
    QVERIFY2(elapsed < 2000, qPrintable(QStringLiteral("elapsed %1 ms").arg(elapsed)));

    QCOMPARE(recording.progress.last().phase, FlashPhase::Cancelled);
    QCOMPARE(recording.progress.last().etaSeconds, -1);
    QVERIFY(recording.progress.last().overallFraction < 0.5);
    QVERIFY(recording.progress.last().bytesDone <= payload);

    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Transfer cancelled.")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("Write complete.")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("Verification passed.")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("Virtual target programmed successfully.")));
    QVERIFY(overallIsMonotonic(recording.progress));
}

void TestSimulator::nonPositiveSpeedUsesDefault()
{
    // 64 KiB at the default 160 KB/s: 0.30 + 0.40 + 0.20 + 0.15 = 1.05 s.
    const quint64 payload = 64 * 1024;
    const FirmwareImage image = makeImage(payload);

    for (const int configuredSpeed : {0, -25}) {
        FlashOptions options;
        options.simulatorSpeedKBps = configuredSpeed;
        Recording recording;
        SimulatorBackend backend;
        QElapsedTimer wall;
        wall.start();
        const FlashResult result = backend.flash(makeContext(image, options, &recording));
        const qint64 elapsed = wall.elapsed();

        QVERIFY(result.success);
        QCOMPARE(result.bytesWritten, payload);
        QCOMPARE(result.bytesVerified, payload);
        QVERIFY2(elapsed >= 900, qPrintable(QStringLiteral("speed %1: elapsed %2 ms").arg(configuredSpeed).arg(elapsed)));
        QVERIFY2(elapsed <= 2500, qPrintable(QStringLiteral("speed %1: elapsed %2 ms").arg(configuredSpeed).arg(elapsed)));
        QVERIFY(overallIsMonotonic(recording.progress));
        QCOMPARE(recording.progress.last().phase, FlashPhase::Completed);
        QCOMPARE(recording.progress.last().overallFraction, 1.0);
    }
}

QTEST_GUILESS_MAIN(TestSimulator)
#include "tst_simulator.moc"
