// SPDX-License-Identifier: MIT
#include "core/backends/stm32serialbackend.h"
#include "core/transport/serialtransport.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QThread>
#include <QtTest/QtTest>

#include <cmath>
#include <functional>
#include <memory>

namespace {

// ---------------------------------------------------------------------------
// Deterministic fake STM32 AN3155 bootloader.
//
// The fake speaks the wire protocol byte for byte (command + complement,
// address + XOR checksum, write packet with N = length - 1 and XOR checksum,
// length + complement for reads, mass erase parameters, GO) and stores data in
// a sparse memory map. Fault injection knobs make error paths deterministic
// without real serial ports or long timeouts.
// ---------------------------------------------------------------------------
class FakeStm32Device
{
public:
    struct WriteRecord {
        quint32 address = 0;
        QByteArray data;
    };
    struct DtrRtsCall {
        bool dtr = false;
        bool rts = false;
    };

    static constexpr quint8 kAck = 0x79;
    static constexpr quint8 kNack = 0x1F;
    static constexpr quint8 kSync = 0x7F;

    // ---- configuration ----
    QList<quint8> reportedCommands = {0x00, 0x01, 0x02, 0x11, 0x21, 0x31,
                                      0x43, 0x44, 0x63, 0x73, 0x82, 0x92};
    quint8 protocolVersion = 0x31;
    quint16 pid = 0x0413;
    bool failOpen = false;
    bool failWrites = false;
    bool failReads = false;
    bool startAlreadySynced = false;
    int ignoreSyncCount = 0;
    int silentWriteAckCount = 0;
    bool silentErase = false;
    bool nackExtendedErase = false;
    bool nackStandardErase = false;
    bool nackWriteAddress = false;
    int badAckCommand = -1; // command whose ACK is replaced by badAckByte (-1 = none)
    quint8 badAckByte = 0;
    bool corruptWrites = false;
    quint32 corruptWriteAddress = 0xFFFFFFFFu;
    int writeDelayMs = 0;
    std::function<void(quint32)> onWriteStored;
    std::function<void()> onEraseParams;
    std::function<void(quint8)> onCommand;

    // ---- observations ----
    int openCount = 0;
    int closeCount = 0;
    int clearInputCount = 0;
    int syncCount = 0;
    QList<quint8> commands;
    QList<WriteRecord> writes;
    QList<WriteRecord> reads;
    QList<DtrRtsCall> dtrRtsCalls;
    int eraseCount = 0;
    int extendedEraseCount = 0;
    int standardEraseCount = 0;
    bool goSeen = false;
    quint32 goAddress = 0;
    QHash<quint32, quint8> memory;

    // ---- ByteTransport surface (forwarded through a non-owning handle) ----
    bool open(QString* error)
    {
        ++openCount;
        if (failOpen) {
            if (error)
                *error = QStringLiteral("Simulated open failure: the port is busy.");
            return false;
        }
        m_open = true;
        if (startAlreadySynced) {
            m_state = State::Ready;
            startAlreadySynced = false;
        }
        return true;
    }

    void close()
    {
        ++closeCount;
        m_open = false;
    }

    bool isOpen() const { return m_open; }

    bool writeAll(const QByteArray& data, QString* error, int timeoutMs)
    {
        Q_UNUSED(timeoutMs)
        if (!m_open) {
            if (error)
                *error = QStringLiteral("Simulated write on a closed port.");
            return false;
        }
        if (failWrites) {
            if (error)
                *error = QStringLiteral("Simulated write failure.");
            return false;
        }
        for (const char byte : data)
            feed(static_cast<quint8>(byte));
        return true;
    }

    QByteArray readExact(qsizetype count, int timeoutMs, QString* error)
    {
        Q_UNUSED(timeoutMs)
        if (count == 0)
            return {};
        if (!m_open) {
            if (error)
                *error = QStringLiteral("Simulated read on a closed port.");
            return {};
        }
        if (failReads) {
            if (error)
                *error = QStringLiteral("Simulated read failure.");
            return {};
        }
        if (m_output.size() < count) {
            if (error) {
                *error = m_output.isEmpty()
                    ? QStringLiteral("Timed out waiting for data from the fake STM32 bootloader.")
                    : QStringLiteral("Fake STM32 transport: requested %1 byte(s) but only %2 were queued (protocol mismatch).")
                          .arg(count)
                          .arg(m_output.size());
            }
            m_output.clear();
            return {};
        }
        const QByteArray data = m_output.left(count);
        m_output.remove(0, count);
        return data;
    }

    void clearInput()
    {
        ++clearInputCount;
        m_output.clear();
    }

    void setDtrRts(bool dtr, bool rts)
    {
        dtrRtsCalls.append({dtr, rts});
    }

private:
    enum class State {
        WaitSync,
        Ready,
        WaitComplement,
        WaitWriteAddress,
        WaitWriteData,
        WaitReadAddress,
        WaitReadLength,
        WaitGoAddress,
        WaitStandardErase,
        WaitExtendedErase,
    };

    void queue(quint8 byte) { m_output.append(static_cast<char>(byte)); }
    void queue(const QByteArray& bytes) { m_output.append(bytes); }

    static quint8 xorChecksum(const QByteArray& bytes)
    {
        quint8 checksum = 0;
        for (const char byte : bytes)
            checksum ^= static_cast<quint8>(byte);
        return checksum;
    }

    void feed(quint8 byte)
    {
        switch (m_state) {
        case State::WaitSync:
            if (byte != kSync)
                return;
            ++syncCount;
            if (ignoreSyncCount > 0) {
                --ignoreSyncCount;
                return;
            }
            // The ROM bootloader ACKs the first sync after reset.
            queue(kAck);
            m_state = State::Ready;
            return;

        case State::Ready:
            if (byte == kSync) {
                // The ROM bootloader NACKs later sync bytes: it is already
                // synchronized and ready for commands.
                ++syncCount;
                queue(kNack);
                return;
            }
            m_command = byte;
            commands.append(byte);
            if (onCommand)
                onCommand(byte);
            m_args.clear();
            m_state = State::WaitComplement;
            return;

        case State::WaitComplement: {
            if (byte != static_cast<quint8>(m_command ^ 0xFF)) {
                queue(kNack);
                m_state = State::Ready;
                return;
            }
            const quint8 commandAck = (badAckCommand >= 0 && m_command == badAckCommand) ? badAckByte : kAck;
            switch (m_command) {
            case 0x00: // GET
                queue(commandAck);
                queue(static_cast<quint8>(reportedCommands.size()));
                queue(protocolVersion);
                for (const quint8 command : reportedCommands)
                    queue(command);
                queue(kAck);
                m_state = State::Ready;
                break;
            case 0x02: // GET ID
                queue(commandAck);
                queue(static_cast<quint8>(0x01));
                queue(static_cast<quint8>((pid >> 8) & 0xFF));
                queue(static_cast<quint8>(pid & 0xFF));
                queue(kAck);
                m_state = State::Ready;
                break;
            case 0x31: // WRITE
                queue(commandAck);
                m_args.clear();
                m_state = State::WaitWriteAddress;
                break;
            case 0x11: // READ
                queue(commandAck);
                m_args.clear();
                m_state = State::WaitReadAddress;
                break;
            case 0x21: // GO
                queue(commandAck);
                m_args.clear();
                m_state = State::WaitGoAddress;
                break;
            case 0x43: // standard erase
                queue(commandAck);
                m_args.clear();
                m_state = State::WaitStandardErase;
                break;
            case 0x44: // extended erase
                queue(commandAck);
                m_args.clear();
                m_state = State::WaitExtendedErase;
                break;
            default:
                queue(kNack);
                m_state = State::Ready;
                break;
            }
            return;
        }

        case State::WaitWriteAddress: {
            m_args.append(static_cast<char>(byte));
            if (m_args.size() < 5)
                return;
            const bool checksumOk = xorChecksum(m_args.left(4)) == static_cast<quint8>(m_args.at(4));
            m_address = (static_cast<quint32>(static_cast<quint8>(m_args.at(0))) << 24)
                | (static_cast<quint32>(static_cast<quint8>(m_args.at(1))) << 16)
                | (static_cast<quint32>(static_cast<quint8>(m_args.at(2))) << 8)
                | static_cast<quint32>(static_cast<quint8>(m_args.at(3)));
            m_args.clear();
            if (!checksumOk || (m_address % 4) != 0 || nackWriteAddress) {
                queue(kNack);
                m_state = State::Ready;
                return;
            }
            queue(kAck);
            m_state = State::WaitWriteData;
            return;
        }

        case State::WaitWriteData: {
            m_args.append(static_cast<char>(byte));
            if (m_args.size() == 1)
                m_expected = static_cast<quint8>(m_args.at(0)) + 1;
            if (m_args.size() < 1 + m_expected + 1)
                return;
            const quint8 lengthField = static_cast<quint8>(m_args.at(0));
            const QByteArray payload = m_args.mid(1, m_expected);
            const quint8 checksum = static_cast<quint8>(m_args.at(1 + m_expected));
            quint8 computed = lengthField;
            for (const char dataByte : payload)
                computed ^= static_cast<quint8>(dataByte);
            m_args.clear();

            // AN3155: the address must be 4-byte aligned and N + 1 must be a
            // multiple of 4, and the checksum is XOR(N, all data bytes).
            if ((m_expected % 4) != 0 || computed != checksum) {
                queue(kNack);
                m_state = State::Ready;
                return;
            }

            QByteArray stored = payload;
            if (corruptWrites && m_address == corruptWriteAddress && !stored.isEmpty())
                stored[0] = static_cast<char>(static_cast<quint8>(stored.at(0)) ^ 0x01);
            for (int index = 0; index < stored.size(); ++index)
                memory.insert(m_address + static_cast<quint32>(index), static_cast<quint8>(stored.at(index)));

            WriteRecord record;
            record.address = m_address;
            record.data = payload;
            writes.append(record);

            if (writeDelayMs > 0)
                QThread::msleep(static_cast<unsigned long>(writeDelayMs));
            if (onWriteStored)
                onWriteStored(m_address);
            if (silentWriteAckCount > 0) {
                --silentWriteAckCount;
                m_state = State::Ready;
                return;
            }
            queue(kAck);
            m_state = State::Ready;
            return;
        }

        case State::WaitReadAddress: {
            m_args.append(static_cast<char>(byte));
            if (m_args.size() < 5)
                return;
            const bool checksumOk = xorChecksum(m_args.left(4)) == static_cast<quint8>(m_args.at(4));
            m_address = (static_cast<quint32>(static_cast<quint8>(m_args.at(0))) << 24)
                | (static_cast<quint32>(static_cast<quint8>(m_args.at(1))) << 16)
                | (static_cast<quint32>(static_cast<quint8>(m_args.at(2))) << 8)
                | static_cast<quint32>(static_cast<quint8>(m_args.at(3)));
            m_args.clear();
            if (!checksumOk) {
                queue(kNack);
                m_state = State::Ready;
                return;
            }
            queue(kAck);
            m_state = State::WaitReadLength;
            return;
        }

        case State::WaitReadLength: {
            m_args.append(static_cast<char>(byte));
            if (m_args.size() < 2)
                return;
            const quint8 lengthField = static_cast<quint8>(m_args.at(0));
            const quint8 complement = static_cast<quint8>(m_args.at(1));
            m_args.clear();
            if (complement != static_cast<quint8>(lengthField ^ 0xFF)) {
                queue(kNack);
                m_state = State::Ready;
                return;
            }
            const int length = lengthField + 1;
            queue(kAck);
            QByteArray data;
            data.reserve(length);
            for (int index = 0; index < length; ++index)
                data.append(static_cast<char>(memory.value(m_address + static_cast<quint32>(index), 0xFF)));
            queue(data);
            WriteRecord record;
            record.address = m_address;
            record.data = data;
            reads.append(record);
            m_state = State::Ready;
            return;
        }

        case State::WaitGoAddress: {
            m_args.append(static_cast<char>(byte));
            if (m_args.size() < 5)
                return;
            const bool checksumOk = xorChecksum(m_args.left(4)) == static_cast<quint8>(m_args.at(4));
            m_address = (static_cast<quint32>(static_cast<quint8>(m_args.at(0))) << 24)
                | (static_cast<quint32>(static_cast<quint8>(m_args.at(1))) << 16)
                | (static_cast<quint32>(static_cast<quint8>(m_args.at(2))) << 8)
                | static_cast<quint32>(static_cast<quint8>(m_args.at(3)));
            m_args.clear();
            if (!checksumOk) {
                queue(kNack);
                m_state = State::Ready;
                return;
            }
            goSeen = true;
            goAddress = m_address;
            queue(kAck);
            m_state = State::Ready;
            return;
        }

        case State::WaitStandardErase: {
            m_args.append(static_cast<char>(byte));
            if (m_args.size() < 2)
                return;
            const bool valid = static_cast<quint8>(m_args.at(0)) == 0xFF
                && static_cast<quint8>(m_args.at(1)) == 0x00;
            m_args.clear();
            if (!valid) {
                queue(kNack);
                m_state = State::Ready;
                return;
            }
            ++standardEraseCount;
            if (onEraseParams)
                onEraseParams();
            if (silentErase) {
                m_state = State::Ready;
                return;
            }
            if (nackStandardErase) {
                queue(kNack);
                m_state = State::Ready;
                return;
            }
            ++eraseCount;
            memory.clear();
            queue(kAck);
            m_state = State::Ready;
            return;
        }

        case State::WaitExtendedErase: {
            m_args.append(static_cast<char>(byte));
            if (m_args.size() < 3)
                return;
            const bool valid = static_cast<quint8>(m_args.at(0)) == 0xFF
                && static_cast<quint8>(m_args.at(1)) == 0xFF
                && static_cast<quint8>(m_args.at(2)) == 0x00;
            m_args.clear();
            if (!valid) {
                queue(kNack);
                m_state = State::Ready;
                return;
            }
            ++extendedEraseCount;
            if (onEraseParams)
                onEraseParams();
            if (silentErase) {
                m_state = State::Ready;
                return;
            }
            if (nackExtendedErase) {
                queue(kNack);
                m_state = State::Ready;
                return;
            }
            ++eraseCount;
            memory.clear();
            queue(kAck);
            m_state = State::Ready;
            return;
        }
        }
    }

    bool m_open = false;
    State m_state = State::WaitSync;
    quint8 m_command = 0;
    QByteArray m_args;
    quint32 m_address = 0;
    int m_expected = 0;
    QByteArray m_output;
};

// Owning handle returned by the test factory; the fake itself is owned by the
// test so it can still be inspected after the backend has closed and released
// the transport.
class FakeTransportHandle final : public swp::ByteTransport
{
public:
    explicit FakeTransportHandle(FakeStm32Device* device)
        : m_device(device)
    {
    }

    bool open(QString* error) override { return m_device->open(error); }
    void close() override { m_device->close(); }
    bool isOpen() const override { return m_device->isOpen(); }
    bool writeAll(const QByteArray& data, QString* error, int timeoutMs) override
    {
        return m_device->writeAll(data, error, timeoutMs);
    }
    QByteArray readExact(qsizetype count, int timeoutMs, QString* error) override
    {
        return m_device->readExact(count, timeoutMs, error);
    }
    void clearInput() override { m_device->clearInput(); }
    void setDtrRts(bool dtr, bool rts) override { m_device->setDtrRts(dtr, rts); }

private:
    FakeStm32Device* m_device = nullptr;
};

struct FactoryObservation {
    int calls = 0;
    QString port;
    qint32 baud = 0;
    bool evenParity = false;
};

swp::TransportFactory fakeFactory(FakeStm32Device* device, FactoryObservation* observation = nullptr)
{
    return [device, observation](const QString& port, qint32 baud, bool evenParity) -> std::unique_ptr<swp::ByteTransport> {
        if (observation) {
            ++observation->calls;
            observation->port = port;
            observation->baud = baud;
            observation->evenParity = evenParity;
        }
        return std::make_unique<FakeTransportHandle>(device);
    };
}

QByteArray patternBytes(int count, int seed = 0)
{
    QByteArray data(count, '\0');
    for (int index = 0; index < count; ++index)
        data[index] = static_cast<char>((seed * 53 + index * 37 + 11) & 0xFF);
    return data;
}

swp::FirmwareImage makeImage(std::initializer_list<swp::FirmwareSegment> segments,
                             swp::FirmwareFormat format = swp::FirmwareFormat::Raw)
{
    swp::FirmwareImage image;
    image.format = format;
    for (const swp::FirmwareSegment& segment : segments)
        image.segments.append(segment);
    return image;
}

struct RunHarness {
    explicit RunHarness(swp::FirmwareImage image, swp::FlashOptions options = {})
    {
        context.device.id = QStringLiteral("serial:/dev/ttyFAKE0");
        context.device.openPath = QStringLiteral("/dev/ttyFAKE0");
        context.device.portName = QStringLiteral("ttyFAKE0");
        context.image = std::move(image);
        context.options = options;
        context.progress = [this](const swp::FlashProgress& value) { progress.append(value); };
        context.log = [this](swp::LogLevel level, const QString& message) {
            swp::LogEntry entry;
            entry.level = level;
            entry.message = message;
            logs.append(entry);
        };
        context.isCancelled = [this]() { return cancelled; };
    }

    QString logText() const
    {
        QStringList parts;
        for (const swp::LogEntry& entry : logs)
            parts.append(entry.message);
        return parts.join(QLatin1Char('\n'));
    }

    bool hasLogContaining(const QString& needle) const
    {
        return logText().contains(needle, Qt::CaseInsensitive);
    }

    bool hasLogAtLevel(swp::LogLevel level) const
    {
        for (const swp::LogEntry& entry : logs) {
            if (entry.level == level)
                return true;
        }
        return false;
    }

    QList<swp::FlashProgress> progress;
    QList<swp::LogEntry> logs;
    bool cancelled = false;
    swp::FlashContext context;
};

} // namespace

class TestStm32Backend : public QObject
{
    Q_OBJECT

private slots:
    void serialTransportBehavior();
    void successWithAllOptions();
    void unalignedSegmentsPaddedAndVerified();
    void entryPointAndRawBaseGo();
    void optionCombinations();
    void progressSpeedAndEta();
    void syncRetriesAfterTimeout();
    void alreadySynchronizedTargetIsAccepted();
    void alreadySynchronizedTargetRejectingGetFailsWithHint();
    void syncNoResponseFailsWithActionableError();
    void openFailureReported();
    void missingPortRejected();
    void nullFactoryRejected();
    void portNameFallbackUsed();
    void invalidImageRejectedBeforeTransport();
    void outOfRangeImageRejected();
    void unexpectedCommandByteReported();
    void writeAddressNackReported();
    void extendedEraseFallsBackToStandard();
    void standardEraseOnlyUsedWhenExtendedMissing();
    void extendedEraseNackWithoutStandardFails();
    void eraseNotSupportedRejected();
    void verifyMismatchReportsAddress();
    void writeNotAcknowledgedFails();
    void eraseNotAcknowledgedFails();
    void cancellationBeforeStart();
    void cancellationDuringWrite();
    void cancellationDuringEraseWait();

private:
    void checkMonotonicProgress(const QList<swp::FlashProgress>& progress, quint64 payload, swp::FlashPhase finalPhase);
    static double firstOverallForPhase(const QList<swp::FlashProgress>& progress, swp::FlashPhase phase);
    static bool hasPhase(const QList<swp::FlashProgress>& progress, swp::FlashPhase phase);
    static QList<swp::FlashPhase> phaseSequence(const QList<swp::FlashProgress>& progress);
};

void TestStm32Backend::checkMonotonicProgress(const QList<swp::FlashProgress>& progress,
                                              quint64 payload,
                                              swp::FlashPhase finalPhase)
{
    QVERIFY(!progress.isEmpty());
    double lastOverall = 0.0;
    for (const swp::FlashProgress& value : progress) {
        QVERIFY(value.overallFraction >= 0.0);
        QVERIFY(value.overallFraction <= 1.0);
        QVERIFY(value.overallFraction + 1e-9 >= lastOverall);
        lastOverall = value.overallFraction;
        QVERIFY(value.phaseFraction >= 0.0);
        QVERIFY(value.phaseFraction <= 1.0);
        QCOMPARE(value.bytesTotal, payload);
        QVERIFY(value.bytesDone <= value.bytesTotal);
        QVERIFY(!value.indeterminate);
        QVERIFY(std::isfinite(value.bytesPerSecond));
        QVERIFY(value.bytesPerSecond >= 0.0);
        QVERIFY(value.etaSeconds >= -1);
    }
    QCOMPARE(progress.last().phase, finalPhase);
}

double TestStm32Backend::firstOverallForPhase(const QList<swp::FlashProgress>& progress, swp::FlashPhase phase)
{
    for (const swp::FlashProgress& value : progress) {
        if (value.phase == phase)
            return value.overallFraction;
    }
    return -1.0;
}

bool TestStm32Backend::hasPhase(const QList<swp::FlashProgress>& progress, swp::FlashPhase phase)
{
    for (const swp::FlashProgress& value : progress) {
        if (value.phase == phase)
            return true;
    }
    return false;
}

QList<swp::FlashPhase> TestStm32Backend::phaseSequence(const QList<swp::FlashProgress>& progress)
{
    QList<swp::FlashPhase> phases;
    for (const swp::FlashProgress& value : progress) {
        if (phases.isEmpty() || phases.last() != value.phase)
            phases.append(value.phase);
    }
    return phases;
}

// Verifies the production Qt Serial Port transport and its graceful fallback
// without touching real hardware. The selected port path does not exist.
void TestStm32Backend::serialTransportBehavior()
{
#ifdef Q_OS_WIN
    const QString missingPort = QStringLiteral("COM254");
#else
    const QString missingPort = QStringLiteral("/dev/swp-nonexistent-port-xyz");
#endif

    if (!swp::isSerialTransportAvailable()) {
        QVERIFY(!swp::defaultSerialTransportFactory(missingPort, 115200, true));
        swp::SerialTransport transport(missingPort, 115200, true);
        QVERIFY(!transport.isOpen());
        QString error = QStringLiteral("sentinel");
        QVERIFY(!transport.open(&error));
        QVERIFY(!error.isEmpty());
        QVERIFY(error.contains(QStringLiteral("not available"), Qt::CaseInsensitive));
        QVERIFY(!transport.writeAll(QByteArrayLiteral("abc"), &error, 100));
        QVERIFY(!error.isEmpty());
        QVERIFY(transport.readExact(1, 10, &error).isEmpty());
        QVERIFY(!error.isEmpty());
        transport.clearInput();
        transport.setDtrRts(true, false);
        transport.close();
        return;
    }

    QVERIFY(swp::isSerialTransportAvailable());

    // A real transport object can be created for a non-existent port, but it
    // must fail to open with an actionable error that names the port.
    std::unique_ptr<swp::ByteTransport> transport = swp::defaultSerialTransportFactory(missingPort, 115200, true);
    QVERIFY(transport);
    QVERIFY(!transport->isOpen());
    QString error = QStringLiteral("sentinel");
    QVERIFY(!transport->open(&error));
    QVERIFY(!transport->isOpen());
    QVERIFY(!error.isEmpty());
    QVERIFY(error.contains(missingPort));
    QVERIFY(error.contains(QStringLiteral("open"), Qt::CaseInsensitive));

    // Operations on a closed port fail with clear errors; zero-byte reads
    // succeed immediately per the ByteTransport contract.
    QVERIFY(!transport->writeAll(QByteArrayLiteral("abc"), &error, 100));
    QVERIFY(error.contains(QStringLiteral("not open"), Qt::CaseInsensitive));
    QVERIFY(transport->readExact(4, 20, &error).isEmpty());
    QVERIFY(error.contains(QStringLiteral("not open"), Qt::CaseInsensitive));
    error = QStringLiteral("sentinel");
    QVERIFY(transport->readExact(0, 20, &error).isEmpty());
    QVERIFY(error.isEmpty());

    // Idempotent cleanup and modem-control calls on a closed port are safe.
    transport->clearInput();
    transport->setDtrRts(true, false);
    transport->close();
    transport->close();
    QVERIFY(!transport->isOpen());

    // Invalid baud rates are rejected before the port is opened.
    swp::SerialTransport invalidBaud(missingPort, 0, false);
    error.clear();
    QVERIFY(!invalidBaud.open(&error));
    QVERIFY(error.contains(QStringLiteral("baud"), Qt::CaseInsensitive));
}

void TestStm32Backend::successWithAllOptions()
{
    const QByteArray payload = patternBytes(600, 1);
    RunHarness harness(makeImage({{0x08000000ULL, payload}}));
    FakeStm32Device fake;
    FactoryObservation observation;

    swp::Stm32SerialBackend backend(fakeFactory(&fake, &observation));
    const swp::FlashResult result = backend.flash(harness.context);

    // Factory and transport contract.
    QCOMPARE(observation.calls, 1);
    QCOMPARE(observation.port, QStringLiteral("/dev/ttyFAKE0"));
    QCOMPARE(observation.baud, qint32(115200));
    QCOMPARE(observation.evenParity, true);
    QCOMPARE(fake.openCount, 1);
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(!fake.isOpen());
    QVERIFY(fake.clearInputCount >= 1);
    QVERIFY(fake.dtrRtsCalls.isEmpty()); // STM32 uses 8E1 and no modem lines

    // Exact wire framing: GET, GET ID, extended erase, three WRITE chunks,
    // three READ chunks, GO.
    const QList<quint8> expectedCommands = {0x00, 0x02, 0x44, 0x31, 0x31, 0x31, 0x11, 0x11, 0x11, 0x21};
    QVERIFY(fake.commands == expectedCommands);

    QCOMPARE(fake.writes.size(), 3);
    QCOMPARE(fake.writes.at(0).address, quint32(0x08000000));
    QCOMPARE(fake.writes.at(0).data, payload.mid(0, 256));
    QCOMPARE(fake.writes.at(1).address, quint32(0x08000100));
    QCOMPARE(fake.writes.at(1).data, payload.mid(256, 256));
    QCOMPARE(fake.writes.at(2).address, quint32(0x08000200));
    QCOMPARE(fake.writes.at(2).data, payload.mid(512, 88));

    // The fake's flash memory must hold exactly the image bytes.
    for (int index = 0; index < payload.size(); ++index) {
        const quint32 address = 0x08000000u + static_cast<quint32>(index);
        QCOMPARE(fake.memory.value(address, 0), static_cast<quint8>(payload.at(index)));
    }
    QCOMPARE(fake.memory.size(), payload.size());

    QCOMPARE(fake.extendedEraseCount, 1);
    QCOMPARE(fake.standardEraseCount, 0);
    QCOMPARE(fake.eraseCount, 1);

    // Verification read back the same layouts.
    QCOMPARE(fake.reads.size(), 3);
    QCOMPARE(fake.reads.at(0).address, quint32(0x08000000));
    QCOMPARE(fake.reads.at(0).data.size(), 256);
    QCOMPARE(fake.reads.at(1).address, quint32(0x08000100));
    QCOMPARE(fake.reads.at(1).data.size(), 256);
    QCOMPARE(fake.reads.at(2).address, quint32(0x08000200));
    QCOMPARE(fake.reads.at(2).data.size(), 88);

    // Reset executes GO at the first segment address for a raw image.
    QVERIFY(fake.goSeen);
    QCOMPARE(fake.goAddress, quint32(0x08000000));

    // Result contract.
    QVERIFY(result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.bytesWritten, quint64(600));
    QCOMPARE(result.bytesVerified, quint64(600));
    QVERIFY(result.elapsedMs >= 0);
    QVERIFY(result.summary.contains(QStringLiteral("Flashed")));
    QVERIFY(result.summary.contains(QStringLiteral("600")));

    // Progress contract: every phase appears in order, bands follow the
    // 10/60/25/5 split and overall is monotonic and ends at exactly 1.0.
    checkMonotonicProgress(harness.progress, 600, swp::FlashPhase::Completed);
    const QList<swp::FlashPhase> expectedPhases = {
        swp::FlashPhase::Preparing, swp::FlashPhase::Erasing, swp::FlashPhase::Writing,
        swp::FlashPhase::Verifying, swp::FlashPhase::Resetting, swp::FlashPhase::Completed};
    QVERIFY(phaseSequence(harness.progress) == expectedPhases);
    QVERIFY(std::abs(firstOverallForPhase(harness.progress, swp::FlashPhase::Erasing) - 0.00) < 1e-9);
    QVERIFY(std::abs(firstOverallForPhase(harness.progress, swp::FlashPhase::Writing) - 0.10) < 1e-9);
    QVERIFY(std::abs(firstOverallForPhase(harness.progress, swp::FlashPhase::Verifying) - 0.70) < 1e-9);
    QVERIFY(std::abs(firstOverallForPhase(harness.progress, swp::FlashPhase::Resetting) - 0.95) < 1e-9);

    const swp::FlashProgress& last = harness.progress.last();
    QCOMPARE(last.overallFraction, 1.0);
    QCOMPARE(last.phaseFraction, 1.0);
    QCOMPARE(last.bytesDone, quint64(600));
    QCOMPARE(last.bytesTotal, quint64(600));
    QCOMPARE(last.etaSeconds, qint64(0));
    QVERIFY(hasPhase(harness.progress, swp::FlashPhase::Writing));
    QVERIFY(hasPhase(harness.progress, swp::FlashPhase::Verifying));

    // Key details are logged once per phase/device, not per chunk.
    QVERIFY(harness.hasLogContaining(QStringLiteral("protocol version 0x31")));
    QVERIFY(harness.hasLogContaining(QStringLiteral("0x0413")));
    QVERIFY(harness.hasLogContaining(QStringLiteral("Writing 600 bytes in 3 chunk")));
    QVERIFY(harness.hasLogContaining(QStringLiteral("Verification passed (600 bytes)")));
    QVERIFY(harness.hasLogContaining(QStringLiteral("Target started")));
    QVERIFY(!harness.hasLogAtLevel(swp::LogLevel::Error));
}

void TestStm32Backend::unalignedSegmentsPaddedAndVerified()
{
    // First segment starts at an unaligned address and needs padding on both
    // sides of its aligned word; the second segment is 301 bytes, so its final
    // 256-byte chunk (45 bytes) is padded to 48 with 0xFF.
    const QByteArray first = patternBytes(6, 3);
    const QByteArray second = patternBytes(301, 4);
    // Segments are deliberately supplied out of order; the backend sorts them.
    RunHarness harness(makeImage({{0x08000100ULL, second}, {0x08000003ULL, first}}));
    FakeStm32Device fake;

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);
    QVERIFY2(result.success, qPrintable(result.error));
    QVERIFY(result.error.isEmpty());

    QCOMPARE(fake.writes.size(), 3);
    QCOMPARE(fake.writes.at(0).address, quint32(0x08000000));
    QCOMPARE(fake.writes.at(0).data.size(), 12);
    QCOMPARE(fake.writes.at(0).data.left(3), QByteArray(3, static_cast<char>(0xFF)));
    QCOMPARE(fake.writes.at(0).data.mid(3, 6), first);
    QCOMPARE(fake.writes.at(0).data.right(3), QByteArray(3, static_cast<char>(0xFF)));
    QCOMPARE(fake.writes.at(1).address, quint32(0x08000100));
    QCOMPARE(fake.writes.at(1).data.size(), 256);
    QCOMPARE(fake.writes.at(1).data, second.mid(0, 256));
    QCOMPARE(fake.writes.at(2).address, quint32(0x08000200));
    QCOMPARE(fake.writes.at(2).data.size(), 48);
    QCOMPARE(fake.writes.at(2).data.left(45), second.mid(256, 45));
    QCOMPARE(fake.writes.at(2).data.right(3), QByteArray(3, static_cast<char>(0xFF)));

    // Padding bytes were written to the target as 0xFF and the image bytes are
    // intact; nothing outside the padded spans was touched.
    for (int index = 0; index < 3; ++index)
        QCOMPARE(fake.memory.value(0x08000000u + static_cast<quint32>(index), 0), quint8(0xFF));
    for (int index = 0; index < 6; ++index)
        QCOMPARE(fake.memory.value(0x08000003u + static_cast<quint32>(index), 0), static_cast<quint8>(first.at(index)));
    for (int index = 0; index < 3; ++index)
        QCOMPARE(fake.memory.value(0x08000009u + static_cast<quint32>(index), 0), quint8(0xFF));
    for (int index = 0; index < second.size(); ++index)
        QCOMPARE(fake.memory.value(0x08000100u + static_cast<quint32>(index), 0), static_cast<quint8>(second.at(index)));
    for (int index = 0; index < 3; ++index)
        QCOMPARE(fake.memory.value(0x0800022Du + static_cast<quint32>(index), 0), quint8(0xFF));
    QVERIFY(!fake.memory.contains(0x0800000Cu));
    QVERIFY(!fake.memory.contains(0x080000FFu));

    // Verification reads the aligned spans; the trailing 0xFF padding is not
    // part of the image and is not counted as verified bytes.
    QCOMPARE(fake.reads.size(), 3);
    QCOMPARE(fake.reads.at(0).address, quint32(0x08000000));
    QCOMPARE(fake.reads.at(0).data.size(), 12);
    QCOMPARE(fake.reads.at(2).address, quint32(0x08000200));
    QCOMPARE(fake.reads.at(2).data.size(), 48);

    QCOMPARE(result.bytesWritten, quint64(307));
    QCOMPARE(result.bytesVerified, quint64(307));
    checkMonotonicProgress(harness.progress, 307, swp::FlashPhase::Completed);
}

void TestStm32Backend::entryPointAndRawBaseGo()
{
    {
        // Raw image without an entry point: GO uses the first segment address.
        RunHarness harness(makeImage({{0x08000000ULL, patternBytes(16, 5)}}));
        FakeStm32Device fake;
        swp::Stm32SerialBackend backend(fakeFactory(&fake));
        const swp::FlashResult result = backend.flash(harness.context);
        QVERIFY2(result.success, qPrintable(result.error));
        QVERIFY(fake.goSeen);
        QCOMPARE(fake.goAddress, quint32(0x08000000));
    }
    {
        // HEX/ELF images carry an entry point (including the Thumb bit); GO
        // must use it verbatim rather than aligning it.
        swp::FirmwareImage image = makeImage({{0x08000000ULL, patternBytes(32, 6)}}, swp::FirmwareFormat::IntelHex);
        image.hasEntryPoint = true;
        image.entryPoint = 0x08000101ULL;
        RunHarness harness(std::move(image));
        FakeStm32Device fake;
        swp::Stm32SerialBackend backend(fakeFactory(&fake));
        const swp::FlashResult result = backend.flash(harness.context);
        QVERIFY2(result.success, qPrintable(result.error));
        QVERIFY(fake.goSeen);
        QCOMPARE(fake.goAddress, quint32(0x08000101));
        QVERIFY(fake.commands.contains(0x21));
    }
    {
        // Reset disabled: no GO command is sent.
        swp::FlashOptions options;
        options.reset = false;
        RunHarness harness(makeImage({{0x08000000ULL, patternBytes(16, 7)}}), options);
        FakeStm32Device fake;
        swp::Stm32SerialBackend backend(fakeFactory(&fake));
        const swp::FlashResult result = backend.flash(harness.context);
        QVERIFY2(result.success, qPrintable(result.error));
        QVERIFY(!fake.goSeen);
        QVERIFY(!fake.commands.contains(0x21));
    }
}

void TestStm32Backend::optionCombinations()
{
    const QByteArray payload = patternBytes(100, 8);
    for (int mask = 0; mask < 8; ++mask) {
        const bool erase = (mask & 1) != 0;
        const bool verify = (mask & 2) != 0;
        const bool reset = (mask & 4) != 0;

        swp::FlashOptions options;
        options.erase = erase;
        options.verify = verify;
        options.reset = reset;

        RunHarness harness(makeImage({{0x08000000ULL, payload}}), options);
        FakeStm32Device fake;
        swp::Stm32SerialBackend backend(fakeFactory(&fake));
        const swp::FlashResult result = backend.flash(harness.context);
        QVERIFY2(result.success, qPrintable(result.error));

        QList<quint8> expectedCommands = {0x00, 0x02};
        if (erase)
            expectedCommands.append(0x44);
        expectedCommands.append(0x31);
        if (verify)
            expectedCommands.append(0x11);
        if (reset)
            expectedCommands.append(0x21);
        QVERIFY(fake.commands == expectedCommands);

        QCOMPARE(fake.eraseCount, erase ? 1 : 0);
        QVERIFY(fake.reads.isEmpty() == !verify);
        QCOMPARE(fake.goSeen, reset);
        QCOMPARE(fake.closeCount, 1);
        QCOMPARE(result.bytesWritten, quint64(100));
        QCOMPARE(result.bytesVerified, verify ? quint64(100) : quint64(0));
        QVERIFY(result.error.isEmpty());

        QVERIFY(hasPhase(harness.progress, swp::FlashPhase::Erasing) == erase);
        QVERIFY(hasPhase(harness.progress, swp::FlashPhase::Verifying) == verify);
        QVERIFY(hasPhase(harness.progress, swp::FlashPhase::Resetting) == reset);
        checkMonotonicProgress(harness.progress, 100, swp::FlashPhase::Completed);
        QCOMPARE(harness.progress.last().overallFraction, 1.0);
        QCOMPARE(harness.progress.last().bytesDone, quint64(100));
    }
}

void TestStm32Backend::progressSpeedAndEta()
{
    // A 700-byte image spans three chunks. Each write ACK is delayed so the
    // throttled reporter emits at least one intermediate update with a real
    // transfer rate and ETA.
    const QByteArray payload = patternBytes(700, 9);
    RunHarness harness(makeImage({{0x08000000ULL, payload}}));
    FakeStm32Device fake;
    fake.writeDelayMs = 60;

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);
    QVERIFY2(result.success, qPrintable(result.error));
    QVERIFY(fake.commands.size() >= 1);

    int intermediate = 0;
    int positiveSpeed = 0;
    int knownEta = 0;
    for (const swp::FlashProgress& value : harness.progress) {
        if (value.phase != swp::FlashPhase::Writing)
            continue;
        if (value.bytesDone > 0 && value.bytesDone < 700) {
            ++intermediate;
            if (value.bytesPerSecond > 0.0)
                ++positiveSpeed;
            if (value.etaSeconds >= 0)
                ++knownEta;
            QVERIFY(std::isfinite(value.bytesPerSecond));
            QVERIFY(value.phaseFraction > 0.0 && value.phaseFraction < 1.0);
        }
    }
    QVERIFY2(intermediate >= 1, "expected at least one intermediate write progress update");
    QCOMPARE(positiveSpeed, intermediate);
    QCOMPARE(knownEta, intermediate);

    checkMonotonicProgress(harness.progress, 700, swp::FlashPhase::Completed);
    QCOMPARE(harness.progress.last().overallFraction, 1.0);
}

void TestStm32Backend::syncRetriesAfterTimeout()
{
    // The first two sync bytes get no response; the third is acknowledged.
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(32, 10)}}));
    FakeStm32Device fake;
    fake.ignoreSyncCount = 2;

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);
    QVERIFY2(result.success, qPrintable(result.error));
    QCOMPARE(fake.syncCount, 3);
    QCOMPARE(fake.closeCount, 1);
    QCOMPARE(fake.writes.size(), 1);
    QVERIFY(result.error.isEmpty());
}

void TestStm32Backend::alreadySynchronizedTargetIsAccepted()
{
    // A target left in bootloader command state NACKs the sync byte (the ROM
    // only ACKs the first sync after reset). That NACK means "already
    // synchronized"; the operation must continue with GET/GET ID.
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(96, 30)}}));
    FakeStm32Device fake;
    fake.startAlreadySynced = true;

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY2(result.success, qPrintable(result.error));
    QVERIFY(result.error.isEmpty());
    QCOMPARE(fake.syncCount, 1);
    QVERIFY(fake.commands.contains(0x00));
    QVERIFY(fake.commands.contains(0x02));
    QCOMPARE(fake.writes.size(), 1);
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(harness.hasLogContaining(QStringLiteral("already synchronized")));
    QCOMPARE(result.bytesWritten, quint64(96));
    QCOMPARE(result.bytesVerified, quint64(96));
    checkMonotonicProgress(harness.progress, 96, swp::FlashPhase::Completed);
}

void TestStm32Backend::alreadySynchronizedTargetRejectingGetFailsWithHint()
{
    // If the NACK-synced target then rejects GET, the error explains that the
    // board should be reset into bootloader mode.
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(32, 31)}}));
    FakeStm32Device fake;
    fake.startAlreadySynced = true;
    fake.badAckCommand = 0x00;
    fake.badAckByte = 0x1F;

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("rejected the GET (0x00) command")));
    QVERIFY(result.error.contains(QStringLiteral("already synchronized")));
    QVERIFY(result.error.contains(QStringLiteral("reset the board")));
    QCOMPARE(fake.syncCount, 1);
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(fake.writes.isEmpty());
    checkMonotonicProgress(harness.progress, 32, swp::FlashPhase::Failed);
}

void TestStm32Backend::syncNoResponseFailsWithActionableError()
{
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(32, 11)}}));
    FakeStm32Device fake;
    fake.ignoreSyncCount = 100;

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("Could not synchronize")));
    QVERIFY(result.error.contains(QStringLiteral("BOOT0")));
    QVERIFY(result.error.contains(QStringLiteral("/dev/ttyFAKE0")));
    QVERIFY(result.error.contains(QStringLiteral("115200")));
    QVERIFY(result.summary.isEmpty());
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(fake.syncCount, 5);
    QCOMPARE(fake.openCount, 1);
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(!fake.isOpen());
    QVERIFY(fake.commands.isEmpty());
    QVERIFY(fake.writes.isEmpty());
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Error));

    checkMonotonicProgress(harness.progress, 32, swp::FlashPhase::Failed);
    QCOMPARE(harness.progress.last().overallFraction, 0.0);
    QCOMPARE(harness.progress.last().bytesDone, quint64(0));
}

void TestStm32Backend::openFailureReported()
{
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(32, 13)}}));
    FakeStm32Device fake;
    fake.failOpen = true;

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("/dev/ttyFAKE0")));
    QVERIFY(result.error.contains(QStringLiteral("Simulated open failure")));
    QVERIFY(result.error.contains(QStringLiteral("open"), Qt::CaseInsensitive));
    QCOMPARE(fake.openCount, 1);
    QCOMPARE(fake.closeCount, 0); // open failed, so the transport was never closed
    QVERIFY(!fake.isOpen());
    QVERIFY(fake.syncCount == 0);
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Error));
    checkMonotonicProgress(harness.progress, 32, swp::FlashPhase::Failed);
    QVERIFY(hasPhase(harness.progress, swp::FlashPhase::Preparing));
}

void TestStm32Backend::missingPortRejected()
{
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(32, 14)}}));
    harness.context.device.openPath.clear();
    harness.context.device.portName.clear();
    FakeStm32Device fake;
    FactoryObservation observation;

    swp::Stm32SerialBackend backend(fakeFactory(&fake, &observation));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("No serial port")));
    QCOMPARE(observation.calls, 0);
    QCOMPARE(fake.openCount, 0);
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Error));
    checkMonotonicProgress(harness.progress, 32, swp::FlashPhase::Failed);
}

void TestStm32Backend::nullFactoryRejected()
{
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(32, 15)}}));
    int factoryCalls = 0;
    swp::TransportFactory factory = [&factoryCalls](const QString&, qint32, bool) -> std::unique_ptr<swp::ByteTransport> {
        ++factoryCalls;
        return nullptr;
    };

    swp::Stm32SerialBackend backend(std::move(factory));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("No serial transport")));
    QVERIFY(result.error.contains(QStringLiteral("/dev/ttyFAKE0")));
    QCOMPARE(factoryCalls, 1);
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Error));
    checkMonotonicProgress(harness.progress, 32, swp::FlashPhase::Failed);
}

void TestStm32Backend::portNameFallbackUsed()
{
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(32, 16)}}));
    harness.context.device.openPath.clear();
    harness.context.device.portName = QStringLiteral("ttyFAKE1");
    FakeStm32Device fake;
    FactoryObservation observation;

    swp::Stm32SerialBackend backend(fakeFactory(&fake, &observation));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY2(result.success, qPrintable(result.error));
    QCOMPARE(observation.calls, 1);
    QCOMPARE(observation.port, QStringLiteral("ttyFAKE1"));
    QCOMPARE(fake.closeCount, 1);
}

void TestStm32Backend::invalidImageRejectedBeforeTransport()
{
    const swp::FirmwareImage invalidImage; // format Unknown, no segments
    QString reason;
    FakeStm32Device fake;
    FactoryObservation observation;
    swp::Stm32SerialBackend backend(fakeFactory(&fake, &observation));

    QVERIFY(!backend.supportsImage(invalidImage, &reason));
    QVERIFY(!reason.isEmpty());

    RunHarness harness(invalidImage);
    const swp::FlashResult result = backend.flash(harness.context);
    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(!result.error.isEmpty());
    QCOMPARE(observation.calls, 0);
    QCOMPARE(fake.openCount, 0);
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Error));
    checkMonotonicProgress(harness.progress, 0, swp::FlashPhase::Failed);

    // An image with a valid header but no segments is also rejected.
    swp::FirmwareImage emptyImage;
    emptyImage.format = swp::FirmwareFormat::Raw;
    QVERIFY(!backend.supportsImage(emptyImage, &reason));
    QVERIFY(!reason.isEmpty());
}

void TestStm32Backend::outOfRangeImageRejected()
{
    FakeStm32Device fake;
    FactoryObservation observation;
    swp::Stm32SerialBackend backend(fakeFactory(&fake, &observation));

    QString reason;
    {
        // Segment above the 32-bit address space.
        const swp::FirmwareImage image = makeImage({{0x100000000ULL, QByteArrayLiteral("data")}});
        QVERIFY(!backend.supportsImage(image, &reason));
        QVERIFY(reason.contains(QStringLiteral("32-bit")));
    }
    {
        // Segment starting inside 32 bits but extending past the end.
        const swp::FirmwareImage image = makeImage({{0xFFFFFFFCULL, QByteArrayLiteral("12345")}});
        QVERIFY(!backend.supportsImage(image, &reason));
        QVERIFY(reason.contains(QStringLiteral("32-bit")));
    }
    {
        // Entry point outside the 32-bit range.
        swp::FirmwareImage image = makeImage({{0x08000000ULL, patternBytes(8, 17)}});
        image.hasEntryPoint = true;
        image.entryPoint = 0x100000000ULL;
        QVERIFY(!backend.supportsImage(image, &reason));
        QVERIFY(reason.contains(QStringLiteral("entry point")));
    }
    {
        // Overlapping segments cannot be written safely.
        const swp::FirmwareImage image = makeImage({{0x08000000ULL, patternBytes(16, 18)},
                                                    {0x08000008ULL, patternBytes(16, 19)}});
        QVERIFY(!backend.supportsImage(image, &reason));
        QVERIFY(reason.contains(QStringLiteral("overlap"), Qt::CaseInsensitive));
    }
    {
        // Empty segments are rejected.
        swp::FirmwareImage image = makeImage({{0x08000000ULL, QByteArray()}});
        image.format = swp::FirmwareFormat::Raw;
        QVERIFY(!backend.supportsImage(image, &reason));
        QVERIFY(!reason.isEmpty());
    }

    // A rejected image never reaches the transport factory.
    RunHarness harness(makeImage({{0x100000000ULL, QByteArrayLiteral("data")}}));
    const swp::FlashResult result = backend.flash(harness.context);
    QVERIFY(!result.success);
    QVERIFY(!result.error.isEmpty());
    QCOMPARE(observation.calls, 0);
    QCOMPARE(fake.openCount, 0);
}

void TestStm32Backend::unexpectedCommandByteReported()
{
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(32, 20)}}));
    FakeStm32Device fake;
    fake.badAckCommand = 0x02; // GET ID
    fake.badAckByte = 0x55;

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("Unexpected response byte 0x55")));
    QVERIFY(result.error.contains(QStringLiteral("GET ID (0x02)")));
    QVERIFY(result.error.contains(QStringLiteral("0x79")));
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(fake.writes.isEmpty());
    checkMonotonicProgress(harness.progress, 32, swp::FlashPhase::Failed);
}

void TestStm32Backend::writeAddressNackReported()
{
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(32, 21)}}));
    FakeStm32Device fake;
    fake.nackWriteAddress = true;

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("rejected the WRITE address 0x08000000")));
    QVERIFY(result.error.contains(QStringLiteral("NACK")));
    QCOMPARE(fake.writes.size(), 0);
    QCOMPARE(fake.reads.size(), 0);
    QVERIFY(!fake.goSeen);
    QCOMPARE(fake.closeCount, 1);
    checkMonotonicProgress(harness.progress, 32, swp::FlashPhase::Failed);
}

void TestStm32Backend::extendedEraseFallsBackToStandard()
{
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(120, 22)}}));
    FakeStm32Device fake;
    fake.nackExtendedErase = true;

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY2(result.success, qPrintable(result.error));
    QCOMPARE(fake.extendedEraseCount, 1);
    QCOMPARE(fake.standardEraseCount, 1);
    QCOMPARE(fake.eraseCount, 1);
    QVERIFY(fake.commands.contains(0x44));
    QVERIFY(fake.commands.contains(0x43));
    QVERIFY(fake.commands.indexOf(0x44) < fake.commands.indexOf(0x43));
    QVERIFY(fake.commands.indexOf(0x43) < fake.commands.indexOf(0x31));
    QVERIFY(harness.hasLogContaining(QStringLiteral("falling back")));
    QCOMPARE(fake.closeCount, 1);
    QCOMPARE(result.bytesVerified, quint64(120));
    checkMonotonicProgress(harness.progress, 120, swp::FlashPhase::Completed);
}

void TestStm32Backend::standardEraseOnlyUsedWhenExtendedMissing()
{
    // A bootloader that only advertises the standard erase command (0x43) must
    // be erased with 0xFF 0x00 rather than 0x44.
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(120, 30)}}));
    FakeStm32Device fake;
    fake.reportedCommands = {0x00, 0x02, 0x11, 0x21, 0x31, 0x43, 0x63, 0x73};

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY2(result.success, qPrintable(result.error));
    QCOMPARE(fake.extendedEraseCount, 0);
    QCOMPARE(fake.standardEraseCount, 1);
    QCOMPARE(fake.eraseCount, 1);
    QVERIFY(!fake.commands.contains(0x44));
    QVERIFY(fake.commands.contains(0x43));
    QVERIFY(fake.commands.indexOf(0x43) < fake.commands.indexOf(0x31));
    QCOMPARE(fake.closeCount, 1);
    QCOMPARE(result.bytesWritten, quint64(120));
    QCOMPARE(result.bytesVerified, quint64(120));
    checkMonotonicProgress(harness.progress, 120, swp::FlashPhase::Completed);
}

void TestStm32Backend::extendedEraseNackWithoutStandardFails()
{
    // When only extended erase is advertised and it is rejected, there is no
    // fallback; the flash must abort before any write.
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(120, 31)}}));
    FakeStm32Device fake;
    fake.reportedCommands = {0x00, 0x02, 0x11, 0x21, 0x31, 0x44};
    fake.nackExtendedErase = true;

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("rejected the extended erase command")));
    QVERIFY(result.error.contains(QStringLiteral("standard erase command (0x43)")));
    QCOMPARE(fake.extendedEraseCount, 1);
    QCOMPARE(fake.standardEraseCount, 0);
    QVERIFY(!fake.commands.contains(0x43));
    QVERIFY(fake.writes.isEmpty());
    QVERIFY(fake.reads.isEmpty());
    QVERIFY(!fake.goSeen);
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Error));
    checkMonotonicProgress(harness.progress, 120, swp::FlashPhase::Failed);
}

void TestStm32Backend::eraseNotSupportedRejected()
{
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(32, 23)}}));
    FakeStm32Device fake;
    fake.reportedCommands = {0x00, 0x02, 0x11, 0x21, 0x31};

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("chip erase")));
    QVERIFY(result.error.contains(QStringLiteral("0x43")));
    QVERIFY(result.error.contains(QStringLiteral("Disable the erase option")));
    QVERIFY(!fake.commands.contains(0x44));
    QVERIFY(!fake.commands.contains(0x43));
    QVERIFY(fake.writes.isEmpty());
    QCOMPARE(fake.closeCount, 1);
    checkMonotonicProgress(harness.progress, 32, swp::FlashPhase::Failed);
}

void TestStm32Backend::verifyMismatchReportsAddress()
{
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(100, 24)}}));
    FakeStm32Device fake;
    fake.corruptWrites = true;
    fake.corruptWriteAddress = 0x08000000;

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("Verification failed at address 0x08000000")));
    QVERIFY(result.error.contains(QStringLiteral("expected 0x")));
    QVERIFY(result.error.contains(QStringLiteral("read 0x")));
    QVERIFY(result.error.contains(QStringLiteral("power supply")));
    QCOMPARE(fake.writes.size(), 1);
    QCOMPARE(fake.reads.size(), 1);
    QVERIFY(!fake.goSeen);
    QCOMPARE(fake.closeCount, 1);
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(result.bytesVerified, quint64(0));
    QVERIFY(result.summary.isEmpty()); // only successful or cancelled results carry a summary
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Error));
    checkMonotonicProgress(harness.progress, 100, swp::FlashPhase::Failed);
    QVERIFY(std::abs(harness.progress.last().overallFraction - 0.7) < 1e-9);
}

void TestStm32Backend::writeNotAcknowledgedFails()
{
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(64, 25)}}));
    FakeStm32Device fake;
    fake.silentWriteAckCount = 1;

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("WRITE (0x31)")));
    QVERIFY(result.error.contains(QStringLiteral("acknowledgement")));
    QCOMPARE(fake.writes.size(), 1);
    QVERIFY(fake.reads.isEmpty());
    QVERIFY(!fake.goSeen);
    QCOMPARE(fake.closeCount, 1);
    checkMonotonicProgress(harness.progress, 64, swp::FlashPhase::Failed);
}

void TestStm32Backend::eraseNotAcknowledgedFails()
{
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(64, 26)}}));
    FakeStm32Device fake;
    fake.silentErase = true;

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("extended erase (0x44)")));
    QVERIFY(result.error.contains(QStringLiteral("acknowledgement")));
    QCOMPARE(fake.extendedEraseCount, 1);
    QCOMPARE(fake.standardEraseCount, 0);
    QVERIFY(fake.writes.isEmpty());
    QCOMPARE(fake.closeCount, 1);
    checkMonotonicProgress(harness.progress, 64, swp::FlashPhase::Failed);
}

void TestStm32Backend::cancellationBeforeStart()
{
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(32, 27)}}));
    harness.cancelled = true;
    FakeStm32Device fake;
    FactoryObservation observation;

    swp::Stm32SerialBackend backend(fakeFactory(&fake, &observation));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(result.cancelled);
    QVERIFY(!result.success);
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.summary, QStringLiteral("Transfer cancelled."));
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(observation.calls, 0);
    QCOMPARE(fake.openCount, 0);
    QCOMPARE(fake.closeCount, 0);
    QVERIFY(harness.hasLogContaining(QStringLiteral("Flash cancelled")));

    checkMonotonicProgress(harness.progress, 32, swp::FlashPhase::Cancelled);
    QCOMPARE(harness.progress.last().overallFraction, 0.0);
    QCOMPARE(harness.progress.last().bytesDone, quint64(0));
    QCOMPARE(harness.progress.last().etaSeconds, qint64(-1));
}

void TestStm32Backend::cancellationDuringWrite()
{
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(700, 28)}}));
    FakeStm32Device fake;
    int writeCommands = 0;
    fake.onCommand = [&harness, &writeCommands](quint8 command) {
        if (command == 0x31 && ++writeCommands == 2)
            harness.cancelled = true;
    };

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(result.cancelled);
    QVERIFY(!result.success);
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.summary, QStringLiteral("Transfer cancelled."));
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(fake.writes.size(), 1); // only the first chunk was completed
    QCOMPARE(fake.reads.size(), 0);
    QVERIFY(!fake.commands.contains(0x11));
    QVERIFY(!fake.commands.contains(0x21));
    QVERIFY(!fake.goSeen);
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(!fake.isOpen());
    QVERIFY(harness.hasLogContaining(QStringLiteral("incomplete firmware")));
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Warning));

    checkMonotonicProgress(harness.progress, 700, swp::FlashPhase::Cancelled);
    const swp::FlashProgress& last = harness.progress.last();
    QCOMPARE(last.bytesDone, quint64(256));
    QVERIFY(last.overallFraction > 0.10);
    QVERIFY(last.overallFraction < 0.70);
    QCOMPARE(last.etaSeconds, qint64(-1));
    QCOMPARE(last.bytesPerSecond, 0.0);
}

void TestStm32Backend::cancellationDuringEraseWait()
{
    RunHarness harness(makeImage({{0x08000000ULL, patternBytes(64, 29)}}));
    FakeStm32Device fake;
    fake.silentErase = true;
    fake.onEraseParams = [&harness]() { harness.cancelled = true; };

    swp::Stm32SerialBackend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(result.cancelled);
    QVERIFY(!result.success);
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.summary, QStringLiteral("Transfer cancelled."));
    QCOMPARE(fake.extendedEraseCount, 1);
    QVERIFY(fake.writes.isEmpty());
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(harness.hasLogContaining(QStringLiteral("Flash cancelled")));
    QVERIFY(!harness.hasLogContaining(QStringLiteral("incomplete firmware")));

    checkMonotonicProgress(harness.progress, 64, swp::FlashPhase::Cancelled);
    const swp::FlashProgress& last = harness.progress.last();
    QCOMPARE(last.bytesDone, quint64(0));
    QCOMPARE(last.overallFraction, 0.0);
    QCOMPARE(last.etaSeconds, qint64(-1));
}

QTEST_GUILESS_MAIN(TestStm32Backend)
#include "tst_stm32backend.moc"
