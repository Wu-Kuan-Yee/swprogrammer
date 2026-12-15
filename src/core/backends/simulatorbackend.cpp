// SPDX-License-Identifier: MIT
#include "core/backends/simulatorbackend.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <functional>

namespace swp {

namespace {

// Visual weights for the overall progress bar. They are normalized over the
// phases that are actually enabled for a request, so skipping a phase never
// leaves a hole in the bar.
constexpr double kEraseWeight = 15.0;
constexpr double kWriteWeight = 60.0;
constexpr double kVerifyWeight = 20.0;
constexpr double kResetWeight = 5.0;

// Fixed durations for the non-transfer phases and the verification rate. With
// the default throughput, a 256 KiB image takes roughly
// 0.30 s erase + 1.60 s write + 0.80 s verify + 0.15 s reset = 2.85 s.
constexpr double kEraseDurationMs = 300.0;
constexpr double kResetDurationMs = 150.0;
constexpr double kVerifyFactor = 0.5; // verification runs at twice the write rate

constexpr qint64 kProgressIntervalMs = 33; // at most ~30 progress updates per second
constexpr qint64 kTickMs = 10;             // cancellation polling granularity

constexpr int kDefaultSpeedKBps = 160;
constexpr int kMinSpeedKBps = 1;
constexpr int kMaxSpeedKBps = 4000000;

bool isValidFlashableImage(const FirmwareImage& image, QString* reason)
{
    if (!image.isValid()) {
        if (reason)
            *reason = QCoreApplication::translate("Backends", "The firmware image is not valid.");
        return false;
    }
    if (image.payloadSize() == 0) {
        if (reason)
            *reason = QCoreApplication::translate("Backends", "The firmware image does not contain any data.");
        return false;
    }
    return true;
}

} // namespace

BackendCapabilities SimulatorBackend::capabilities() const
{
    return backendCapabilities(BackendKind::Simulator);
}

bool SimulatorBackend::supportsImage(const FirmwareImage& image, QString* reason) const
{
    return isValidFlashableImage(image, reason);
}

FlashResult SimulatorBackend::flash(const FlashContext& context)
{
    QElapsedTimer runTimer;
    runTimer.start();

    FlashResult result;
    const FirmwareImage& image = context.image;
    const quint64 payload = image.payloadSize();

    double lastOverall = 0.0;
    quint64 lastBytesDone = 0;
    double lastSpeed = 0.0;

    auto emitCancelled = [&]() {
        FlashProgress progress;
        progress.phase = FlashPhase::Cancelled;
        progress.overallFraction = std::clamp(lastOverall, 0.0, 1.0);
        progress.phaseFraction = 0.0;
        progress.bytesDone = qMin(lastBytesDone, payload);
        progress.bytesTotal = payload;
        progress.bytesPerSecond = lastSpeed;
        progress.etaSeconds = -1;
        progress.indeterminate = false;
        context.reportProgress(progress);
        context.reportLog(LogLevel::Warning, QCoreApplication::translate("Backends", "Transfer cancelled."));
        FlashResult cancelled;
        cancelled.cancelled = true;
        cancelled.error.clear();
        cancelled.summary = QCoreApplication::translate("Backends", "Transfer cancelled.");
        cancelled.elapsedMs = runTimer.elapsed();
        return cancelled;
    };

    auto emitFailed = [&](const QString& message) {
        FlashProgress progress;
        progress.phase = FlashPhase::Failed;
        progress.overallFraction = std::clamp(lastOverall, 0.0, 1.0);
        progress.phaseFraction = 0.0;
        progress.bytesDone = 0;
        progress.bytesTotal = payload;
        progress.etaSeconds = -1;
        progress.indeterminate = false;
        context.reportProgress(progress);
        context.reportLog(LogLevel::Error, message);
        FlashResult failed;
        failed.error = message;
        failed.elapsedMs = runTimer.elapsed();
        return failed;
    };

    if (context.cancellationRequested())
        return emitCancelled();

    QString reason;
    if (!supportsImage(image, &reason)) {
        if (reason.isEmpty())
            reason = QCoreApplication::translate("Backends", "The firmware image is not valid.");
        return emitFailed(reason);
    }
    if (payload == 0)
        return emitFailed(QCoreApplication::translate("Backends", "The firmware image does not contain any data."));

    const bool eraseEnabled = context.options.erase;
    const bool verifyEnabled = context.options.verify;
    const bool resetEnabled = context.options.reset;

    int speedKBps = context.options.simulatorSpeedKBps;
    if (speedKBps <= 0)
        speedKBps = kDefaultSpeedKBps;
    speedKBps = qBound(kMinSpeedKBps, speedKBps, kMaxSpeedKBps);

    const double writeMs = static_cast<double>(payload) * 1000.0
        / (static_cast<double>(speedKBps) * 1024.0);
    const double verifyMs = verifyEnabled ? writeMs * kVerifyFactor : 0.0;
    const double eraseMs = eraseEnabled ? kEraseDurationMs : 0.0;
    const double resetMs = resetEnabled ? kResetDurationMs : 0.0;
    const double totalTimingMs = eraseMs + writeMs + verifyMs + resetMs;

    double totalWeight = kWriteWeight;
    if (eraseEnabled)
        totalWeight += kEraseWeight;
    if (verifyEnabled)
        totalWeight += kVerifyWeight;
    if (resetEnabled)
        totalWeight += kResetWeight;

    const double eraseWeight = eraseEnabled ? kEraseWeight / totalWeight : 0.0;
    const double writeWeight = kWriteWeight / totalWeight;
    const double verifyWeight = verifyEnabled ? kVerifyWeight / totalWeight : 0.0;
    const double resetWeight = resetEnabled ? kResetWeight / totalWeight : 0.0;

    // Throughput is derived from the amount of payload actually processed
    // (write bytes plus, when enabled, verification bytes) over wall-clock time.
    const double totalWorkBytes = static_cast<double>(payload) * (verifyEnabled ? 2.0 : 1.0);

    qint64 lastEmitMs = -1000;

    auto emitProgress = [&](FlashPhase phase, double phaseFraction, double overall,
                            quint64 bytesDone, double workDone, bool force, bool terminal) {
        const qint64 now = runTimer.elapsed();
        if (!force && now - lastEmitMs < kProgressIntervalMs)
            return;

        FlashProgress progress;
        progress.phase = phase;
        progress.phaseFraction = std::clamp(phaseFraction, 0.0, 1.0);
        progress.overallFraction = std::clamp(std::max(overall, lastOverall), 0.0, 1.0);
        progress.bytesDone = qMin(bytesDone, payload);
        progress.bytesTotal = payload;

        const double elapsedSec = static_cast<double>(now) / 1000.0;
        progress.bytesPerSecond = (elapsedSec > 0.0005 && workDone > 0.0)
            ? workDone / elapsedSec
            : 0.0;
        if (terminal) {
            progress.etaSeconds = 0;
        } else {
            const double remainingMs = totalTimingMs - static_cast<double>(now);
            progress.etaSeconds = remainingMs <= 0.0
                ? 0
                : static_cast<qint64>(std::ceil(remainingMs / 1000.0));
        }
        progress.indeterminate = false;

        lastOverall = progress.overallFraction;
        lastBytesDone = progress.bytesDone;
        lastSpeed = progress.bytesPerSecond;
        lastEmitMs = now;
        context.reportProgress(progress);
    };

    auto runPhase = [&](FlashPhase phase, double base, double weight, double durationMs,
                        const std::function<void(double, quint64&, double&)>& compute) -> bool {
        QElapsedTimer phaseTimer;
        phaseTimer.start();

        auto report = [&](double fraction, bool force) {
            fraction = std::clamp(fraction, 0.0, 1.0);
            quint64 bytesDone = 0;
            double workDone = 0.0;
            compute(fraction, bytesDone, workDone);
            emitProgress(phase, fraction, base + weight * fraction, bytesDone, workDone, force, false);
        };

        report(0.0, true);
        while (true) {
            if (context.cancellationRequested())
                return false;
            const double elapsed = static_cast<double>(phaseTimer.elapsed());
            if (elapsed >= durationMs)
                break;
            const qint64 remaining = static_cast<qint64>(std::ceil(durationMs - elapsed));
            const qint64 sleepMs = qBound<qint64>(1, remaining, kTickMs);
            QThread::msleep(static_cast<unsigned long>(sleepMs));
            report(static_cast<double>(phaseTimer.elapsed()) / durationMs, false);
        }
        if (context.cancellationRequested())
            return false;
        report(1.0, true);
        if (context.cancellationRequested())
            return false;
        return true;
    };

    context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Preparing virtual target (%1 bytes).").arg(payload));
    emitProgress(FlashPhase::Preparing, 0.0, 0.0, 0, 0.0, true, false);

    double base = 0.0;

    // Erase ---------------------------------------------------------------
    if (eraseEnabled) {
        context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Erasing virtual flash."));
        const bool completed = runPhase(FlashPhase::Erasing, base, eraseWeight, eraseMs,
            [](double, quint64& bytesDone, double& workDone) {
                bytesDone = 0;
                workDone = 0.0;
            });
        if (!completed)
            return emitCancelled();
        base += eraseWeight;
    } else {
        context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Erase skipped."));
    }

    // Write ---------------------------------------------------------------
    context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Writing %1 bytes to virtual flash.").arg(payload));
    {
        const bool completed = runPhase(FlashPhase::Writing, base, writeWeight, writeMs,
            [payload](double fraction, quint64& bytesDone, double& workDone) {
                bytesDone = static_cast<quint64>(
                    std::llround(static_cast<double>(payload) * fraction));
                if (bytesDone > payload)
                    bytesDone = payload;
                workDone = static_cast<double>(bytesDone);
            });
        if (!completed)
            return emitCancelled();
        base += writeWeight;
    }
    context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Write complete."));

    // Verify --------------------------------------------------------------
    if (verifyEnabled) {
        context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Verifying written data."));
        const bool completed = runPhase(FlashPhase::Verifying, base, verifyWeight, verifyMs,
            [payload](double fraction, quint64& bytesDone, double& workDone) {
                bytesDone = static_cast<quint64>(
                    std::llround(static_cast<double>(payload) * fraction));
                if (bytesDone > payload)
                    bytesDone = payload;
                workDone = static_cast<double>(payload) + static_cast<double>(bytesDone);
            });
        if (!completed)
            return emitCancelled();
        base += verifyWeight;
        result.bytesVerified = payload;
        context.reportLog(LogLevel::Success, QCoreApplication::translate("Backends", "Verification passed."));
    } else {
        context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Verification skipped."));
    }

    // Reset ---------------------------------------------------------------
    if (resetEnabled) {
        context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Resetting virtual target."));
        const bool completed = runPhase(FlashPhase::Resetting, base, resetWeight, resetMs,
            [payload, totalWorkBytes](double, quint64& bytesDone, double& workDone) {
                bytesDone = payload;
                workDone = totalWorkBytes;
            });
        if (!completed)
            return emitCancelled();
        base += resetWeight;
    } else {
        context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Reset skipped."));
    }

    // Complete ------------------------------------------------------------
    emitProgress(FlashPhase::Completed, 1.0, 1.0, payload, totalWorkBytes, true, true);
    context.reportLog(LogLevel::Success, QCoreApplication::translate("Backends", "Virtual target programmed successfully."));

    result.success = true;
    result.bytesWritten = payload;
    if (verifyEnabled)
        result.bytesVerified = payload;
    result.summary = QCoreApplication::translate("Backends", "Virtual target programmed successfully.");
    result.elapsedMs = runTimer.elapsed();
    return result;
}

} // namespace swp
