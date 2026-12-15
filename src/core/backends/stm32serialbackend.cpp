// SPDX-License-Identifier: MIT
#include "core/backends/stm32serialbackend.h"

#include "core/firmware/firmwareimage.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QList>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <utility>

namespace swp {
namespace {

// ---------------------------------------------------------------------------
// STM32 AN3155 (USART bootloader) wire protocol
// ---------------------------------------------------------------------------
//
// Serial framing: 8 data bits, even parity, 1 stop bit (8E1).
//
// Every command starts with the command byte followed by its one's complement
// (XOR 0xFF); the bootloader answers with ACK (0x79) or NACK (0x1F). While a
// long operation is running the bootloader may also send BUSY (0x76).
//
//   Sync        host: 0x7F                          -> ACK (first sync after reset)
//               The ROM ACKs the first 0x7F after reset and answers NACK to
//               later sync bytes; a NACK therefore means the target is already
//               synchronized and ready for commands, and is accepted as such.
//   GET         host: 00 FF                         -> ACK, N, version, cmds[N], ACK
//               (N + 1 bytes follow N: one version byte plus N command codes)
//   GET ID      host: 02 FD                         -> ACK, N (= 1), PID MSB, PID LSB, ACK
//   READ        host: 11 EE                         -> ACK
//               host: addr[4] MSB first, XOR(addr)   -> ACK
//               host: (len-1), ~(len-1)               -> ACK, data[len]
//               (1 <= len <= 256; no trailing ACK; aligned reads are used)
//   WRITE       host: 31 CE                         -> ACK
//               host: addr[4] MSB first, XOR(addr)   -> ACK
//               host: (len-1), data[len], XOR((len-1), data...) -> ACK
//               (len is a multiple of 4, 4 <= len <= 256; AN3155 requires
//                N+1 to be a multiple of 4 and the address to be 4-byte
//                aligned, so partial chunks are padded with 0xFF.)
//   ERASE       host: 43 BC                         -> ACK
//               host: FF 00 (global mass erase)      -> ACK (after erase)
//   EXT ERASE   host: 44 BB                         -> ACK
//               host: FF FF (0xFFFF = mass erase), checksum 0x00 -> ACK
//               (checksum is the XOR of all bytes after the command, i.e.
//                0xFF ^ 0xFF = 0x00)
//   GO          host: 21 DE                         -> ACK
//               host: addr[4] MSB first, XOR(addr)   -> ACK, then jumps
//
// Chunk size is capped at 256 bytes; addresses are 32-bit big-endian.
// ---------------------------------------------------------------------------

constexpr quint8 kAck = 0x79;
constexpr quint8 kNack = 0x1F;
constexpr quint8 kBusy = 0x76;
constexpr quint8 kSyncByte = 0x7F;

constexpr quint8 kCmdGet = 0x00;
constexpr quint8 kCmdGetId = 0x02;
constexpr quint8 kCmdRead = 0x11;
constexpr quint8 kCmdGo = 0x21;
constexpr quint8 kCmdWrite = 0x31;
constexpr quint8 kCmdErase = 0x43;
constexpr quint8 kCmdExtendedErase = 0x44;

constexpr int kMaxChunkBytes = 256;
constexpr quint64 kAddressSpaceEnd = 0x100000000ULL; // 4 GiB, 32-bit addresses

// Timeouts in milliseconds. Data frames use a generous write timeout so slow
// baud rates (the ROM bootloader accepts down to 1200 baud) still complete.
constexpr int kWriteTimeoutMs = 5000;
constexpr int kShortAckTimeoutMs = 1500;
constexpr int kReplyTimeoutMs = 2000;
constexpr int kDataReadTimeoutMs = 5000;
constexpr int kWriteAckTimeoutMs = 10000;
constexpr int kEraseAckTimeoutMs = 30000;
constexpr int kGoAckTimeoutMs = 2000;
constexpr int kSyncAttempts = 5;
constexpr int kSyncReadTimeoutMs = 350;
constexpr int kAckPollSliceMs = 100;
// A read that fails faster than this is an I/O error rather than a timeout.
constexpr int kFastFailureThresholdMs = 20;
// Progress updates are throttled to roughly 20-30 per second; phase boundaries
// and the final state are always reported.
constexpr int kProgressIntervalMs = 50;

QString hexValue(quint64 value, int digits)
{
    return QStringLiteral("0x%1").arg(value, digits, 16, QLatin1Char('0'));
}

QString hex32(quint64 value)
{
    return hexValue(value, 8);
}

QString hex16(quint64 value)
{
    return hexValue(value, 4);
}

QString hexByte(quint64 value)
{
    return hexValue(value, 2);
}

QString unknownTransportError()
{
    return QCoreApplication::translate("Backends", "unknown transport error");
}

// Validates everything the STM32 backend needs before a port is opened. The
// STM32 bootloader uses 32-bit addresses and 4-byte aligned writes; images with
// segments outside the 32-bit range cannot be expressed on the wire.
bool validateStm32Image(const FirmwareImage& image, QString* reason)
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
        if (segment.address > 0xFFFFFFFFULL) {
            return fail(QCoreApplication::translate("Backends", "The firmware segment at address %1 is outside the 32-bit address range supported by the STM32 bootloader.")
                            .arg(hex32(segment.address)));
        }
        // `address` is known to fit in 32 bits, so endAddress() cannot overflow.
        if (segment.endAddress() > kAddressSpaceEnd) {
            return fail(QCoreApplication::translate("Backends", "The firmware segment at address %1 extends beyond the 32-bit address range supported by the STM32 bootloader.")
                            .arg(hex32(segment.address)));
        }
        if (!first && segment.address < previousEnd) {
            return fail(QCoreApplication::translate("Backends", "The firmware image contains overlapping segments; only non-overlapping images can be written safely."));
        }
        previousEnd = segment.endAddress();
        first = false;
    }

    if (image.hasEntryPoint && image.entryPoint > 0xFFFFFFFFULL) {
        return fail(QCoreApplication::translate("Backends", "The firmware entry point %1 is outside the 32-bit address range supported by the STM32 bootloader.")
                        .arg(hex32(image.entryPoint)));
    }
    return true;
}

// Reports phase progress with a monotonic overall fraction. Enabled phases split
// the bar as erase 10%, write 60%, verify 25%, reset 5%, renormalized so that
// disabled options do not leave unreachable gaps. bytesDone/bytesTotal describe
// the current phase and bytesTotal is always the image payload size.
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

struct WriteOp {
    quint32 address = 0;
    QByteArray data;
    quint32 payloadBytes = 0;
};

struct AckWait {
    bool ack = false;
    bool nack = false;
    bool cancelled = false;
    QString error;
};

// One flash operation. Owns the transport and guarantees it is closed on every
// return path, including early validation failures and cancellations.
class Stm32Session {
public:
    Stm32Session(const FlashContext& context, TransportFactory factory)
        : m_context(context)
        , m_factory(std::move(factory))
        , m_reporter(context, m_totalTimer)
    {
        m_payloadSize = context.image.payloadSize();
        m_totalTimer.start();
    }

    ~Stm32Session()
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
        if (!validateStm32Image(image, &reason)) {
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
            m_transport = m_factory(m_port, m_baud, /*evenParity=*/true);
        } else {
            if (!isSerialTransportAvailable()) {
                m_error = QCoreApplication::translate("Backends", "Serial port support is not available in this build. Rebuild with Qt Serial Port enabled to flash over UART.");
                return finishFailure();
            }
            m_transport = defaultSerialTransportFactory(m_port, m_baud, true);
        }
        if (!m_transport) {
            m_error = QCoreApplication::translate("Backends", "No serial transport is available for port %1. Serial port support may be missing from this build.").arg(m_port);
            return finishFailure();
        }

        m_reporter.begin(FlashPhase::Preparing);
        m_context.reportLog(LogLevel::Info,
                            QCoreApplication::translate("Backends", "Opening serial port %1 at %2 baud (8E1)...")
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
        if (!erase())
            return finishFailure();
        if (!program())
            return finishFailure();
        if (!verify())
            return finishFailure();
        if (!resetTarget())
            return finishFailure();

        m_reporter.completed();
        FlashResult result;
        result.success = true;
        result.bytesWritten = m_payloadSize;
        result.bytesVerified = options.verify ? m_payloadSize : 0;
        result.elapsedMs = m_totalTimer.elapsed();
        result.summary = QCoreApplication::translate("Backends", "Flashed %1 bytes to the STM32 target.").arg(m_payloadSize);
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
            m_error = QCoreApplication::translate("Backends", "The STM32 flash operation failed.");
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
            m_error = QCoreApplication::translate("Backends", "Failed to send %1 to the STM32 bootloader: %2")
                          .arg(what, writeError.isEmpty() ? unknownTransportError() : writeError);
            return false;
        }
        return true;
    }

    bool readBytes(qsizetype count, int timeoutMs, const QString& what, QByteArray* out)
    {
        if (!checkCancel())
            return false;
        QString readError;
        const QByteArray data = m_transport->readExact(count, timeoutMs, &readError);
        if (data.size() == count) {
            *out = data;
            return true;
        }
        if (isCancelled()) {
            m_cancelled = true;
            return false;
        }
        m_error = QCoreApplication::translate("Backends", "No complete response from the STM32 bootloader while waiting for %1: %2")
                      .arg(what, readError.isEmpty()
                                     ? QCoreApplication::translate("Backends", "incomplete response")
                                     : readError);
        return false;
    }

    // Reads a single ACK/NACK byte with cancellation polling. This is used for
    // the long flash-write and mass-erase waits (up to 30 s); a read that fails
    // almost immediately is reported as an I/O error instead of spinning.
    AckWait waitForAck(int timeoutMs, const QString& what)
    {
        AckWait result;
        QElapsedTimer timer;
        timer.start();
        while (true) {
            if (isCancelled()) {
                m_cancelled = true;
                result.cancelled = true;
                return result;
            }
            const qint64 remaining = static_cast<qint64>(timeoutMs) - timer.elapsed();
            if (remaining <= 0) {
                result.error = QCoreApplication::translate("Backends", "Timed out after %1 s while waiting for the %2 acknowledgement.")
                                   .arg(static_cast<double>(timeoutMs) / 1000.0, 0, 'f', 1)
                                   .arg(what);
                return result;
            }
            const int slice = static_cast<int>(qMin<qint64>(remaining, kAckPollSliceMs));
            QElapsedTimer sliceTimer;
            sliceTimer.start();
            QString readError;
            const QByteArray reply = m_transport->readExact(1, slice, &readError);
            if (isCancelled()) {
                m_cancelled = true;
                result.cancelled = true;
                return result;
            }
            if (reply.size() == 1) {
                const quint8 byte = static_cast<quint8>(reply.at(0));
                if (byte == kAck) {
                    result.ack = true;
                    return result;
                }
                if (byte == kNack) {
                    result.nack = true;
                    return result;
                }
                if (byte == kBusy) {
                    // The bootloader is still busy; keep waiting until the
                    // overall timeout expires.
                    continue;
                }
                result.error = QCoreApplication::translate("Backends", "Unexpected response byte %1 from the STM32 bootloader while waiting for the %2 acknowledgement (expected ACK 0x79).")
                                   .arg(hexByte(byte), what);
                return result;
            }
            // An empty reply is either a read timeout or a transport error. A
            // real timeout blocks for the requested slice; an immediate failure
            // means the transport is broken, so report it right away.
            if (slice >= kFastFailureThresholdMs && sliceTimer.elapsed() < kFastFailureThresholdMs) {
                result.error = QCoreApplication::translate("Backends", "Failed to read the %1 acknowledgement from the STM32 bootloader: %2")
                                   .arg(what, readError.isEmpty() ? unknownTransportError() : readError);
                return result;
            }
        }
    }

    AckWait sendCommand(quint8 command, int ackTimeoutMs, const QString& label)
    {
        QByteArray frame;
        frame.append(static_cast<char>(command));
        frame.append(static_cast<char>(command ^ 0xFF));
        AckWait result;
        const QString commandText = QCoreApplication::translate("Backends", "the %1 command").arg(label);
        if (!writeBytes(frame, commandText, kWriteTimeoutMs)) {
            result.cancelled = m_cancelled;
            result.error = m_error;
            return result;
        }
        return waitForAck(ackTimeoutMs, label);
    }

    bool requireCommandAck(const AckWait& wait, const QString& label)
    {
        if (wait.ack)
            return true;
        if (wait.cancelled) {
            m_cancelled = true;
            return false;
        }
        if (wait.nack) {
            m_error = QCoreApplication::translate("Backends", "The STM32 bootloader rejected the %1 command (NACK). Check that the target is in its system bootloader and that the command is supported.")
                          .arg(label);
        } else {
            m_error = wait.error;
        }
        return false;
    }

    bool requireAddressAck(const AckWait& wait, const QString& what)
    {
        if (wait.ack)
            return true;
        if (wait.cancelled) {
            m_cancelled = true;
            return false;
        }
        if (wait.nack) {
            m_error = QCoreApplication::translate("Backends", "The STM32 bootloader rejected %1 (NACK). Check that the address is valid memory for this device.")
                          .arg(what);
        } else {
            m_error = wait.error;
        }
        return false;
    }

    bool sendAddress(quint32 address, const QString& what, int ackTimeoutMs = kShortAckTimeoutMs)
    {
        QByteArray frame(5, '\0');
        frame[0] = static_cast<char>((address >> 24) & 0xFF);
        frame[1] = static_cast<char>((address >> 16) & 0xFF);
        frame[2] = static_cast<char>((address >> 8) & 0xFF);
        frame[3] = static_cast<char>(address & 0xFF);
        frame[4] = static_cast<char>(static_cast<quint8>(frame[0]) ^ static_cast<quint8>(frame[1])
                                     ^ static_cast<quint8>(frame[2]) ^ static_cast<quint8>(frame[3]));
        if (!writeBytes(frame, what, kWriteTimeoutMs))
            return false;
        return requireAddressAck(waitForAck(ackTimeoutMs, what), what);
    }

    bool readFinalAck(const QString& label)
    {
        QByteArray byte;
        if (!readBytes(1, kReplyTimeoutMs, QCoreApplication::translate("Backends", "the %1 acknowledgement").arg(label), &byte))
            return false;
        const quint8 value = static_cast<quint8>(byte.at(0));
        if (value == kAck)
            return true;
        if (value == kNack) {
            m_error = QCoreApplication::translate("Backends", "The STM32 bootloader rejected the %1 command (NACK).").arg(label);
        } else {
            m_error = QCoreApplication::translate("Backends", "Unexpected response byte %1 from the STM32 bootloader after the %2 command (expected ACK 0x79).")
                          .arg(hexByte(value), label);
        }
        return false;
    }

    // ---- Phase 1: synchronize and identify the target ----------------------

    bool prepare()
    {
        if (!synchronize())
            return false;
        if (!readBootloaderInfo()) {
            if (m_alreadySynchronized && !m_cancelled) {
                m_error += QLatin1Char(' ')
                    + QCoreApplication::translate("Backends", "The target answered the sync byte with NACK as if it was already synchronized, but did not accept the next command; reset the board into bootloader mode and try again.");
            }
            return false;
        }
        if (!planWrites())
            return false;
        return true;
    }

    bool synchronize()
    {
        m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Synchronizing with the STM32 bootloader..."));
        QString lastProblem;
        const QByteArray syncByte(1, static_cast<char>(kSyncByte));
        for (int attempt = 1; attempt <= kSyncAttempts; ++attempt) {
            if (!checkCancel())
                return false;
            // Drop any stale bytes (for example a late ACK from a previous
            // attempt) before sending the synchronization byte again.
            m_transport->clearInput();
            QString writeError;
            if (!m_transport->writeAll(syncByte, &writeError, kWriteTimeoutMs)) {
                if (isCancelled()) {
                    m_cancelled = true;
                    return false;
                }
                m_error = QCoreApplication::translate("Backends", "Failed to send the synchronization byte to the STM32 bootloader: %1")
                              .arg(writeError.isEmpty() ? unknownTransportError() : writeError);
                return false;
            }
            if (isCancelled()) {
                m_cancelled = true;
                return false;
            }
            QString readError;
            const QByteArray reply = m_transport->readExact(1, kSyncReadTimeoutMs, &readError);
            if (isCancelled()) {
                m_cancelled = true;
                return false;
            }
            if (reply.size() == 1) {
                const quint8 byte = static_cast<quint8>(reply.at(0));
                if (byte == kAck) {
                    m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Synchronized with the STM32 bootloader."));
                    return true;
                }
                if (byte == kNack) {
                    // The ROM bootloader acknowledges the first sync byte after
                    // reset and NACKs every later one. A NACK therefore means
                    // the target is already synchronized and ready for commands.
                    m_alreadySynchronized = true;
                    m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "The target was already synchronized with the bootloader (sync byte answered with NACK); continuing."));
                    return true;
                }
                lastProblem = QCoreApplication::translate("Backends", "unexpected byte %1").arg(hexByte(byte));
                m_transport->clearInput();
            } else {
                lastProblem = readError.isEmpty()
                    ? QCoreApplication::translate("Backends", "no response")
                    : readError;
            }
        }

        m_error = QCoreApplication::translate("Backends", "Could not synchronize with the STM32 bootloader on %1 after %2 attempts (%3). Check that BOOT0 is held high (or the BOOT button is held) while resetting the board, that the USART TX/RX lines are wired correctly, and that the selected baud rate (%4) is supported by the target.")
                      .arg(m_port)
                      .arg(kSyncAttempts)
                      .arg(lastProblem)
                      .arg(m_baud);
        return false;
    }

    bool readBootloaderInfo()
    {
        // GET (0x00): ACK, N, version, command codes[N], ACK. N + 1 bytes follow
        // the length byte: one protocol version byte and N command bytes.
        const QString getLabel = QStringLiteral("GET (0x00)");
        AckWait ack = sendCommand(kCmdGet, kShortAckTimeoutMs, getLabel);
        if (!requireCommandAck(ack, getLabel))
            return false;

        QByteArray lengthByte;
        if (!readBytes(1, kReplyTimeoutMs, QCoreApplication::translate("Backends", "the GET (0x00) reply length"), &lengthByte))
            return false;
        const int lengthField = static_cast<quint8>(lengthByte.at(0));
        if (lengthField < 1 || lengthField > 64) {
            m_error = QCoreApplication::translate("Backends", "The STM32 bootloader returned an invalid GET (0x00) reply length (%1).").arg(lengthField);
            return false;
        }
        QByteArray reply;
        if (!readBytes(lengthField + 1, kReplyTimeoutMs, QCoreApplication::translate("Backends", "the GET (0x00) reply"), &reply))
            return false;
        if (!readFinalAck(getLabel))
            return false;

        const quint8 protocolVersion = static_cast<quint8>(reply.at(0));
        m_commands.clear();
        for (int index = 0; index < lengthField; ++index)
            m_commands.append(static_cast<quint8>(reply.at(1 + index)));

        // GET ID (0x02): ACK, N, PID bytes[N + 1], ACK. STM32 returns N = 1 and
        // two PID bytes (MSB first).
        const QString getIdLabel = QStringLiteral("GET ID (0x02)");
        ack = sendCommand(kCmdGetId, kShortAckTimeoutMs, getIdLabel);
        if (!requireCommandAck(ack, getIdLabel))
            return false;
        QByteArray idLengthByte;
        if (!readBytes(1, kReplyTimeoutMs, QCoreApplication::translate("Backends", "the GET ID (0x02) reply length"), &idLengthByte))
            return false;
        const int idLengthField = static_cast<quint8>(idLengthByte.at(0));
        if (idLengthField < 1 || idLengthField > 15) {
            m_error = QCoreApplication::translate("Backends", "The STM32 bootloader returned an invalid GET ID (0x02) reply length (%1).").arg(idLengthField);
            return false;
        }
        QByteArray idReply;
        if (!readBytes(idLengthField + 1, kReplyTimeoutMs, QCoreApplication::translate("Backends", "the GET ID (0x02) reply"), &idReply))
            return false;
        if (!readFinalAck(getIdLabel))
            return false;
        const quint16 pid = static_cast<quint16>((static_cast<quint8>(idReply.at(0)) << 8) | static_cast<quint8>(idReply.at(1)));

        m_context.reportLog(LogLevel::Info,
                            QCoreApplication::translate("Backends", "STM32 bootloader protocol version %1; %2 command(s) reported.")
                                .arg(hexByte(protocolVersion))
                                .arg(static_cast<int>(m_commands.size())));
        m_context.reportLog(LogLevel::Info,
                            QCoreApplication::translate("Backends", "Target device ID: %1.").arg(hex16(pid)));

        // Verify that the bootloader advertises every command this operation
        // needs before erasing or writing anything.
        const auto hasCommand = [this](quint8 code) { return m_commands.contains(code); };
        m_extendedEraseSupported = hasCommand(kCmdExtendedErase);
        m_standardEraseSupported = hasCommand(kCmdErase);

        if (!hasCommand(kCmdWrite)) {
            m_error = QCoreApplication::translate("Backends", "The STM32 bootloader does not report support for the WRITE command (0x31), so this target cannot be flashed with this backend.");
            return false;
        }
        if (m_context.options.erase && !m_extendedEraseSupported && !m_standardEraseSupported) {
            m_error = QCoreApplication::translate("Backends", "The STM32 bootloader does not report support for chip erase (0x43 or 0x44). Disable the erase option and try again.");
            return false;
        }
        if (m_context.options.verify && !hasCommand(kCmdRead)) {
            m_error = QCoreApplication::translate("Backends", "The STM32 bootloader does not report support for the READ command (0x11), so verification cannot be performed. Disable the verify option and try again.");
            return false;
        }
        if (m_context.options.reset && !hasCommand(kCmdGo)) {
            m_error = QCoreApplication::translate("Backends", "The STM32 bootloader does not report support for the GO command (0x21), so the firmware cannot be started automatically. Disable the reset option and reset the board manually.");
            return false;
        }
        return true;
    }

    // Builds 4-byte aligned, <= 256-byte write chunks. Segments that share an
    // aligned word are merged; bytes outside the image are padded with 0xFF so
    // every WRITE command satisfies the AN3155 alignment rule.
    bool planWrites()
    {
        m_segments = m_context.image.segments;
        std::sort(m_segments.begin(), m_segments.end(), [](const FirmwareSegment& left, const FirmwareSegment& right) {
            return left.address < right.address;
        });

        struct Span {
            quint64 start = 0;
            quint64 end = 0;
        };
        QList<Span> spans;
        for (const FirmwareSegment& segment : m_segments) {
            const quint64 start = segment.address & ~0x3ULL;
            const quint64 end = (segment.endAddress() + 0x3ULL) & ~0x3ULL;
            if (!spans.isEmpty() && start <= spans.last().end) {
                spans.last().end = qMax(spans.last().end, end);
            } else {
                spans.append({start, end});
            }
        }

        m_writeOps.clear();
        quint64 payloadCounted = 0;
        for (const Span& span : spans) {
            for (quint64 chunkStart = span.start; chunkStart < span.end; chunkStart += kMaxChunkBytes) {
                const quint64 chunkEnd = qMin<quint64>(chunkStart + kMaxChunkBytes, span.end);
                const quint64 chunkLength = chunkEnd - chunkStart;
                if (chunkLength == 0 || chunkLength > kMaxChunkBytes || (chunkLength % 4) != 0
                    || chunkStart > 0xFFFFFFFFULL) {
                    m_error = QCoreApplication::translate("Backends", "Internal error: the firmware image could not be split into aligned STM32 write chunks.");
                    return false;
                }
                WriteOp op;
                op.address = static_cast<quint32>(chunkStart);
                op.data = QByteArray(static_cast<qsizetype>(chunkLength), static_cast<char>(0xFF));
                for (const FirmwareSegment& segment : m_segments) {
                    const quint64 overlapStart = qMax(segment.address, chunkStart);
                    const quint64 overlapEnd = qMin(segment.endAddress(), chunkEnd);
                    if (overlapEnd <= overlapStart)
                        continue;
                    const qsizetype destinationOffset = static_cast<qsizetype>(overlapStart - chunkStart);
                    const qsizetype sourceOffset = static_cast<qsizetype>(overlapStart - segment.address);
                    const qsizetype length = static_cast<qsizetype>(overlapEnd - overlapStart);
                    std::memcpy(op.data.data() + destinationOffset,
                                segment.data.constData() + sourceOffset,
                                static_cast<size_t>(length));
                    op.payloadBytes += static_cast<quint32>(length);
                    payloadCounted += static_cast<quint64>(length);
                }
                m_writeOps.append(op);
            }
        }
        if (payloadCounted != m_payloadSize) {
            m_error = QCoreApplication::translate("Backends", "Internal error: the write plan does not cover the whole firmware image.");
            return false;
        }
        return true;
    }

    // ---- Phase 2: erase -----------------------------------------------------

    bool erase()
    {
        if (!m_context.options.erase)
            return true;

        m_reporter.begin(FlashPhase::Erasing);
        m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Erasing target flash (global mass erase)..."));

        bool erased = false;
        if (m_extendedEraseSupported) {
            // Extended Erase (0x44): after the command ACK send 0xFFFF (number
            // of pages - 1; 0xFFFF selects a global mass erase) followed by the
            // checksum 0x00, then wait up to 30 s for the completion ACK.
            const QString label = QStringLiteral("extended erase (0x44)");
            AckWait ack = sendCommand(kCmdExtendedErase, kShortAckTimeoutMs, label);
            if (ack.ack) {
                QByteArray parameters;
                parameters.append(static_cast<char>(0xFF));
                parameters.append(static_cast<char>(0xFF));
                parameters.append(static_cast<char>(0x00));
                if (!writeBytes(parameters, QCoreApplication::translate("Backends", "the extended erase parameters"), kWriteTimeoutMs))
                    return false;
                ack = waitForAck(kEraseAckTimeoutMs, label);
            }
            if (ack.ack) {
                erased = true;
            } else if (ack.cancelled || m_cancelled) {
                m_cancelled = true;
                return false;
            } else if (ack.nack) {
                if (!m_standardEraseSupported) {
                    m_error = QCoreApplication::translate("Backends", "The STM32 bootloader rejected the extended erase command (NACK) and does not report support for the standard erase command (0x43). Some devices do not support a global mass erase; you can disable the erase option and try again.");
                    return false;
                }
                m_context.reportLog(LogLevel::Warning,
                                    QCoreApplication::translate("Backends", "The extended erase command was rejected; falling back to standard chip erase (0x43)."));
            } else {
                m_error = ack.error.isEmpty()
                    ? QCoreApplication::translate("Backends", "The STM32 bootloader did not acknowledge the extended erase command.")
                    : ack.error;
                return false;
            }
        }

        if (!erased) {
            if (!m_standardEraseSupported) {
                m_error = QCoreApplication::translate("Backends", "The STM32 bootloader does not support chip erase (commands 0x43 and 0x44 are not reported by GET). Disable the erase option and try again.");
                return false;
            }
            // Standard Erase (0x43): after the command ACK send 0xFF (global
            // mass erase) and its complement 0x00, then wait for the ACK.
            const QString label = QStringLiteral("chip erase (0x43)");
            AckWait ack = sendCommand(kCmdErase, kShortAckTimeoutMs, label);
            if (!requireCommandAck(ack, label))
                return false;
            QByteArray parameters;
            parameters.append(static_cast<char>(0xFF));
            parameters.append(static_cast<char>(0x00));
            if (!writeBytes(parameters, QCoreApplication::translate("Backends", "the chip erase parameters"), kWriteTimeoutMs))
                return false;
            ack = waitForAck(kEraseAckTimeoutMs, label);
            if (ack.ack) {
                erased = true;
            } else if (ack.cancelled || m_cancelled) {
                m_cancelled = true;
                return false;
            } else if (ack.nack) {
                m_error = QCoreApplication::translate("Backends", "The STM32 bootloader rejected the chip erase command (NACK). Some devices do not support a global mass erase; you can disable the erase option and try again.");
                return false;
            } else {
                m_error = ack.error.isEmpty()
                    ? QCoreApplication::translate("Backends", "The STM32 bootloader did not acknowledge the chip erase command.")
                    : ack.error;
                return false;
            }
        }

        m_reporter.finish(0);
        m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Target flash erase complete."));
        return true;
    }

    // ---- Phase 3: write -----------------------------------------------------

    bool writeMemory(quint32 address, const QByteArray& data)
    {
        const QString addressText = hex32(address);
        const QString writeLabel = QStringLiteral("WRITE (0x31)");
        AckWait ack = sendCommand(kCmdWrite, kShortAckTimeoutMs, writeLabel);
        if (!requireCommandAck(ack, writeLabel))
            return false;
        if (!sendAddress(address, QCoreApplication::translate("Backends", "the WRITE address %1").arg(addressText)))
            return false;

        // After the address ACK the host sends N = length - 1, the data bytes,
        // and the XOR checksum of N and every data byte in one packet.
        quint8 checksum = static_cast<quint8>(data.size() - 1);
        QByteArray frame;
        frame.reserve(data.size() + 2);
        frame.append(static_cast<char>(checksum));
        frame.append(data);
        for (const char byte : data)
            checksum ^= static_cast<quint8>(byte);
        frame.append(static_cast<char>(checksum));

        if (!writeBytes(frame, QCoreApplication::translate("Backends", "the WRITE data for address %1").arg(addressText), kWriteTimeoutMs))
            return false;
        ack = waitForAck(kWriteAckTimeoutMs, writeLabel);
        if (ack.ack)
            return true;
        if (ack.cancelled) {
            m_cancelled = true;
            return false;
        }
        if (ack.nack) {
            m_error = QCoreApplication::translate("Backends", "The STM32 bootloader rejected the write to address %1 (NACK). Check that the address is in writable flash and that flash is not write-protected.")
                          .arg(addressText);
        } else {
            m_error = QCoreApplication::translate("Backends", "The STM32 bootloader did not confirm the write to address %1: %2")
                          .arg(addressText, ack.error);
        }
        return false;
    }

    bool program()
    {
        m_reporter.begin(FlashPhase::Writing);
        m_writeStarted = true;
        m_context.reportLog(LogLevel::Info,
                            QCoreApplication::translate("Backends", "Writing %1 bytes in %2 chunk(s)...")
                                .arg(m_payloadSize)
                                .arg(static_cast<int>(m_writeOps.size())));

        quint64 written = 0;
        for (const WriteOp& op : m_writeOps) {
            if (!checkCancel())
                return false;
            if (!writeMemory(op.address, op.data))
                return false;
            written += op.payloadBytes;
            m_reporter.update(written);
        }
        m_reporter.finish(m_payloadSize);
        m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Wrote %1 bytes to target flash.").arg(m_payloadSize));
        return true;
    }

    // ---- Phase 4: verify ----------------------------------------------------

    // READ (0x11): command ACK, address + checksum ACK, length byte and its
    // complement ACK, then exactly `length` data bytes (1..256, no final ACK).
    bool readMemory(quint32 address, int length, QByteArray* data)
    {
        if (length < 1 || length > kMaxChunkBytes) {
            m_error = QCoreApplication::translate("Backends", "Internal error: invalid STM32 read size %1.").arg(length);
            return false;
        }
        const QString readLabel = QStringLiteral("READ (0x11)");
        const QString addressText = hex32(address);
        AckWait ack = sendCommand(kCmdRead, kShortAckTimeoutMs, readLabel);
        if (!requireCommandAck(ack, readLabel))
            return false;
        if (!sendAddress(address, QCoreApplication::translate("Backends", "the READ address %1").arg(addressText)))
            return false;

        const quint8 encodedLength = static_cast<quint8>(length - 1);
        QByteArray lengthFrame;
        lengthFrame.append(static_cast<char>(encodedLength));
        lengthFrame.append(static_cast<char>(encodedLength ^ 0xFF));
        const QString lengthLabel = QCoreApplication::translate("Backends", "READ length (address %1)").arg(addressText);
        if (!writeBytes(lengthFrame, QCoreApplication::translate("Backends", "the %1").arg(lengthLabel), kWriteTimeoutMs))
            return false;
        if (!requireCommandAck(waitForAck(kShortAckTimeoutMs, lengthLabel), lengthLabel))
            return false;

        QByteArray payload;
        if (!readBytes(length, kDataReadTimeoutMs, QCoreApplication::translate("Backends", "the READ data at %1").arg(addressText), &payload))
            return false;
        *data = payload;
        return true;
    }

    bool verify()
    {
        if (!m_context.options.verify)
            return true;

        m_reporter.begin(FlashPhase::Verifying);
        m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Verifying %1 bytes...").arg(m_payloadSize));

        quint64 verified = 0;
        for (const FirmwareSegment& segment : m_segments) {
            // Read back the 4-byte aligned span covering the segment; compare
            // only the image bytes and report the first mismatch with its
            // absolute address.
            const quint64 spanStart = segment.address & ~0x3ULL;
            const quint64 spanEnd = (segment.endAddress() + 0x3ULL) & ~0x3ULL;
            for (quint64 chunkStart = spanStart; chunkStart < spanEnd; chunkStart += kMaxChunkBytes) {
                if (!checkCancel())
                    return false;
                const quint64 chunkEnd = qMin<quint64>(chunkStart + kMaxChunkBytes, spanEnd);
                const int chunkLength = static_cast<int>(chunkEnd - chunkStart);
                QByteArray readData;
                if (!readMemory(static_cast<quint32>(chunkStart), chunkLength, &readData))
                    return false;

                const quint64 overlapStart = qMax(segment.address, chunkStart);
                const quint64 overlapEnd = qMin(segment.endAddress(), chunkEnd);
                for (quint64 address = overlapStart; address < overlapEnd; ++address) {
                    const quint8 expected = static_cast<quint8>(segment.data.at(static_cast<qsizetype>(address - segment.address)));
                    const quint8 actual = static_cast<quint8>(readData.at(static_cast<qsizetype>(address - chunkStart)));
                    if (expected != actual) {
                        m_error = QCoreApplication::translate("Backends", "Verification failed at address %1: expected %2, read %3. Check the power supply, wiring, and baud rate, and try again.")
                                      .arg(hex32(address), hexByte(expected), hexByte(actual));
                        return false;
                    }
                }
                verified += overlapEnd - overlapStart;
                m_reporter.update(verified);
            }
        }
        if (verified != m_payloadSize) {
            m_error = QCoreApplication::translate("Backends", "Internal error: verification did not cover the whole firmware image.");
            return false;
        }
        m_reporter.finish(m_payloadSize);
        m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Verification passed (%1 bytes).").arg(m_payloadSize));
        return true;
    }

    // ---- Phase 5: start the firmware ---------------------------------------

    bool resetTarget()
    {
        if (!m_context.options.reset)
            return true;

        const FirmwareImage& image = m_context.image;
        const quint64 target = image.hasEntryPoint ? image.entryPoint : image.minAddress();
        if (target > 0xFFFFFFFFULL) {
            m_error = QCoreApplication::translate("Backends", "The firmware start address %1 is outside the 32-bit address range supported by the STM32 bootloader.").arg(hex32(target));
            return false;
        }
        const QString addressText = hex32(target);

        m_reporter.begin(FlashPhase::Resetting);
        m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Starting firmware at %1...").arg(addressText));

        const QString goLabel = QStringLiteral("GO (0x21)");
        AckWait ack = sendCommand(kCmdGo, kShortAckTimeoutMs, goLabel);
        if (!requireCommandAck(ack, goLabel))
            return false;
        if (!sendAddress(static_cast<quint32>(target),
                         QCoreApplication::translate("Backends", "the GO address %1").arg(addressText),
                         kGoAckTimeoutMs))
            return false;

        m_reporter.finish(m_payloadSize);
        m_context.reportLog(LogLevel::Info, QCoreApplication::translate("Backends", "Target started; firmware is now running."));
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
    QList<quint8> m_commands;
    QList<FirmwareSegment> m_segments;
    QList<WriteOp> m_writeOps;
    bool m_extendedEraseSupported = false;
    bool m_standardEraseSupported = false;
    bool m_writeStarted = false;
    bool m_alreadySynchronized = false;
};

} // namespace

Stm32SerialBackend::Stm32SerialBackend(TransportFactory factory)
    : m_factory(std::move(factory))
{
}

BackendCapabilities Stm32SerialBackend::capabilities() const
{
    return backendCapabilities(BackendKind::Stm32Serial);
}

bool Stm32SerialBackend::supportsImage(const FirmwareImage& image, QString* reason) const
{
    return validateStm32Image(image, reason);
}

FlashResult Stm32SerialBackend::flash(const FlashContext& context)
{
    Stm32Session session(context, m_factory);
    return session.run();
}

} // namespace swp
