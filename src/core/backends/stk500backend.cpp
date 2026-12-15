// SPDX-License-Identifier: MIT
#include "core/backends/stk500backend.h"

#include "core/firmware/firmwareimage.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QList>
#include <QMap>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <utility>

namespace swp {
namespace {

// ---------------------------------------------------------------------------
// AVR STK500v1 / optiboot wire protocol
// ---------------------------------------------------------------------------
//
// Serial framing: 8 data bits, no parity, 1 stop bit (8N1).
//
// Every request is a command byte, its arguments, and the end-of-packet marker
// 0x20 (' '). The bootloader answers INSYNC (0x14), optional payload bytes, and
// OK (0x10); NOSYNC (0x15) means the protocol state was lost and a GET_SYNC is
// needed. This backend implements the optiboot-compatible subset:
//
//   GET_SYNC        30 20                         -> 14 10
//   ENTER_PROGMODE  50 20                         -> 14 10
//   LEAVE_PROGMODE  51 20                         -> 14 10 (then runs the app)
//   CHIP_ERASE      52 20                         -> 14 10
//                   (optiboot acknowledges and erases each page on PROG_PAGE;
//                    other STK500v1 bootloaders erase the whole chip here)
//   LOAD_ADDRESS    55 lo hi 20                   -> 14 10
//                   (16-bit *word* address for classic AVRs; the high word bit
//                    also selects RAMPZ bit 0 on parts above 64 KiB)
//   PROG_PAGE       64 lenHi lenLo 'F' data 20    -> 14 10
//   READ_PAGE       74 lenHi lenLo 'F' 20         -> 14 data 10
//   READ_SIGN       75 20                         -> 14 sig0 sig1 sig2 10
//   STK_UNIVERSAL   56 4D 00 ext 00 20            -> 14 00 10
//                   (optiboot's LOAD_EXTENDED_ADDRESS: sets RAMPZ bits 1..7
//                    for parts with more than 128 KiB of flash; needed for the
//                    ATmega2560, matching avrdude's stk500_loadaddr())
//
// Word addresses are 16-bit, so classic parts are limited to 128 KiB per RAMPZ
// bit 0; the 256 KiB ATmega2560/2561 use the STK_UNIVERSAL extended address
// byte (word address bit 16) on top of that. Images are written in whole pages
// of the detected part (padded with 0xFF); only pages covered by image segments
// are programmed and verified.
// ---------------------------------------------------------------------------

constexpr quint8 kStkInsync = 0x14;
constexpr quint8 kStkOk = 0x10;
constexpr quint8 kStkNosync = 0x15;
constexpr quint8 kStkNoDevice = 0x13;
constexpr quint8 kStkFailed = 0x11;
constexpr quint8 kStkEop = 0x20;

constexpr quint8 kCmdGetSync = 0x30;
constexpr quint8 kCmdEnterProgMode = 0x50;
constexpr quint8 kCmdLeaveProgMode = 0x51;
constexpr quint8 kCmdChipErase = 0x52;
constexpr quint8 kCmdLoadAddress = 0x55;
constexpr quint8 kCmdProgPage = 0x64;
constexpr quint8 kCmdReadPage = 0x74;
constexpr quint8 kCmdReadSign = 0x75;
constexpr quint8 kCmdUniversal = 0x56;

constexpr quint8 kMemTypeFlash = 0x46; // 'F'
constexpr quint8 kUniversalLoadExtAddr = 0x4D;

constexpr quint64 kMaxFlashBytes = 256ULL * 1024ULL;
constexpr int kUnknownPageSize = 128;

// Builds a command that takes no arguments: command byte + end-of-packet marker.
QByteArray commandWithEop(quint8 command)
{
    QByteArray frame;
    frame.append(static_cast<char>(command));
    frame.append(static_cast<char>(kStkEop));
    return frame;
}

// Timeouts in milliseconds. Data frames use a generous write timeout so slower
// bootloaders (for example 57600 or 19200 baud) still complete.
constexpr int kWriteTimeoutMs = 5000;
constexpr int kCommandTimeoutMs = 1500;
constexpr int kDataReadTimeoutMs = 5000;
constexpr int kProgPageTimeoutMs = 3000;
constexpr int kReadPageTimeoutMs = 3000;
constexpr int kChipEraseTimeoutMs = 10000;
constexpr int kSyncAttempts = 8;
constexpr int kSyncRepulseAttempt = 4;
constexpr int kSyncByteTimeoutMs = 400;
constexpr int kDtrAssertMs = 40;
constexpr int kBootloaderStartMs = 220;
constexpr int kChipEraseSettleMs = 30;
constexpr int kAckPollSliceMs = 100;
// A read that fails faster than this is an I/O error rather than a timeout.
constexpr int kFastFailureThresholdMs = 20;
// Progress updates are throttled to roughly 20-30 per second; phase boundaries
// and the final state are always reported.
constexpr int kProgressIntervalMs = 50;

struct AvrPart {
    quint8 signature[3];
    const char* name;
    quint32 flashBytes;
    quint16 pageSize;
};

// Flash sizes and page sizes for the Arduino-relevant classic AVR parts
// (verified against the AVR datasheets and avrdude's part definitions).
constexpr AvrPart kAvrParts[] = {
    {{0x1E, 0x92, 0x05}, "ATmega48", 4096, 64},
    {{0x1E, 0x92, 0x0A}, "ATmega48P", 4096, 64},
    {{0x1E, 0x93, 0x07}, "ATmega8", 8192, 64},
    {{0x1E, 0x93, 0x0A}, "ATmega88", 8192, 64},
    {{0x1E, 0x93, 0x0F}, "ATmega88P", 8192, 64},
    {{0x1E, 0x94, 0x03}, "ATmega16", 16384, 128},
    {{0x1E, 0x94, 0x06}, "ATmega168", 16384, 128},
    {{0x1E, 0x94, 0x0A}, "ATmega164P", 16384, 128},
    {{0x1E, 0x94, 0x0B}, "ATmega168P", 16384, 128},
    {{0x1E, 0x94, 0x88}, "ATmega16U4", 16384, 128},
    {{0x1E, 0x95, 0x02}, "ATmega32", 32768, 128},
    {{0x1E, 0x95, 0x08}, "ATmega324P", 32768, 128},
    {{0x1E, 0x95, 0x0F}, "ATmega328P", 32768, 128},
    {{0x1E, 0x95, 0x14}, "ATmega328", 32768, 128},
    {{0x1E, 0x95, 0x16}, "ATmega328PB", 32768, 128},
    {{0x1E, 0x95, 0x87}, "ATmega32U4", 32768, 128},
    {{0x1E, 0x96, 0x02}, "ATmega64", 65536, 256},
    {{0x1E, 0x96, 0x08}, "ATmega640", 65536, 256},
    {{0x1E, 0x96, 0x09}, "ATmega644", 65536, 256},
    {{0x1E, 0x96, 0x0A}, "ATmega644P", 65536, 256},
    {{0x1E, 0x97, 0x02}, "ATmega128", 131072, 256},
    {{0x1E, 0x97, 0x03}, "ATmega1280", 131072, 256},
    {{0x1E, 0x97, 0x04}, "ATmega1281", 131072, 256},
    {{0x1E, 0x97, 0x05}, "ATmega1284P", 131072, 256},
    {{0x1E, 0x97, 0x06}, "ATmega1284", 131072, 256},
    {{0x1E, 0x98, 0x01}, "ATmega2560", 262144, 256},
    {{0x1E, 0x98, 0x02}, "ATmega2561", 262144, 256},
};

const AvrPart* findAvrPart(quint8 s0, quint8 s1, quint8 s2)
{
    for (const AvrPart& part : kAvrParts) {
        if (part.signature[0] == s0 && part.signature[1] == s1 && part.signature[2] == s2)
            return &part;
    }
    return nullptr;
}

QString hexValue(quint64 value, int minDigits)
{
    return QStringLiteral("0x%1").arg(value, minDigits, 16, QLatin1Char('0'));
}

QString hexByte(quint64 value)
{
    return hexValue(value, 2);
}

// AVR flash addresses are at most 0x3FFFF; four digits keeps small addresses
// readable and grows automatically for larger parts.
QString hexAvr(quint64 value)
{
    return hexValue(value, 4);
}

QString unknownTransportError()
{
    return QCoreApplication::translate("Backends", "unknown transport error");
}

// Validates the image constraints that do not depend on the detected part. The
// STK500v1 word address plus the optiboot extended address byte covers up to
// 256 KiB, so anything beyond that cannot be expressed on the wire.
bool validateAvrImage(const FirmwareImage& image, QString* reason)
{
    const auto fail = [reason](const QString& message) {
        if (reason)
            *reason = message;
        return false;
    };

    if (!image.isValid()) {
        return fail(image.error.isEmpty()
                        ? QCoreApplication::translate("Backends", "The firmware image is not valid.")
                        : image.error);
    }
    if (image.segments.isEmpty())
        return fail(QCoreApplication::translate("Backends", "The firmware image contains no data to write."));

    QList<FirmwareSegment> segments = image.segments;
    std::sort(segments.begin(), segments.end(), [](const FirmwareSegment& left, const FirmwareSegment& right) {
        return left.address < right.address;
    });

    quint64 previousEnd = 0;
    bool first = true;
    for (const FirmwareSegment& segment : segments) {
        if (segment.data.isEmpty()) {
            return fail(QCoreApplication::translate("Backends", "The firmware image contains an empty segment."));
        }
        if (segment.address >= kMaxFlashBytes || segment.endAddress() > kMaxFlashBytes) {
            return fail(QCoreApplication::translate("Backends", "The firmware segment at address %1 is outside the 256 KiB flash range supported by the AVR STK500 backend.")
                            .arg(hexAvr(segment.address)));
        }
        if (!first && segment.address < previousEnd) {
            return fail(QCoreApplication::translate("Backends", "The firmware image contains overlapping segments; only non-overlapping images can be written safely."));
        }
        previousEnd = segment.endAddress();
        first = false;
    }
    return true;
}

// Monotonic overall progress: enabled phases split the bar as erase 10%, write
// 60%, verify 25%, reset 5%, renormalized over the enabled options.
// bytesDone/bytesTotal describe the current phase and bytesTotal is always the
// image payload size.
class ProgressReporter {
public:
    ProgressReporter(const FlashContext& context, const QElapsedTimer& totalTimer)
        : m_context(context)
        , m_totalTimer(totalTimer)
        , m_payload(context.image.payloadSize())
    {
        const FlashOptions& options = context.options;
        const double eraseWeight = options.erase ? 0.10 : 0.0;
        const double writeWeight = 0.60;
        const double verifyWeight = options.verify ? 0.25 : 0.0;
        const double resetWeight = options.reset ? 0.05 : 0.0;
        const double totalWeight = eraseWeight + writeWeight + verifyWeight + resetWeight;
        double cursor = 0.0;
        m_eraseStart = cursor;
        cursor += eraseWeight / totalWeight;
        m_eraseEnd = cursor;
        m_writeStart = cursor;
        cursor += writeWeight / totalWeight;
        m_writeEnd = cursor;
        m_verifyStart = cursor;
        cursor += verifyWeight / totalWeight;
        m_verifyEnd = cursor;
        m_resetStart = cursor;
        cursor += resetWeight / totalWeight;
        m_resetEnd = cursor;
    }

    void begin(FlashPhase phase)
    {
        m_phase = phase;
        m_phaseActive = true;
        m_bandStart = bandStart(phase);
        m_bandEnd = bandEnd(phase);
        m_currentFraction = 0.0;
        m_currentBytes = (phase == FlashPhase::Resetting) ? m_payload : 0;
        m_currentSpeed = 0.0;
        m_currentEta = -1;
        m_currentOverall = qMax(m_lastEmittedOverall, m_bandStart);
        m_phaseTimer.start();
        m_throttleTimer.restart();
        emitCurrent();
    }

    void update(quint64 bytesDone, bool force = false)
    {
        if (!m_phaseActive)
            return;
        if (m_phase != FlashPhase::Writing && m_phase != FlashPhase::Verifying)
            return;

        const quint64 done = qMin(bytesDone, m_payload);
        const double fraction = m_payload > 0
            ? qBound(0.0, static_cast<double>(done) / static_cast<double>(m_payload), 1.0)
            : 1.0;
        m_currentBytes = done;
        m_currentFraction = fraction;
        m_currentOverall = qMax(m_lastEmittedOverall, m_bandStart + (m_bandEnd - m_bandStart) * fraction);

        const qint64 elapsedMs = qMax<qint64>(1, m_phaseTimer.elapsed());
        m_currentSpeed = done > 0 ? static_cast<double>(done) * 1000.0 / static_cast<double>(elapsedMs) : 0.0;
        const quint64 remaining = m_payload > done ? m_payload - done : 0;
        if (remaining == 0 && done > 0 && fraction >= 1.0)
            m_currentEta = 0;
        else if (remaining > 0 && m_currentSpeed > 0.0)
            m_currentEta = static_cast<qint64>(std::ceil(static_cast<double>(remaining) / m_currentSpeed));
        else
            m_currentEta = -1;

        if (force || m_throttleTimer.elapsed() >= kProgressIntervalMs) {
            m_throttleTimer.restart();
            emitCurrent();
        }
    }

    void finish(quint64 bytesDone)
    {
        if (!m_phaseActive)
            return;
        m_currentFraction = 1.0;
        m_currentBytes = qMin(bytesDone, m_payload);
        m_currentOverall = qMax(m_lastEmittedOverall, m_bandEnd);
        if (m_phase == FlashPhase::Writing || m_phase == FlashPhase::Verifying) {
            const qint64 elapsedMs = qMax<qint64>(1, m_phaseTimer.elapsed());
            m_currentSpeed = m_currentBytes > 0
                ? static_cast<double>(m_currentBytes) * 1000.0 / static_cast<double>(elapsedMs)
                : 0.0;
            m_currentEta = 0;
        } else {
            m_currentSpeed = 0.0;
            m_currentEta = -1;
        }
        m_throttleTimer.restart();
        emitCurrent();
        m_phaseActive = false;
    }

    void completed()
    {
        const qint64 elapsedMs = qMax<qint64>(1, m_totalTimer.elapsed());
        const double speed = m_payload > 0
            ? static_cast<double>(m_payload) * 1000.0 / static_cast<double>(elapsedMs)
            : 0.0;
        m_lastEmittedOverall = 1.0;
        FlashProgress progress;
        progress.phase = FlashPhase::Completed;
        progress.overallFraction = 1.0;
        progress.phaseFraction = 1.0;
        progress.bytesDone = m_payload;
        progress.bytesTotal = m_payload;
        progress.bytesPerSecond = speed;
        progress.etaSeconds = 0;
        progress.indeterminate = false;
        publish(progress);
    }

    void cancelled()
    {
        emitTerminal(FlashPhase::Cancelled);
    }

    void failed()
    {
        emitTerminal(FlashPhase::Failed);
    }

private:
    double bandStart(FlashPhase phase) const
    {
        switch (phase) {
        case FlashPhase::Erasing:
            return m_eraseStart;
        case FlashPhase::Writing:
            return m_writeStart;
        case FlashPhase::Verifying:
            return m_verifyStart;
        case FlashPhase::Resetting:
            return m_resetStart;
        default:
            return 0.0;
        }
    }

    double bandEnd(FlashPhase phase) const
    {
        switch (phase) {
        case FlashPhase::Erasing:
            return m_eraseEnd;
        case FlashPhase::Writing:
            return m_writeEnd;
        case FlashPhase::Verifying:
            return m_verifyEnd;
        case FlashPhase::Resetting:
            return m_resetEnd;
        default:
            return 0.0;
        }
    }

    void emitCurrent()
    {
        m_lastEmittedOverall = m_currentOverall;
        FlashProgress progress;
        progress.phase = m_phase;
        progress.overallFraction = m_currentOverall;
        progress.phaseFraction = m_currentFraction;
        progress.bytesDone = m_currentBytes;
        progress.bytesTotal = m_payload;
        progress.bytesPerSecond = m_currentSpeed;
        progress.etaSeconds = m_currentEta;
        progress.indeterminate = false;
        publish(progress);
    }

    void emitTerminal(FlashPhase phase)
    {
        FlashProgress progress;
        progress.phase = phase;
        progress.overallFraction = qMax(m_lastEmittedOverall, m_currentOverall);
        progress.phaseFraction = m_currentFraction;
        progress.bytesDone = m_currentBytes;
        progress.bytesTotal = m_payload;
        progress.bytesPerSecond = 0.0;
        progress.etaSeconds = -1;
        progress.indeterminate = false;
        publish(progress);
    }

    void publish(const FlashProgress& progress)
    {
        if (m_context.progress)
            m_context.progress(progress);
    }

    const FlashContext& m_context;
    const QElapsedTimer& m_totalTimer;
    quint64 m_payload = 0;

    double m_eraseStart = 0.0;
    double m_eraseEnd = 0.0;
    double m_writeStart = 0.0;
    double m_writeEnd = 0.0;
    double m_verifyStart = 0.0;
    double m_verifyEnd = 0.0;
    double m_resetStart = 0.0;
    double m_resetEnd = 0.0;

    FlashPhase m_phase = FlashPhase::Idle;
    bool m_phaseActive = false;
    double m_bandStart = 0.0;
    double m_bandEnd = 0.0;
    double m_currentOverall = 0.0;
    double m_currentFraction = 0.0;
    double m_currentSpeed = 0.0;
    qint64 m_currentEta = -1;
    quint64 m_currentBytes = 0;
    double m_lastEmittedOverall = 0.0;
    QElapsedTimer m_phaseTimer;
    QElapsedTimer m_throttleTimer;
};

struct AvrPage {
    quint32 start = 0;
    QByteArray data;
    quint32 payloadBytes = 0;
};

struct StkReply {
    bool ok = false;
    bool cancelled = false;
    QString error;
    QByteArray payload;
    quint8 status = 0;
};

// One flash operation. Owns the transport and guarantees it is closed on every
// return path, including early validation failures and cancellations.
class Stk500Session {
public:
    Stk500Session(const FlashContext& context, TransportFactory factory)
        : m_context(context)
        , m_factory(std::move(factory))
        , m_reporter(context, m_totalTimer)
    {
        m_payloadSize = context.image.payloadSize();
        m_totalTimer.start();
    }

    ~Stk500Session()
    {
        if (m_opened && m_transport)
            m_transport->close();
    }

    FlashResult run()
    {
        const FirmwareImage& image = m_context.image;
        const FlashOptions& options = m_context.options;

        // Validate the image before any transport or port is touched.
        QString reason;
        if (!validateAvrImage(image, &reason)) {
            m_error = reason.isEmpty()
                ? QCoreApplication::translate("Backends", "The firmware image is not valid.")
                : reason;
            return finishFailure();
        }
        if (isCancelled()) {
            m_cancelled = true;
            return finishFailure();
        }

        m_port = m_context.device.openPath;
        if (m_port.isEmpty())
            m_port = m_context.device.portName;
        if (m_port.isEmpty()) {
            m_error = QCoreApplication::translate("Backends", "No serial port is selected for this target. Choose a serial device before flashing.");
            return finishFailure();
        }
        m_baud = options.baudRate;
        if (m_baud <= 0) {
            m_error = QCoreApplication::translate("Backends", "The serial baud rate %1 is not valid.").arg(m_baud);
            return finishFailure();
        }

        if (m_factory) {
            m_transport = m_factory(m_port, m_baud, /*evenParity=*/false);
        } else {
            if (!isSerialTransportAvailable()) {
                m_error = QCoreApplication::translate("Backends", "Serial port support is not available in this build. Rebuild with Qt Serial Port enabled to flash over UART.");
                return finishFailure();
            }
            m_transport = defaultSerialTransportFactory(m_port, m_baud, false);
        }
        if (!m_transport) {
            m_error = QCoreApplication::translate("Backends", "No serial transport is available for port %1. Serial port support may be missing from this build.").arg(m_port);
            return finishFailure();
        }

        m_reporter.begin(FlashPhase::Preparing);
        m_context.reportLog(LogLevel::Info,
                            QCoreApplication::translate("Backends", "Opening serial port %1 at %2 baud (8N1)...")
                                .arg(m_port)
                                .arg(m_baud));
        QString openError;
        if (!m_transport->open(&openError)) {
            if (isCancelled()) {
                m_cancelled = true;
                return finishFailure();
            }
            m_error = QCoreApplication::translate("Backends", "Could not open serial port %1: %2")
                          .arg(m_port, openError.isEmpty() ? unknownTransportError() : openError);
            return finishFailure();
        }
        m_opened = true;

        if (!prepare())
            return finishFailure();
        if (!eraseFlash())
            return finishFailure();
        if (!writePages())
            return finishFailure();
        if (!verifyPages())
            return finishFailure();
        if (!leaveProgramMode())
            return finishFailure();

        m_reporter.completed();
        FlashResult result;
        result.success = true;
        result.bytesWritten = m_payloadSize;
        result.bytesVerified = options.verify ? m_payloadSize : 0;
        result.elapsedMs = m_totalTimer.elapsed();
        result.summary = m_partName.isEmpty()
            ? QCoreApplication::translate("Backends", "Flashed %1 bytes to the AVR target.").arg(m_payloadSize)
            : QCoreApplication::translate("Backends", "Flashed %1 bytes to %2.").arg(m_payloadSize).arg(m_partName);
        return result;
    }

private:
    bool isCancelled() const
    {
        return m_context.cancellationRequested();
    }

    bool checkCancel()
    {
        if (isCancelled()) {
            m_cancelled = true;
            return false;
        }
        return true;
    }

    bool sleepInterruptible(int milliseconds)
    {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < milliseconds) {
            if (isCancelled()) {
                m_cancelled = true;
                return false;
            }
            const int remaining = milliseconds - static_cast<int>(timer.elapsed());
            QThread::msleep(static_cast<unsigned long>(qBound(1, remaining, 25)));
        }
        return checkCancel();
    }

    FlashResult finishFailure()
    {
        FlashResult result;
        result.elapsedMs = m_totalTimer.elapsed();
        if (m_cancelled || isCancelled()) {
            m_cancelled = true;
            m_reporter.cancelled();
            result.cancelled = true;
            result.success = false;
            result.summary = QCoreApplication::translate("Backends", "Transfer cancelled.");
            if (m_writeStarted) {
                m_context.reportLog(LogLevel::Warning, QCoreApplication::translate("Backends", "Flash cancelled after programming started; the target may contain incomplete firmware or unverified data."));
            } else {
                m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Flash cancelled."));
            }
            return result;
        }
        m_reporter.failed();
        if (m_error.isEmpty())
            m_error = QCoreApplication::translate("Backends", "The AVR flash operation failed.");
        m_context.reportLog(LogLevel::Error, m_error);
        result.error = m_error;
        return result;
    }

    // ---- Transport helpers -------------------------------------------------

    bool writeBytes(const QByteArray& data, const QString& what, int timeoutMs)
    {
        if (!checkCancel())
            return false;
        QString writeError;
        if (!m_transport->writeAll(data, &writeError, timeoutMs)) {
            if (isCancelled()) {
                m_cancelled = true;
                return false;
            }
            m_error = QCoreApplication::translate("Backends", "Failed to send %1 to the AVR bootloader: %2")
                          .arg(what, writeError.isEmpty() ? unknownTransportError() : writeError);
            return false;
        }
        return true;
    }

    // Reads one response byte (INSYNC or the final status byte) with cancellation
    // polling. The byte is small, so polling in slices stays reliable at slow
    // baud rates while keeping long waits (for example CHIP_ERASE) cancellable.
    bool waitForResponseByte(int timeoutMs, const QString& what, QByteArray* out, StkReply* reply)
    {
        QElapsedTimer timer;
        timer.start();
        while (true) {
            if (isCancelled()) {
                m_cancelled = true;
                reply->cancelled = true;
                return false;
            }
            const qint64 remaining = static_cast<qint64>(timeoutMs) - timer.elapsed();
            if (remaining <= 0) {
                reply->error = QCoreApplication::translate("Backends", "Timed out after %1 ms waiting for the %2 response from the AVR bootloader.")
                                   .arg(timeoutMs)
                                   .arg(what);
                return false;
            }
            const int slice = static_cast<int>(qMin<qint64>(remaining, kAckPollSliceMs));
            QElapsedTimer sliceTimer;
            sliceTimer.start();
            QString readError;
            const QByteArray data = m_transport->readExact(1, slice, &readError);
            if (isCancelled()) {
                m_cancelled = true;
                reply->cancelled = true;
                return false;
            }
            if (data.size() == 1) {
                *out = data;
                return true;
            }
            // A real timeout blocks for the slice; an immediate failure means the
            // transport is broken, so report it instead of spinning.
            if (slice >= kFastFailureThresholdMs && sliceTimer.elapsed() < kFastFailureThresholdMs) {
                reply->error = QCoreApplication::translate("Backends", "Failed to read the %1 response from the AVR bootloader: %2")
                                   .arg(what, readError.isEmpty() ? unknownTransportError() : readError);
                return false;
            }
        }
    }

    // Reads a multi-byte payload (signature, extended-address byte, page data) in
    // one bounded call. A single call avoids discarding partially received bytes
    // at slow baud rates, where 256 bytes can take more than two seconds.
    bool readPayloadBytes(qsizetype count, const QString& what, QByteArray* out, StkReply* reply)
    {
        if (!checkCancel()) {
            reply->cancelled = true;
            return false;
        }
        QString readError;
        const QByteArray data = m_transport->readExact(count, kDataReadTimeoutMs, &readError);
        if (data.size() == count) {
            *out = data;
            return true;
        }
        if (isCancelled()) {
            m_cancelled = true;
            reply->cancelled = true;
            return false;
        }
        reply->error = QCoreApplication::translate("Backends", "Failed to read %1 from the AVR bootloader: %2")
                           .arg(what, readError.isEmpty()
                                          ? QCoreApplication::translate("Backends", "incomplete response")
                                          : readError);
        return false;
    }

    // Sends one STK500v1 command and parses INSYNC [payload] OK. When the
    // bootloader reports NOSYNC and `allowResync` is set, the session is
    // resynchronized and the command is retried once.
    StkReply exchange(const QByteArray& request,
                      qsizetype payloadLength,
                      const QString& label,
                      int timeoutMs,
                      bool allowResync)
    {
        StkReply reply;
        const QString commandText = QCoreApplication::translate("Backends", "the %1 command").arg(label);
        if (!writeBytes(request, commandText, kWriteTimeoutMs)) {
            reply.cancelled = m_cancelled;
            reply.error = m_error;
            return reply;
        }
        if (!checkCancel()) {
            reply.cancelled = true;
            return reply;
        }

        QByteArray firstByte;
        if (!waitForResponseByte(timeoutMs, label, &firstByte, &reply))
            return reply;
        const quint8 first = static_cast<quint8>(firstByte.at(0));
        if (first == kStkNosync) {
            if (!allowResync) {
                reply.status = first;
                reply.error = QCoreApplication::translate("Backends", "The AVR bootloader reported a synchronization error (NOSYNC, 0x15) for %1.").arg(label);
                return reply;
            }
            if (!resynchronize()) {
                if (!m_cancelled && isCancelled())
                    m_cancelled = true;
                if (m_cancelled) {
                    reply.cancelled = true;
                } else {
                    reply.error = QCoreApplication::translate("Backends", "The AVR bootloader lost synchronization while running %1, and resynchronization failed.").arg(label);
                }
                return reply;
            }
            ++m_resyncCount;
            // The bootloader state is no longer trustworthy; make sure the next
            // page access reprograms the extended address byte.
            m_lastExtByte = -1;
            return exchange(request, payloadLength, label, timeoutMs, false);
        }
        if (first != kStkInsync) {
            reply.status = first;
            reply.error = QCoreApplication::translate("Backends", "The AVR bootloader returned unexpected byte %1 for %2 (expected INSYNC 0x14).")
                              .arg(hexByte(first), label);
            return reply;
        }

        if (payloadLength > 0) {
            QByteArray payload;
            if (!readPayloadBytes(payloadLength,
                                  QCoreApplication::translate("Backends", "the %1 response data").arg(label),
                                  &payload,
                                  &reply))
                return reply;
            reply.payload = payload;
        }

        QByteArray finalByte;
        if (!waitForResponseByte(timeoutMs, label, &finalByte, &reply))
            return reply;
        const quint8 status = static_cast<quint8>(finalByte.at(0));
        reply.status = status;
        if (status == kStkOk) {
            reply.ok = true;
            return reply;
        }
        switch (status) {
        case kStkFailed:
            reply.error = QCoreApplication::translate("Backends", "The AVR bootloader reported a command failure (0x11) for %1.").arg(label);
            break;
        case kStkNosync:
            reply.error = QCoreApplication::translate("Backends", "The AVR bootloader reported a synchronization error (NOSYNC, 0x15) for %1.").arg(label);
            break;
        case kStkNoDevice:
            reply.error = QCoreApplication::translate("Backends", "The AVR bootloader reported no device (0x13) for %1.").arg(label);
            break;
        default:
            reply.error = QCoreApplication::translate("Backends", "The AVR bootloader returned unexpected status byte %1 for %2 (expected OK 0x10).")
                              .arg(hexByte(status), label);
            break;
        }
        return reply;
    }

    bool acceptReply(const StkReply& reply)
    {
        if (reply.ok)
            return true;
        if (reply.cancelled) {
            m_cancelled = true;
            return false;
        }
        m_error = reply.error.isEmpty()
            ? QCoreApplication::translate("Backends", "The AVR bootloader did not respond as expected.")
            : reply.error;
        return false;
    }

    // ---- Phase 1: reset, synchronize, identify ------------------------------

    bool prepare()
    {
        if (!synchronize())
            return false;
        if (!enterProgramMode())
            return false;
        if (!readSignature())
            return false;
        if (!planPages())
            return false;
        return true;
    }

    // Arduino-compatible boards reset when DTR is asserted (the USB-serial
    // bridge drives DTR low, coupling a reset pulse through the series
    // capacitor). Assert DTR with RTS released, hold briefly, release DTR, then
    // give the bootloader time to start before draining stale bytes.
    bool pulseReset()
    {
        m_transport->setDtrRts(true, false);
        if (!sleepInterruptible(kDtrAssertMs)) {
            m_transport->setDtrRts(false, false);
            return false;
        }
        m_transport->setDtrRts(false, false);
        if (!sleepInterruptible(kBootloaderStartMs))
            return false;
        m_transport->clearInput();
        return true;
    }

    bool synchronize()
    {
        m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Resetting the AVR target into its bootloader and synchronizing..."));
        if (!pulseReset())
            return false;

        const QByteArray request = commandWithEop(kCmdGetSync);
        QString lastProblem;
        for (int attempt = 1; attempt <= kSyncAttempts; ++attempt) {
            if (!checkCancel())
                return false;
            if (attempt == kSyncRepulseAttempt) {
                m_context.reportLog(LogLevel::Debug, QCoreApplication::translate("Backends", "The bootloader did not respond; resetting the target again."));
                if (!pulseReset())
                    return false;
            } else if (attempt > 1) {
                m_transport->clearInput();
            }

            QString writeError;
            if (!m_transport->writeAll(request, &writeError, kWriteTimeoutMs)) {
                if (isCancelled()) {
                    m_cancelled = true;
                    return false;
                }
                m_error = QCoreApplication::translate("Backends", "Failed to send GET_SYNC (0x30) to the AVR bootloader: %1")
                              .arg(writeError.isEmpty() ? unknownTransportError() : writeError);
                return false;
            }
            if (isCancelled()) {
                m_cancelled = true;
                return false;
            }

            QString readError;
            QByteArray reply = m_transport->readExact(1, kSyncByteTimeoutMs, &readError);
            if (isCancelled()) {
                m_cancelled = true;
                return false;
            }
            if (reply.size() == 1 && static_cast<quint8>(reply.at(0)) == kStkInsync) {
                reply = m_transport->readExact(1, kSyncByteTimeoutMs, &readError);
                if (isCancelled()) {
                    m_cancelled = true;
                    return false;
                }
                if (reply.size() == 1 && static_cast<quint8>(reply.at(0)) == kStkOk) {
                    m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Synchronized with the AVR bootloader."));
                    return true;
                }
                lastProblem = QCoreApplication::translate("Backends", "unexpected reply after INSYNC");
            } else if (reply.size() == 1) {
                lastProblem = QCoreApplication::translate("Backends", "unexpected byte %1").arg(hexByte(static_cast<quint8>(reply.at(0))));
            } else {
                lastProblem = readError.isEmpty()
                    ? QCoreApplication::translate("Backends", "no response")
                    : readError;
            }
        }

        m_error = QCoreApplication::translate("Backends", "Could not synchronize with the AVR bootloader on %1 at %2 baud after %3 attempts (%4). Check that the correct port is selected, that the baud rate matches the bootloader (115200 for most Arduino optiboot builds), and that the board resets into its bootloader when the port opens. Press the reset button manually if needed.")
                      .arg(m_port)
                      .arg(m_baud)
                      .arg(kSyncAttempts)
                      .arg(lastProblem);
        return false;
    }

    bool resynchronize()
    {
        m_context.reportLog(LogLevel::Warning, QCoreApplication::translate("Backends", "Lost synchronization with the AVR bootloader; resynchronizing..."));
        const QByteArray request = commandWithEop(kCmdGetSync);
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (!checkCancel())
                return false;
            m_transport->clearInput();
            QString writeError;
            if (!m_transport->writeAll(request, &writeError, kWriteTimeoutMs))
                return false;
            QString readError;
            const QByteArray reply = m_transport->readExact(2, kSyncByteTimeoutMs, &readError);
            if (isCancelled()) {
                m_cancelled = true;
                return false;
            }
            if (reply.size() == 2 && static_cast<quint8>(reply.at(0)) == kStkInsync
                && static_cast<quint8>(reply.at(1)) == kStkOk) {
                m_lastExtByte = -1;
                return true;
            }
        }
        return false;
    }

    bool enterProgramMode()
    {
        const QByteArray request = commandWithEop(kCmdEnterProgMode);
        StkReply reply = exchange(request, 0, QStringLiteral("ENTER_PROGMODE (0x50)"), kCommandTimeoutMs, true);
        if (!acceptReply(reply))
            return false;
        m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Entered AVR programming mode."));
        return true;
    }

    bool readSignature()
    {
        const QByteArray request = commandWithEop(kCmdReadSign);
        StkReply reply = exchange(request, 3, QStringLiteral("READ_SIGN (0x75)"), kCommandTimeoutMs, true);
        if (!acceptReply(reply))
            return false;
        if (reply.payload.size() != 3) {
            m_error = QCoreApplication::translate("Backends", "The AVR bootloader returned an incomplete device signature (%1 byte(s) instead of 3).")
                          .arg(static_cast<int>(reply.payload.size()));
            return false;
        }
        const quint8 s0 = static_cast<quint8>(reply.payload.at(0));
        const quint8 s1 = static_cast<quint8>(reply.payload.at(1));
        const quint8 s2 = static_cast<quint8>(reply.payload.at(2));
        const QString signatureText = QStringLiteral("%1 %2 %3").arg(hexByte(s0), hexByte(s1), hexByte(s2));
        const AvrPart* part = findAvrPart(s0, s1, s2);
        if (part) {
            m_flashSize = part->flashBytes;
            m_pageSize = part->pageSize;
            m_partName = QString::fromLatin1(part->name);
            m_context.reportLog(LogLevel::Info,
                                QCoreApplication::translate("Backends", "Detected %1 (signature %2): %3 bytes of flash, %4-byte pages.")
                                    .arg(m_partName, signatureText)
                                    .arg(m_flashSize)
                                    .arg(m_pageSize));
        } else {
            m_flashSize = 0;
            m_pageSize = kUnknownPageSize;
            m_partName.clear();
            m_context.reportLog(LogLevel::Warning,
                                QCoreApplication::translate("Backends", "Unrecognized AVR signature %1; assuming %2-byte pages and validating addresses against the 256 KiB STK500 limit.")
                                    .arg(signatureText)
                                    .arg(m_pageSize));
        }
        return true;
    }

    // Converts image segments into whole-page program units. Sparse segments
    // pad the surrounding bytes with 0xFF; pages shared by segments are merged.
    bool planPages()
    {
        const FirmwareImage& image = m_context.image;
        m_segments = image.segments;
        std::sort(m_segments.begin(), m_segments.end(), [](const FirmwareSegment& left, const FirmwareSegment& right) {
            return left.address < right.address;
        });

        if (m_flashSize > 0 && image.maxAddress() > m_flashSize) {
            m_error = QCoreApplication::translate("Backends", "The firmware image ends at %1, beyond the %2-byte flash of the detected %3. Check that the correct board is selected and that the image fits in flash.")
                          .arg(hexAvr(image.maxAddress()))
                          .arg(m_flashSize)
                          .arg(m_partName);
            return false;
        }
        if (m_flashSize == 0 && image.maxAddress() > kMaxFlashBytes) {
            m_error = QCoreApplication::translate("Backends", "The firmware image ends at %1, beyond the 256 KiB limit supported by the AVR STK500 backend.")
                          .arg(hexAvr(image.maxAddress()));
            return false;
        }

        const quint64 pageSize = static_cast<quint64>(m_pageSize);
        QMap<quint64, AvrPage> pageMap;
        for (const FirmwareSegment& segment : m_segments) {
            const quint64 firstPage = (segment.address / pageSize) * pageSize;
            const quint64 lastPageEnd = ((segment.endAddress() + pageSize - 1) / pageSize) * pageSize;
            for (quint64 pageStart = firstPage; pageStart < lastPageEnd; pageStart += pageSize) {
                if (pageStart + pageSize > kMaxFlashBytes
                    || (m_flashSize > 0 && pageStart + pageSize > m_flashSize)) {
                    m_error = QCoreApplication::translate("Backends", "The firmware page at %1 does not fit in the detected flash size (%2 bytes).")
                                  .arg(hexAvr(pageStart))
                                  .arg(m_flashSize);
                    return false;
                }
                if (!pageMap.contains(pageStart)) {
                    AvrPage page;
                    page.start = static_cast<quint32>(pageStart);
                    page.data = QByteArray(m_pageSize, static_cast<char>(0xFF));
                    page.payloadBytes = 0;
                    pageMap.insert(pageStart, page);
                }
                AvrPage& page = pageMap[pageStart];
                const quint64 overlapStart = qMax(segment.address, pageStart);
                const quint64 overlapEnd = qMin(segment.endAddress(), pageStart + pageSize);
                if (overlapEnd > overlapStart) {
                    const qsizetype destinationOffset = static_cast<qsizetype>(overlapStart - pageStart);
                    const qsizetype sourceOffset = static_cast<qsizetype>(overlapStart - segment.address);
                    const qsizetype length = static_cast<qsizetype>(overlapEnd - overlapStart);
                    std::memcpy(page.data.data() + destinationOffset,
                                segment.data.constData() + sourceOffset,
                                static_cast<size_t>(length));
                    page.payloadBytes += static_cast<quint32>(length);
                }
            }
        }

        m_pages.clear();
        quint64 payloadCounted = 0;
        for (auto it = pageMap.cbegin(); it != pageMap.cend(); ++it) {
            m_pages.append(it.value());
            payloadCounted += static_cast<quint64>(it.value().payloadBytes);
        }
        if (payloadCounted != m_payloadSize) {
            m_error = QCoreApplication::translate("Backends", "Internal error: the page plan does not cover the whole firmware image.");
            return false;
        }
        return true;
    }

    // ---- Word / extended address handling -----------------------------------

    // The optiboot build for parts with more than 128 KiB of flash accepts a
    // 4-byte STK_UNIVERSAL payload 4D 00 <ext> 00 to load the upper RAMPZ bits;
    // <ext> is word-address bit 16. It returns one status byte (0x00) before OK.
    bool sendExtendedAddress(int extByte)
    {
        QByteArray request;
        request.append(static_cast<char>(kCmdUniversal));
        request.append(static_cast<char>(kUniversalLoadExtAddr));
        request.append(static_cast<char>(0x00));
        request.append(static_cast<char>(extByte));
        request.append(static_cast<char>(0x00));
        request.append(static_cast<char>(kStkEop));
        StkReply reply = exchange(request, 1, QStringLiteral("STK_UNIVERSAL (0x56) extended address"), kCommandTimeoutMs, true);
        if (!acceptReply(reply))
            return false;
        m_lastExtByte = extByte;
        return true;
    }

    // LOAD_ADDRESS sends the 16-bit word address. On RAMPZ-capable parts the high
    // bit of that word also selects RAMPZ bit 0, so a 128 KiB part is addressed
    // without any STK_UNIVERSAL command.
    bool loadAddress(quint32 address)
    {
        const quint32 wordAddress = address / 2;
        const int extByte = static_cast<int>((wordAddress >> 16) & 0xFF);
        // Only parts above 128 KiB (or images actually using an extended byte)
        // receive STK_UNIVERSAL; older bootloaders do not implement it.
        const bool extendedNeeded = (m_flashSize > 128ULL * 1024ULL) || (extByte != 0) || (m_lastExtByte > 0);

        for (int attempt = 0; attempt < 2; ++attempt) {
            if (extByte != m_lastExtByte && extendedNeeded) {
                if (!sendExtendedAddress(extByte))
                    return false;
            }
            const int resyncsBefore = m_resyncCount;
            QByteArray request;
            request.append(static_cast<char>(kCmdLoadAddress));
            request.append(static_cast<char>(wordAddress & 0xFF));
            request.append(static_cast<char>((wordAddress >> 8) & 0xFF));
            request.append(static_cast<char>(kStkEop));
            StkReply reply = exchange(request, 0, QStringLiteral("LOAD_ADDRESS (0x55)"), kCommandTimeoutMs, true);
            if (!acceptReply(reply))
                return false;
            if (m_resyncCount == resyncsBefore)
                return true;
            // A resync happened while loading the address; the bootloader's
            // extended address state may have been lost, so load it again.
        }
        return true;
    }

    // A read page that ends exactly at a 64 KiB word boundary (128 KiB of
    // bytes) makes optiboot's auto-incrementing ELPM pointer carry into the
    // RAMPZ extended-address bits. Invalidate the cached byte like avrdude does
    // so the next access explicitly reprograms it.
    void invalidateExtAddressIfNeeded(quint32 pageStart)
    {
        const quint32 wordAddress = pageStart / 2;
        const quint32 pageWords = static_cast<quint32>(m_pageSize / 2);
        if ((wordAddress & 0xFFFFu) + pageWords >= 0x10000u)
            m_lastExtByte = -1;
    }

    // ---- Phase 2: erase -----------------------------------------------------

    bool eraseFlash()
    {
        if (!m_context.options.erase)
            return true;

        m_reporter.begin(FlashPhase::Erasing);
        m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Erasing AVR flash (chip erase)..."));

        const QByteArray request = commandWithEop(kCmdChipErase);
        StkReply reply = exchange(request, 0, QStringLiteral("CHIP_ERASE (0x52)"), kChipEraseTimeoutMs, true);
        if (!acceptReply(reply))
            return false;

        // optiboot acknowledges CHIP_ERASE and erases each page on PROG_PAGE;
        // other STK500v1 bootloaders may still be finishing the erase, so give
        // them a moment to settle before the first page write.
        if (!sleepInterruptible(kChipEraseSettleMs))
            return false;

        m_reporter.finish(0);
        m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Target flash erase complete."));
        return true;
    }

    // ---- Phase 3: write -----------------------------------------------------

    bool programPage(const AvrPage& page)
    {
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (!loadAddress(page.start))
                return false;
            const int resyncsBefore = m_resyncCount;

            QByteArray request;
            request.reserve(page.data.size() + 6);
            request.append(static_cast<char>(kCmdProgPage));
            request.append(static_cast<char>((page.data.size() >> 8) & 0xFF));
            request.append(static_cast<char>(page.data.size() & 0xFF));
            request.append(static_cast<char>(kMemTypeFlash));
            request.append(page.data);
            request.append(static_cast<char>(kStkEop));

            StkReply reply = exchange(request, 0, QStringLiteral("PROG_PAGE (0x64)"), kProgPageTimeoutMs, true);
            if (!acceptReply(reply))
                return false;
            if (m_resyncCount == resyncsBefore) {
                invalidateExtAddressIfNeeded(page.start);
                return true;
            }
            // The bootloader was resynchronized while this page was in flight;
            // reload the address and program the page again so the extended
            // address byte is guaranteed to be current.
        }
        return true;
    }

    bool writePages()
    {
        m_reporter.begin(FlashPhase::Writing);
        m_writeStarted = true;
        m_context.reportLog(LogLevel::Info,
                            QCoreApplication::translate("Backends", "Writing %1 bytes in %2 page(s) of %3 bytes...")
                                .arg(m_payloadSize)
                                .arg(static_cast<int>(m_pages.size()))
                                .arg(m_pageSize));

        quint64 written = 0;
        for (const AvrPage& page : m_pages) {
            if (!checkCancel())
                return false;
            if (!programPage(page))
                return false;
            written += page.payloadBytes;
            m_reporter.update(written);
        }
        m_reporter.finish(m_payloadSize);
        m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Wrote %1 bytes to AVR flash.").arg(m_payloadSize));
        return true;
    }

    // ---- Phase 4: verify ----------------------------------------------------

    bool readPage(const AvrPage& page, QByteArray* data)
    {
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (!loadAddress(page.start))
                return false;
            const int resyncsBefore = m_resyncCount;

            QByteArray request;
            request.append(static_cast<char>(kCmdReadPage));
            request.append(static_cast<char>((m_pageSize >> 8) & 0xFF));
            request.append(static_cast<char>(m_pageSize & 0xFF));
            request.append(static_cast<char>(kMemTypeFlash));
            request.append(static_cast<char>(kStkEop));

            StkReply reply = exchange(request, m_pageSize, QStringLiteral("READ_PAGE (0x74)"), kReadPageTimeoutMs, true);
            if (!acceptReply(reply))
                return false;
            if (reply.payload.size() != m_pageSize) {
                m_error = QCoreApplication::translate("Backends", "The AVR bootloader returned %1 byte(s) instead of a full %2-byte page.")
                              .arg(static_cast<int>(reply.payload.size()))
                              .arg(m_pageSize);
                return false;
            }
            if (m_resyncCount == resyncsBefore) {
                *data = reply.payload;
                invalidateExtAddressIfNeeded(page.start);
                return true;
            }
            // Resynchronized mid-read; reload the address and read the page again.
        }
        m_error = QCoreApplication::translate("Backends", "The AVR bootloader kept losing synchronization while reading flash at %1.").arg(hexAvr(page.start));
        return false;
    }

    bool verifyPages()
    {
        if (!m_context.options.verify)
            return true;

        m_reporter.begin(FlashPhase::Verifying);
        m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Verifying %1 bytes...").arg(m_payloadSize));

        quint64 verified = 0;
        for (const AvrPage& page : m_pages) {
            if (!checkCancel())
                return false;
            QByteArray readData;
            if (!readPage(page, &readData))
                return false;
            for (int index = 0; index < m_pageSize; ++index) {
                const quint8 expected = static_cast<quint8>(page.data.at(index));
                const quint8 actual = static_cast<quint8>(readData.at(index));
                if (expected != actual) {
                    const quint64 address = static_cast<quint64>(page.start) + static_cast<quint64>(index);
                    m_error = QCoreApplication::translate("Backends", "Verification failed at address %1: expected %2, read %3. Check the power supply, wiring, and baud rate, and try again.")
                                  .arg(hexAvr(address), hexByte(expected), hexByte(actual));
                    return false;
                }
            }
            verified += page.payloadBytes;
            m_reporter.update(verified);
        }
        if (verified != m_payloadSize) {
            m_error = QCoreApplication::translate("Backends", "Internal error: verification did not cover the whole firmware image.");
            return false;
        }
        m_reporter.finish(m_payloadSize);
        m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Verification passed (%1 bytes).").arg(m_payloadSize));
        return true;
    }

    // ---- Phase 5: leave programming mode (reset) ----------------------------

    bool leaveProgramMode()
    {
        if (!m_context.options.reset)
            return true;

        m_reporter.begin(FlashPhase::Resetting);
        m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Leaving programming mode and starting the application..."));

        const QByteArray request = commandWithEop(kCmdLeaveProgMode);
        // Do not resynchronize here: the bootloader may already be resetting
        // into the application before it answers.
        StkReply reply = exchange(request, 0, QStringLiteral("LEAVE_PROGMODE (0x51)"), kCommandTimeoutMs, false);
        if (reply.cancelled || m_cancelled || isCancelled()) {
            m_cancelled = true;
            return false;
        }
        if (!reply.ok) {
            // Programming and verification already succeeded; optiboot starts the
            // application on its own after leaving programming mode even if the
            // acknowledgement is missed.
            m_context.reportLog(LogLevel::Warning,
                                QCoreApplication::translate("Backends", "The AVR bootloader did not acknowledge leaving programming mode (%1). The board should start the application automatically when the bootloader times out.")
                                    .arg(reply.error.isEmpty() ? QCoreApplication::translate("Backends", "no acknowledgement") : reply.error));
            m_reporter.finish(m_payloadSize);
            return true;
        }
        m_reporter.finish(m_payloadSize);
        m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Application started."));
        return true;
    }

    const FlashContext& m_context;
    TransportFactory m_factory;
    QElapsedTimer m_totalTimer;
    ProgressReporter m_reporter;

    std::unique_ptr<ByteTransport> m_transport;
    bool m_opened = false;
    QString m_error;
    bool m_cancelled = false;
    QString m_port;
    qint32 m_baud = 115200;
    quint64 m_payloadSize = 0;

    quint64 m_flashSize = 0; // 0 when the signature is unknown
    int m_pageSize = kUnknownPageSize;
    QString m_partName;
    QList<FirmwareSegment> m_segments;
    QList<AvrPage> m_pages;
    int m_lastExtByte = -1;
    int m_resyncCount = 0;
    bool m_writeStarted = false;
};

} // namespace

Stk500Backend::Stk500Backend(TransportFactory factory)
    : m_factory(std::move(factory))
{
}

BackendCapabilities Stk500Backend::capabilities() const
{
    return backendCapabilities(BackendKind::Stk500Serial);
}

bool Stk500Backend::supportsImage(const FirmwareImage& image, QString* reason) const
{
    return validateAvrImage(image, reason);
}

FlashResult Stk500Backend::flash(const FlashContext& context)
{
    Stk500Session session(context, m_factory);
    return session.run();
}

} // namespace swp
