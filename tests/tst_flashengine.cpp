// SPDX-License-Identifier: MIT
#include "core/backends/backendregistry.h"
#include "core/backends/simulatorbackend.h"
#include "core/backends/uf2backend.h"
#include "core/devices/devicediscovery.h"
#include "core/flash/flashengine.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QList>
#include <QSignalSpy>
#include <QStringList>
#include <QTest>
#include <QThread>

#include <cmath>
#include <memory>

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
    segment.data = QByteArray(static_cast<qsizetype>(payloadBytes), '\x3C');
    image.segments.append(segment);
    return image;
}

FlashOptions fastOptions()
{
    FlashOptions options;
    options.erase = false;
    options.verify = false;
    options.reset = false;
    options.simulatorSpeedKBps = 100000;
    return options;
}

FlashOptions fullOptions(int speedKBps)
{
    FlashOptions options;
    options.erase = true;
    options.verify = true;
    options.reset = true;
    options.simulatorSpeedKBps = speedKBps;
    return options;
}

FlashRequest makeSimulatorRequest(quint64 payloadBytes, const FlashOptions& options)
{
    FlashRequest request;
    request.backend = BackendKind::Simulator;
    request.device = DeviceDiscovery::simulatorDevice();
    request.deviceId = request.device.id;
    request.image = makeImage(payloadBytes);
    request.options = options;
    return request;
}

bool waitForSpy(const QSignalSpy& spy, int count, int timeoutMs = 5000)
{
    QElapsedTimer timer;
    timer.start();
    while (spy.count() < count && timer.elapsed() < timeoutMs)
        QTest::qWait(5);
    return spy.count() >= count;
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

QList<FlashProgress> collectedProgress(const QSignalSpy& spy)
{
    QList<FlashProgress> result;
    for (int i = 0; i < spy.count(); ++i)
        result.append(qvariant_cast<FlashProgress>(spy.at(i).at(0)));
    return result;
}

QList<LogEntry> collectedLogs(const QSignalSpy& spy)
{
    QList<LogEntry> result;
    for (int i = 0; i < spy.count(); ++i)
        result.append(qvariant_cast<LogEntry>(spy.at(i).at(0)));
    return result;
}

bool logsContain(const QList<LogEntry>& logs, const QString& needle)
{
    for (const LogEntry& entry : logs) {
        if (entry.message.contains(needle))
            return true;
    }
    return false;
}

} // namespace

class TestFlashEngine : public QObject {
    Q_OBJECT

private slots:
    void registryCreatesBackends();
    void successfulRunEmitsOrderedSignals();
    void rejectsInvalidRequests();
    void rejectsConcurrentStartAndRunsSequentially();
    void backendFailureIsReportedAsFailedResult();
    void cancellationDuringWrite();
    void cancellationDuringErase();
    void waitForFinishedBlocksUntilWorkerDone();
    void destructorWhileRunningCancelsCleanly();
    void restartFromFinishedSlot();
};

void TestFlashEngine::registryCreatesBackends()
{
    QCOMPARE(BackendRegistry::allKeys(),
             QStringList({QStringLiteral("simulator"), QStringLiteral("stm32"), QStringLiteral("stk500"),
                          QStringLiteral("uf2"), QStringLiteral("openocd")}));

    const QList<BackendKind> kinds = {
        BackendKind::Simulator, BackendKind::Stm32Serial, BackendKind::Stk500Serial,
        BackendKind::Uf2, BackendKind::OpenOcd,
    };
    for (const BackendKind kind : kinds) {
        QString key = backendKindKey(kind);
        QVERIFY(BackendRegistry::allKeys().contains(key));
        BackendKind parsed = BackendKind::Simulator;
        QVERIFY(backendKindFromKey(key, &parsed));
        QCOMPARE(parsed, kind);

        const std::unique_ptr<FlashBackend> backend = BackendRegistry::create(kind);
        QVERIFY(backend != nullptr);
        QCOMPARE(backend->kind(), kind);

        const BackendCapabilities expected = backendCapabilities(kind);
        const BackendCapabilities fromRegistry = BackendRegistry::capabilities(kind);
        const BackendCapabilities fromBackend = backend->capabilities();
        QCOMPARE(fromRegistry.erase, expected.erase);
        QCOMPARE(fromRegistry.verify, expected.verify);
        QCOMPARE(fromRegistry.reset, expected.reset);
        QCOMPARE(fromRegistry.rawAddress, expected.rawAddress);
        QCOMPARE(fromRegistry.requiresUf2, expected.requiresUf2);
        QCOMPARE(fromBackend.erase, expected.erase);
        QCOMPARE(fromBackend.verify, expected.verify);
        QCOMPARE(fromBackend.reset, expected.reset);
    }

    const FirmwareImage raw = makeImage(1024);
    const FirmwareImage elf = makeImage(1024, FirmwareFormat::Elf);
    const FirmwareImage invalid;
    QVERIFY(BackendRegistry::supportsImage(BackendKind::Simulator, raw));
    QVERIFY(BackendRegistry::supportsImage(BackendKind::OpenOcd, elf));
    QVERIFY(!BackendRegistry::supportsImage(BackendKind::Uf2, raw));
    QVERIFY(!BackendRegistry::supportsImage(BackendKind::Simulator, invalid));

    QString reason;
    QVERIFY(!BackendRegistry::supportsImage(BackendKind::Uf2, raw, &reason));
    QVERIFY(!reason.isEmpty());

    QVERIFY(BackendRegistry::create(static_cast<BackendKind>(42)) == nullptr);
}

void TestFlashEngine::successfulRunEmitsOrderedSignals()
{
    FlashEngine engine;
    const QThread* const ownerThread = QThread::currentThread();
    QStringList events;
    bool allSignalsOnOwnerThread = true;

    QSignalSpy startedSpy(&engine, &FlashEngine::started);
    QSignalSpy progressSpy(&engine, &FlashEngine::progress);
    QSignalSpy logSpy(&engine, &FlashEngine::log);
    QSignalSpy finishedSpy(&engine, &FlashEngine::finished);
    QSignalSpy runningSpy(&engine, &FlashEngine::runningChanged);

    QObject::connect(&engine, &FlashEngine::started, &engine, [&]() {
        events.append(QStringLiteral("started"));
        if (QThread::currentThread() != ownerThread)
            allSignalsOnOwnerThread = false;
    });
    QObject::connect(&engine, &FlashEngine::progress, &engine, [&](const FlashProgress&) {
        events.append(QStringLiteral("progress"));
        if (QThread::currentThread() != ownerThread)
            allSignalsOnOwnerThread = false;
    });
    QObject::connect(&engine, &FlashEngine::log, &engine, [&](const LogEntry&) {
        events.append(QStringLiteral("log"));
        if (QThread::currentThread() != ownerThread)
            allSignalsOnOwnerThread = false;
    });
    QObject::connect(&engine, &FlashEngine::finished, &engine, [&](const FlashResult&) {
        events.append(QStringLiteral("finished"));
        if (QThread::currentThread() != ownerThread)
            allSignalsOnOwnerThread = false;
    });
    QObject::connect(&engine, &FlashEngine::runningChanged, &engine, [&]() {
        events.append(QStringLiteral("runningChanged"));
        if (QThread::currentThread() != ownerThread)
            allSignalsOnOwnerThread = false;
    });

    const quint64 payload = 32 * 1024;
    const FlashRequest request = makeSimulatorRequest(payload, fullOptions(100000));

    QVERIFY(engine.start(request));
    QVERIFY(engine.isRunning());
    QCOMPARE(startedSpy.count(), 1);
    QCOMPARE(runningSpy.count(), 1);
    QCOMPARE(events.size(), 2);
    QCOMPARE(events.at(0), QStringLiteral("started"));
    QCOMPARE(events.at(1), QStringLiteral("runningChanged"));

    QVERIFY(waitForSpy(finishedSpy, 1, 5000));
    QVERIFY(!engine.isRunning());
    QCOMPARE(finishedSpy.count(), 1);
    QCOMPARE(startedSpy.count(), 1);
    QCOMPARE(runningSpy.count(), 2);
    QVERIFY(progressSpy.count() > 0);
    QVERIFY(logSpy.count() > 0);
    QVERIFY(allSignalsOnOwnerThread);

    // `finished` is emitted before the final `runningChanged`; nothing is
    // forwarded after the result.
    QCOMPARE(events.last(), QStringLiteral("runningChanged"));
    QCOMPARE(events.at(events.size() - 2), QStringLiteral("finished"));
    const qsizetype finishedIndex = events.indexOf(QStringLiteral("finished"));
    for (qsizetype i = finishedIndex + 1; i < events.size(); ++i)
        QCOMPARE(events.at(i), QStringLiteral("runningChanged"));
    QCOMPARE(events.first(), QStringLiteral("started"));

    const FlashResult result = qvariant_cast<FlashResult>(finishedSpy.at(0).at(0));
    QVERIFY(result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.isEmpty());
    QVERIFY(!result.summary.isEmpty());
    QCOMPARE(result.bytesWritten, payload);
    QCOMPARE(result.bytesVerified, payload);
    QVERIFY(result.elapsedMs > 0);

    const QList<FlashProgress> progress = collectedProgress(progressSpy);
    QVERIFY(overallIsMonotonic(progress));
    QCOMPARE(progress.first().phase, FlashPhase::Preparing);
    QCOMPARE(progress.last().phase, FlashPhase::Completed);
    QCOMPARE(progress.last().overallFraction, 1.0);
    QCOMPARE(progress.last().bytesDone, payload);
    QCOMPARE(progress.last().bytesTotal, payload);

    const QList<LogEntry> logs = collectedLogs(logSpy);
    for (const LogEntry& entry : logs) {
        QVERIFY(!entry.message.isEmpty());
        QVERIFY(entry.timestampMs > 0);
    }
    QVERIFY(logsContain(logs, QStringLiteral("Erasing virtual flash.")));
    QVERIFY(logsContain(logs, QStringLiteral("Writing 32768 bytes to virtual flash.")));
    QVERIFY(logsContain(logs, QStringLiteral("Verification passed.")));
    QVERIFY(logsContain(logs, QStringLiteral("Virtual target programmed successfully.")));
    bool sawSuccessLog = false;
    for (const LogEntry& entry : logs) {
        if (entry.message.contains(QStringLiteral("Virtual target programmed successfully.")))
            sawSuccessLog = entry.level == LogLevel::Success;
    }
    QVERIFY(sawSuccessLog);
}

void TestFlashEngine::rejectsInvalidRequests()
{
    FlashEngine engine;
    QSignalSpy startedSpy(&engine, &FlashEngine::started);
    QSignalSpy progressSpy(&engine, &FlashEngine::progress);
    QSignalSpy logSpy(&engine, &FlashEngine::log);
    QSignalSpy finishedSpy(&engine, &FlashEngine::finished);
    QSignalSpy runningSpy(&engine, &FlashEngine::runningChanged);

    {
        // No image.
        FlashRequest request = makeSimulatorRequest(1024, fastOptions());
        request.image = FirmwareImage();
        QVERIFY(!engine.start(request));
        QVERIFY(!engine.isRunning());
    }
    {
        // Unknown backend kind.
        FlashRequest request = makeSimulatorRequest(1024, fastOptions());
        request.backend = static_cast<BackendKind>(42);
        QVERIFY(!engine.start(request));
        QVERIFY(!engine.isRunning());
    }

    QTest::qWait(50);
    QCOMPARE(startedSpy.count(), 0);
    QCOMPARE(progressSpy.count(), 0);
    QCOMPARE(logSpy.count(), 0);
    QCOMPARE(finishedSpy.count(), 0);
    QCOMPARE(runningSpy.count(), 0);
    QVERIFY(!engine.isRunning());
}

void TestFlashEngine::rejectsConcurrentStartAndRunsSequentially()
{
    FlashEngine engine;
    QSignalSpy startedSpy(&engine, &FlashEngine::started);
    QSignalSpy finishedSpy(&engine, &FlashEngine::finished);
    QSignalSpy runningSpy(&engine, &FlashEngine::runningChanged);

    const FlashRequest first = makeSimulatorRequest(16 * 1024, fastOptions());
    QVERIFY(engine.start(first));
    QVERIFY(engine.isRunning());

    // A second start while the first job is active is rejected without signals.
    const FlashRequest second = makeSimulatorRequest(8 * 1024, fastOptions());
    QVERIFY(!engine.start(second));
    QCOMPARE(startedSpy.count(), 1);

    QVERIFY(waitForSpy(finishedSpy, 1, 5000));
    QVERIFY(!engine.isRunning());
    FlashResult result = qvariant_cast<FlashResult>(finishedSpy.at(0).at(0));
    QVERIFY(result.success);
    QCOMPARE(result.bytesWritten, quint64(16 * 1024));

    // The engine can be reused once the previous job has completed.
    QVERIFY(engine.start(second));
    QVERIFY(engine.isRunning());
    QCOMPARE(startedSpy.count(), 2);
    QVERIFY(waitForSpy(finishedSpy, 2, 5000));
    QVERIFY(!engine.isRunning());
    result = qvariant_cast<FlashResult>(finishedSpy.at(1).at(0));
    QVERIFY(result.success);
    QCOMPARE(result.bytesWritten, quint64(8 * 1024));

    // Cancelling while idle is a no-op and must not poison the next job.
    engine.cancel();
    QTest::qWait(20);
    QVERIFY(!engine.isRunning());
    QVERIFY(engine.start(first));
    QVERIFY(waitForSpy(finishedSpy, 3, 5000));
    result = qvariant_cast<FlashResult>(finishedSpy.at(2).at(0));
    QVERIFY(result.success);
    QVERIFY(!result.cancelled);
    QCOMPARE(result.bytesWritten, quint64(16 * 1024));
    QCOMPARE(startedSpy.count(), 3);
    QCOMPARE(runningSpy.count(), 6);
}

void TestFlashEngine::backendFailureIsReportedAsFailedResult()
{
    FlashEngine engine;
    QSignalSpy startedSpy(&engine, &FlashEngine::started);
    QSignalSpy progressSpy(&engine, &FlashEngine::progress);
    QSignalSpy logSpy(&engine, &FlashEngine::log);
    QSignalSpy finishedSpy(&engine, &FlashEngine::finished);
    QSignalSpy runningSpy(&engine, &FlashEngine::runningChanged);

    FlashRequest request = makeSimulatorRequest(1024, fastOptions());
    request.backend = BackendKind::Uf2;
    request.device.volumePath.clear(); // no mounted volume
    request.image = makeImage(1024);   // Raw image: not accepted by the UF2 backend

    QVERIFY(engine.start(request));
    QVERIFY(waitForSpy(finishedSpy, 1, 3000));
    QVERIFY(!engine.isRunning());
    QCOMPARE(startedSpy.count(), 1);
    QCOMPARE(runningSpy.count(), 2);

    const FlashResult result = qvariant_cast<FlashResult>(finishedSpy.at(0).at(0));
    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(!result.error.isEmpty());
    QVERIFY(result.bytesWritten == 0);

    const QList<FlashProgress> progress = collectedProgress(progressSpy);
    QVERIFY(!progress.isEmpty());
    QCOMPARE(progress.last().phase, FlashPhase::Failed);

    const QList<LogEntry> logs = collectedLogs(logSpy);
    QVERIFY(!logs.isEmpty());
    QVERIFY(logs.last().level == LogLevel::Error);
    QVERIFY(logs.last().message.contains(result.error));
}

void TestFlashEngine::cancellationDuringWrite()
{
    FlashEngine engine;
    QSignalSpy startedSpy(&engine, &FlashEngine::started);
    QSignalSpy progressSpy(&engine, &FlashEngine::progress);
    QSignalSpy logSpy(&engine, &FlashEngine::log);
    QSignalSpy finishedSpy(&engine, &FlashEngine::finished);
    QSignalSpy runningSpy(&engine, &FlashEngine::runningChanged);

    bool cancelIssued = false;
    QElapsedTimer cancelTimer;
    QObject::connect(&engine, &FlashEngine::progress, &engine, [&](const FlashProgress& value) {
        if (!cancelIssued && value.phase == FlashPhase::Writing && value.bytesDone > 0) {
            cancelIssued = true;
            cancelTimer.start();
            engine.cancel();
        }
    });

    const quint64 payload = 256 * 1024;
    const FlashRequest request = makeSimulatorRequest(payload, fullOptions(20));

    QElapsedTimer wall;
    wall.start();
    QVERIFY(engine.start(request));
    QVERIFY(waitForSpy(finishedSpy, 1, 5000));
    const qint64 elapsed = wall.elapsed();

    QVERIFY(cancelIssued);
    QVERIFY2(cancelTimer.elapsed() < 500, qPrintable(QStringLiteral("cancel took %1 ms").arg(cancelTimer.elapsed())));
    QVERIFY2(elapsed < 2500, qPrintable(QStringLiteral("elapsed %1 ms").arg(elapsed)));
    QVERIFY(!engine.isRunning());
    QCOMPARE(startedSpy.count(), 1);
    QCOMPARE(runningSpy.count(), 2);

    const FlashResult result = qvariant_cast<FlashResult>(finishedSpy.at(0).at(0));
    QVERIFY(result.cancelled);
    QVERIFY(!result.success);
    QVERIFY(result.error.isEmpty());
    QVERIFY(!result.summary.isEmpty());
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(result.bytesVerified, quint64(0));

    const QList<FlashProgress> progress = collectedProgress(progressSpy);
    QVERIFY(overallIsMonotonic(progress));
    QVERIFY(progress.last().phase == FlashPhase::Cancelled);
    QCOMPARE(progress.last().etaSeconds, -1);
    QVERIFY(progress.last().overallFraction < 0.5);

    const QList<LogEntry> logs = collectedLogs(logSpy);
    QVERIFY(logsContain(logs, QStringLiteral("Transfer cancelled.")));
    QVERIFY(!logsContain(logs, QStringLiteral("Virtual target programmed successfully.")));
}

void TestFlashEngine::cancellationDuringErase()
{
    FlashEngine engine;
    QSignalSpy progressSpy(&engine, &FlashEngine::progress);
    QSignalSpy finishedSpy(&engine, &FlashEngine::finished);

    bool cancelIssued = false;
    QElapsedTimer cancelTimer;
    QObject::connect(&engine, &FlashEngine::progress, &engine, [&](const FlashProgress& value) {
        if (!cancelIssued && value.phase == FlashPhase::Erasing) {
            cancelIssued = true;
            cancelTimer.start();
            engine.cancel();
        }
    });

    const FlashRequest request = makeSimulatorRequest(256 * 1024, fullOptions(20));
    QElapsedTimer wall;
    wall.start();
    QVERIFY(engine.start(request));
    QVERIFY(waitForSpy(finishedSpy, 1, 5000));
    const qint64 elapsed = wall.elapsed();

    QVERIFY(cancelIssued);
    QVERIFY2(cancelTimer.elapsed() < 500, qPrintable(QStringLiteral("cancel took %1 ms").arg(cancelTimer.elapsed())));
    QVERIFY2(elapsed < 1500, qPrintable(QStringLiteral("elapsed %1 ms").arg(elapsed)));
    QVERIFY(!engine.isRunning());

    const FlashResult result = qvariant_cast<FlashResult>(finishedSpy.at(0).at(0));
    QVERIFY(result.cancelled);
    QVERIFY(!result.success);
    QVERIFY(result.error.isEmpty());

    const QList<FlashProgress> progress = collectedProgress(progressSpy);
    QVERIFY(overallIsMonotonic(progress));
    QVERIFY(progress.last().phase == FlashPhase::Cancelled);
    QVERIFY(progress.last().overallFraction < 0.2);
}

void TestFlashEngine::waitForFinishedBlocksUntilWorkerDone()
{
    FlashEngine engine;
    QSignalSpy finishedSpy(&engine, &FlashEngine::finished);

    const quint64 payload = 24 * 1024;
    QVERIFY(engine.start(makeSimulatorRequest(payload, fullOptions(100000))));
    QVERIFY(engine.isRunning());

    QElapsedTimer timer;
    timer.start();
    engine.waitForFinished();
    const qint64 blockedMs = timer.elapsed();
    QVERIFY2(blockedMs >= 100, qPrintable(QStringLiteral("blocked %1 ms").arg(blockedMs)));
    QVERIFY2(blockedMs < 3000, qPrintable(QStringLiteral("blocked %1 ms").arg(blockedMs)));

    // The result is delivered through the event loop after the worker exits.
    QVERIFY(waitForSpy(finishedSpy, 1, 2000));
    QVERIFY(!engine.isRunning());
    const FlashResult result = qvariant_cast<FlashResult>(finishedSpy.at(0).at(0));
    QVERIFY(result.success);
    QCOMPARE(result.bytesWritten, payload);
    QCOMPARE(result.bytesVerified, payload);

    // Calling it again when idle is harmless.
    engine.waitForFinished();
    QVERIFY(!engine.isRunning());
}

void TestFlashEngine::destructorWhileRunningCancelsCleanly()
{
    QSignalSpy* finishedSpy = nullptr;
    QElapsedTimer destroyTimer;
    {
        auto engine = std::make_unique<FlashEngine>();
        finishedSpy = new QSignalSpy(engine.get(), &FlashEngine::finished);
        QVERIFY(engine->start(makeSimulatorRequest(256 * 1024, fullOptions(20))));
        QVERIFY(engine->isRunning());

        destroyTimer.start();
        engine.reset();
        QVERIFY2(destroyTimer.elapsed() < 2000,
                 qPrintable(QStringLiteral("destructor took %1 ms").arg(destroyTimer.elapsed())));
    }
    // The destructor joins and cleans up without emitting a terminal signal.
    QTest::qWait(50);
    QCOMPARE(finishedSpy->count(), 0);
    delete finishedSpy;
}

void TestFlashEngine::restartFromFinishedSlot()
{
    FlashEngine engine;
    QSignalSpy startedSpy(&engine, &FlashEngine::started);
    QSignalSpy finishedSpy(&engine, &FlashEngine::finished);

    FlashRequest second = makeSimulatorRequest(8 * 1024, fastOptions());
    bool restartAccepted = false;
    bool runningDuringFinished = true;
    bool restartAttempted = false;

    QObject::connect(&engine, &FlashEngine::finished, &engine, [&](const FlashResult&) {
        if (restartAttempted)
            return;
        restartAttempted = true;
        // The engine must already report idle while finished() is being emitted,
        // and must accept a fresh job from the slot.
        runningDuringFinished = engine.isRunning();
        restartAccepted = engine.start(second);
    });

    QVERIFY(engine.start(makeSimulatorRequest(16 * 1024, fastOptions())));
    QVERIFY(waitForSpy(finishedSpy, 2, 5000));
    QVERIFY(restartAttempted);
    QVERIFY(!runningDuringFinished);
    QVERIFY(restartAccepted);
    QVERIFY(!engine.isRunning());
    QCOMPARE(startedSpy.count(), 2);
    QCOMPARE(finishedSpy.count(), 2);

    const FlashResult firstResult = qvariant_cast<FlashResult>(finishedSpy.at(0).at(0));
    const FlashResult secondResult = qvariant_cast<FlashResult>(finishedSpy.at(1).at(0));
    QVERIFY(firstResult.success);
    QVERIFY(secondResult.success);
    QCOMPARE(firstResult.bytesWritten, quint64(16 * 1024));
    QCOMPARE(secondResult.bytesWritten, quint64(8 * 1024));
}

QTEST_GUILESS_MAIN(TestFlashEngine)
#include "tst_flashengine.moc"
