// SPDX-License-Identifier: MIT
// Firmware format detection, parsing, and validation.
//
// Every parser is self-contained and defensive: offsets, counts, and address
// ranges read from untrusted input are bounds- or overflow-checked before use,
// input size is capped by FirmwareLoadOptions::maxFileSize, and failures are
// reported through FirmwareImage::error rather than exceptions. User-facing
// messages are translated in the "Firmware" context.

#include "core/firmware/firmwareloader.h"

#include "core/checksum/checksum.h"

#include <QByteArrayView>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QString>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <limits>
#include <new>

namespace swp {
namespace {

// Defensive limits for untrusted input. They are generous for real firmware
// images while keeping worst-case memory use and parser work bounded.
constexpr qsizetype kMaxSegments = 4096;
constexpr int kMaxTextRecords = 1000000;
constexpr quint64 kMaxUf2Blocks = 1000000;
constexpr quint64 kMaxElfSections = 65536;
constexpr int kMaxElfProgramHeaders = 4096;

constexpr quint64 kAddressSpace32 = 0x1'0000'0000ULL;

QString hexDigits(quint64 value)
{
    return QString::number(value, 16);
}

QString hexByteDigits(quint8 value)
{
    return QString::number(static_cast<uint>(value), 16).rightJustified(2, QLatin1Char('0'));
}

// True when [address, address + size) fits in the 32-bit address space.
bool rangeFits32(quint64 address, quint64 size)
{
    if (address > 0xFFFF'FFFFULL)
        return false;
    return size <= kAddressSpace32 - address;
}

// True when address + size <= 2^64 - 1, so FirmwareSegment::endAddress()
// cannot overflow.
bool rangeFits64(quint64 address, quint64 size)
{
    return size <= std::numeric_limits<quint64>::max() - address;
}

// True when [address, address + size) fits in an address field of `bits` bits.
bool rangeFitsWidth(quint64 address, quint64 size, int bits)
{
    const quint64 limit = quint64(1) << bits;
    if (address >= limit)
        return false;
    return size <= limit - address;
}

QString tooLargeMessage(quint64 size, quint64 maximum)
{
    return QCoreApplication::translate("Firmware", "The firmware file is too large (%1 bytes; the maximum is %2 bytes).")
        .arg(static_cast<qulonglong>(size))
        .arg(static_cast<qulonglong>(maximum));
}

QString truncatedRecordMessage(int lineNumber, quint64 byteCount, quint64 foundAfterCount, quint64 expectedAfterCount)
{
    return QCoreApplication::translate("Firmware", "Line %1: record is truncated (byte count %2 requires %3 bytes after the count field, found %4).")
        .arg(lineNumber)
        .arg(static_cast<qulonglong>(byteCount))
        .arg(static_cast<qulonglong>(expectedAfterCount))
        .arg(static_cast<qulonglong>(foundAfterCount));
}

QString recordLengthMismatchMessage(int lineNumber, quint64 byteCount, quint64 foundAfterCount, quint64 expectedAfterCount)
{
    return QCoreApplication::translate("Firmware", "Line %1: byte count %2 does not match the record length (%3 bytes after the count field, expected %4).")
        .arg(lineNumber)
        .arg(static_cast<qulonglong>(byteCount))
        .arg(static_cast<qulonglong>(foundAfterCount))
        .arg(static_cast<qulonglong>(expectedAfterCount));
}

QString checksumMismatchMessage(int lineNumber, quint8 expected, quint8 found)
{
    return QCoreApplication::translate("Firmware", "Line %1: checksum mismatch (expected 0x%2, found 0x%3).")
        .arg(lineNumber)
        .arg(hexByteDigits(expected))
        .arg(hexByteDigits(found));
}

QString tooManySegmentsMessage()
{
    return QCoreApplication::translate("Firmware", "The image contains too many segments (maximum %1).")
        .arg(static_cast<qulonglong>(kMaxSegments));
}

QString tooManyRecordsMessage()
{
    return QCoreApplication::translate("Firmware", "The file contains too many records (maximum %1).")
        .arg(kMaxTextRecords);
}

int hexDigit(char character)
{
    if (character >= '0' && character <= '9')
        return character - '0';
    if (character >= 'a' && character <= 'f')
        return character - 'a' + 10;
    if (character >= 'A' && character <= 'F')
        return character - 'A' + 10;
    return -1;
}

// Validates that line[from..] consists of hexadecimal digits only. Column
// numbers in the error are 1-based within the trimmed line.
bool validateHexDigits(QByteArrayView line, qsizetype from, int lineNumber, QString& error)
{
    for (qsizetype i = from; i < line.size(); ++i) {
        if (hexDigit(line.at(i)) < 0) {
            error = QCoreApplication::translate("Firmware", "Line %1: invalid hexadecimal character at column %2.")
                        .arg(lineNumber)
                        .arg(static_cast<qulonglong>(i + 1));
            return false;
        }
    }
    return true;
}

// Iterates text lines, accepting LF, CRLF, and bare CR terminators. A UTF-8
// byte-order mark at the start of the file is skipped, and ASCII spaces and
// tabs surrounding a line are ignored.
class LineReader {
public:
    explicit LineReader(const QByteArray& data)
        : m_data(data)
    {
        if (m_data.size() >= 3
            && static_cast<quint8>(m_data.at(0)) == 0xEF
            && static_cast<quint8>(m_data.at(1)) == 0xBB
            && static_cast<quint8>(m_data.at(2)) == 0xBF) {
            m_position = 3;
        }
    }

    bool next(QByteArrayView& line, int& lineNumber)
    {
        if (m_position >= m_data.size())
            return false;

        const qsizetype start = m_position;
        qsizetype end = start;
        while (end < m_data.size() && m_data.at(end) != '\n' && m_data.at(end) != '\r')
            ++end;
        qsizetype nextPosition = end;
        if (nextPosition < m_data.size()) {
            if (m_data.at(nextPosition) == '\r' && nextPosition + 1 < m_data.size()
                && m_data.at(nextPosition + 1) == '\n') {
                nextPosition += 2;
            } else {
                nextPosition += 1;
            }
        }
        m_position = nextPosition;
        ++m_lineNumber;
        lineNumber = m_lineNumber;

        qsizetype begin = start;
        qsizetype finish = end;
        while (begin < finish && (m_data.at(begin) == ' ' || m_data.at(begin) == '\t'))
            ++begin;
        while (finish > begin && (m_data.at(finish - 1) == ' ' || m_data.at(finish - 1) == '\t'))
            --finish;
        line = QByteArrayView(m_data.constData() + begin, finish - begin);
        return true;
    }

private:
    const QByteArray& m_data;
    qsizetype m_position = 0;
    int m_lineNumber = 0;
};

enum class SourceKind {
    Line,
    Block,
    Segment,
};

// A slice of a backing buffer that maps to [address, address + length).
// `sourceIndex` identifies the originating line, block, or program header for
// diagnostics.
struct SegmentInput {
    quint64 address = 0;
    qsizetype offset = 0;
    qsizetype length = 0;
    int sourceIndex = 0;
};

struct OverlapInfo {
    quint64 firstAddress = 0;
    int firstSource = 0;
    quint64 secondAddress = 0;
    int secondSource = 0;
};

enum class MergeStatus {
    Ok,
    InvalidRange,
    Overlap,
    TooManySegments,
};

// Sorts the inputs by target address, rejects overlaps, merges contiguous
// runs, and materializes the normalized segments. Inputs must have been
// bounds-checked by the caller; the slice checks here are a final safety net.
MergeStatus mergeInputs(const QByteArray& backing,
                        QList<SegmentInput>& inputs,
                        QList<FirmwareSegment>& segments,
                        OverlapInfo& overlap)
{
    segments.clear();
    std::sort(inputs.begin(), inputs.end(), [](const SegmentInput& left, const SegmentInput& right) {
        if (left.address != right.address)
            return left.address < right.address;
        return left.offset < right.offset;
    });

    for (qsizetype i = 0; i < inputs.size(); ++i) {
        const SegmentInput& input = inputs.at(i);
        if (input.offset < 0 || input.length <= 0 || input.offset > backing.size()
            || input.length > backing.size() - input.offset) {
            return MergeStatus::InvalidRange;
        }
        if (static_cast<quint64>(input.length) > std::numeric_limits<quint64>::max() - input.address)
            return MergeStatus::InvalidRange;
        if (i > 0) {
            const SegmentInput& previous = inputs.at(i - 1);
            const quint64 previousEnd = previous.address + static_cast<quint64>(previous.length);
            if (input.address < previousEnd) {
                overlap = {previous.address, previous.sourceIndex, input.address, input.sourceIndex};
                return MergeStatus::Overlap;
            }
        }
    }

    struct Group {
        qsizetype first = 0;
        qsizetype count = 0;
        quint64 address = 0;
        quint64 total = 0;
    };

    QList<Group> groups;
    qsizetype index = 0;
    while (index < inputs.size()) {
        Group group;
        group.first = index;
        group.count = 1;
        group.address = inputs.at(index).address;
        group.total = static_cast<quint64>(inputs.at(index).length);
        quint64 end = group.address + group.total;

        qsizetype next = index + 1;
        while (next < inputs.size() && inputs.at(next).address == end) {
            const quint64 length = static_cast<quint64>(inputs.at(next).length);
            if (length > std::numeric_limits<quint64>::max() - end)
                return MergeStatus::InvalidRange;
            group.total += length;
            end += length;
            ++group.count;
            ++next;
        }
        if (group.total > static_cast<quint64>(std::numeric_limits<qsizetype>::max()))
            return MergeStatus::InvalidRange;
        groups.append(group);
        if (groups.size() > kMaxSegments)
            return MergeStatus::TooManySegments;
        index = next;
    }

    segments.reserve(groups.size());
    for (const Group& group : groups) {
        QByteArray data;
        data.reserve(static_cast<qsizetype>(group.total));
        for (qsizetype i = group.first; i < group.first + group.count; ++i) {
            const SegmentInput& input = inputs.at(i);
            data.append(backing.constData() + input.offset, input.length);
        }
        FirmwareSegment segment;
        segment.address = group.address;
        segment.data = std::move(data);
        segments.append(std::move(segment));
    }
    return MergeStatus::Ok;
}

QString describeOverlap(SourceKind kind, const OverlapInfo& overlap)
{
    switch (kind) {
    case SourceKind::Line:
        return QCoreApplication::translate("Firmware", "Data at 0x%1 (line %2) overlaps data at 0x%3 (line %4).")
            .arg(hexDigits(overlap.firstAddress))
            .arg(overlap.firstSource)
            .arg(hexDigits(overlap.secondAddress))
            .arg(overlap.secondSource);
    case SourceKind::Block:
        return QCoreApplication::translate("Firmware", "Data at 0x%1 (block %2) overlaps data at 0x%3 (block %4).")
            .arg(hexDigits(overlap.firstAddress))
            .arg(overlap.firstSource)
            .arg(hexDigits(overlap.secondAddress))
            .arg(overlap.secondSource);
    case SourceKind::Segment:
        return QCoreApplication::translate("Firmware", "Data at 0x%1 (PT_LOAD segment %2) overlaps data at 0x%3 (PT_LOAD segment %4).")
            .arg(hexDigits(overlap.firstAddress))
            .arg(overlap.firstSource)
            .arg(hexDigits(overlap.secondAddress))
            .arg(overlap.secondSource);
    }
    return {};
}

QString mergeErrorMessage(MergeStatus status, SourceKind kind, const OverlapInfo& overlap)
{
    switch (status) {
    case MergeStatus::Ok:
        break;
    case MergeStatus::Overlap:
        return describeOverlap(kind, overlap);
    case MergeStatus::TooManySegments:
        return tooManySegmentsMessage();
    case MergeStatus::InvalidRange:
        break;
    }
    return QCoreApplication::translate("Firmware", "The firmware image contains an invalid data range.");
}

// ---------------------------------------------------------------------------
// Raw binary
// ---------------------------------------------------------------------------

bool parseRaw(const QByteArray& data,
              const FirmwareLoadOptions& options,
              FirmwareImage& image,
              QString& error)
{
    if (data.isEmpty()) {
        error = QCoreApplication::translate("Firmware", "Raw binary file is empty.");
        return false;
    }

    const quint64 baseAddress = options.rawBaseAddress;
    const quint64 size = static_cast<quint64>(data.size());
    if (!rangeFits64(baseAddress, size)) {
        error = QCoreApplication::translate("Firmware", "The raw load address 0x%1 with an image size of %2 bytes exceeds the 64-bit address space.")
                    .arg(hexDigits(baseAddress))
                    .arg(static_cast<qulonglong>(size));
        return false;
    }

    FirmwareSegment segment;
    segment.address = baseAddress;
    segment.data = data;

    image.segments = {segment};
    image.format = FirmwareFormat::Raw;
    image.entryPoint = 0;
    image.hasEntryPoint = false;
    return true;
}

// ---------------------------------------------------------------------------
// Intel HEX
// ---------------------------------------------------------------------------

// Validates count and address fields of a non-data Intel HEX record.
bool requireHexLayout(quint8 type,
                      quint16 address,
                      qsizetype dataLength,
                      qsizetype expectedDataLength,
                      int lineNumber,
                      QString& error)
{
    if (dataLength != expectedDataLength) {
        error = QCoreApplication::translate("Firmware", "Line %1: record type 0x%2 must have a byte count of %3, but found %4.")
                    .arg(lineNumber)
                    .arg(hexByteDigits(type))
                    .arg(static_cast<qulonglong>(expectedDataLength))
                    .arg(static_cast<qulonglong>(dataLength));
        return false;
    }
    if (address != 0) {
        error = QCoreApplication::translate("Firmware", "Line %1: record type 0x%2 must use address 0000.")
                    .arg(lineNumber)
                    .arg(hexByteDigits(type));
        return false;
    }
    return true;
}

bool parseIntelHex(const QByteArray& data, FirmwareImage& image, QString& error)
{
    if (data.isEmpty()) {
        error = QCoreApplication::translate("Firmware", "Intel HEX file is empty.");
        return false;
    }

    QByteArray payload;
    payload.reserve(qMin<qsizetype>(data.size() / 2, 1024 * 1024));
    QList<SegmentInput> inputs;

    quint64 baseAddress = 0;
    quint64 segmentEntry = 0;
    quint64 linearEntry = 0;
    bool hasSegmentEntry = false;
    bool hasLinearEntry = false;
    bool endOfFileSeen = false;
    int recordCount = 0;
    int dataRecordCount = 0;

    LineReader reader(data);
    QByteArrayView line;
    int lineNumber = 0;
    while (reader.next(line, lineNumber)) {
        if (line.isEmpty())
            continue;
        if (endOfFileSeen) {
            error = QCoreApplication::translate("Firmware", "Line %1: unexpected record after the end-of-file record.").arg(lineNumber);
            return false;
        }
        if (++recordCount > kMaxTextRecords) {
            error = tooManyRecordsMessage();
            return false;
        }
        if (line.at(0) != ':') {
            error = QCoreApplication::translate("Firmware", "Line %1: record must start with ':'.").arg(lineNumber);
            return false;
        }

        const qsizetype hexLength = line.size() - 1;
        if (hexLength < 10) {
            error = QCoreApplication::translate("Firmware", "Line %1: record is truncated.").arg(lineNumber);
            return false;
        }
        if (hexLength % 2 != 0) {
            error = QCoreApplication::translate("Firmware", "Line %1: record has an odd number of hexadecimal digits.").arg(lineNumber);
            return false;
        }
        if (!validateHexDigits(line, 1, lineNumber, error))
            return false;

        const qsizetype actualBytes = hexLength / 2;
        const quint8 byteCount = static_cast<quint8>((hexDigit(line.at(1)) << 4) | hexDigit(line.at(2)));
        const qsizetype expectedBytes = 5 + static_cast<qsizetype>(byteCount);
        if (actualBytes < expectedBytes) {
            error = truncatedRecordMessage(lineNumber,
                                           byteCount,
                                           static_cast<quint64>(actualBytes - 1),
                                           static_cast<quint64>(byteCount) + 4);
            return false;
        }
        if (actualBytes > expectedBytes) {
            error = recordLengthMismatchMessage(lineNumber,
                                                byteCount,
                                                static_cast<quint64>(actualBytes - 1),
                                                static_cast<quint64>(byteCount) + 4);
            return false;
        }

        quint8 record[260];
        for (qsizetype i = 0; i < actualBytes; ++i) {
            const int high = hexDigit(line.at(1 + i * 2));
            const int low = hexDigit(line.at(2 + i * 2));
            record[i] = static_cast<quint8>((high << 4) | low);
        }

        quint32 sum = 0;
        for (qsizetype i = 0; i < actualBytes; ++i)
            sum += record[i];
        if ((sum & 0xFFu) != 0) {
            const quint32 withoutChecksum = sum - record[actualBytes - 1];
            const quint8 expected = static_cast<quint8>((0x100u - (withoutChecksum & 0xFFu)) & 0xFFu);
            error = checksumMismatchMessage(lineNumber, expected, record[actualBytes - 1]);
            return false;
        }

        const quint8 type = record[3];
        const quint16 offset = static_cast<quint16>((record[1] << 8) | record[2]);
        const quint8* recordData = record + 4;
        const qsizetype dataLength = actualBytes - 5;

        switch (type) {
        case 0x00: {
            if (dataLength == 0) {
                error = QCoreApplication::translate("Firmware", "Line %1: data record has no data bytes.").arg(lineNumber);
                return false;
            }
            const quint64 address = baseAddress + offset;
            if (!rangeFits32(address, static_cast<quint64>(dataLength))) {
                error = QCoreApplication::translate("Firmware", "Line %1: data at 0x%2 with %3 bytes exceeds the 32-bit address space.")
                            .arg(lineNumber)
                            .arg(hexDigits(address))
                            .arg(static_cast<qulonglong>(dataLength));
                return false;
            }
            const qsizetype payloadOffset = payload.size();
            payload.append(reinterpret_cast<const char*>(recordData), dataLength);
            inputs.append({address, payloadOffset, dataLength, lineNumber});
            ++dataRecordCount;
            break;
        }
        case 0x01:
            if (!requireHexLayout(type, offset, dataLength, 0, lineNumber, error))
                return false;
            endOfFileSeen = true;
            break;
        case 0x02:
            if (!requireHexLayout(type, offset, dataLength, 2, lineNumber, error))
                return false;
            baseAddress = static_cast<quint64>((recordData[0] << 8) | recordData[1]) << 4;
            break;
        case 0x03: {
            if (!requireHexLayout(type, offset, dataLength, 4, lineNumber, error))
                return false;
            const quint64 codeSegment = static_cast<quint64>((recordData[0] << 8) | recordData[1]);
            const quint64 instructionPointer = static_cast<quint64>((recordData[2] << 8) | recordData[3]);
            segmentEntry = (codeSegment << 4) + instructionPointer;
            hasSegmentEntry = true;
            break;
        }
        case 0x04:
            if (!requireHexLayout(type, offset, dataLength, 2, lineNumber, error))
                return false;
            baseAddress = static_cast<quint64>((recordData[0] << 8) | recordData[1]) << 16;
            break;
        case 0x05: {
            if (!requireHexLayout(type, offset, dataLength, 4, lineNumber, error))
                return false;
            linearEntry = (static_cast<quint64>(recordData[0]) << 24)
                | (static_cast<quint64>(recordData[1]) << 16)
                | (static_cast<quint64>(recordData[2]) << 8)
                | static_cast<quint64>(recordData[3]);
            hasLinearEntry = true;
            break;
        }
        default:
            error = QCoreApplication::translate("Firmware", "Line %1: unsupported record type 0x%2.")
                        .arg(lineNumber)
                        .arg(hexByteDigits(type));
            return false;
        }
    }

    if (recordCount == 0) {
        error = QCoreApplication::translate("Firmware", "Intel HEX file is empty.");
        return false;
    }
    if (!endOfFileSeen) {
        error = QCoreApplication::translate("Firmware", "Intel HEX file is missing an end-of-file record.");
        return false;
    }
    if (dataRecordCount == 0) {
        error = QCoreApplication::translate("Firmware", "Intel HEX file contains no data records.");
        return false;
    }

    OverlapInfo overlap;
    const MergeStatus status = mergeInputs(payload, inputs, image.segments, overlap);
    if (status != MergeStatus::Ok) {
        error = mergeErrorMessage(status, SourceKind::Line, overlap);
        return false;
    }

    image.format = FirmwareFormat::IntelHex;
    if (hasLinearEntry) {
        // Type 05 carries the full linear address and wins over CS:IP when a
        // file contains both start-address records.
        image.entryPoint = linearEntry;
        image.hasEntryPoint = true;
    } else if (hasSegmentEntry) {
        image.entryPoint = segmentEntry;
        image.hasEntryPoint = true;
    } else {
        image.entryPoint = 0;
        image.hasEntryPoint = false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Motorola S-record
// ---------------------------------------------------------------------------

bool parseSRecord(const QByteArray& data, FirmwareImage& image, QString& error)
{
    if (data.isEmpty()) {
        error = QCoreApplication::translate("Firmware", "Motorola S-record file is empty.");
        return false;
    }

    struct CountRecord {
        int lineNumber = 0;
        int type = 0;
        quint64 declared = 0;
    };

    QByteArray payload;
    payload.reserve(qMin<qsizetype>(data.size() / 2, 1024 * 1024));
    QList<SegmentInput> inputs;
    QList<CountRecord> countRecords;

    quint64 entryPoint = 0;
    bool hasEntryPoint = false;
    bool terminated = false;
    int recordCount = 0;
    int dataRecordCount = 0;

    LineReader reader(data);
    QByteArrayView line;
    int lineNumber = 0;
    while (reader.next(line, lineNumber)) {
        if (line.isEmpty())
            continue;
        if (terminated) {
            error = QCoreApplication::translate("Firmware", "Line %1: unexpected record after the termination record.").arg(lineNumber);
            return false;
        }
        if (++recordCount > kMaxTextRecords) {
            error = tooManyRecordsMessage();
            return false;
        }
        if (line.at(0) != 'S') {
            error = QCoreApplication::translate("Firmware", "Line %1: record must start with 'S'.").arg(lineNumber);
            return false;
        }
        if (line.size() < 4) {
            error = QCoreApplication::translate("Firmware", "Line %1: record is truncated.").arg(lineNumber);
            return false;
        }

        const char typeCharacter = line.at(1);
        if (typeCharacter < '0' || typeCharacter > '9') {
            error = QCoreApplication::translate("Firmware", "Line %1: unsupported S-record type '%2'.")
                        .arg(lineNumber)
                        .arg(QStringLiteral("S%1").arg(QChar::fromLatin1(typeCharacter)));
            return false;
        }
        const int recordType = typeCharacter - '0';
        if (recordType == 4) {
            error = QCoreApplication::translate("Firmware", "Line %1: unsupported S-record type '%2'.")
                        .arg(lineNumber)
                        .arg(QStringLiteral("S%1").arg(recordType));
            return false;
        }

        const qsizetype hexLength = line.size() - 2;
        if (hexLength % 2 != 0) {
            error = QCoreApplication::translate("Firmware", "Line %1: record has an odd number of hexadecimal digits.").arg(lineNumber);
            return false;
        }
        if (!validateHexDigits(line, 2, lineNumber, error))
            return false;

        const quint8 byteCount = static_cast<quint8>((hexDigit(line.at(2)) << 4) | hexDigit(line.at(3)));
        const qsizetype actualBytesAfterCount = (hexLength / 2) - 1;
        if (actualBytesAfterCount < byteCount) {
            error = truncatedRecordMessage(lineNumber,
                                           byteCount,
                                           static_cast<quint64>(actualBytesAfterCount),
                                           static_cast<quint64>(byteCount));
            return false;
        }
        if (actualBytesAfterCount > byteCount) {
            error = recordLengthMismatchMessage(lineNumber,
                                                byteCount,
                                                static_cast<quint64>(actualBytesAfterCount),
                                                static_cast<quint64>(byteCount));
            return false;
        }

        int addressBytes = 0;
        int minimumCount = 0;
        switch (recordType) {
        case 0:
        case 1:
        case 5:
        case 9:
            addressBytes = 2;
            minimumCount = 3;
            break;
        case 2:
        case 6:
        case 8:
            addressBytes = 3;
            minimumCount = 4;
            break;
        case 3:
        case 7:
            addressBytes = 4;
            minimumCount = 5;
            break;
        default:
            break;
        }
        if (byteCount < minimumCount) {
            error = QCoreApplication::translate("Firmware", "Line %1: byte count %2 is too small for S%3 records (minimum %4).")
                        .arg(lineNumber)
                        .arg(static_cast<qulonglong>(byteCount))
                        .arg(recordType)
                        .arg(minimumCount);
            return false;
        }

        // Bytes after the count field: address, optional data, checksum.
        std::array<quint8, 255> record{};
        for (qsizetype i = 0; i < byteCount; ++i) {
            const qsizetype index = 4 + i * 2;
            record[i] = static_cast<quint8>((hexDigit(line.at(index)) << 4) | hexDigit(line.at(index + 1)));
        }

        quint32 sum = byteCount;
        for (qsizetype i = 0; i < byteCount; ++i)
            sum += record[i];
        if ((sum & 0xFFu) != 0xFFu) {
            const quint32 withoutChecksum = sum - record[byteCount - 1];
            const quint8 expected = static_cast<quint8>(0xFFu - (withoutChecksum & 0xFFu));
            error = checksumMismatchMessage(lineNumber, expected, record[byteCount - 1]);
            return false;
        }

        quint64 address = 0;
        for (int i = 0; i < addressBytes; ++i)
            address = (address << 8) | record[static_cast<qsizetype>(i)];
        const qsizetype dataLength = byteCount - addressBytes - 1;

        switch (recordType) {
        case 0:
            // Header record: the payload is informational and ignored.
            break;
        case 1:
        case 2:
        case 3: {
            if (dataLength <= 0) {
                error = QCoreApplication::translate("Firmware", "Line %1: data record has no data bytes.").arg(lineNumber);
                return false;
            }
            if (!rangeFitsWidth(address, static_cast<quint64>(dataLength), addressBytes * 8)) {
                error = QCoreApplication::translate("Firmware", "Line %1: data at 0x%2 with %3 bytes exceeds the address range of S%4 records.")
                            .arg(lineNumber)
                            .arg(hexDigits(address))
                            .arg(static_cast<qulonglong>(dataLength))
                            .arg(recordType);
                return false;
            }
            const qsizetype payloadOffset = payload.size();
            payload.append(reinterpret_cast<const char*>(record.data() + addressBytes), dataLength);
            inputs.append({address, payloadOffset, dataLength, lineNumber});
            ++dataRecordCount;
            break;
        }
        case 5:
        case 6:
            if (dataLength != 0) {
                error = QCoreApplication::translate("Firmware", "Line %1: S%2 record must have a byte count of %3, but found %4.")
                            .arg(lineNumber)
                            .arg(recordType)
                            .arg(addressBytes + 1)
                            .arg(static_cast<qulonglong>(byteCount));
                return false;
            }
            countRecords.append({lineNumber, recordType, address});
            break;
        case 7:
        case 8:
        case 9:
            if (dataLength != 0) {
                error = QCoreApplication::translate("Firmware", "Line %1: S%2 record must have a byte count of %3, but found %4.")
                            .arg(lineNumber)
                            .arg(recordType)
                            .arg(addressBytes + 1)
                            .arg(static_cast<qulonglong>(byteCount));
                return false;
            }
            entryPoint = address;
            hasEntryPoint = true;
            terminated = true;
            break;
        default:
            break;
        }
    }

    if (recordCount == 0) {
        error = QCoreApplication::translate("Firmware", "Motorola S-record file is empty.");
        return false;
    }
    if (!terminated) {
        error = QCoreApplication::translate("Firmware", "Motorola S-record file is missing a termination record (S7, S8, or S9).");
        return false;
    }
    if (dataRecordCount == 0) {
        error = QCoreApplication::translate("Firmware", "Motorola S-record file contains no data records.");
        return false;
    }
    for (const CountRecord& countRecord : countRecords) {
        if (countRecord.declared != static_cast<quint64>(dataRecordCount)) {
            error = QCoreApplication::translate("Firmware", "Line %1: S%2 record declares %3 data records, but the file contains %4.")
                        .arg(countRecord.lineNumber)
                        .arg(countRecord.type)
                        .arg(static_cast<qulonglong>(countRecord.declared))
                        .arg(dataRecordCount);
            return false;
        }
    }

    OverlapInfo overlap;
    const MergeStatus status = mergeInputs(payload, inputs, image.segments, overlap);
    if (status != MergeStatus::Ok) {
        error = mergeErrorMessage(status, SourceKind::Line, overlap);
        return false;
    }

    image.format = FirmwareFormat::SRecord;
    image.entryPoint = entryPoint;
    image.hasEntryPoint = hasEntryPoint;
    return true;
}

// ---------------------------------------------------------------------------
// UF2
// ---------------------------------------------------------------------------

bool parseUf2(const QByteArray& data, FirmwareImage& image, QString& error)
{
    constexpr qsizetype kBlockSize = 512;
    constexpr quint32 kMagicStart0 = 0x0A324655u;
    constexpr quint32 kMagicStart1 = 0x9E5D5157u;
    constexpr quint32 kMagicEnd = 0x0AB16F30u;
    constexpr quint32 kFlagNotMainFlash = 0x00000001u;
    constexpr quint32 kMaxPayloadSize = 256;

    if (data.isEmpty()) {
        error = QCoreApplication::translate("Firmware", "UF2 file is empty.");
        return false;
    }
    if (data.size() % kBlockSize != 0) {
        error = QCoreApplication::translate("Firmware", "UF2 file size (%1 bytes) is not a multiple of 512 bytes; the file is truncated or not a UF2 image.")
                    .arg(static_cast<qulonglong>(data.size()));
        return false;
    }
    const qsizetype blockCount = data.size() / kBlockSize;
    if (static_cast<quint64>(blockCount) > kMaxUf2Blocks) {
        error = QCoreApplication::translate("Firmware", "UF2 file contains too many blocks (%1; the maximum is %2).")
                    .arg(static_cast<qulonglong>(blockCount))
                    .arg(static_cast<qulonglong>(kMaxUf2Blocks));
        return false;
    }

    struct Block {
        quint64 address = 0;
        qsizetype offset = 0;
        qsizetype size = 0;
        quint32 blockNumber = 0;
    };

    QList<Block> blocks;
    QSet<quint32> seenBlockNumbers;
    quint32 declaredBlocks = 0;
    bool haveDeclaredBlocks = false;

    for (qsizetype i = 0; i < blockCount; ++i) {
        const char* block = data.constData() + i * kBlockSize;
        const int position = static_cast<int>(i) + 1;
        const quint32 magicStart0 = qFromLittleEndian<quint32>(block + 0);
        const quint32 magicStart1 = qFromLittleEndian<quint32>(block + 4);
        const quint32 flags = qFromLittleEndian<quint32>(block + 8);
        const quint32 targetAddress = qFromLittleEndian<quint32>(block + 12);
        const quint32 payloadSize = qFromLittleEndian<quint32>(block + 16);
        const quint32 blockNumber = qFromLittleEndian<quint32>(block + 20);
        const quint32 totalBlocks = qFromLittleEndian<quint32>(block + 24);
        const quint32 magicEnd = qFromLittleEndian<quint32>(block + 508);

        if (magicStart0 != kMagicStart0 || magicStart1 != kMagicStart1) {
            error = QCoreApplication::translate("Firmware", "UF2 block %1 has an invalid start magic.").arg(position);
            return false;
        }
        if (magicEnd != kMagicEnd) {
            error = QCoreApplication::translate("Firmware", "UF2 block %1 has an invalid end magic.").arg(position);
            return false;
        }
        if (payloadSize > kMaxPayloadSize) {
            error = QCoreApplication::translate("Firmware", "UF2 block %1 has an invalid payload size (%2 bytes; the maximum is 256).")
                        .arg(position)
                        .arg(static_cast<qulonglong>(payloadSize));
            return false;
        }
        if (totalBlocks == 0) {
            error = QCoreApplication::translate("Firmware", "UF2 block %1 declares zero total blocks.").arg(position);
            return false;
        }
        if (blockNumber >= totalBlocks) {
            error = QCoreApplication::translate("Firmware", "UF2 block %1 has block number %2, which is outside the declared block count (%3).")
                        .arg(position)
                        .arg(static_cast<qulonglong>(blockNumber))
                        .arg(static_cast<qulonglong>(totalBlocks));
            return false;
        }
        if (!haveDeclaredBlocks) {
            declaredBlocks = totalBlocks;
            haveDeclaredBlocks = true;
        } else if (totalBlocks != declaredBlocks) {
            error = QCoreApplication::translate("Firmware", "UF2 block %1 declares %2 total blocks, but earlier blocks declare %3.")
                        .arg(position)
                        .arg(static_cast<qulonglong>(totalBlocks))
                        .arg(static_cast<qulonglong>(declaredBlocks));
            return false;
        }
        if (seenBlockNumbers.contains(blockNumber)) {
            error = QCoreApplication::translate("Firmware", "UF2 block %1 repeats block number %2.")
                        .arg(position)
                        .arg(static_cast<qulonglong>(blockNumber));
            return false;
        }
        seenBlockNumbers.insert(blockNumber);

        // Blocks flagged as "not main flash" (for example metadata or file
        // container payloads) are still validated, then skipped.
        if ((flags & kFlagNotMainFlash) != 0)
            continue;

        if (payloadSize == 0)
            continue;

        const quint64 address = targetAddress;
        if (!rangeFits32(address, static_cast<quint64>(payloadSize))) {
            error = QCoreApplication::translate("Firmware", "UF2 block %1: target address 0x%2 with %3 payload bytes exceeds the 32-bit address space.")
                        .arg(position)
                        .arg(hexDigits(address))
                        .arg(static_cast<qulonglong>(payloadSize));
            return false;
        }
        blocks.append({address, i * kBlockSize + 32, static_cast<qsizetype>(payloadSize), blockNumber});
    }

    // The UF2 header's block count describes the whole file. Requiring the
    // file to contain exactly that many blocks catches both truncation and
    // trailing garbage even when the byte length is a multiple of 512.
    if (static_cast<quint64>(blockCount) != static_cast<quint64>(declaredBlocks)) {
        error = QCoreApplication::translate("Firmware", "UF2 file contains %1 blocks, but the headers declare %2.")
                    .arg(static_cast<qulonglong>(blockCount))
                    .arg(static_cast<qulonglong>(declaredBlocks));
        return false;
    }
    if (blocks.isEmpty()) {
        error = QCoreApplication::translate("Firmware", "UF2 file contains no main-flash data blocks.");
        return false;
    }

    QList<SegmentInput> inputs;
    inputs.reserve(blocks.size());
    for (const Block& block : blocks)
        inputs.append({block.address, block.offset, block.size, static_cast<int>(block.blockNumber)});

    OverlapInfo overlap;
    const MergeStatus status = mergeInputs(data, inputs, image.segments, overlap);
    if (status != MergeStatus::Ok) {
        error = mergeErrorMessage(status, SourceKind::Block, overlap);
        return false;
    }

    image.format = FirmwareFormat::Uf2;
    image.entryPoint = 0;
    image.hasEntryPoint = false;
    return true;
}

// ---------------------------------------------------------------------------
// ELF
// ---------------------------------------------------------------------------

quint16 readU16(const char* data, bool bigEndian)
{
    return bigEndian ? qFromBigEndian<quint16>(data) : qFromLittleEndian<quint16>(data);
}

quint32 readU32(const char* data, bool bigEndian)
{
    return bigEndian ? qFromBigEndian<quint32>(data) : qFromLittleEndian<quint32>(data);
}

quint64 readU64(const char* data, bool bigEndian)
{
    return bigEndian ? qFromBigEndian<quint64>(data) : qFromLittleEndian<quint64>(data);
}

// Validates the section header table when one is present. Section data is not
// needed to load a firmware image, but a table or section that points outside
// the file is a strong sign of a truncated or corrupted executable.
bool validateElfSections(const QByteArray& data,
                         bool is64,
                         bool bigEndian,
                         quint64 sectionTableOffset,
                         quint16 sectionEntrySize,
                         quint16 sectionCount,
                         quint64 headerSize,
                         QString& error)
{
    const qsizetype expectedEntrySize = is64 ? 64 : 40;
    const quint64 dataSize = static_cast<quint64>(data.size());

    if (sectionCount != 0 && sectionTableOffset == 0) {
        error = QCoreApplication::translate("Firmware", "ELF file declares section headers but has no section header table.");
        return false;
    }
    if (sectionTableOffset == 0)
        return true;

    if (sectionTableOffset < headerSize || sectionTableOffset > dataSize) {
        error = QCoreApplication::translate("Firmware", "ELF file has an invalid section header table offset (0x%1).")
                    .arg(hexDigits(sectionTableOffset));
        return false;
    }
    if (sectionEntrySize != expectedEntrySize) {
        error = QCoreApplication::translate("Firmware", "ELF file has an invalid section header entry size (%1; expected %2).")
                    .arg(sectionEntrySize)
                    .arg(expectedEntrySize);
        return false;
    }

    const quint64 available = dataSize - sectionTableOffset;
    quint64 count = sectionCount;
    bool extendedCount = false;
    if (count == 0) {
        // ELF extended numbering: section 0's sh_size holds the real count.
        if (available < static_cast<quint64>(expectedEntrySize)) {
            error = QCoreApplication::translate("Firmware", "ELF section header table extends beyond the end of the file.");
            return false;
        }
        const char* sectionZero = data.constData() + sectionTableOffset;
        count = is64 ? readU64(sectionZero + 32, bigEndian) : readU32(sectionZero + 20, bigEndian);
        extendedCount = true;
    }
    if (count > kMaxElfSections) {
        error = QCoreApplication::translate("Firmware", "ELF file has too many section headers (%1; the maximum is %2).")
                    .arg(static_cast<qulonglong>(count))
                    .arg(static_cast<qulonglong>(kMaxElfSections));
        return false;
    }
    if (count > available / static_cast<quint64>(expectedEntrySize)) {
        error = QCoreApplication::translate("Firmware", "ELF section header table extends beyond the end of the file.");
        return false;
    }

    for (quint64 index = 0; index < count; ++index) {
        const char* section = data.constData() + sectionTableOffset + index * static_cast<quint64>(expectedEntrySize);
        const quint32 sectionType = readU32(section + 4, bigEndian);
        quint64 sectionOffset = 0;
        quint64 sectionSize = 0;
        if (is64) {
            sectionOffset = readU64(section + 24, bigEndian);
            sectionSize = readU64(section + 32, bigEndian);
        } else {
            sectionOffset = readU32(section + 16, bigEndian);
            sectionSize = readU32(section + 20, bigEndian);
        }
        if (index == 0 && extendedCount)
            continue;
        // SHT_NULL and SHT_NOBITS occupy no file space.
        if (sectionType == 0 || sectionType == 8)
            continue;
        if (sectionSize > 0 && (sectionOffset > dataSize || sectionSize > dataSize - sectionOffset)) {
            error = QCoreApplication::translate("Firmware", "ELF section %1 has a file range (offset 0x%2, size 0x%3) that extends beyond the end of the file.")
                        .arg(static_cast<qulonglong>(index))
                        .arg(hexDigits(sectionOffset))
                        .arg(hexDigits(sectionSize));
            return false;
        }
    }
    return true;
}

bool parseElf(const QByteArray& data, qsizetype maxFileSize, FirmwareImage& image, QString& error)
{
    constexpr qsizetype kElf32HeaderSize = 52;
    constexpr qsizetype kElf64HeaderSize = 64;
    constexpr qsizetype kElf32PhdrSize = 32;
    constexpr qsizetype kElf64PhdrSize = 56;
    constexpr quint16 kTypeRelocatable = 1;
    constexpr quint16 kTypeExecutable = 2;
    constexpr quint16 kTypeSharedObject = 3;
    constexpr quint16 kTypeCore = 4;
    constexpr quint32 kProgramHeaderLoad = 1;

    if (data.isEmpty()) {
        error = QCoreApplication::translate("Firmware", "ELF file is empty.");
        return false;
    }
    if (data.size() >= 4
        && (static_cast<quint8>(data.at(0)) != 0x7F || data.at(1) != 'E' || data.at(2) != 'L' || data.at(3) != 'F')) {
        error = QCoreApplication::translate("Firmware", "Not an ELF file: the ELF magic number is missing.");
        return false;
    }
    if (data.size() < 16) {
        error = QCoreApplication::translate("Firmware", "ELF file is truncated: the file is too small to contain the ELF header.");
        return false;
    }

    const quint8 elfClass = static_cast<quint8>(data.at(4));
    const quint8 elfData = static_cast<quint8>(data.at(5));
    const quint8 identificationVersion = static_cast<quint8>(data.at(6));
    if (elfClass != 1 && elfClass != 2) {
        error = QCoreApplication::translate("Firmware", "ELF file has an unsupported class (%1); only 32-bit and 64-bit ELF files are supported.")
                    .arg(elfClass);
        return false;
    }
    if (elfData != 1 && elfData != 2) {
        error = QCoreApplication::translate("Firmware", "ELF file has an unsupported data encoding (%1); only little-endian and big-endian files are supported.")
                    .arg(elfData);
        return false;
    }
    if (identificationVersion != 1) {
        error = QCoreApplication::translate("Firmware", "ELF file has an unsupported identification version (%1).")
                    .arg(identificationVersion);
        return false;
    }

    const bool is64 = elfClass == 2;
    const bool bigEndian = elfData == 2;
    const qsizetype headerSize = is64 ? kElf64HeaderSize : kElf32HeaderSize;
    if (data.size() < headerSize) {
        error = QCoreApplication::translate("Firmware", "ELF file is truncated: the file is too small to contain the ELF header.");
        return false;
    }

    const char* base = data.constData();
    const quint64 dataSize = static_cast<quint64>(data.size());

    const quint16 fileType = readU16(base + 16, bigEndian);
    const quint32 fileVersion = readU32(base + 20, bigEndian);
    const quint64 entryAddress = is64 ? readU64(base + 24, bigEndian) : readU32(base + 24, bigEndian);
    const quint64 programHeaderOffset = is64 ? readU64(base + 32, bigEndian) : readU32(base + 28, bigEndian);
    const quint64 sectionHeaderOffset = is64 ? readU64(base + 40, bigEndian) : readU32(base + 32, bigEndian);
    const quint16 headerEntrySize = readU16(base + (is64 ? 52 : 40), bigEndian);
    const quint16 programHeaderEntrySize = readU16(base + (is64 ? 54 : 42), bigEndian);
    const quint16 programHeaderCount = readU16(base + (is64 ? 56 : 44), bigEndian);
    const quint16 sectionHeaderEntrySize = readU16(base + (is64 ? 58 : 46), bigEndian);
    const quint16 sectionHeaderCount = readU16(base + (is64 ? 60 : 48), bigEndian);

    if (fileVersion != 1) {
        error = QCoreApplication::translate("Firmware", "ELF file header is invalid (ELF version %1; expected 1).").arg(fileVersion);
        return false;
    }
    if (headerEntrySize < headerSize) {
        error = QCoreApplication::translate("Firmware", "ELF file header is invalid (header size %1; expected at least %2).")
                    .arg(headerEntrySize)
                    .arg(static_cast<quint64>(headerSize));
        return false;
    }
    if (static_cast<quint64>(headerEntrySize) > dataSize) {
        error = QCoreApplication::translate("Firmware", "ELF file is truncated: the ELF header extends beyond the end of the file.");
        return false;
    }

    if (fileType == kTypeRelocatable) {
        error = QCoreApplication::translate("Firmware", "ELF file is not executable: relocatable object files (ET_REL) are not supported. Link the firmware into an executable first.");
        return false;
    }
    if (fileType == kTypeCore) {
        error = QCoreApplication::translate("Firmware", "ELF file is a core dump (ET_CORE), not a firmware image.");
        return false;
    }
    if (fileType != kTypeExecutable && fileType != kTypeSharedObject) {
        error = QCoreApplication::translate("Firmware", "ELF file has an unsupported type (%1); expected an executable (ET_EXEC) or shared object (ET_DYN).")
                    .arg(fileType);
        return false;
    }
    const bool isExecutable = fileType == kTypeExecutable;

    if (programHeaderCount == 0) {
        error = QCoreApplication::translate("Firmware", "ELF file has no program headers.");
        return false;
    }
    if (programHeaderCount > kMaxElfProgramHeaders) {
        error = QCoreApplication::translate("Firmware", "ELF file has too many program headers (%1; the maximum is %2).")
                    .arg(programHeaderCount)
                    .arg(kMaxElfProgramHeaders);
        return false;
    }
    const qsizetype programHeaderSize = is64 ? kElf64PhdrSize : kElf32PhdrSize;
    if (programHeaderEntrySize != programHeaderSize) {
        error = QCoreApplication::translate("Firmware", "ELF file has an invalid program header entry size (%1; expected %2).")
                    .arg(programHeaderEntrySize)
                    .arg(programHeaderSize);
        return false;
    }
    if (programHeaderOffset < static_cast<quint64>(headerSize) || programHeaderOffset > dataSize) {
        error = QCoreApplication::translate("Firmware", "ELF file has an invalid program header table offset (0x%1).")
                    .arg(hexDigits(programHeaderOffset));
        return false;
    }
    const quint64 programHeaderBytes = static_cast<quint64>(programHeaderCount) * static_cast<quint64>(programHeaderSize);
    if (programHeaderBytes > dataSize - programHeaderOffset) {
        error = QCoreApplication::translate("Firmware", "ELF program header table extends beyond the end of the file.");
        return false;
    }

    if (!validateElfSections(data,
                             is64,
                             bigEndian,
                             sectionHeaderOffset,
                             sectionHeaderEntrySize,
                             sectionHeaderCount,
                             static_cast<quint64>(headerSize),
                             error)) {
        return false;
    }

    QList<SegmentInput> inputs;
    const quint64 payloadLimit = static_cast<quint64>(maxFileSize);
    quint64 totalPayload = 0;
    int loadCount = 0;

    for (int index = 0; index < static_cast<int>(programHeaderCount); ++index) {
        const char* header = base + programHeaderOffset + static_cast<quint64>(index) * static_cast<quint64>(programHeaderSize);
        const quint32 segmentType = readU32(header, bigEndian);

        quint64 fileOffset = 0;
        quint64 virtualAddress = 0;
        quint64 physicalAddress = 0;
        quint64 fileSize = 0;
        if (is64) {
            fileOffset = readU64(header + 8, bigEndian);
            virtualAddress = readU64(header + 16, bigEndian);
            physicalAddress = readU64(header + 24, bigEndian);
            fileSize = readU64(header + 32, bigEndian);
        } else {
            fileOffset = readU32(header + 4, bigEndian);
            virtualAddress = readU32(header + 8, bigEndian);
            physicalAddress = readU32(header + 12, bigEndian);
            fileSize = readU32(header + 16, bigEndian);
        }

        if (fileSize > 0 && (fileOffset > dataSize || fileSize > dataSize - fileOffset)) {
            error = QCoreApplication::translate("Firmware", "ELF program header %1 has a file range (offset 0x%2, size 0x%3) that extends beyond the end of the file.")
                        .arg(index)
                        .arg(hexDigits(fileOffset))
                        .arg(hexDigits(fileSize));
            return false;
        }
        if (segmentType != kProgramHeaderLoad || fileSize == 0)
            continue;

        // Executables carry a physical load address for firmware images;
        // when it is absent, and for position-independent ET_DYN images, the
        // virtual address is the load address.
        const quint64 loadAddress = (isExecutable && physicalAddress != 0) ? physicalAddress : virtualAddress;
        const bool addressFits = is64 ? rangeFits64(loadAddress, fileSize) : rangeFits32(loadAddress, fileSize);
        if (!addressFits) {
            error = QCoreApplication::translate("Firmware", "ELF PT_LOAD segment %1 at 0x%2 with 0x%3 bytes exceeds the %4-bit address space.")
                        .arg(index)
                        .arg(hexDigits(loadAddress))
                        .arg(hexDigits(fileSize))
                        .arg(is64 ? 64 : 32);
            return false;
        }
        if (++loadCount > kMaxSegments) {
            error = QCoreApplication::translate("Firmware", "ELF file contains too many loadable segments (maximum %1).")
                        .arg(static_cast<qulonglong>(kMaxSegments));
            return false;
        }
        // Cap the total copied payload at maxFileSize. Program headers may
        // legally reference overlapping file ranges, so summing p_filesz is
        // what bounds the memory the merged segments can consume.
        if (fileSize > payloadLimit || totalPayload > payloadLimit - fileSize) {
            error = QCoreApplication::translate("Firmware", "ELF image payload is too large (%1 bytes across loadable segments; the maximum is %2 bytes).")
                        .arg(static_cast<qulonglong>(totalPayload + fileSize))
                        .arg(static_cast<qulonglong>(payloadLimit));
            return false;
        }
        totalPayload += fileSize;
        inputs.append({loadAddress, static_cast<qsizetype>(fileOffset), static_cast<qsizetype>(fileSize), index});
    }

    if (inputs.isEmpty()) {
        error = QCoreApplication::translate("Firmware", "ELF file contains no loadable data segments.");
        return false;
    }

    OverlapInfo overlap;
    const MergeStatus status = mergeInputs(data, inputs, image.segments, overlap);
    if (status != MergeStatus::Ok) {
        error = mergeErrorMessage(status, SourceKind::Segment, overlap);
        return false;
    }

    image.format = FirmwareFormat::Elf;
    image.entryPoint = entryAddress;
    image.hasEntryPoint = entryAddress != 0;
    return true;
}

// ---------------------------------------------------------------------------
// Detection helpers
// ---------------------------------------------------------------------------

FirmwareFormat formatFromExtension(const QString& fileName)
{
    const QString suffix = QFileInfo(fileName).suffix().toLower();
    if (suffix == QLatin1String("bin"))
        return FirmwareFormat::Raw;
    if (suffix == QLatin1String("hex") || suffix == QLatin1String("ihex") || suffix == QLatin1String("ihx"))
        return FirmwareFormat::IntelHex;
    if (suffix == QLatin1String("srec") || suffix == QLatin1String("s19") || suffix == QLatin1String("s28")
        || suffix == QLatin1String("s37")) {
        return FirmwareFormat::SRecord;
    }
    if (suffix == QLatin1String("uf2"))
        return FirmwareFormat::Uf2;
    if (suffix == QLatin1String("elf") || suffix == QLatin1String("axf") || suffix == QLatin1String("out"))
        return FirmwareFormat::Elf;
    return FirmwareFormat::Unknown;
}

} // namespace

// ---------------------------------------------------------------------------
// FirmwareLoader
// ---------------------------------------------------------------------------

FirmwareFormat FirmwareLoader::detectFormat(const QString& fileName, const QByteArray& data)
{
    // Container formats are identified by their fixed magic numbers first, so
    // a misleading extension cannot change how they are parsed.
    if (data.size() >= 4) {
        if (qFromLittleEndian<quint32>(data.constData()) == 0x0A324655u) // "UF2\n"
            return FirmwareFormat::Uf2;
        if (static_cast<quint8>(data.at(0)) == 0x7F && data.at(1) == 'E' && data.at(2) == 'L' && data.at(3) == 'F')
            return FirmwareFormat::Elf;
    }

    // Text formats: inspect the first non-blank character, tolerating a UTF-8
    // byte-order mark and leading whitespace.
    qsizetype position = 0;
    if (data.size() >= 3
        && static_cast<quint8>(data.at(0)) == 0xEF
        && static_cast<quint8>(data.at(1)) == 0xBB
        && static_cast<quint8>(data.at(2)) == 0xBF) {
        position = 3;
    }
    while (position < data.size()) {
        const char character = data.at(position);
        if (character == ' ' || character == '\t' || character == '\r' || character == '\n'
            || character == '\f' || character == '\v') {
            ++position;
        } else {
            break;
        }
    }
    if (position < data.size()) {
        const char first = data.at(position);
        if (first == ':')
            return FirmwareFormat::IntelHex;
        if (first == 'S' && position + 1 < data.size() && data.at(position + 1) >= '0'
            && data.at(position + 1) <= '9') {
            return FirmwareFormat::SRecord;
        }
    }

    // Content was not conclusive; fall back to the extension. The parser then
    // validates the bytes and rejects garbage.
    return formatFromExtension(fileName);
}

bool FirmwareLoader::isSupportedFile(const QString& fileName)
{
    return formatFromExtension(fileName) != FirmwareFormat::Unknown;
}

QStringList FirmwareLoader::supportedExtensions()
{
    return {
        QStringLiteral("bin"), QStringLiteral("hex"), QStringLiteral("ihex"), QStringLiteral("ihx"),
        QStringLiteral("srec"), QStringLiteral("s19"), QStringLiteral("s28"), QStringLiteral("s37"),
        QStringLiteral("uf2"), QStringLiteral("elf"), QStringLiteral("axf"), QStringLiteral("out"),
    };
}

FirmwareImage FirmwareLoader::loadFile(const QString& path, const FirmwareLoadOptions& options)
{
    auto errorImage = [&path](const QString& message) {
        FirmwareImage image;
        image.sourcePath = path;
        image.error = message;
        return image;
    };
    try {
        if (path.isEmpty()) {
            return errorImage(QCoreApplication::translate("Firmware", "No firmware file path was provided."));
        }

        const QFileInfo info(path);
        if (!info.exists()) {
            return errorImage(QCoreApplication::translate("Firmware", "Firmware file not found: %1")
                                  .arg(QDir::toNativeSeparators(path)));
        }
        if (info.isDir()) {
            return errorImage(QCoreApplication::translate("Firmware", "The selected path is a directory, not a firmware file: %1")
                                  .arg(QDir::toNativeSeparators(path)));
        }
        if (!info.isFile()) {
            return errorImage(QCoreApplication::translate("Firmware", "The selected path is not a regular file: %1")
                                  .arg(QDir::toNativeSeparators(path)));
        }

        const qsizetype maxFileSize = options.maxFileSize > 0 ? options.maxFileSize : 0;
        if (info.size() > static_cast<qint64>(maxFileSize)) {
            return errorImage(tooLargeMessage(static_cast<quint64>(info.size()),
                                              static_cast<quint64>(maxFileSize)));
        }

        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            return errorImage(QCoreApplication::translate("Firmware", "Cannot open firmware file \"%1\": %2")
                                  .arg(QDir::toNativeSeparators(path), file.errorString()));
        }

        QByteArray data;
        if (maxFileSize >= std::numeric_limits<qsizetype>::max() - 1) {
            data = file.readAll();
        } else {
            data = file.read(static_cast<qint64>(maxFileSize) + 1);
        }
        const bool readFailed = file.error() != QFileDevice::NoError;
        const QString readError = file.errorString();
        file.close();

        if (readFailed) {
            return errorImage(QCoreApplication::translate("Firmware", "Failed to read firmware file \"%1\": %2")
                                  .arg(QDir::toNativeSeparators(path), readError));
        }
        if (data.size() > maxFileSize) {
            return errorImage(tooLargeMessage(static_cast<quint64>(data.size()),
                                              static_cast<quint64>(maxFileSize)));
        }

        return loadData(data, path, options);
    } catch (const std::bad_alloc&) {
        return errorImage(QCoreApplication::translate("Firmware", "The firmware file could not be loaded because not enough memory is available."));
    } catch (...) {
        return errorImage(QCoreApplication::translate("Firmware", "The firmware file could not be parsed because of an unexpected error."));
    }
}

FirmwareImage FirmwareLoader::loadData(const QByteArray& data,
                                       const QString& sourceName,
                                       const FirmwareLoadOptions& options)
{
    auto errorImage = [&sourceName](const QString& message) {
        FirmwareImage image;
        image.sourcePath = sourceName;
        image.error = message;
        return image;
    };
    try {
        const qsizetype maxFileSize = options.maxFileSize > 0 ? options.maxFileSize : 0;
        if (data.size() > maxFileSize)
            return errorImage(tooLargeMessage(static_cast<quint64>(data.size()),
                                              static_cast<quint64>(maxFileSize)));

        const FirmwareFormat format = detectFormat(sourceName, data);
        if (format == FirmwareFormat::Unknown) {
            if (data.isEmpty())
                return errorImage(QCoreApplication::translate("Firmware", "The firmware file is empty."));
            return errorImage(QCoreApplication::translate("Firmware", "Unrecognized firmware format. Supported formats are raw binary (.bin), Intel HEX (.hex, .ihex, .ihx), Motorola S-record (.srec, .s19, .s28, .s37), UF2 (.uf2), and ELF (.elf, .axf, .out)."));
        }

        FirmwareImage parsed;
        parsed.sourcePath = sourceName;
        QString parseError;
        bool ok = false;
        switch (format) {
        case FirmwareFormat::Raw:
            ok = parseRaw(data, options, parsed, parseError);
            break;
        case FirmwareFormat::IntelHex:
            ok = parseIntelHex(data, parsed, parseError);
            break;
        case FirmwareFormat::SRecord:
            ok = parseSRecord(data, parsed, parseError);
            break;
        case FirmwareFormat::Uf2:
            ok = parseUf2(data, parsed, parseError);
            break;
        case FirmwareFormat::Elf:
            ok = parseElf(data, maxFileSize, parsed, parseError);
            break;
        case FirmwareFormat::Unknown:
            break;
        }

        if (!ok) {
            if (parseError.isEmpty())
                parseError = QCoreApplication::translate("Firmware", "The firmware file could not be parsed because of an unexpected error.");
            return errorImage(parseError);
        }

        parsed.sourceData = data;
        parsed.sha256 = swp::sha256(data);
        parsed.crc32 = swp::crc32(data);
        return parsed;
    } catch (const std::bad_alloc&) {
        return errorImage(QCoreApplication::translate("Firmware", "The firmware file could not be loaded because not enough memory is available."));
    } catch (...) {
        return errorImage(QCoreApplication::translate("Firmware", "The firmware file could not be parsed because of an unexpected error."));
    }
}

} // namespace swp
