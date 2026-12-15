// SPDX-License-Identifier: MIT
#include "core/backends/stk500backend.h"
#include "core/transport/serialtransport.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QtTest/QtTest>

#include <cmath>
#include <functional>
#include <memory>

namespace {

// ---------------------------------------------------------------------------
// Deterministic fake optiboot-compatible STK500v1 bootloader.
//
// The parser consumes the real command framing (command byte, arguments, 0x20
// end-of-packet) and reproduces optiboot's addressing: LOAD_ADDRESS takes a
// 16-bit word address where the high bit also selects RAMPZ bit 0, and
// STK_UNIVERSAL 4D 00 <ext> 00 loads RAMPZ bits 1..7 for 256 KiB parts. Reads
// simulate optiboot's auto-incrementing ELPM pointer across the 64 KiB word
// boundary so a stale extended-address cache would make verification fail.
// ---------------------------------------------------------------------------
class FakeStk500Device
{
public:
    struct PageWrite {
        quint32 address = 0;
        QByteArray data;
    };
    struct PageRead {
        quint32 address = 0;
        int length = 0;
    };
    struct DtrRtsCall {
        bool dtr = false;
        bool rts = false;
    };

    // ---- configuration ----
    QByteArray signature = QByteArray::fromHex("1e950f"); // ATmega328P
    bool failOpen = false;
    bool failWrites = false;
    bool failReads = false;
    int ignoreSyncCount = 0;
    bool silentEnter = false;
    bool silentLeave = false;
    bool silentChipErase = false;
    bool silentProgPage = false;
    bool failProgPage = false;
    quint8 nosyncCommand = 0;
    int nosyncCount = 0;
    bool corruptPageWrites = false;
    quint32 corruptPageAddress = 0xFFFFFFFFu;
    std::function<void()> onSyncRequest;
    std::function<void()> onPageWritten;
    std::function<void()> onChipErase;
    std::function<void(quint8)> onCommand;

    // ---- observations ----
    int openCount = 0;
    int closeCount = 0;
    int clearInputCount = 0;
    int syncCount = 0;
    int enterCount = 0;
    int leaveCount = 0;
    int chipEraseCount = 0;
    int readSignCount = 0;
    int loadAddressCount = 0;
    int progPageCount = 0;
    int readPageCount = 0;
    int universalCount = 0;
    QList<quint8> commands;
    QList<quint32> loadAddresses;
    QList<int> universalExtBytes;
    QList<PageWrite> pageWrites;
    QList<PageRead> pageReads;
    QList<DtrRtsCall> dtrRtsCalls;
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
                    ? QStringLiteral("Timed out waiting for data from the fake AVR bootloader.")
                    : QStringLiteral("Fake AVR transport: requested %1 byte(s) but only %2 were queued (protocol mismatch).")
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
        WaitCommand,
        CollectArgs,
        ProgData,
        WaitEop,
    };

    void queue(quint8 byte) { m_output.append(static_cast<char>(byte)); }
    void queue(const QByteArray& bytes) { m_output.append(bytes); }
    void ackOk()
    {
        queue(0x14); // INSYNC
        queue(0x10); // OK
    }

    void feed(quint8 byte)
    {
        switch (m_state) {
        case State::WaitCommand:
            m_command = byte;
            commands.append(byte);
            if (onCommand)
                onCommand(byte);
            m_args.clear();
            m_data.clear();
            m_dataLen = 0;
            switch (m_command) {
            case 0x55: // LOAD_ADDRESS: 2 address bytes
                m_argsNeeded = 2;
                m_state = State::CollectArgs;
                break;
            case 0x74: // READ_PAGE: length hi/lo + memory type
                m_argsNeeded = 3;
                m_state = State::CollectArgs;
                break;
            case 0x56: // STK_UNIVERSAL: 4 command bytes
                m_argsNeeded = 4;
                m_state = State::CollectArgs;
                break;
            case 0x64: // PROG_PAGE: length hi/lo + memory type, then data
                m_argsNeeded = 3;
                m_state = State::CollectArgs;
                break;
            default:
                m_argsNeeded = 0;
                m_state = State::WaitEop;
                break;
            }
            return;

        case State::CollectArgs:
            m_args.append(static_cast<char>(byte));
            if (m_args.size() < m_argsNeeded)
                return;
            if (m_command == 0x64) {
                m_dataLen = (static_cast<int>(static_cast<quint8>(m_args.at(0))) << 8)
                    | static_cast<int>(static_cast<quint8>(m_args.at(1)));
                m_data.clear();
                m_state = m_dataLen > 0 ? State::ProgData : State::WaitEop;
            } else {
                m_state = State::WaitEop;
            }
            return;

        case State::ProgData:
            m_data.append(static_cast<char>(byte));
            if (m_data.size() == m_dataLen)
                m_state = State::WaitEop;
            return;

        case State::WaitEop:
            if (byte != 0x20) {
                // Optiboot expects the end-of-packet marker for every command.
                queue(0x15); // NOSYNC
                m_state = State::WaitCommand;
                return;
            }
            handleCommand();
            m_state = State::WaitCommand;
            return;
        }
    }

    void handleCommand()
    {
        // Fault injection: swallow the whole command and report NOSYNC, like a
        // bootloader that lost protocol state.
        if (nosyncCount > 0 && m_command == nosyncCommand) {
            --nosyncCount;
            queue(0x15);
            return;
        }

        switch (m_command) {
        case 0x30: // GET_SYNC
            ++syncCount;
            if (onSyncRequest)
                onSyncRequest();
            if (ignoreSyncCount > 0) {
                --ignoreSyncCount;
                return;
            }
            ackOk();
            return;

        case 0x50: // ENTER_PROGMODE
            ++enterCount;
            if (silentEnter)
                return;
            ackOk();
            return;

        case 0x51: // LEAVE_PROGMODE
            ++leaveCount;
            if (silentLeave)
                return;
            ackOk();
            return;

        case 0x52: // CHIP_ERASE
            ++chipEraseCount;
            if (onChipErase)
                onChipErase();
            if (silentChipErase)
                return;
            memory.clear();
            ackOk();
            return;

        case 0x75: // READ_SIGN
            ++readSignCount;
            queue(0x14);
            queue(signature);
            queue(0x10);
            return;

        case 0x55: { // LOAD_ADDRESS
            const quint8 low = static_cast<quint8>(m_args.at(0));
            const quint8 high = static_cast<quint8>(m_args.at(1));
            const quint32 word = static_cast<quint32>(low) | (static_cast<quint32>(high) << 8);
            // optiboot: if (address.bytes[1] & 0x80) RAMPZ |= 0x01; else RAMPZ &= 0xFE;
            //           address.word *= 2;  (16-bit, wraps: the high bit moved to RAMPZ)
            m_rampz = (m_rampz & ~0x01) | ((high & 0x80) != 0 ? 0x01 : 0x00);
            const quint32 z = (word & 0x7FFF) * 2u;
            m_currentAddress = ((static_cast<quint32>(m_rampz) & 0x03u) << 16) | z;
            ++loadAddressCount;
            loadAddresses.append(m_currentAddress);
            ackOk();
            return;
        }

        case 0x56: { // STK_UNIVERSAL
            ++universalCount;
            if (m_args.size() >= 4 && static_cast<quint8>(m_args.at(0)) == 0x4D) {
                const int extByte = static_cast<quint8>(m_args.at(2));
                // optiboot: RAMPZ = (RAMPZ & 0x01) | ((ext << 1) & 0xFF);
                m_rampz = (m_rampz & 0x01) | ((extByte << 1) & 0xFF);
                universalExtBytes.append(extByte);
            }
            queue(0x14);
            queue(0x00);
            queue(0x10);
            return;
        }

        case 0x64: { // PROG_PAGE (flash only; optiboot erases the page first)
            ++progPageCount;
            if (silentProgPage)
                return;
            if (failProgPage) {
                queue(0x14);
                queue(0x11); // FAILED
                return;
            }
            QByteArray stored = m_data;
            if (corruptPageWrites && m_currentAddress == corruptPageAddress && !stored.isEmpty())
                stored[0] = static_cast<char>(static_cast<quint8>(stored.at(0)) ^ 0x01);
            for (int index = 0; index < stored.size(); ++index)
                memory.insert(m_currentAddress + static_cast<quint32>(index), static_cast<quint8>(stored.at(index)));
            PageWrite record;
            record.address = m_currentAddress;
            record.data = m_data;
            pageWrites.append(record);
            if (onPageWritten)
                onPageWritten();
            ackOk();
            return;
        }

        case 0x74: { // READ_PAGE (flash only)
            ++readPageCount;
            const int length = (static_cast<int>(static_cast<quint8>(m_args.at(0))) << 8)
                | static_cast<int>(static_cast<quint8>(m_args.at(1)));
            QByteArray data;
            data.reserve(length);
            for (int index = 0; index < length; ++index)
                data.append(static_cast<char>(memory.value(m_currentAddress + static_cast<quint32>(index), 0xFF)));
            PageRead record;
            record.address = m_currentAddress;
            record.length = length;
            pageReads.append(record);
            queue(0x14);
            queue(data);
            queue(0x10);
            // optiboot reads with ELPM Z+, which carries into RAMPZ when Z wraps
            // at the 64 KiB word (128 KiB byte) boundary.
            const quint32 wordAddress = m_currentAddress / 2u;
            const quint32 pageWords = static_cast<quint32>(length / 2);
            if ((wordAddress & 0xFFFFu) + pageWords >= 0x10000u)
                m_rampz = (m_rampz + 1) & 0xFF;
            return;
        }

        default:
            // optiboot silently accepts unknown commands terminated by EOP.
            ackOk();
            return;
        }
    }

    bool m_open = false;
    State m_state = State::WaitCommand;
    quint8 m_command = 0;
    int m_argsNeeded = 0;
    QByteArray m_args;
    QByteArray m_data;
    int m_dataLen = 0;
    int m_rampz = 0;
    quint32 m_currentAddress = 0;
    QByteArray m_output;
};

class FakeTransportHandle final : public swp::ByteTransport
{
public:
    explicit FakeTransportHandle(FakeStk500Device* device)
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
    FakeStk500Device* m_device = nullptr;
};

struct FactoryObservation {
    int calls = 0;
    QString port;
    qint32 baud = 0;
    bool evenParity = true;
};

swp::TransportFactory fakeFactory(FakeStk500Device* device, FactoryObservation* observation = nullptr)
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

class TestStk500Backend : public QObject
{
    Q_OBJECT

private slots:
    void successWithAllOptions();
    void unalignedSparseSegmentsPaddedPerPage();
    void optionCombinations();
    void signatureMappingSelectsPageSize_data();
    void signatureMappingSelectsPageSize();
    void atMega2560ExtendedAddressing();
    void atMega1284PWordAddressHighBit();
    void verifyMismatchReportsAddress();
    void leaveNotAcknowledgedStillSucceeds();
    void syncRetriesWithResetPulse();
    void syncNoResponseFailsWithActionableError();
    void openFailureReported();
    void missingPortRejected();
    void nullFactoryRejected();
    void invalidImageRejectedBeforeTransport();
    void imageBeyondDetectedFlashRejected();
    void unknownSignatureDefaultsTo128BytePages();
    void nosyncOnLoadAddressResynchronizes();
    void nosyncOnProgPageReloadsAddress();
    void progPageFailureReported();
    void progPageNoResponseFails();
    void cancellationBeforeStart();
    void cancellationDuringSync();
    void cancellationDuringWrite();
    void cancellationDuringChipEraseWait();

private:
    void checkMonotonicProgress(const QList<swp::FlashProgress>& progress, quint64 payload, swp::FlashPhase finalPhase);
    static double firstOverallForPhase(const QList<swp::FlashProgress>& progress, swp::FlashPhase phase);
    static bool hasPhase(const QList<swp::FlashProgress>& progress, swp::FlashPhase phase);
    static QList<swp::FlashPhase> phaseSequence(const QList<swp::FlashProgress>& progress);
};

void TestStk500Backend::checkMonotonicProgress(const QList<swp::FlashProgress>& progress,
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

double TestStk500Backend::firstOverallForPhase(const QList<swp::FlashProgress>& progress, swp::FlashPhase phase)
{
    for (const swp::FlashProgress& value : progress) {
        if (value.phase == phase)
            return value.overallFraction;
    }
    return -1.0;
}

bool TestStk500Backend::hasPhase(const QList<swp::FlashProgress>& progress, swp::FlashPhase phase)
{
    for (const swp::FlashProgress& value : progress) {
        if (value.phase == phase)
            return true;
    }
    return false;
}

QList<swp::FlashPhase> TestStk500Backend::phaseSequence(const QList<swp::FlashProgress>& progress)
{
    QList<swp::FlashPhase> phases;
    for (const swp::FlashProgress& value : progress) {
        if (phases.isEmpty() || phases.last() != value.phase)
            phases.append(value.phase);
    }
    return phases;
}

void TestStk500Backend::successWithAllOptions()
{
    // 200 bytes on an ATmega328P: two 128-byte pages; the second page carries
    // 72 image bytes followed by 56 bytes of 0xFF padding.
    const QByteArray payload = patternBytes(200, 1);
    RunHarness harness(makeImage({{0x0000ULL, payload}}));
    FakeStk500Device fake;
    FactoryObservation observation;

    swp::Stk500Backend backend(fakeFactory(&fake, &observation));
    const swp::FlashResult result = backend.flash(harness.context);

    // Factory and transport contract: 8N1, port path, open/close.
    QCOMPARE(observation.calls, 1);
    QCOMPARE(observation.port, QStringLiteral("/dev/ttyFAKE0"));
    QCOMPARE(observation.baud, qint32(115200));
    QCOMPARE(observation.evenParity, false);
    QCOMPARE(fake.openCount, 1);
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(!fake.isOpen());

    // DTR is asserted (reset pulse) and then released, with RTS kept inactive.
    QCOMPARE(fake.dtrRtsCalls.size(), 2);
    QCOMPARE(fake.dtrRtsCalls.at(0).dtr, true);
    QCOMPARE(fake.dtrRtsCalls.at(0).rts, false);
    QCOMPARE(fake.dtrRtsCalls.at(1).dtr, false);
    QCOMPARE(fake.dtrRtsCalls.at(1).rts, false);

    // Exact command sequence: sync, enter progmode, signature, chip erase,
    // two LOAD_ADDRESS+PROG_PAGE pairs, two LOAD_ADDRESS+READ_PAGE pairs, leave.
    const QList<quint8> expectedCommands = {0x30, 0x50, 0x75, 0x52, 0x55, 0x64, 0x55, 0x64,
                                            0x55, 0x74, 0x55, 0x74, 0x51};
    QVERIFY(fake.commands == expectedCommands);
    QVERIFY(!fake.commands.contains(0x56)); // no STK_UNIVERSAL needed for a 32 KiB part

    QCOMPARE(fake.syncCount, 1);
    QCOMPARE(fake.enterCount, 1);
    QCOMPARE(fake.readSignCount, 1);
    QCOMPARE(fake.chipEraseCount, 1);
    QCOMPARE(fake.leaveCount, 1);
    QCOMPARE(fake.universalCount, 0);

    // Page writes use word addresses and 128-byte payloads.
    QCOMPARE(fake.loadAddresses.size(), 4);
    QCOMPARE(fake.loadAddresses.at(0), quint32(0x0000));
    QCOMPARE(fake.loadAddresses.at(1), quint32(0x0080));
    QCOMPARE(fake.pageWrites.size(), 2);
    QCOMPARE(fake.pageWrites.at(0).address, quint32(0x0000));
    QCOMPARE(fake.pageWrites.at(0).data.size(), 128);
    QCOMPARE(fake.pageWrites.at(0).data, payload.mid(0, 128));
    QCOMPARE(fake.pageWrites.at(1).address, quint32(0x0080));
    QCOMPARE(fake.pageWrites.at(1).data.size(), 128);
    QCOMPARE(fake.pageWrites.at(1).data.left(72), payload.mid(128, 72));
    QCOMPARE(fake.pageWrites.at(1).data.right(56), QByteArray(56, static_cast<char>(0xFF)));

    QCOMPARE(fake.memory.size(), 256);
    for (int index = 0; index < payload.size(); ++index)
        QCOMPARE(fake.memory.value(static_cast<quint32>(index), 0), static_cast<quint8>(payload.at(index)));
    for (int index = payload.size(); index < 256; ++index)
        QCOMPARE(fake.memory.value(static_cast<quint32>(index), 0), quint8(0xFF));
    QVERIFY(!fake.memory.contains(0x100u));

    // Verification reads the same two pages in full.
    QCOMPARE(fake.pageReads.size(), 2);
    QCOMPARE(fake.pageReads.at(0).address, quint32(0x0000));
    QCOMPARE(fake.pageReads.at(0).length, 128);
    QCOMPARE(fake.pageReads.at(1).address, quint32(0x0080));
    QCOMPARE(fake.pageReads.at(1).length, 128);

    // Result contract.
    QVERIFY(result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.bytesWritten, quint64(200));
    QCOMPARE(result.bytesVerified, quint64(200));
    QVERIFY(result.elapsedMs >= 0);
    QVERIFY(result.summary.contains(QStringLiteral("Flashed")));
    QVERIFY(result.summary.contains(QStringLiteral("200")));
    QVERIFY(result.summary.contains(QStringLiteral("ATmega328P")));

    // Progress: ordered phases, 10/60/25/5 bands, monotonic, exact final state.
    checkMonotonicProgress(harness.progress, 200, swp::FlashPhase::Completed);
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
    QCOMPARE(last.bytesDone, quint64(200));
    QCOMPARE(last.bytesTotal, quint64(200));
    QCOMPARE(last.etaSeconds, qint64(0));

    // Key details are logged; nothing is logged per page.
    QVERIFY(harness.hasLogContaining(QStringLiteral("ATmega328P")));
    QVERIFY(harness.hasLogContaining(QStringLiteral("signature 0x1e 0x95 0x0f")));
    QVERIFY(harness.hasLogContaining(QStringLiteral("32768 bytes of flash, 128-byte pages")));
    QVERIFY(harness.hasLogContaining(QStringLiteral("Synchronized with the AVR bootloader")));
    QVERIFY(harness.hasLogContaining(QStringLiteral("Writing 200 bytes in 2 page(s) of 128 bytes")));
    QVERIFY(harness.hasLogContaining(QStringLiteral("Verification passed (200 bytes)")));
    QVERIFY(harness.hasLogContaining(QStringLiteral("Application started")));
    QVERIFY(!harness.hasLogAtLevel(swp::LogLevel::Error));
}

void TestStk500Backend::unalignedSparseSegmentsPaddedPerPage()
{
    // Segments are supplied out of order: two are contiguous inside page 0,
    // another is unaligned in page 0, and the last is unaligned in page 1.
    // Only the two covered pages are written and verified.
    const QByteArray first = patternBytes(5, 2);       // 0x0001..0x0005 (page 0)
    const QByteArray second = patternBytes(4, 3);      // 0x0040..0x0043 (page 0)
    const QByteArray secondTail = patternBytes(4, 5);  // 0x0044..0x0047 (page 0, contiguous)
    const QByteArray third = patternBytes(20, 4);      // 0x00E0..0x00F3 (page 1)
    RunHarness harness(makeImage({{0x00E0ULL, third}, {0x0044ULL, secondTail}, {0x0001ULL, first}, {0x0040ULL, second}}));
    FakeStk500Device fake;

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);
    QVERIFY2(result.success, qPrintable(result.error));
    QVERIFY(result.error.isEmpty());

    QCOMPARE(fake.pageWrites.size(), 2);
    QCOMPARE(fake.pageWrites.at(0).address, quint32(0x0000));
    QCOMPARE(fake.pageWrites.at(0).data.size(), 128);
    QCOMPARE(fake.pageWrites.at(1).address, quint32(0x0080));
    QCOMPARE(fake.pageWrites.at(1).data.size(), 128);

    // Page 0: FF, first bytes, FF gap, second + contiguous tail, FF.
    QCOMPARE(fake.pageWrites.at(0).data.at(0), static_cast<char>(0xFF));
    QCOMPARE(fake.pageWrites.at(0).data.mid(1, 5), first);
    QCOMPARE(fake.pageWrites.at(0).data.mid(6, 0x40 - 6), QByteArray(0x40 - 6, static_cast<char>(0xFF)));
    QCOMPARE(fake.pageWrites.at(0).data.mid(0x40, 4), second);
    QCOMPARE(fake.pageWrites.at(0).data.mid(0x44, 4), secondTail);
    QCOMPARE(fake.pageWrites.at(0).data.mid(0x48, 128 - 0x48), QByteArray(128 - 0x48, static_cast<char>(0xFF)));

    // Page 1: FF until 0xE0, third bytes, FF tail.
    QCOMPARE(fake.pageWrites.at(1).data.mid(0, 0x60), QByteArray(0x60, static_cast<char>(0xFF)));
    QCOMPARE(fake.pageWrites.at(1).data.mid(0x60, 20), third);
    QCOMPARE(fake.pageWrites.at(1).data.mid(0x74, 128 - 0x74), QByteArray(128 - 0x74, static_cast<char>(0xFF)));

    QCOMPARE(fake.memory.size(), 256);
    for (int index = 0; index < 5; ++index) {
        const quint32 address = 1u + static_cast<quint32>(index);
        QCOMPARE(fake.memory.value(address, 0), static_cast<quint8>(first.at(index)));
    }
    for (int index = 0; index < 4; ++index) {
        const quint32 address = 0x40u + static_cast<quint32>(index);
        QCOMPARE(fake.memory.value(address, 0), static_cast<quint8>(second.at(index)));
    }
    for (int index = 0; index < 4; ++index) {
        const quint32 address = 0x44u + static_cast<quint32>(index);
        QCOMPARE(fake.memory.value(address, 0), static_cast<quint8>(secondTail.at(index)));
    }
    for (int index = 0; index < 20; ++index) {
        const quint32 address = 0xE0u + static_cast<quint32>(index);
        QCOMPARE(fake.memory.value(address, 0), static_cast<quint8>(third.at(index)));
    }
    QCOMPARE(fake.memory.value(0x0000u, 0), quint8(0xFF));
    QCOMPARE(fake.memory.value(0x0048u, 0), quint8(0xFF));
    QCOMPARE(fake.memory.value(0x00F4u, 0), quint8(0xFF));

    // Only the two covered pages are verified.
    QCOMPARE(fake.pageReads.size(), 2);
    QCOMPARE(fake.pageReads.at(0).address, quint32(0x0000));
    QCOMPARE(fake.pageReads.at(1).address, quint32(0x0080));

    QCOMPARE(result.bytesWritten, quint64(33));
    QCOMPARE(result.bytesVerified, quint64(33));
    checkMonotonicProgress(harness.progress, 33, swp::FlashPhase::Completed);
}

void TestStk500Backend::optionCombinations()
{
    const QByteArray payload = patternBytes(64, 5);
    struct Combo {
        bool erase;
        bool verify;
        bool reset;
    };
    const QList<Combo> combos = {
        {true, true, true},
        {false, false, false},
        {false, true, true},
        {true, false, true},
        {true, true, false},
    };
    for (const Combo& combo : combos) {
        swp::FlashOptions options;
        options.erase = combo.erase;
        options.verify = combo.verify;
        options.reset = combo.reset;

        RunHarness harness(makeImage({{0x0000ULL, payload}}), options);
        FakeStk500Device fake;
        swp::Stk500Backend backend(fakeFactory(&fake));
        const swp::FlashResult result = backend.flash(harness.context);
        QVERIFY2(result.success, qPrintable(result.error));

        QCOMPARE(fake.chipEraseCount, combo.erase ? 1 : 0);
        QCOMPARE(fake.readPageCount, combo.verify ? 1 : 0);
        QCOMPARE(fake.leaveCount, combo.reset ? 1 : 0);
        QCOMPARE(fake.pageWrites.size(), 1);
        QVERIFY(fake.commands.contains(0x52) == combo.erase);
        QVERIFY(fake.commands.contains(0x74) == combo.verify);
        QVERIFY(fake.commands.contains(0x51) == combo.reset);
        QCOMPARE(fake.closeCount, 1);
        QCOMPARE(result.bytesWritten, quint64(64));
        QCOMPARE(result.bytesVerified, combo.verify ? quint64(64) : quint64(0));
        QVERIFY(result.error.isEmpty());

        QVERIFY(hasPhase(harness.progress, swp::FlashPhase::Erasing) == combo.erase);
        QVERIFY(hasPhase(harness.progress, swp::FlashPhase::Verifying) == combo.verify);
        QVERIFY(hasPhase(harness.progress, swp::FlashPhase::Resetting) == combo.reset);
        checkMonotonicProgress(harness.progress, 64, swp::FlashPhase::Completed);
        QCOMPARE(harness.progress.last().overallFraction, 1.0);
        QCOMPARE(harness.progress.last().bytesDone, quint64(64));
    }
}

void TestStk500Backend::signatureMappingSelectsPageSize_data()
{
    QTest::addColumn<QByteArray>("signature");
    QTest::addColumn<QString>("partName");
    QTest::addColumn<int>("pageSize");
    QTest::addColumn<int>("flashBytes");

    QTest::newRow("ATmega168") << QByteArray::fromHex("1e9406") << QStringLiteral("ATmega168") << 128 << 16384;
    QTest::newRow("ATmega8") << QByteArray::fromHex("1e9307") << QStringLiteral("ATmega8") << 64 << 8192;
    QTest::newRow("ATmega32U4") << QByteArray::fromHex("1e9587") << QStringLiteral("ATmega32U4") << 128 << 32768;
    QTest::newRow("ATmega1284P") << QByteArray::fromHex("1e9705") << QStringLiteral("ATmega1284P") << 256 << 131072;
    QTest::newRow("ATmega2560") << QByteArray::fromHex("1e9801") << QStringLiteral("ATmega2560") << 256 << 262144;
}

void TestStk500Backend::signatureMappingSelectsPageSize()
{
    QFETCH(QByteArray, signature);
    QFETCH(QString, partName);
    QFETCH(int, pageSize);
    QFETCH(int, flashBytes);

    RunHarness harness(makeImage({{0x0000ULL, patternBytes(20, 6)}}));
    FakeStk500Device fake;
    fake.signature = signature;

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);
    QVERIFY2(result.success, qPrintable(result.error));

    QCOMPARE(fake.pageWrites.size(), 1);
    QCOMPARE(fake.pageWrites.at(0).data.size(), pageSize);
    QVERIFY(harness.hasLogContaining(partName));
    QVERIFY(harness.hasLogContaining(QStringLiteral("%1 bytes of flash, %2-byte pages").arg(flashBytes).arg(pageSize)));
    QVERIFY(result.summary.contains(partName));
    QCOMPARE(fake.closeCount, 1);
}

void TestStk500Backend::atMega2560ExtendedAddressing()
{
    // A 512-byte image ending exactly at the 128 KiB boundary and continuing
    // into the upper half of the ATmega2560's 256 KiB flash. Every page needs
    // the right RAMPZ bits; verification reads across the boundary and the
    // bootloader's ELPM pointer auto-increments RAMPZ.
    const QByteArray payload = patternBytes(512, 7);
    RunHarness harness(makeImage({{0x1FF00ULL, payload}}));
    FakeStk500Device fake;
    fake.signature = QByteArray::fromHex("1e9801");

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);
    QVERIFY2(result.success, qPrintable(result.error));
    QVERIFY(result.error.isEmpty());

    QVERIFY(harness.hasLogContaining(QStringLiteral("ATmega2560")));
    QVERIFY(harness.hasLogContaining(QStringLiteral("262144 bytes of flash, 256-byte pages")));

    // Two pages straddling the 128 KiB boundary.
    QCOMPARE(fake.pageWrites.size(), 2);
    QCOMPARE(fake.pageWrites.at(0).address, quint32(0x1FF00));
    QCOMPARE(fake.pageWrites.at(0).data, payload.mid(0, 256));
    QCOMPARE(fake.pageWrites.at(1).address, quint32(0x20000));
    QCOMPARE(fake.pageWrites.at(1).data, payload.mid(256, 256));
    QCOMPARE(fake.pageReads.size(), 2);
    QCOMPARE(fake.pageReads.at(0).address, quint32(0x1FF00));
    QCOMPARE(fake.pageReads.at(1).address, quint32(0x20000));

    for (int index = 0; index < payload.size(); ++index) {
        const quint32 address = 0x1FF00u + static_cast<quint32>(index);
        QCOMPARE(fake.memory.value(address, 0), static_cast<quint8>(payload.at(index)));
    }

    // Extended address bytes: 0 for the first 128 KiB page, 1 for the page in
    // the upper half; the read-back across the auto-incrementing boundary
    // reprograms them in the same order (0, 1, 0, 1).
    QVERIFY(fake.universalCount >= 4);
    QVERIFY(fake.universalExtBytes == QList<int>({0, 1, 0, 1}));

    QCOMPARE(result.bytesWritten, quint64(512));
    QCOMPARE(result.bytesVerified, quint64(512));
    QCOMPARE(fake.closeCount, 1);
    checkMonotonicProgress(harness.progress, 512, swp::FlashPhase::Completed);
}

void TestStk500Backend::atMega1284PWordAddressHighBit()
{
    // 128 KiB parts are addressed with 16-bit word addresses; the high bit of
    // the word selects RAMPZ bit 0, so no STK_UNIVERSAL command is used.
    const QByteArray payload = patternBytes(256, 8);
    RunHarness harness(makeImage({{0x1FF00ULL, payload}}));
    FakeStk500Device fake;
    fake.signature = QByteArray::fromHex("1e9705");

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);
    QVERIFY2(result.success, qPrintable(result.error));

    QVERIFY(harness.hasLogContaining(QStringLiteral("ATmega1284P")));
    QCOMPARE(fake.universalCount, 0);
    QVERIFY(!fake.commands.contains(0x56));
    QCOMPARE(fake.pageWrites.size(), 1);
    QCOMPARE(fake.pageWrites.at(0).address, quint32(0x1FF00));
    QCOMPARE(fake.pageWrites.at(0).data, payload);
    QCOMPARE(fake.pageReads.size(), 1);
    QCOMPARE(fake.pageReads.at(0).address, quint32(0x1FF00));
    QCOMPARE(result.bytesWritten, quint64(256));
    QCOMPARE(result.bytesVerified, quint64(256));
    QCOMPARE(fake.closeCount, 1);
    checkMonotonicProgress(harness.progress, 256, swp::FlashPhase::Completed);
}

void TestStk500Backend::verifyMismatchReportsAddress()
{
    RunHarness harness(makeImage({{0x0000ULL, patternBytes(200, 9)}}));
    FakeStk500Device fake;
    fake.corruptPageWrites = true;
    fake.corruptPageAddress = 0x0000;

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("Verification failed at address 0x0000")));
    QVERIFY(result.error.contains(QStringLiteral("expected 0x")));
    QVERIFY(result.error.contains(QStringLiteral("read 0x")));
    QVERIFY(result.error.contains(QStringLiteral("power supply")));
    QCOMPARE(fake.pageWrites.size(), 2);
    QCOMPARE(fake.pageReads.size(), 1); // stopped at the first mismatching page
    QCOMPARE(fake.leaveCount, 0);
    QCOMPARE(fake.closeCount, 1);
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(result.bytesVerified, quint64(0));
    QVERIFY(result.summary.isEmpty());
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Error));
    checkMonotonicProgress(harness.progress, 200, swp::FlashPhase::Failed);
    QVERIFY(std::abs(harness.progress.last().overallFraction - 0.70) < 1e-9);
}

void TestStk500Backend::leaveNotAcknowledgedStillSucceeds()
{
    // Programming and verification succeeded; a missing LEAVE_PROGMODE reply
    // (the bootloader may already be resetting into the application) is only a
    // warning, not a failed flash.
    RunHarness harness(makeImage({{0x0000ULL, patternBytes(64, 10)}}));
    FakeStk500Device fake;
    fake.silentLeave = true;

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY2(result.success, qPrintable(result.error));
    QVERIFY(result.error.isEmpty());
    QVERIFY(result.cancelled == false);
    QCOMPARE(result.bytesWritten, quint64(64));
    QCOMPARE(result.bytesVerified, quint64(64));
    QCOMPARE(fake.leaveCount, 1);
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(fake.commands.contains(0x51));
    QVERIFY(harness.hasLogContaining(QStringLiteral("did not acknowledge leaving programming mode")));
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Warning));
    QVERIFY(!harness.hasLogAtLevel(swp::LogLevel::Error));
    checkMonotonicProgress(harness.progress, 64, swp::FlashPhase::Completed);
    QCOMPARE(harness.progress.last().overallFraction, 1.0);
}

void TestStk500Backend::syncRetriesWithResetPulse()
{
    // The first three GET_SYNC requests are ignored; the backend resets the
    // board again on attempt four and then synchronizes.
    RunHarness harness(makeImage({{0x0000ULL, patternBytes(32, 11)}}));
    FakeStk500Device fake;
    fake.ignoreSyncCount = 3;

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY2(result.success, qPrintable(result.error));
    QCOMPARE(fake.syncCount, 4);
    QCOMPARE(fake.dtrRtsCalls.size(), 4); // initial pulse + retry pulse
    QCOMPARE(fake.dtrRtsCalls.at(0).dtr, true);
    QCOMPARE(fake.dtrRtsCalls.at(0).rts, false);
    QCOMPARE(fake.dtrRtsCalls.at(1).dtr, false);
    QCOMPARE(fake.dtrRtsCalls.at(1).rts, false);
    QCOMPARE(fake.dtrRtsCalls.at(2).dtr, true);
    QCOMPARE(fake.dtrRtsCalls.at(2).rts, false);
    QCOMPARE(fake.dtrRtsCalls.at(3).dtr, false);
    QCOMPARE(fake.dtrRtsCalls.at(3).rts, false);
    QCOMPARE(fake.closeCount, 1);
}

void TestStk500Backend::syncNoResponseFailsWithActionableError()
{
    RunHarness harness(makeImage({{0x0000ULL, patternBytes(32, 12)}}));
    FakeStk500Device fake;
    fake.ignoreSyncCount = 100;

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("Could not synchronize")));
    QVERIFY(result.error.contains(QStringLiteral("115200")));
    QVERIFY(result.error.contains(QStringLiteral("/dev/ttyFAKE0")));
    QVERIFY(result.error.contains(QStringLiteral("reset"), Qt::CaseInsensitive));
    QVERIFY(result.summary.isEmpty());
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(fake.syncCount, 8);
    QCOMPARE(fake.dtrRtsCalls.size(), 4);
    QCOMPARE(fake.openCount, 1);
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(!fake.isOpen());
    QVERIFY(fake.pageWrites.isEmpty());
    QCOMPARE(fake.commands.size(), 8);
    for (const quint8 command : fake.commands)
        QCOMPARE(command, quint8(0x30));
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Error));

    checkMonotonicProgress(harness.progress, 32, swp::FlashPhase::Failed);
    QCOMPARE(harness.progress.last().overallFraction, 0.0);
    QCOMPARE(harness.progress.last().bytesDone, quint64(0));
}

void TestStk500Backend::openFailureReported()
{
    RunHarness harness(makeImage({{0x0000ULL, patternBytes(32, 13)}}));
    FakeStk500Device fake;
    fake.failOpen = true;

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("/dev/ttyFAKE0")));
    QVERIFY(result.error.contains(QStringLiteral("Simulated open failure")));
    QCOMPARE(fake.openCount, 1);
    QCOMPARE(fake.closeCount, 0);
    QVERIFY(fake.dtrRtsCalls.isEmpty()); // no reset pulse before a successful open
    QCOMPARE(fake.syncCount, 0);
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Error));
    checkMonotonicProgress(harness.progress, 32, swp::FlashPhase::Failed);
    QVERIFY(hasPhase(harness.progress, swp::FlashPhase::Preparing));
}

void TestStk500Backend::missingPortRejected()
{
    RunHarness harness(makeImage({{0x0000ULL, patternBytes(32, 14)}}));
    harness.context.device.openPath.clear();
    harness.context.device.portName.clear();
    FakeStk500Device fake;
    FactoryObservation observation;

    swp::Stk500Backend backend(fakeFactory(&fake, &observation));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(result.error.contains(QStringLiteral("No serial port")));
    QCOMPARE(observation.calls, 0);
    QCOMPARE(fake.openCount, 0);
    QVERIFY(fake.dtrRtsCalls.isEmpty());
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Error));
    checkMonotonicProgress(harness.progress, 32, swp::FlashPhase::Failed);
}

void TestStk500Backend::nullFactoryRejected()
{
    RunHarness harness(makeImage({{0x0000ULL, patternBytes(32, 15)}}));
    int factoryCalls = 0;
    swp::TransportFactory factory = [&factoryCalls](const QString&, qint32, bool) -> std::unique_ptr<swp::ByteTransport> {
        ++factoryCalls;
        return nullptr;
    };

    swp::Stk500Backend backend(std::move(factory));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(result.error.contains(QStringLiteral("No serial transport")));
    QVERIFY(result.error.contains(QStringLiteral("/dev/ttyFAKE0")));
    QCOMPARE(factoryCalls, 1);
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Error));
    checkMonotonicProgress(harness.progress, 32, swp::FlashPhase::Failed);
}

void TestStk500Backend::invalidImageRejectedBeforeTransport()
{
    const swp::FirmwareImage invalidImage;
    FakeStk500Device fake;
    FactoryObservation observation;
    swp::Stk500Backend backend(fakeFactory(&fake, &observation));

    QString reason;
    QVERIFY(!backend.supportsImage(invalidImage, &reason));
    QVERIFY(!reason.isEmpty());

    RunHarness harness(invalidImage);
    const swp::FlashResult result = backend.flash(harness.context);
    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(!result.error.isEmpty());
    QCOMPARE(observation.calls, 0);
    QCOMPARE(fake.openCount, 0);
    QVERIFY(fake.dtrRtsCalls.isEmpty());
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Error));
    checkMonotonicProgress(harness.progress, 0, swp::FlashPhase::Failed);

    // Addresses beyond the 256 KiB STK500/optiboot limit are rejected.
    {
        const swp::FirmwareImage image = makeImage({{0x40000ULL, QByteArrayLiteral("data")}});
        QVERIFY(!backend.supportsImage(image, &reason));
        QVERIFY(reason.contains(QStringLiteral("256 KiB")));
    }
    {
        const swp::FirmwareImage image = makeImage({{0x3FF00ULL, patternBytes(512, 16)}});
        QVERIFY(!backend.supportsImage(image, &reason));
        QVERIFY(reason.contains(QStringLiteral("256 KiB")));
    }
    {
        const swp::FirmwareImage image = makeImage({{0x0000ULL, patternBytes(16, 17)},
                                                    {0x0008ULL, patternBytes(16, 18)}});
        QVERIFY(!backend.supportsImage(image, &reason));
        QVERIFY(reason.contains(QStringLiteral("overlap"), Qt::CaseInsensitive));
    }
    {
        swp::FirmwareImage image = makeImage({{0x0000ULL, QByteArray()}});
        image.format = swp::FirmwareFormat::Raw;
        QVERIFY(!backend.supportsImage(image, &reason));
        QVERIFY(!reason.isEmpty());
    }
}

void TestStk500Backend::imageBeyondDetectedFlashRejected()
{
    // 100 bytes at 0x8000 do not fit the ATmega328P's 32 KiB flash. The image
    // is rejected after signature detection and before chip erase or writes.
    RunHarness harness(makeImage({{0x8000ULL, patternBytes(100, 19)}}));
    FakeStk500Device fake; // ATmega328P

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("0x8064")));
    QVERIFY(result.error.contains(QStringLiteral("beyond the 32768-byte flash")));
    QVERIFY(result.error.contains(QStringLiteral("ATmega328P")));
    QVERIFY(!fake.commands.contains(0x52)); // no erase before validation
    QVERIFY(fake.pageWrites.isEmpty());
    QVERIFY(fake.pageReads.isEmpty());
    QCOMPARE(fake.chipEraseCount, 0);
    QCOMPARE(fake.leaveCount, 0);
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Error));
    checkMonotonicProgress(harness.progress, 100, swp::FlashPhase::Failed);
    QVERIFY(hasPhase(harness.progress, swp::FlashPhase::Preparing));
    QVERIFY(!hasPhase(harness.progress, swp::FlashPhase::Erasing));
}

void TestStk500Backend::unknownSignatureDefaultsTo128BytePages()
{
    // An unrecognized part still flashes with the conservative 128-byte page
    // size and up to 256 KiB of address space, with a warning in the log.
    const QByteArray payload = patternBytes(300, 20);
    RunHarness harness(makeImage({{0x0000ULL, payload}}));
    FakeStk500Device fake;
    fake.signature = QByteArray::fromHex("1e0000");

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);
    QVERIFY2(result.success, qPrintable(result.error));

    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Warning));
    QVERIFY(harness.hasLogContaining(QStringLiteral("Unrecognized AVR signature 0x1e 0x00 0x00")));
    QVERIFY(harness.hasLogContaining(QStringLiteral("128-byte pages")));
    QVERIFY(harness.hasLogContaining(QStringLiteral("256 KiB")));
    // 300 bytes => three 128-byte pages: 0x0000, 0x0080, 0x0100.
    QCOMPARE(fake.pageWrites.size(), 3);
    QCOMPARE(fake.pageWrites.at(0).address, quint32(0x0000));
    QCOMPARE(fake.pageWrites.at(0).data.size(), 128);
    QCOMPARE(fake.pageWrites.at(1).address, quint32(0x0080));
    QCOMPARE(fake.pageWrites.at(2).address, quint32(0x0100));
    QCOMPARE(fake.pageWrites.at(2).data.left(44), payload.mid(256, 44));
    QCOMPARE(fake.pageWrites.at(2).data.right(84), QByteArray(84, static_cast<char>(0xFF)));
    QCOMPARE(result.bytesWritten, quint64(300));
    QCOMPARE(result.bytesVerified, quint64(300));
    QCOMPARE(fake.closeCount, 1);
    checkMonotonicProgress(harness.progress, 300, swp::FlashPhase::Completed);
}

void TestStk500Backend::nosyncOnLoadAddressResynchronizes()
{
    // The first LOAD_ADDRESS is answered with NOSYNC; the backend resyncs with
    // GET_SYNC and retries the page access with a freshly loaded address.
    RunHarness harness(makeImage({{0x0000ULL, patternBytes(64, 21)}}));
    FakeStk500Device fake;
    fake.nosyncCommand = 0x55;
    fake.nosyncCount = 1;

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);
    QVERIFY2(result.success, qPrintable(result.error));

    // Initial sync + resync.
    QCOMPARE(fake.syncCount, 2);
    QVERIFY(fake.commands.contains(0x30));
    QCOMPARE(fake.pageWrites.size(), 1);
    QCOMPARE(fake.pageWrites.at(0).address, quint32(0x0000));
    QCOMPARE(fake.pageReads.size(), 1);
    // Completed LOAD_ADDRESS frames: the retry inside the exchange, the reload
    // after the resync, and one for the read. (The NOSYNC one was not executed.)
    QCOMPARE(fake.loadAddressCount, 3);
    QCOMPARE(fake.commands.count(0x55), 4);
    QCOMPARE(fake.leaveCount, 1);
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(harness.hasLogContaining(QStringLiteral("resynchronizing")));
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Warning));
    QVERIFY(result.success);
    checkMonotonicProgress(harness.progress, 64, swp::FlashPhase::Completed);
}

void TestStk500Backend::nosyncOnProgPageReloadsAddress()
{
    // The first PROG_PAGE is answered with NOSYNC; the backend resyncs and
    // reprograms the page after reloading its address, so the page is written
    // twice but the final contents are correct.
    RunHarness harness(makeImage({{0x0000ULL, patternBytes(64, 22)}}));
    FakeStk500Device fake;
    fake.nosyncCommand = 0x64;
    fake.nosyncCount = 1;

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);
    QVERIFY2(result.success, qPrintable(result.error));

    QCOMPARE(fake.syncCount, 2);
    QCOMPARE(fake.pageWrites.size(), 2); // retried inside exchange, then re-issued after reloading the address
    QCOMPARE(fake.pageWrites.at(0).data, fake.pageWrites.at(1).data);
    QCOMPARE(fake.pageWrites.at(0).address, fake.pageWrites.at(1).address);
    QCOMPARE(fake.pageReads.size(), 1);
    QCOMPARE(fake.leaveCount, 1);
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(harness.hasLogContaining(QStringLiteral("resynchronizing")));
    checkMonotonicProgress(harness.progress, 64, swp::FlashPhase::Completed);
}

void TestStk500Backend::progPageFailureReported()
{
    RunHarness harness(makeImage({{0x0000ULL, patternBytes(64, 23)}}));
    FakeStk500Device fake;
    fake.failProgPage = true;

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("command failure (0x11)")));
    QVERIFY(result.error.contains(QStringLiteral("PROG_PAGE (0x64)")));
    QCOMPARE(fake.pageWrites.size(), 0);
    QCOMPARE(fake.pageReads.size(), 0);
    QCOMPARE(fake.leaveCount, 0);
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Error));
    checkMonotonicProgress(harness.progress, 64, swp::FlashPhase::Failed);
    QVERIFY(std::abs(harness.progress.last().overallFraction - 0.10) < 1e-9);
}

void TestStk500Backend::progPageNoResponseFails()
{
    RunHarness harness(makeImage({{0x0000ULL, patternBytes(64, 24)}}));
    FakeStk500Device fake;
    fake.silentProgPage = true;

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("PROG_PAGE (0x64)")));
    QVERIFY(result.error.contains(QStringLiteral("response")));
    QCOMPARE(fake.progPageCount, 1);
    QCOMPARE(fake.pageReads.size(), 0);
    QCOMPARE(fake.leaveCount, 0);
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Error));
    checkMonotonicProgress(harness.progress, 64, swp::FlashPhase::Failed);
}

void TestStk500Backend::cancellationBeforeStart()
{
    RunHarness harness(makeImage({{0x0000ULL, patternBytes(64, 25)}}));
    harness.cancelled = true;
    FakeStk500Device fake;
    FactoryObservation observation;

    swp::Stk500Backend backend(fakeFactory(&fake, &observation));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(result.cancelled);
    QVERIFY(!result.success);
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.summary, QStringLiteral("Transfer cancelled."));
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(result.bytesVerified, quint64(0));
    QCOMPARE(observation.calls, 0);
    QCOMPARE(fake.openCount, 0);
    QVERIFY(fake.dtrRtsCalls.isEmpty());
    QVERIFY(harness.hasLogContaining(QStringLiteral("Flash cancelled")));

    checkMonotonicProgress(harness.progress, 64, swp::FlashPhase::Cancelled);
    QCOMPARE(harness.progress.last().overallFraction, 0.0);
    QCOMPARE(harness.progress.last().bytesDone, quint64(0));
    QCOMPARE(harness.progress.last().etaSeconds, qint64(-1));
}

void TestStk500Backend::cancellationDuringSync()
{
    RunHarness harness(makeImage({{0x0000ULL, patternBytes(64, 26)}}));
    FakeStk500Device fake;
    fake.ignoreSyncCount = 100;
    fake.onSyncRequest = [&harness]() { harness.cancelled = true; };

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(result.cancelled);
    QVERIFY(!result.success);
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.summary, QStringLiteral("Transfer cancelled."));
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(fake.syncCount, 1);
    QCOMPARE(fake.dtrRtsCalls.size(), 2);
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(!fake.isOpen());
    QVERIFY(harness.hasLogContaining(QStringLiteral("Flash cancelled")));
    QVERIFY(!harness.hasLogContaining(QStringLiteral("incomplete firmware")));
    QVERIFY(!harness.hasLogAtLevel(swp::LogLevel::Error));

    checkMonotonicProgress(harness.progress, 64, swp::FlashPhase::Cancelled);
    QCOMPARE(harness.progress.last().overallFraction, 0.0);
    QCOMPARE(harness.progress.last().bytesDone, quint64(0));
    QCOMPARE(harness.progress.last().etaSeconds, qint64(-1));
}

void TestStk500Backend::cancellationDuringWrite()
{
    // 300 bytes => three pages; cancellation is requested after the first page
    // is programmed, so the backend stops before the second page.
    RunHarness harness(makeImage({{0x0000ULL, patternBytes(300, 27)}}));
    FakeStk500Device fake;
    int loadAddressCommands = 0;
    fake.onCommand = [&harness, &loadAddressCommands](quint8 command) {
        // Cancel when the second page's LOAD_ADDRESS is sent, after the first
        // page was acknowledged and counted.
        if (command == 0x55 && ++loadAddressCommands == 2)
            harness.cancelled = true;
    };

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(result.cancelled);
    QVERIFY(!result.success);
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.summary, QStringLiteral("Transfer cancelled."));
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(result.bytesVerified, quint64(0));
    QCOMPARE(fake.pageWrites.size(), 1);
    QCOMPARE(fake.pageWrites.at(0).address, quint32(0x0000));
    QCOMPARE(fake.pageReads.size(), 0);
    QCOMPARE(fake.leaveCount, 0);
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(!fake.isOpen());
    QVERIFY(harness.hasLogContaining(QStringLiteral("incomplete firmware")));
    QVERIFY(harness.hasLogAtLevel(swp::LogLevel::Warning));
    QVERIFY(!harness.hasLogAtLevel(swp::LogLevel::Error));

    checkMonotonicProgress(harness.progress, 300, swp::FlashPhase::Cancelled);
    const swp::FlashProgress& last = harness.progress.last();
    QCOMPARE(last.bytesDone, quint64(128));
    QVERIFY(last.overallFraction > 0.10);
    QVERIFY(last.overallFraction < 0.70);
    QCOMPARE(last.etaSeconds, qint64(-1));
    QCOMPARE(last.bytesPerSecond, 0.0);
}

void TestStk500Backend::cancellationDuringChipEraseWait()
{
    RunHarness harness(makeImage({{0x0000ULL, patternBytes(64, 28)}}));
    FakeStk500Device fake;
    fake.silentChipErase = true;
    fake.onChipErase = [&harness]() { harness.cancelled = true; };

    swp::Stk500Backend backend(fakeFactory(&fake));
    const swp::FlashResult result = backend.flash(harness.context);

    QVERIFY(result.cancelled);
    QVERIFY(!result.success);
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.summary, QStringLiteral("Transfer cancelled."));
    QCOMPARE(fake.chipEraseCount, 1);
    QVERIFY(fake.pageWrites.isEmpty());
    QCOMPARE(fake.leaveCount, 0);
    QCOMPARE(fake.closeCount, 1);
    QVERIFY(harness.hasLogContaining(QStringLiteral("Flash cancelled")));
    QVERIFY(!harness.hasLogContaining(QStringLiteral("incomplete firmware")));
    QVERIFY(!harness.hasLogAtLevel(swp::LogLevel::Error));

    checkMonotonicProgress(harness.progress, 64, swp::FlashPhase::Cancelled);
    const swp::FlashProgress& last = harness.progress.last();
    QCOMPARE(last.bytesDone, quint64(0));
    QCOMPARE(last.overallFraction, 0.0);
    QCOMPARE(last.etaSeconds, qint64(-1));
}

QTEST_GUILESS_MAIN(TestStk500Backend)
#include "tst_stk500backend.moc"
