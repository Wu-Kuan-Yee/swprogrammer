// SPDX-License-Identifier: MIT
#include "core/backends/uf2backend.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QThread>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>

#if defined(Q_OS_UNIX) && !defined(Q_OS_WASM)
#include <unistd.h>
#endif

namespace swp {

namespace {

constexpr qint64 kMaxInfoBytes = 64 * 1024;
constexpr qint64 kChunkSize = 64 * 1024;
constexpr qint64 kProgressIntervalMs = 33; // at most ~30 progress updates per second
constexpr qint64 kChunkPauseMs = 5;        // keeps host-side copies close to that update rate
constexpr qint64 kRebootWaitMs = 200;
constexpr qint64 kRebootPollMs = 10;

// Overall progress is based on bytes written, with thin slices reserved for
// preparation and the post-copy reboot wait.
constexpr double kPreparingWeight = 0.05;
constexpr double kWritingWeight = 0.90;
constexpr double kResettingWeight = 0.05;

constexpr int kMaxCollisionSuffix = 99;
constexpr int kMaxStemLength = 100;
constexpr int kMaxLogLineLength = 200;

bool isAsciiAlnum(QChar ch)
{
    const ushort code = ch.unicode();
    return (code >= 'A' && code <= 'Z')
        || (code >= 'a' && code <= 'z')
        || (code >= '0' && code <= '9');
}

// Derives a file name that is safe on FAT-family bootloader volumes: ASCII
// letters, digits, '.', '_' and '-' only, no path separators, a bounded length,
// and always the ".uf2" extension. Falls back to "firmware.uf2" when the source
// name cannot be used.
QString sanitizedUf2FileName(const QString& sourcePath)
{
    const QString base = QFileInfo(sourcePath).fileName();
    if (base.isEmpty() || !base.endsWith(QStringLiteral(".uf2"), Qt::CaseInsensitive))
        return QStringLiteral("firmware.uf2");

    const QString stem = base.left(base.size() - 4);
    QString safe;
    safe.reserve(stem.size());
    for (const QChar ch : stem) {
        const ushort code = ch.unicode();
        if (isAsciiAlnum(ch) || code == '.' || code == '_' || code == '-') {
            safe.append(ch);
        } else if (!safe.isEmpty() && !safe.endsWith('_')) {
            // Collapse runs of unsupported characters into a single separator.
            safe.append('_');
        }
    }

    // Drop leading/trailing punctuation so the name stays visible and tidy.
    while (!safe.isEmpty() && (safe.front() == '.' || safe.front() == '_' || safe.front() == '-'))
        safe.remove(0, 1);
    while (!safe.isEmpty() && (safe.back() == '.' || safe.back() == '_' || safe.back() == '-'))
        safe.chop(1);

    if (safe.size() > kMaxStemLength) {
        safe.truncate(kMaxStemLength);
        while (!safe.isEmpty() && (safe.back() == '.' || safe.back() == '_' || safe.back() == '-'))
            safe.chop(1);
    }

    bool hasAlnum = false;
    for (const QChar ch : safe) {
        if (isAsciiAlnum(ch)) {
            hasAlnum = true;
            break;
        }
    }
    if (!hasAlnum)
        return QStringLiteral("firmware.uf2");

    return safe + QStringLiteral(".uf2");
}

// Returns a free path inside `volumePath` for `fileName`, adding "_1".."_99" to
// the stem when a file with that name already exists. Empty when every
// candidate is taken.
QString uniqueUf2Destination(const QString& volumePath, const QString& fileName)
{
    const QDir dir(volumePath);
    const QString first = dir.filePath(fileName);
    if (!QFileInfo::exists(first))
        return first;

    const QString stem = fileName.left(fileName.size() - 4);
    for (int suffix = 1; suffix <= kMaxCollisionSuffix; ++suffix) {
        const QString candidate = QStringLiteral("%1_%2.uf2").arg(stem).arg(suffix);
        const QString path = dir.filePath(candidate);
        if (!QFileInfo::exists(path))
            return path;
    }
    return {};
}

bool flushAndSync(QFile& file, QString* errorText)
{
    if (!file.flush()) {
        if (errorText)
            *errorText = file.errorString();
        return false;
    }
#if defined(Q_OS_UNIX) && !defined(Q_OS_WASM)
    // Qt's QFile::flush() only drains the C library buffer; fsync() is what
    // makes the copy durable before the bootloader reads the file.
    const int fd = static_cast<int>(file.handle());
    if (fd >= 0 && ::fsync(fd) != 0) {
        const int error = errno;
        if (error != EINVAL && error != ENOTSUP && error != ENOSYS) {
            if (errorText)
                *errorText = QString::fromLocal8Bit(std::strerror(error));
            return false;
        }
    }
#elif defined(Q_OS_WIN)
    // QFile::flush() flushes native Windows handles; no descriptor sync exists.
#endif
    return true;
}

QString shortForLog(const QString& value)
{
    if (value.size() <= kMaxLogLineLength)
        return value;
    return value.left(kMaxLogLineLength) + QStringLiteral("...");
}

} // namespace

BackendCapabilities Uf2Backend::capabilities() const
{
    return backendCapabilities(BackendKind::Uf2);
}

bool Uf2Backend::supportsImage(const FirmwareImage& image, QString* reason) const
{
    if (!image.isValid()) {
        if (reason)
            *reason = QCoreApplication::translate("Backends", "The firmware image is not valid.");
        return false;
    }
    if (image.format != FirmwareFormat::Uf2) {
        if (reason)
            *reason = QCoreApplication::translate("Backends", "The selected target only accepts UF2 images.");
        return false;
    }
    if (image.sourceData.isEmpty()) {
        if (reason)
            *reason = QCoreApplication::translate("Backends", "The UF2 image does not contain any data.");
        return false;
    }
    return true;
}

bool Uf2Backend::readVolumeInfo(const QString& volumePath, QString* boardId, QString* model)
{
    if (boardId)
        boardId->clear();
    if (model)
        model->clear();

    const QString root = volumePath.trimmed();
    if (root.isEmpty())
        return false;

    const QFileInfo rootInfo(root);
    if (!rootInfo.exists() || !rootInfo.isDir())
        return false;

    const QDir dir(root);
    // Match the exact name ourselves; macOS and Windows file systems are
    // usually case-insensitive and would otherwise accept differently cased
    // files that a UF2 bootloader would not recognise.
    const QStringList entries = dir.entryList(
        QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::NoSort);
    if (!entries.contains(QStringLiteral("INFO_UF2.TXT")))
        return false;

    const QString infoPath = dir.filePath(QStringLiteral("INFO_UF2.TXT"));
    const QFileInfo infoFile(infoPath);
    if (!infoFile.exists() || !infoFile.isFile())
        return false;

    QFile file(infoPath);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray data = file.read(kMaxInfoBytes);
    const bool readFailed = data.isEmpty() && file.error() != QFileDevice::NoError;
    file.close();
    if (readFailed)
        return false;

    QString foundBoardId;
    QString foundModel;
    const QList<QByteArray> lines = data.split('\n');
    for (const QByteArray& rawLine : lines) {
        const QString line = QString::fromUtf8(rawLine).trimmed();
        if (line.isEmpty())
            continue;
        const qsizetype colon = line.indexOf(QLatin1Char(':'));
        if (colon <= 0)
            continue;
        const QString key = line.left(colon).trimmed();
        const QString value = line.mid(colon + 1).trimmed();
        if (value.isEmpty())
            continue;
        if (key.compare(QStringLiteral("Board-ID"), Qt::CaseInsensitive) == 0) {
            if (foundBoardId.isEmpty())
                foundBoardId = value;
        } else if (key.compare(QStringLiteral("Model"), Qt::CaseInsensitive) == 0) {
            if (foundModel.isEmpty())
                foundModel = value;
        }
    }

    if (boardId)
        *boardId = foundBoardId;
    if (model)
        *model = foundModel;
    return true;
}

FlashResult Uf2Backend::flash(const FlashContext& context)
{
    QElapsedTimer runTimer;
    runTimer.start();

    FlashResult result;
    const FirmwareImage& image = context.image;
    const QByteArray& sourceData = image.sourceData;
    const qint64 total = static_cast<qint64>(sourceData.size());
    const quint64 totalBytes = static_cast<quint64>(qMax<qint64>(0, total));

    qint64 lastEmitMs = -1000;
    double lastOverall = 0.0;
    double lastSpeed = 0.0;

    auto emitCancelled = [&](quint64 bytesDone) {
        FlashProgress progress;
        progress.phase = FlashPhase::Cancelled;
        progress.overallFraction = std::clamp(lastOverall, 0.0, 1.0);
        progress.phaseFraction = 0.0;
        progress.bytesDone = qMin(bytesDone, totalBytes);
        progress.bytesTotal = totalBytes;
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

    auto emitFailed = [&](const QString& message, quint64 bytesDone) {
        FlashProgress progress;
        progress.phase = FlashPhase::Failed;
        progress.overallFraction = std::clamp(lastOverall, 0.0, 1.0);
        progress.phaseFraction = 0.0;
        progress.bytesDone = qMin(bytesDone, totalBytes);
        progress.bytesTotal = totalBytes;
        progress.bytesPerSecond = lastSpeed;
        progress.etaSeconds = -1;
        progress.indeterminate = false;
        context.reportProgress(progress);
        context.reportLog(LogLevel::Error, shortForLog(message));
        FlashResult failed;
        failed.error = message;
        failed.elapsedMs = runTimer.elapsed();
        return failed;
    };

    auto emitProgress = [&](FlashPhase phase, double phaseFraction, double overall,
                            quint64 bytesDone, double speed, qint64 eta, bool force, bool terminal) {
        const qint64 now = runTimer.elapsed();
        if (!force && now - lastEmitMs < kProgressIntervalMs)
            return;

        FlashProgress progress;
        progress.phase = phase;
        progress.phaseFraction = std::clamp(phaseFraction, 0.0, 1.0);
        progress.overallFraction = std::clamp(std::max(overall, lastOverall), 0.0, 1.0);
        progress.bytesDone = qMin(bytesDone, totalBytes);
        progress.bytesTotal = totalBytes;
        progress.bytesPerSecond = speed;
        progress.etaSeconds = terminal ? 0 : eta;
        progress.indeterminate = false;

        lastOverall = progress.overallFraction;
        lastEmitMs = now;
        context.reportProgress(progress);
    };

    if (context.cancellationRequested())
        return emitCancelled(0);

    QString reason;
    if (!supportsImage(image, &reason)) {
        if (reason.isEmpty())
            reason = QCoreApplication::translate("Backends", "The firmware image is not valid.");
        return emitFailed(reason, 0);
    }

    // Volume ---------------------------------------------------------------
    const QString volumePath = context.device.volumePath.trimmed();
    if (volumePath.isEmpty())
        return emitFailed(QCoreApplication::translate("Backends", "No UF2 volume is selected."), 0);
    const QFileInfo volumeInfo(volumePath);
    if (!volumeInfo.exists() || !volumeInfo.isDir())
        return emitFailed(QCoreApplication::translate("Backends", "The UF2 volume is not available. Reconnect the device in bootloader mode."), 0);

    QString boardId;
    QString model;
    if (!readVolumeInfo(volumePath, &boardId, &model)) {
        return emitFailed(QCoreApplication::translate("Backends", "INFO_UF2.TXT was not found on the selected volume. Make sure the device is in UF2 bootloader mode."), 0);
    }

    // Preparation ----------------------------------------------------------
    context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Preparing UF2 volume at %1.").arg(shortForLog(volumePath)));
    if (!boardId.isEmpty())
        context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "UF2 bootloader detected: %1.").arg(shortForLog(boardId)));

    FlashProgress preparing;
    preparing.phase = FlashPhase::Preparing;
    preparing.overallFraction = 0.0;
    preparing.phaseFraction = 0.0;
    preparing.bytesDone = 0;
    preparing.bytesTotal = totalBytes;
    preparing.etaSeconds = -1;
    preparing.indeterminate = false;
    lastEmitMs = runTimer.elapsed();
    context.reportProgress(preparing);

    // Destination ----------------------------------------------------------
    const QString baseName = sanitizedUf2FileName(image.sourcePath);
    if (baseName.isEmpty() || baseName.contains(QLatin1Char('/')) || baseName.contains(QLatin1Char('\\'))
        || baseName == QStringLiteral(".") || baseName == QStringLiteral("..")) {
        return emitFailed(QCoreApplication::translate("Backends", "The firmware file name could not be used on the UF2 volume."), 0);
    }

    const QString destination = uniqueUf2Destination(volumePath, baseName);
    if (destination.isEmpty()) {
        return emitFailed(QCoreApplication::translate("Backends", "The UF2 volume already contains too many files with the same name. Remove some files and try again."), 0);
    }
    const QString destinationName = QFileInfo(destination).fileName();

    // A cancellation that arrives while the volume is being inspected must not
    // leave a file behind, so check once more before creating anything.
    if (context.cancellationRequested())
        return emitCancelled(0);

    QFile file(destination);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        const QString errorText = file.errorString();
        return emitFailed(QCoreApplication::translate("Backends", "Could not create %1 on the UF2 volume: %2").arg(destinationName, errorText), 0);
    }

    qint64 writtenOffset = 0;

    auto removePartialFile = [&]() {
        file.close();
        const bool removed = QFile::remove(destination);
        if (removed)
            context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Removed the partial file from the UF2 volume."));
    };

    auto failWrite = [&](const QString& errorText) {
        removePartialFile();
        const bool volumePresent = QFileInfo(volumePath).isDir();
        QString message;
        if (!volumePresent) {
            message = QCoreApplication::translate("Backends", "The UF2 volume disconnected during the copy. Reconnect the device in bootloader mode and try again.");
        } else {
            message = QCoreApplication::translate("Backends", "Could not write %1 to the UF2 volume: %2")
                          .arg(destinationName, errorText.isEmpty() ? QCoreApplication::translate("Backends", "Unknown error") : errorText);
        }
        return emitFailed(message, static_cast<quint64>(qMax<qint64>(0, writtenOffset)));
    };

    // Writing --------------------------------------------------------------
    context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Writing %1 (%2 bytes) to the UF2 volume.").arg(destinationName).arg(totalBytes));
    lastOverall = kPreparingWeight;
    lastEmitMs = runTimer.elapsed();
    emitProgress(FlashPhase::Writing, 0.0, kPreparingWeight, 0, 0.0, -1, true, false);

    bool firstChunk = true;
    while (writtenOffset < total) {
        if (context.cancellationRequested()) {
            removePartialFile();
            return emitCancelled(static_cast<quint64>(writtenOffset));
        }

        const qint64 chunk = qMin<qint64>(kChunkSize, total - writtenOffset);
        const qint64 written = file.write(sourceData.constData() + writtenOffset, chunk);
        if (written != chunk) {
            const QString errorText = file.errorString();
            return failWrite(errorText);
        }
        writtenOffset += written;

        if (!file.flush()) {
            const QString errorText = file.errorString();
            return failWrite(errorText);
        }

        const bool done = writtenOffset >= total;
        const double elapsedSec = qMax(0.001, static_cast<double>(runTimer.elapsed()) / 1000.0);
        const double speed = static_cast<double>(writtenOffset) / elapsedSec;
        const double fraction = static_cast<double>(writtenOffset) / static_cast<double>(total);
        const double overall = kPreparingWeight + kWritingWeight * fraction;
        qint64 eta = -1;
        if (done) {
            eta = 0;
        } else if (speed > 0.0) {
            eta = static_cast<qint64>(std::ceil(
                static_cast<double>(total - writtenOffset) / speed));
        }
        lastSpeed = speed;
        emitProgress(FlashPhase::Writing, fraction, overall,
                     static_cast<quint64>(writtenOffset), speed, eta, firstChunk || done, false);
        firstChunk = false;

        if (!done) {
            // Pace host-side copies to roughly 30 updates per second and yield
            // regularly so cancellation is noticed promptly. Real USB volumes
            // are slower than this and spend no time in the pause.
            const qint64 sinceEmit = runTimer.elapsed() - lastEmitMs;
            if (sinceEmit < kProgressIntervalMs) {
                const qint64 pause = qMin<qint64>(kChunkPauseMs, kProgressIntervalMs - sinceEmit);
                if (pause > 0)
                    QThread::msleep(static_cast<unsigned long>(pause));
            }
        }
    }

    // Flush and close before waiting for the bootloader to take over. Once all
    // bytes are on the volume the transfer is complete; cancellation is no
    // longer meaningful from this point on.
    QString syncError;
    if (!flushAndSync(file, &syncError)) {
        return failWrite(syncError);
    }
    file.close();

    context.reportLog(LogLevel::Success, QCoreApplication::translate("Backends", "Firmware copied to the UF2 volume."));

    // Post-copy wait -------------------------------------------------------
    context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Waiting for the bootloader to reboot."));
    emitProgress(FlashPhase::Resetting, 0.0, kPreparingWeight + kWritingWeight,
                 totalBytes, lastSpeed, 0, true, false);

    QElapsedTimer waitTimer;
    waitTimer.start();
    bool volumeGone = false;
    while (waitTimer.elapsed() < kRebootWaitMs) {
        if (!QFileInfo(volumePath).isDir()) {
            volumeGone = true;
            break;
        }
        const qint64 remaining = kRebootWaitMs - waitTimer.elapsed();
        if (remaining <= 0)
            break;
        QThread::msleep(static_cast<unsigned long>(qMin<qint64>(kRebootPollMs, remaining)));
        const double waitFraction = std::clamp(
            static_cast<double>(waitTimer.elapsed()) / static_cast<double>(kRebootWaitMs), 0.0, 1.0);
        emitProgress(FlashPhase::Resetting, waitFraction,
                     kPreparingWeight + kWritingWeight + kResettingWeight * waitFraction,
                     totalBytes, lastSpeed, 0, false, false);
    }

    if (!volumeGone && !QFileInfo(volumePath).isDir())
        volumeGone = true;

    if (volumeGone) {
        context.reportLog(LogLevel::Success, QCoreApplication::translate("Backends", "The bootloader rebooted after receiving the firmware."));
    } else {
        context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "The bootloader will reboot when ready."));
    }

    emitProgress(FlashPhase::Resetting, 1.0, 1.0, totalBytes, lastSpeed, 0, true, false);
    emitProgress(FlashPhase::Completed, 1.0, 1.0, totalBytes, lastSpeed, 0, true, true);
    context.reportLog(LogLevel::Success, QCoreApplication::translate("Backends", "UF2 transfer completed successfully."));

    result.success = true;
    result.bytesWritten = totalBytes;
    result.bytesVerified = 0;
    result.summary = QCoreApplication::translate("Backends", "UF2 transfer completed successfully.");
    result.elapsedMs = runTimer.elapsed();
    return result;
}

} // namespace swp
