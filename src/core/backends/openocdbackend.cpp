// SPDX-License-Identifier: MIT
#include "core/backends/openocdbackend.h"

#include "core/devices/devicediscovery.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QtCore/qtconfigmacros.h>

#if QT_CONFIG(process)
#include <QProcess>
#include <QRegularExpression>
#include <QThread>
#endif

#include <algorithm>
#include <cmath>

namespace swp {

namespace {

#if QT_CONFIG(process)
constexpr qint64 kStartTimeoutMs = 5000;
constexpr qint64 kPollIntervalMs = 25;
constexpr qint64 kTerminateTimeoutMs = 500;
constexpr qint64 kKillWaitMs = 1000;
constexpr qint64 kProcessTimeoutMs = 10 * 60 * 1000; // hard safety limit
constexpr int kMaxBufferedLineBytes = 8192;
#endif
constexpr qint64 kProgressIntervalMs = 33;
constexpr int kMaxLogLineLength = 1000;

QString shortForLog(const QString& value)
{
    if (value.size() <= kMaxLogLineLength)
        return value;
    return value.left(kMaxLogLineLength - 3) + QStringLiteral("...");
}

#if QT_CONFIG(process)
// Strips ANSI colour sequences and control characters and bounds the length so
// arbitrary tool output cannot flood the log model or break QML text layout.
QString cleanupLine(const QString& raw)
{
    static const QRegularExpression ansi(QStringLiteral("\\x{001B}\\[[0-9;]*[A-Za-z]"));
    QString line = raw;
    line.remove(ansi);
    for (QChar& ch : line) {
        if (ch.category() == QChar::Other_Control && ch != QLatin1Char('\t'))
            ch = QLatin1Char(' ');
    }
    line = line.trimmed();
    if (line.size() > kMaxLogLineLength) {
        line.truncate(kMaxLogLineLength - 3);
        line.append(QStringLiteral("..."));
    }
    return line;
}

// Adapter and target config values are passed as separate argv entries (never
// through a shell), but they are kept to a conservative charset anyway: config
// names or paths with letters, digits, `/`, `\`, `.`, `_`, `-`, `+`, `:`, and
// internal spaces. Everything else, including shell metacharacters, quotes,
// semicolons and control characters, is rejected up front.
bool validateConfigPath(const QString& input, QString* cleaned, QString* error,
                        const QString& emptyMessage, const QString& invalidMessage)
{
    const QString trimmed = input.trimmed();
    if (trimmed.isEmpty()) {
        if (error)
            *error = emptyMessage;
        return false;
    }
    if (trimmed.size() > 1024) {
        if (error)
            *error = invalidMessage;
        return false;
    }
    for (const QChar ch : trimmed) {
        const ushort u = ch.unicode();
        const bool allowed = (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z')
            || (u >= '0' && u <= '9') || u == '/' || u == '\\' || u == '.'
            || u == '_' || u == '-' || u == '+' || u == ':' || u == ' ';
        if (!allowed) {
            if (error)
                *error = invalidMessage;
            return false;
        }
    }
    *cleaned = trimmed;
    return true;
}

// Characters that are safe in a bare Tcl word. Backslash is deliberately not
// included: Tcl performs backslash substitution in bare words, so Windows
// paths are always passed inside braces or escaped.
bool isPlainTclChar(QChar ch)
{
    const ushort u = ch.unicode();
    return (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || (u >= '0' && u <= '9')
        || u == '/' || u == '.' || u == '_' || u == '-' || u == '+' || u == ':'
        || u == '@' || u == ',' || u == '=' || u == '~';
}

// Translates the user-facing SWD/JTAG choice into the transport name that the
// selected adapter config actually understands. ST-LINK adapters use the HLA
// (or dapdirect) transport names; plain "swd"/"jtag" are rejected by OpenOCD
// for those drivers ("Debug adapter doesn't support 'swd' transport").
// Everything else keeps the standard names.
QString transportForAdapter(const QString& adapterPath, const QString& transport)
{
    // Accept either separator when extracting the config basename so the
    // mapping also works for Windows-style paths entered on other platforms.
    QString normalized = adapterPath;
    normalized.replace(QLatin1Char('\\'), QLatin1Char('/'));
    const QString adapterName = QFileInfo(normalized).fileName().toLower();
    const bool swd = transport == QStringLiteral("swd");

    if (adapterName == QStringLiteral("stlink.cfg")
        || adapterName == QStringLiteral("stlink-v1.cfg")
        || adapterName == QStringLiteral("stlink-v2.cfg")
        || adapterName == QStringLiteral("stlink-v2-1.cfg")) {
        return swd ? QStringLiteral("hla_swd") : QStringLiteral("hla_jtag");
    }
    if (adapterName == QStringLiteral("stlink-dap.cfg"))
        return swd ? QStringLiteral("dapdirect_swd") : QStringLiteral("dapdirect_jtag");

    return transport;
}

// Quotes one word for inclusion in the Tcl command string passed to `-c`.
// Returns false for paths containing control characters (including newlines).
bool quoteTclWord(const QString& raw, QString* out)
{
    if (raw.isEmpty())
        return false;

    bool simple = true;
    bool hasBrace = false;
    for (const QChar ch : raw) {
        if (ch.category() == QChar::Other_Control)
            return false;
        if (ch == QLatin1Char('{') || ch == QLatin1Char('}'))
            hasBrace = true;
        if (!isPlainTclChar(ch))
            simple = false;
    }

    if (simple) {
        *out = raw;
        return true;
    }
    // Braces preserve spaces, quotes, '$', '[', ';' and backslashes verbatim.
    // A trailing backslash is the exception: inside a braced word a backslash
    // escapes the closing brace (and in general braces must not appear in the
    // path), so those paths fall through to backslash escaping instead.
    if (!hasBrace && !raw.endsWith(QLatin1Char('\\'))) {
        *out = QStringLiteral("{") + raw + QStringLiteral("}");
        return true;
    }

    // Braces cannot be nested safely for arbitrary paths; escape every
    // character that is not a plain Tcl word character instead.
    QString escaped;
    escaped.reserve(raw.size() * 2);
    for (const QChar ch : raw) {
        if (isPlainTclChar(ch)) {
            escaped.append(ch);
        } else {
            escaped.append(QLatin1Char('\\'));
            escaped.append(ch);
        }
    }
    *out = escaped;
    return true;
}

// OpenOCD's `program` command reports failures with banners such as
// "** Programming Failed **", "** Verify Failed **", "** OpenOCD init failed **",
// and "** Unable to reset target **" (see its program_error helper).
bool isFailureBanner(const QString& lower)
{
    if (!lower.startsWith(QStringLiteral("**")))
        return false;
    return lower.contains(QStringLiteral("failed")) || lower.contains(QStringLiteral("unable"));
}

bool lineIsError(const QString& lower)
{
    return isFailureBanner(lower)
        || lower.startsWith(QStringLiteral("error"))
        || lower.startsWith(QStringLiteral("fatal"))
        || lower.contains(QStringLiteral("** error"))
        || lower.startsWith(QStringLiteral("in procedure"));
}

// OpenOCD splits its output over stdout and stderr, so lines can arrive out of
// order on the two pipes. When several error lines are seen, prefer the most
// descriptive one for the user-facing failure message.
int errorLineRank(const QString& lower)
{
    if (isFailureBanner(lower))
        return 1;
    if (lower.startsWith(QStringLiteral("in procedure")))
        return 2;
    return 3; // Explicit Error:/Fatal/** Error lines.
}
#endif // QT_CONFIG(process)

} // namespace

BackendCapabilities OpenOcdBackend::capabilities() const
{
    return backendCapabilities(BackendKind::OpenOcd);
}

bool OpenOcdBackend::supportsImage(const FirmwareImage& image, QString* reason) const
{
    if (!image.isValid()) {
        if (reason)
            *reason = QCoreApplication::translate("Backends", "The firmware image is not valid.");
        return false;
    }
    if (image.format == FirmwareFormat::Uf2) {
        if (reason) {
            *reason = QCoreApplication::translate("Backends", "OpenOCD cannot program UF2 images. Use the UF2 target or convert the firmware to ELF, HEX, or SREC.");
        }
        return false;
    }
    return true;
}

QStringList OpenOcdBackend::buildArguments(const FlashOptions& options,
                                           const FirmwareImage& image,
                                           QString* error)
{
    if (error)
        error->clear();

    auto fail = [error](const QString& message) {
        if (error)
            *error = message;
        return QStringList{};
    };

    if (image.format == FirmwareFormat::Uf2) {
        return fail(QCoreApplication::translate("Backends", "OpenOCD cannot program UF2 images. Use the UF2 target or convert the firmware to ELF, HEX, or SREC."));
    }
    if (image.sourcePath.isEmpty())
        return fail(QCoreApplication::translate("Backends", "The firmware must be loaded from a file for OpenOCD."));

    QString adapter;
    if (!validateConfigPath(
            options.adapterConfig, &adapter, error,
            QCoreApplication::translate("Backends", "Select an OpenOCD adapter config file (for example interface/cmsis-dap.cfg)."),
            QCoreApplication::translate("Backends", "The OpenOCD adapter config contains unsupported characters."))) {
        return {};
    }

    QString target;
    if (!validateConfigPath(
            options.targetConfig, &target, error,
            QCoreApplication::translate("Backends", "Select an OpenOCD target config file (for example target/stm32f4x.cfg)."),
            QCoreApplication::translate("Backends", "The OpenOCD target config contains unsupported characters."))) {
        return {};
    }

    bool transportHasControl = false;
    for (const QChar ch : options.transport) {
        if (ch.category() == QChar::Other_Control) {
            transportHasControl = true;
            break;
        }
    }
    const QString transport = options.transport.trimmed().toLower();
    if (transportHasControl || (transport != QStringLiteral("swd") && transport != QStringLiteral("jtag")))
        return fail(QCoreApplication::translate("Backends", "The OpenOCD transport must be either SWD or JTAG."));
    const QString openOcdTransport = transportForAdapter(adapter, transport);

    QString quotedPath;
    if (!quoteTclWord(image.sourcePath, &quotedPath))
        return fail(QCoreApplication::translate("Backends", "The firmware path contains characters that OpenOCD cannot accept."));

    // OpenOCD's `program` command accepts: program <file> [address] [preverify]
    // [verify] [reset] [exit]. Raw binaries need an explicit base address;
    // ELF/HEX/SREC carry their own addresses. The trailing `exit` makes OpenOCD
    // terminate once programming has finished (or failed).
    QString programCommand = QStringLiteral("program ") + quotedPath;
    if (image.format == FirmwareFormat::Raw) {
        programCommand += QStringLiteral(" 0x%1")
                              .arg(image.minAddress(), 8, 16, QLatin1Char('0'));
    }
    if (options.verify)
        programCommand += QStringLiteral(" verify");
    if (options.reset)
        programCommand += QStringLiteral(" reset");
    programCommand += QStringLiteral(" exit");

    // OpenOCD processes `-f` and `-c` entries strictly in command-line order.
    // Target configs commonly auto-select the first available transport while
    // they are loaded (for example target/stm32f4x.cfg picks SWD), after which
    // `transport select` fails with "Can't change session's transport after the
    // initial selection was made". Selecting the transport right after the
    // adapter config and before the target config avoids that. Keeping
    // `transport select` and `program` as separate `-c` entries also avoids
    // relying on Tcl command separators inside a single `-c` string.
    return {
        QStringLiteral("-f"), adapter,
        QStringLiteral("-c"), QStringLiteral("transport select ") + openOcdTransport,
        QStringLiteral("-f"), target,
        QStringLiteral("-c"), programCommand,
    };
}

FlashResult OpenOcdBackend::flash(const FlashContext& context)
{
    QElapsedTimer runTimer;
    runTimer.start();

    FlashResult result;
    const FirmwareImage& image = context.image;
    const quint64 payload = image.payloadSize();
    const bool verifyEnabled = context.options.verify;
    const bool resetEnabled = context.options.reset;

    // Overall weights are normalized over the phases that are relevant for this
    // request. OpenOCD's own output tells us when each phase starts and ends.
    const double prepareWeightRaw = 5.0;
    const double writeWeightRaw = 60.0;
    const double verifyWeightRaw = verifyEnabled ? 25.0 : 0.0;
    const double resetWeightRaw = resetEnabled ? 15.0 : 0.0;
    const double totalWeight = prepareWeightRaw + writeWeightRaw + verifyWeightRaw + resetWeightRaw;
    const double prepareW = prepareWeightRaw / totalWeight;
    const double writeW = writeWeightRaw / totalWeight;
    const double verifyW = verifyWeightRaw / totalWeight;
    const double resetW = resetWeightRaw / totalWeight;
    const double writeBase = prepareW;
    const double verifyBase = writeBase + writeW;
    const double resetBase = verifyBase + verifyW;

    enum class Stage {
        Idle,
        Programming,
        Verifying,
        Resetting,
    };
    Stage stage = Stage::Idle;
    bool programmingFinished = false;
    bool verifiedOk = false;
    bool sawError = false;
    QString firstErrorLine;
    int firstErrorLineRank = 0;

    qint64 lastEmitMs = -1000;
    double lastOverall = 0.0;
    double lastWriteFraction = 0.0;
    double lastVerifyFraction = 0.0;
    double lastResetFraction = 0.0;

    auto emitProgress = [&](FlashPhase phase, double phaseFraction, double overall,
                            quint64 bytesDone, bool indeterminate, bool force, bool terminal) {
        const qint64 now = runTimer.elapsed();
        if (!force && now - lastEmitMs < kProgressIntervalMs)
            return;

        FlashProgress progress;
        progress.phase = phase;
        progress.phaseFraction = std::clamp(phaseFraction, 0.0, 1.0);
        progress.overallFraction = std::clamp(std::max(overall, lastOverall), 0.0, 1.0);
        progress.bytesDone = qMin(bytesDone, payload);
        progress.bytesTotal = payload;
        if (terminal) {
            const double elapsedSec = static_cast<double>(qMax<qint64>(1, now)) / 1000.0;
            progress.bytesPerSecond = static_cast<double>(payload) / elapsedSec;
            progress.etaSeconds = 0;
        } else {
            progress.bytesPerSecond = 0.0;
            progress.etaSeconds = -1;
        }
        progress.indeterminate = indeterminate && !terminal;

        lastOverall = progress.overallFraction;
        lastEmitMs = now;
        if (phase == FlashPhase::Writing)
            lastWriteFraction = progress.phaseFraction;
        else if (phase == FlashPhase::Verifying)
            lastVerifyFraction = progress.phaseFraction;
        else if (phase == FlashPhase::Resetting)
            lastResetFraction = progress.phaseFraction;
        context.reportProgress(progress);
    };

    auto cancelledResult = [&]() {
        FlashProgress progress;
        progress.phase = FlashPhase::Cancelled;
        progress.overallFraction = std::clamp(lastOverall, 0.0, 1.0);
        progress.phaseFraction = 0.0;
        progress.bytesDone = programmingFinished ? payload : 0;
        progress.bytesTotal = payload;
        progress.etaSeconds = -1;
        progress.indeterminate = false;
        context.reportProgress(progress);
        context.reportLog(LogLevel::Warning, QCoreApplication::translate("Backends", "Transfer cancelled."));
        FlashResult cancelled;
        cancelled.cancelled = true;
        cancelled.error.clear();
        cancelled.summary = QCoreApplication::translate("Backends", "Transfer cancelled.");
        cancelled.bytesWritten = programmingFinished ? payload : 0;
        cancelled.bytesVerified = verifiedOk ? payload : 0;
        cancelled.elapsedMs = runTimer.elapsed();
        return cancelled;
    };

    auto failedResult = [&](const QString& message) {
        FlashProgress progress;
        progress.phase = FlashPhase::Failed;
        progress.overallFraction = std::clamp(lastOverall, 0.0, 1.0);
        progress.phaseFraction = 0.0;
        progress.bytesDone = programmingFinished ? payload : 0;
        progress.bytesTotal = payload;
        progress.etaSeconds = -1;
        progress.indeterminate = false;
        context.reportProgress(progress);
        context.reportLog(LogLevel::Error, shortForLog(message));
        FlashResult failed;
        failed.error = message;
        failed.bytesWritten = programmingFinished ? payload : 0;
        failed.bytesVerified = verifiedOk ? payload : 0;
        failed.elapsedMs = runTimer.elapsed();
        return failed;
    };

    if (context.cancellationRequested())
        return cancelledResult();

    QString reason;
    if (!supportsImage(image, &reason)) {
        if (reason.isEmpty())
            reason = QCoreApplication::translate("Backends", "The firmware image is not valid.");
        return failedResult(reason);
    }

    // OpenOCD needs the firmware on disk. A relative path is resolved against
    // the working directory of this process before the child is started.
    const QString sourcePath = image.sourcePath;
    if (sourcePath.isEmpty())
        return failedResult(QCoreApplication::translate("Backends", "The firmware must be loaded from a file for OpenOCD."));
    const QFileInfo sourceInfo(sourcePath);
    if (!sourceInfo.exists() || !sourceInfo.isFile())
        return failedResult(QCoreApplication::translate("Backends", "The firmware file could not be found. Reload the firmware and try again."));

    FirmwareImage effectiveImage = image;
    effectiveImage.sourcePath = sourceInfo.absoluteFilePath();

    QString argumentError;
    const QStringList arguments = buildArguments(context.options, effectiveImage, &argumentError);
    if (arguments.isEmpty()) {
        return failedResult(argumentError.isEmpty()
                                ? QCoreApplication::translate("Backends", "The OpenOCD command could not be prepared.")
                                : argumentError);
    }

#if !QT_CONFIG(process)
    // QProcess is not available on this platform (for example iOS or
    // WebAssembly), so OpenOCD cannot be launched even when it is configured.
    return failedResult(QCoreApplication::translate("Backends", "OpenOCD is not available on this platform."));
#else
    QString configuredExecutable = context.options.openOcdPath.trimmed();
    if (configuredExecutable.isEmpty())
        configuredExecutable = context.device.toolPath.trimmed();
    const QString executable = DeviceDiscovery::findOpenOcd(configuredExecutable);
    if (executable.isEmpty())
        return failedResult(QCoreApplication::translate("Backends", "OpenOCD was not found. Install OpenOCD or set its path in Settings."));

    // Emit the initial state and log before spawning anything, so the UI has
    // feedback even if the process takes a while to start.
    context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Starting OpenOCD (%1).").arg(shortForLog(executable)));
    emitProgress(FlashPhase::Preparing, 0.0, 0.0, 0, true, true, false);

    QProcess process;
    process.setProgram(executable);
    process.setArguments(arguments);
    process.setProcessChannelMode(QProcess::SeparateChannels);

    QByteArray outBuffer;
    QByteArray errBuffer;

    auto handlePercent = [&](int percent) {
        const double fraction = static_cast<double>(std::clamp(percent, 0, 100)) / 100.0;
        switch (stage) {
        case Stage::Programming: {
            if (programmingFinished)
                return;
            const double clamped = std::max(fraction, lastWriteFraction);
            emitProgress(FlashPhase::Writing, clamped, writeBase + writeW * clamped, 0, false, false, false);
            return;
        }
        case Stage::Verifying: {
            const double clamped = std::max(fraction, lastVerifyFraction);
            emitProgress(FlashPhase::Verifying, clamped, verifyBase + verifyW * clamped, payload, false, false, false);
            return;
        }
        case Stage::Resetting: {
            const double clamped = std::max(fraction, lastResetFraction);
            emitProgress(FlashPhase::Resetting, clamped, resetBase + resetW * clamped, payload, false, false, false);
            return;
        }
        case Stage::Idle:
            break;
        }
        // Some OpenOCD builds print percentages without a preceding marker.
        stage = Stage::Programming;
        const double clamped = std::max(fraction, lastWriteFraction);
        emitProgress(FlashPhase::Writing, clamped, writeBase + writeW * clamped, 0, false, false, false);
    };

    auto handleLine = [&](const QString& rawLine) {
        const QString line = cleanupLine(rawLine);
        if (line.isEmpty())
            return;
        const QString lower = line.toLower();

        const bool errorLine = lineIsError(lower);
        LogLevel level = LogLevel::Info;
        if (errorLine)
            level = LogLevel::Error;
        else if (lower.startsWith(QStringLiteral("warn")) || lower.contains(QStringLiteral("warning")))
            level = LogLevel::Warning;

        // Mirror every non-empty OpenOCD output line for troubleshooting.
        context.reportLog(level, line);

        if (errorLine) {
            sawError = true;
            const int rank = errorLineRank(lower);
            if (firstErrorLine.isEmpty() || rank > firstErrorLineRank) {
                firstErrorLine = line;
                firstErrorLineRank = rank;
            }
        }

        if (lower.contains(QStringLiteral("** programming started **"))) {
            stage = Stage::Programming;
            lastWriteFraction = 0.0;
            context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Programming started."));
            emitProgress(FlashPhase::Writing, 0.0, writeBase, 0, true, true, false);
        } else if (lower.contains(QStringLiteral("** programming finished **"))) {
            programmingFinished = true;
            stage = Stage::Programming;
            context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Programming finished."));
            emitProgress(FlashPhase::Writing, 1.0, writeBase + writeW, payload, false, true, false);
        } else if (lower.contains(QStringLiteral("** verify started **"))) {
            stage = Stage::Verifying;
            lastVerifyFraction = 0.0;
            context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Verification started."));
            emitProgress(FlashPhase::Verifying, 0.0, verifyBase, payload, true, true, false);
        } else if (lower.contains(QStringLiteral("** verified ok **"))) {
            verifiedOk = true;
            context.reportLog(LogLevel::Success, QCoreApplication::translate("Backends", "Verification passed."));
            emitProgress(FlashPhase::Verifying, 1.0, verifyBase + verifyW, payload, false, true, false);
        } else if (lower.contains(QStringLiteral("** resetting target **"))) {
            stage = Stage::Resetting;
            lastResetFraction = 0.0;
            context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Resetting target."));
            emitProgress(FlashPhase::Resetting, 0.0, resetBase, payload, true, true, false);
        } else if (!errorLine) {
            static const QRegularExpression percentPattern(QStringLiteral("(\\d{1,3})\\s*%"));
            const QRegularExpressionMatch match = percentPattern.match(line);
            if (match.hasMatch()) {
                bool ok = false;
                const int percent = match.captured(1).toInt(&ok);
                if (ok && percent >= 0 && percent <= 100)
                    handlePercent(percent);
            }
        }
    };

    auto consume = [&](QByteArray& buffer, const QByteArray& chunk) {
        if (!chunk.isEmpty())
            buffer.append(chunk);
        int lineStart = 0;
        for (int i = 0; i < buffer.size(); ++i) {
            const char c = buffer.at(i);
            if (c == '\n' || c == '\r') {
                if (i > lineStart) {
                    handleLine(QString::fromLocal8Bit(buffer.constData() + lineStart, i - lineStart));
                }
                if (c == '\r' && i + 1 < buffer.size() && buffer.at(i + 1) == '\n')
                    ++i;
                lineStart = i + 1;
            }
        }
        if (lineStart > 0)
            buffer.remove(0, lineStart);
        if (buffer.size() > kMaxBufferedLineBytes) {
            // A tool that never emits a newline must not grow the buffer forever.
            handleLine(QString::fromLocal8Bit(buffer));
            buffer.clear();
        }
    };

    auto drainOutput = [&]() {
        const QByteArray out = process.readAllStandardOutput();
        if (!out.isEmpty())
            consume(outBuffer, out);
        const QByteArray err = process.readAllStandardError();
        if (!err.isEmpty())
            consume(errBuffer, err);
    };

    QObject::connect(&process, &QProcess::readyReadStandardOutput, &process, [&]() { drainOutput(); });
    QObject::connect(&process, &QProcess::readyReadStandardError, &process, [&]() { drainOutput(); });

    process.start();
    if (!process.waitForStarted(kStartTimeoutMs)) {
        const QString errorText = process.errorString();
        process.kill();
        process.waitForFinished(kKillWaitMs);
        return failedResult(QCoreApplication::translate("Backends", "OpenOCD could not be started: %1").arg(errorText));
    }

    emitProgress(FlashPhase::Preparing, 1.0, prepareW, 0, false, true, false);
    // The process is running; from here on the operation is indeterminate until
    // OpenOCD reports a marker or a percentage.
    emitProgress(FlashPhase::Writing, 0.0, writeBase, 0, true, true, false);

    bool cancelled = false;
    bool timedOut = false;
    while (process.state() != QProcess::NotRunning) {
        if (context.cancellationRequested()) {
            cancelled = true;
            break;
        }
        if (runTimer.elapsed() >= kProcessTimeoutMs) {
            timedOut = true;
            break;
        }
        const bool ready = process.waitForReadyRead(kPollIntervalMs);
        drainOutput();
        if (process.state() == QProcess::NotRunning)
            break;
        if (!ready)
            QThread::msleep(5);
    }

    if (cancelled) {
        context.reportLog(LogLevel::Warning, QCoreApplication::translate("Backends", "Cancelling OpenOCD..."));
        process.terminate();
        if (!process.waitForFinished(kTerminateTimeoutMs)) {
            process.kill();
            process.waitForFinished(kKillWaitMs);
        }
    } else if (timedOut) {
        process.kill();
        process.waitForFinished(kKillWaitMs);
    }

    // A process that ignores termination must not block shutdown indefinitely.
    if (process.state() != QProcess::NotRunning) {
        process.kill();
        process.waitForFinished(kKillWaitMs);
    }
    const bool processStuck = process.state() != QProcess::NotRunning;

    // Drain any remaining output and flush partial lines before deciding the
    // outcome, so the log is complete even for very short runs.
    drainOutput();
    if (!outBuffer.isEmpty()) {
        handleLine(QString::fromLocal8Bit(outBuffer));
        outBuffer.clear();
    }
    if (!errBuffer.isEmpty()) {
        handleLine(QString::fromLocal8Bit(errBuffer));
        errBuffer.clear();
    }

    if (processStuck) {
        if (cancelled)
            return cancelledResult();
        return failedResult(QCoreApplication::translate("Backends", "OpenOCD could not be terminated and may still be running."));
    }
    if (cancelled)
        return cancelledResult();
    if (timedOut) {
        return failedResult(QCoreApplication::translate("Backends", "OpenOCD did not finish within %1 minutes and was terminated.")
                                .arg(kProcessTimeoutMs / 60000));
    }

    const bool crashed = process.exitStatus() == QProcess::CrashExit;
    const int exitCode = process.exitCode();
    const bool success = !sawError && !crashed && exitCode == 0;

    if (success) {
        emitProgress(FlashPhase::Completed, 1.0, 1.0, payload, false, true, true);
        context.reportLog(LogLevel::Success, QCoreApplication::translate("Backends", "OpenOCD programming completed successfully."));
        result.success = true;
        result.bytesWritten = payload;
        result.bytesVerified = verifyEnabled ? payload : 0;
        result.summary = QCoreApplication::translate("Backends", "OpenOCD programming completed successfully.");
        result.elapsedMs = runTimer.elapsed();
        return result;
    }

    QString errorMessage;
    if (!firstErrorLine.isEmpty()) {
        errorMessage = QCoreApplication::translate("Backends", "OpenOCD reported: %1").arg(shortForLog(firstErrorLine));
    } else if (crashed) {
        errorMessage = QCoreApplication::translate("Backends", "OpenOCD terminated unexpectedly.");
    } else if (exitCode != 0) {
        errorMessage = QCoreApplication::translate("Backends", "OpenOCD exited with code %1.").arg(exitCode);
    } else {
        errorMessage = QCoreApplication::translate("Backends", "OpenOCD reported an error.");
    }
    return failedResult(errorMessage);
#endif // QT_CONFIG(process)
}

} // namespace swp
