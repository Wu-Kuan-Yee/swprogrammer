// SPDX-License-Identifier: MIT
// Tests for firmware checksums, format detection, and image parsing.

#include "core/checksum/checksum.h"
#include "core/firmware/firmwareimage.h"
#include "core/firmware/firmwareloader.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>

#include <cstring>
#include <limits>

Q_DECLARE_METATYPE(swp::FirmwareFormat)

namespace QTest {
inline char* toString(const swp::FirmwareFormat& format)
{
    return qstrdup(qPrintable(swp::firmwareFormatKey(format)));
}
} // namespace QTest

using namespace swp;

namespace {

// ---------------------------------------------------------------------------
// Shared helpers
// ---------------------------------------------------------------------------

QByteArray patternBytes(int size, int seed = 0)
{
    QByteArray result(size, '\0');
    for (int i = 0; i < size; ++i)
        result[i] = static_cast<char>((seed + i * 7 + 3) & 0xFF);
    return result;
}

QByteArray hexByte(quint8 value)
{
    return QByteArray::number(static_cast<uint>(value), 16).rightJustified(2, '0');
}

QByteArray bigEndianBytes(quint64 value, int byteCount)
{
    QByteArray result;
    result.reserve(byteCount);
    for (int i = byteCount - 1; i >= 0; --i)
        result.append(static_cast<char>((value >> (i * 8)) & 0xFF));
    return result;
}

bool writeTestFile(const QString& path, const QByteArray& data)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return file.write(data) == data.size() && file.flush();
}

void storeU16(char* destination, quint16 value, bool bigEndian)
{
    const quint16 encoded = bigEndian ? qToBigEndian<quint16>(value) : qToLittleEndian<quint16>(value);
    memcpy(destination, &encoded, sizeof encoded);
}

void storeU32(char* destination, quint32 value, bool bigEndian)
{
    const quint32 encoded = bigEndian ? qToBigEndian<quint32>(value) : qToLittleEndian<quint32>(value);
    memcpy(destination, &encoded, sizeof encoded);
}

void storeU64(char* destination, quint64 value, bool bigEndian)
{
    const quint64 encoded = bigEndian ? qToBigEndian<quint64>(value) : qToLittleEndian<quint64>(value);
    memcpy(destination, &encoded, sizeof encoded);
}

void putU16(QByteArray& bytes, qsizetype offset, quint16 value, bool bigEndian)
{
    storeU16(bytes.data() + offset, value, bigEndian);
}

void putU32(QByteArray& bytes, qsizetype offset, quint32 value, bool bigEndian)
{
    storeU32(bytes.data() + offset, value, bigEndian);
}

void putU64(QByteArray& bytes, qsizetype offset, quint64 value, bool bigEndian)
{
    storeU64(bytes.data() + offset, value, bigEndian);
}

void verifyErrorImage(const FirmwareImage& image, const QString& expectedSourcePath, const QString& expectedMessagePart)
{
    QVERIFY2(!image.isValid(), "An error image must not be valid.");
    QCOMPARE(image.format, FirmwareFormat::Unknown);
    QVERIFY(image.segments.isEmpty());
    QVERIFY(image.sourceData.isEmpty());
    QVERIFY(image.sha256.isEmpty());
    QCOMPARE(image.crc32, quint32(0));
    QVERIFY(!image.hasEntryPoint);
    QCOMPARE(image.entryPoint, quint64(0));
    QCOMPARE(image.sourcePath, expectedSourcePath);
    QVERIFY2(!image.error.isEmpty(), "An error image must carry a message.");
    if (!expectedMessagePart.isEmpty()) {
        QVERIFY2(image.error.contains(expectedMessagePart, Qt::CaseInsensitive),
                 qPrintable(QStringLiteral("Error \"%1\" does not contain \"%2\".").arg(image.error, expectedMessagePart)));
    }
}

// ---------------------------------------------------------------------------
// Intel HEX helpers
// ---------------------------------------------------------------------------

QByteArray hexRecord(quint8 type, quint16 address, const QByteArray& data)
{
    const quint8 count = static_cast<quint8>(data.size());
    QByteArray record;
    record.append(':');
    record.append(hexByte(count));
    record.append(hexByte(static_cast<quint8>(address >> 8)));
    record.append(hexByte(static_cast<quint8>(address & 0xFF)));
    record.append(hexByte(type));
    quint32 sum = count + (address >> 8) + (address & 0xFF) + type;
    for (char character : data) {
        const quint8 value = static_cast<quint8>(character);
        record.append(hexByte(value));
        sum += value;
    }
    record.append(hexByte(static_cast<quint8>((0x100u - (sum & 0xFFu)) & 0xFFu)));
    return record;
}

QByteArray hexFile(const QList<QByteArray>& records)
{
    QByteArray result;
    for (const QByteArray& record : records) {
        result.append(record);
        result.append('\n');
    }
    return result;
}

QByteArray hexEof()
{
    return hexRecord(0x01, 0, QByteArray());
}

QByteArray hexData(quint16 address, const QByteArray& data)
{
    return hexRecord(0x00, address, data);
}

QByteArray hexExtendedLinear(quint16 upper)
{
    return hexRecord(0x04, 0, bigEndianBytes(upper, 2));
}

QByteArray hexExtendedSegment(quint16 segment)
{
    return hexRecord(0x02, 0, bigEndianBytes(segment, 2));
}

QByteArray hexStartLinear(quint32 address)
{
    return hexRecord(0x05, 0, bigEndianBytes(address, 4));
}

QByteArray hexStartSegment(quint16 cs, quint16 ip)
{
    return hexRecord(0x03, 0, bigEndianBytes(cs, 2) + bigEndianBytes(ip, 2));
}

QByteArray flipLastChecksumDigit(QByteArray record)
{
    if (record.isEmpty())
        return record;
    const char last = record.at(record.size() - 1);
    int value = 0;
    if (last >= '0' && last <= '9')
        value = last - '0';
    else if (last >= 'a' && last <= 'f')
        value = last - 'a' + 10;
    else if (last >= 'A' && last <= 'F')
        value = last - 'A' + 10;
    value = (value + 1) & 0xF;
    record[record.size() - 1] = static_cast<char>(value < 10 ? '0' + value : 'a' + value - 10);
    return record;
}

// ---------------------------------------------------------------------------
// Motorola S-record helpers
// ---------------------------------------------------------------------------

QByteArray srecRecord(char type, quint64 address, int addressBytes, const QByteArray& data = QByteArray())
{
    const int count = addressBytes + data.size() + 1;
    QByteArray record;
    record.append('S');
    record.append(type);
    record.append(hexByte(static_cast<quint8>(count)));
    quint32 sum = static_cast<quint32>(count);
    for (int i = addressBytes - 1; i >= 0; --i) {
        const quint8 byte = static_cast<quint8>((address >> (i * 8)) & 0xFF);
        record.append(hexByte(byte));
        sum += byte;
    }
    for (char character : data) {
        const quint8 byte = static_cast<quint8>(character);
        record.append(hexByte(byte));
        sum += byte;
    }
    record.append(hexByte(static_cast<quint8>(0xFFu - (sum & 0xFFu))));
    return record;
}

QByteArray srecFile(const QList<QByteArray>& records)
{
    QByteArray result;
    for (const QByteArray& record : records) {
        result.append(record);
        result.append('\n');
    }
    return result;
}

QByteArray srecHeader(const QByteArray& text = QByteArray("firmware"))
{
    return srecRecord('0', 0, 2, text);
}

QByteArray srecS1(quint64 address, const QByteArray& data)
{
    return srecRecord('1', address, 2, data);
}

QByteArray srecS2(quint64 address, const QByteArray& data)
{
    return srecRecord('2', address, 3, data);
}

QByteArray srecS3(quint64 address, const QByteArray& data)
{
    return srecRecord('3', address, 4, data);
}

QByteArray srecS5(quint64 count)
{
    return srecRecord('5', count, 2);
}

QByteArray srecS6(quint64 count)
{
    return srecRecord('6', count, 3);
}

QByteArray srecS7(quint64 entry)
{
    return srecRecord('7', entry, 4);
}

QByteArray srecS8(quint64 entry)
{
    return srecRecord('8', entry, 3);
}

QByteArray srecS9(quint64 entry)
{
    return srecRecord('9', entry, 2);
}

// ---------------------------------------------------------------------------
// UF2 helpers
// ---------------------------------------------------------------------------

QByteArray makeUf2Block(quint32 blockNo,
                        quint32 numBlocks,
                        quint32 target,
                        const QByteArray& payload,
                        quint32 flags = 0,
                        quint32 familyOrSize = 0)
{
    QByteArray block(512, '\0');
    storeU32(block.data() + 0, 0x0A324655u, false);
    storeU32(block.data() + 4, 0x9E5D5157u, false);
    storeU32(block.data() + 8, flags, false);
    storeU32(block.data() + 12, target, false);
    storeU32(block.data() + 16, static_cast<quint32>(payload.size()), false);
    storeU32(block.data() + 20, blockNo, false);
    storeU32(block.data() + 24, numBlocks, false);
    storeU32(block.data() + 28, familyOrSize, false);
    if (!payload.isEmpty())
        memcpy(block.data() + 32, payload.constData(), static_cast<size_t>(payload.size()));
    storeU32(block.data() + 508, 0x0AB16F30u, false);
    return block;
}

QByteArray makeUf2File(const QList<QByteArray>& blocks)
{
    QByteArray result;
    result.reserve(blocks.size() * 512);
    for (const QByteArray& block : blocks)
        result.append(block);
    return result;
}

QByteArray makeUf2MainBlock(quint32 blockNo, quint32 numBlocks, quint32 target, const QByteArray& payload)
{
    return makeUf2Block(blockNo, numBlocks, target, payload, 0, numBlocks * 512);
}

// ---------------------------------------------------------------------------
// ELF helpers
// ---------------------------------------------------------------------------

enum : quint16 {
    EtRelocatable = 1,
    EtExecutable = 2,
    EtSharedObject = 3,
    EtCore = 4,
};

enum : quint32 {
    PtLoad = 1,
    PtNote = 4,
};

struct ElfSegmentSpec {
    quint64 vaddr = 0;
    quint64 paddr = 0;
    QByteArray data;
    quint64 memSize = 0; // 0 -> data.size()
    quint32 type = PtLoad;
    quint32 flags = 5;
    bool hasFileData = true;
};

struct BuiltElf {
    QByteArray bytes;
    bool is64 = false;
    bool bigEndian = false;
    qsizetype headerSize = 0;
    qsizetype phdrSize = 0;
    qsizetype phnum = 0;
    quint64 phoff = 0;
    QList<quint64> payloadOffsets;
    QList<quint64> payloadSizes;
};

BuiltElf buildElf(bool is64, bool bigEndian, quint16 fileType, quint64 entry, const QList<ElfSegmentSpec>& segments)
{
    BuiltElf built;
    built.is64 = is64;
    built.bigEndian = bigEndian;
    built.headerSize = is64 ? 64 : 52;
    built.phdrSize = is64 ? 56 : 32;
    built.phnum = segments.size();
    built.phoff = static_cast<quint64>(built.headerSize);

    QByteArray bytes(built.headerSize + built.phnum * built.phdrSize, '\0');
    for (const ElfSegmentSpec& segment : segments) {
        built.payloadOffsets.append(static_cast<quint64>(bytes.size()));
        if (segment.hasFileData) {
            bytes.append(segment.data);
            built.payloadSizes.append(static_cast<quint64>(segment.data.size()));
        } else {
            built.payloadSizes.append(0);
        }
    }

    bytes[0] = '\x7f';
    bytes[1] = 'E';
    bytes[2] = 'L';
    bytes[3] = 'F';
    bytes[4] = static_cast<char>(is64 ? 2 : 1);
    bytes[5] = static_cast<char>(bigEndian ? 2 : 1);
    bytes[6] = 1; // EI_VERSION

    if (is64) {
        storeU16(bytes.data() + 16, fileType, bigEndian);
        storeU16(bytes.data() + 18, 183, bigEndian); // EM_AARCH64
        storeU32(bytes.data() + 20, 1, bigEndian);
        storeU64(bytes.data() + 24, entry, bigEndian);
        storeU64(bytes.data() + 32, built.phoff, bigEndian);
        storeU64(bytes.data() + 40, 0, bigEndian); // e_shoff
        storeU32(bytes.data() + 48, 0, bigEndian); // e_flags
        storeU16(bytes.data() + 52, static_cast<quint16>(built.headerSize), bigEndian);
        storeU16(bytes.data() + 54, static_cast<quint16>(built.phdrSize), bigEndian);
        storeU16(bytes.data() + 56, static_cast<quint16>(built.phnum), bigEndian);
        storeU16(bytes.data() + 58, 0, bigEndian); // e_shentsize
        storeU16(bytes.data() + 60, 0, bigEndian); // e_shnum
        storeU16(bytes.data() + 62, 0, bigEndian); // e_shstrndx
    } else {
        storeU16(bytes.data() + 16, fileType, bigEndian);
        storeU16(bytes.data() + 18, 40, bigEndian); // EM_ARM
        storeU32(bytes.data() + 20, 1, bigEndian);
        storeU32(bytes.data() + 24, static_cast<quint32>(entry), bigEndian);
        storeU32(bytes.data() + 28, static_cast<quint32>(built.phoff), bigEndian);
        storeU32(bytes.data() + 32, 0, bigEndian); // e_shoff
        storeU32(bytes.data() + 36, 0, bigEndian); // e_flags
        storeU16(bytes.data() + 40, static_cast<quint16>(built.headerSize), bigEndian);
        storeU16(bytes.data() + 42, static_cast<quint16>(built.phdrSize), bigEndian);
        storeU16(bytes.data() + 44, static_cast<quint16>(built.phnum), bigEndian);
        storeU16(bytes.data() + 46, 0, bigEndian); // e_shentsize
        storeU16(bytes.data() + 48, 0, bigEndian); // e_shnum
        storeU16(bytes.data() + 50, 0, bigEndian); // e_shstrndx
    }

    for (qsizetype index = 0; index < built.phnum; ++index) {
        const ElfSegmentSpec& segment = segments.at(index);
        char* header = bytes.data() + built.phoff + static_cast<quint64>(index) * static_cast<quint64>(built.phdrSize);
        const quint64 fileSize = built.payloadSizes.at(index);
        const quint64 memSize = segment.memSize != 0 ? segment.memSize : fileSize;
        const quint64 fileOffset = built.payloadOffsets.at(index);
        if (is64) {
            storeU32(header + 0, segment.type, bigEndian);
            storeU32(header + 4, segment.flags, bigEndian);
            storeU64(header + 8, fileOffset, bigEndian);
            storeU64(header + 16, segment.vaddr, bigEndian);
            storeU64(header + 24, segment.paddr, bigEndian);
            storeU64(header + 32, fileSize, bigEndian);
            storeU64(header + 40, memSize, bigEndian);
            storeU64(header + 48, 0x1000, bigEndian);
        } else {
            storeU32(header + 0, segment.type, bigEndian);
            storeU32(header + 4, static_cast<quint32>(fileOffset), bigEndian);
            storeU32(header + 8, static_cast<quint32>(segment.vaddr), bigEndian);
            storeU32(header + 12, static_cast<quint32>(segment.paddr), bigEndian);
            storeU32(header + 16, static_cast<quint32>(fileSize), bigEndian);
            storeU32(header + 20, static_cast<quint32>(memSize), bigEndian);
            storeU32(header + 24, segment.flags, bigEndian);
            storeU32(header + 28, 0x1000, bigEndian);
        }
    }

    built.bytes = bytes;
    return built;
}

char* elfProgramHeader(BuiltElf& elf, int index)
{
    return elf.bytes.data() + elf.phoff + static_cast<quint64>(index) * static_cast<quint64>(elf.phdrSize);
}

void patchElfPhdrOffset(BuiltElf& elf, int index, quint64 offset)
{
    char* header = elfProgramHeader(elf, index);
    if (elf.is64)
        storeU64(header + 8, offset, elf.bigEndian);
    else
        storeU32(header + 4, static_cast<quint32>(offset), elf.bigEndian);
}

void patchElfPhdrFilesz(BuiltElf& elf, int index, quint64 size)
{
    char* header = elfProgramHeader(elf, index);
    if (elf.is64)
        storeU64(header + 32, size, elf.bigEndian);
    else
        storeU32(header + 16, static_cast<quint32>(size), elf.bigEndian);
}

void patchElfPhdrVaddr(BuiltElf& elf, int index, quint64 address)
{
    char* header = elfProgramHeader(elf, index);
    if (elf.is64)
        storeU64(header + 16, address, elf.bigEndian);
    else
        storeU32(header + 8, static_cast<quint32>(address), elf.bigEndian);
}

void patchElfPhdrPaddr(BuiltElf& elf, int index, quint64 address)
{
    char* header = elfProgramHeader(elf, index);
    if (elf.is64)
        storeU64(header + 24, address, elf.bigEndian);
    else
        storeU32(header + 12, static_cast<quint32>(address), elf.bigEndian);
}

void setElfSectionTableHeader(BuiltElf& elf, quint64 tableOffset, quint16 entrySize, quint16 count)
{
    if (elf.is64) {
        putU64(elf.bytes, 40, tableOffset, elf.bigEndian);
        putU16(elf.bytes, 58, entrySize, elf.bigEndian);
        putU16(elf.bytes, 60, count, elf.bigEndian);
    } else {
        putU32(elf.bytes, 32, static_cast<quint32>(tableOffset), elf.bigEndian);
        putU16(elf.bytes, 46, entrySize, elf.bigEndian);
        putU16(elf.bytes, 48, count, elf.bigEndian);
    }
}

void writeElfSectionHeader(QByteArray& bytes,
                           const BuiltElf& elf,
                           qsizetype tableOffset,
                           int index,
                           quint32 type,
                           quint64 offset,
                           quint64 size)
{
    const qsizetype entrySize = elf.is64 ? 64 : 40;
    const qsizetype base = tableOffset + index * entrySize;
    putU32(bytes, base + 4, type, elf.bigEndian);
    if (elf.is64) {
        putU64(bytes, base + 24, offset, elf.bigEndian);
        putU64(bytes, base + 32, size, elf.bigEndian);
    } else {
        putU32(bytes, base + 16, static_cast<quint32>(offset), elf.bigEndian);
        putU32(bytes, base + 20, static_cast<quint32>(size), elf.bigEndian);
    }
}

enum class ElfDefect {
    BadMagic,
    BadClass,
    BadDataEncoding,
    BadIdentVersion,
    BadHeaderVersion,
    SmallHeaderSize,
    HeaderSizeBeyondFile,
    RelocatableObject,
    CoreDump,
    UnknownType,
    NoProgramHeaders,
    TooManyProgramHeaders,
    BadProgramHeaderEntrySize,
    ProgramHeaderOffsetZero,
    ProgramHeaderOffsetBeyondFile,
    ProgramHeaderTableBeyondFile,
    ProgramRangeBeyondFile,
    ProgramSizeHuge,
    ProgramAddressOverflow32,
    ProgramAddressOverflow64,
    NoLoadSegments,
    OnlyBssSegments,
    OverlappingLoadSegments,
};

QByteArray makeDefectiveElf(ElfDefect defect)
{
    const QList<ElfSegmentSpec> segments32 = {
        {0x08000000ULL, 0x08000000ULL, patternBytes(16, 1), 0, PtLoad, 5, true},
    };
    const QList<ElfSegmentSpec> segments64 = {
        {0x08000000ULL, 0x08000000ULL, patternBytes(16, 1), 0, PtLoad, 5, true},
    };
    auto base32 = [&]() { return buildElf(false, false, EtExecutable, 0x08000101ULL, segments32); };
    auto base64 = [&]() { return buildElf(true, false, EtExecutable, 0x08000101ULL, segments64); };

    switch (defect) {
    case ElfDefect::BadMagic: {
        BuiltElf elf = base32();
        elf.bytes[0] = 'X';
        return elf.bytes;
    }
    case ElfDefect::BadClass: {
        BuiltElf elf = base32();
        elf.bytes[4] = 3;
        return elf.bytes;
    }
    case ElfDefect::BadDataEncoding: {
        BuiltElf elf = base32();
        elf.bytes[5] = 3;
        return elf.bytes;
    }
    case ElfDefect::BadIdentVersion: {
        BuiltElf elf = base32();
        elf.bytes[6] = 0;
        return elf.bytes;
    }
    case ElfDefect::BadHeaderVersion: {
        BuiltElf elf = base32();
        putU32(elf.bytes, 20, 2, false);
        return elf.bytes;
    }
    case ElfDefect::SmallHeaderSize: {
        BuiltElf elf = base32();
        putU16(elf.bytes, 40, 32, false);
        return elf.bytes;
    }
    case ElfDefect::HeaderSizeBeyondFile: {
        BuiltElf elf = base32();
        putU16(elf.bytes, 40, 0xFFFF, false);
        return elf.bytes;
    }
    case ElfDefect::RelocatableObject:
        return buildElf(false, false, EtRelocatable, 0, segments32).bytes;
    case ElfDefect::CoreDump:
        return buildElf(false, false, EtCore, 0, segments32).bytes;
    case ElfDefect::UnknownType:
        return buildElf(false, false, 5, 0, segments32).bytes;
    case ElfDefect::NoProgramHeaders: {
        BuiltElf elf = base32();
        putU16(elf.bytes, 44, 0, false);
        return elf.bytes;
    }
    case ElfDefect::TooManyProgramHeaders: {
        BuiltElf elf = base32();
        putU16(elf.bytes, 44, 5000, false);
        return elf.bytes;
    }
    case ElfDefect::BadProgramHeaderEntrySize: {
        BuiltElf elf = base32();
        putU16(elf.bytes, 42, 16, false);
        return elf.bytes;
    }
    case ElfDefect::ProgramHeaderOffsetZero: {
        BuiltElf elf = base32();
        putU32(elf.bytes, 28, 0, false);
        return elf.bytes;
    }
    case ElfDefect::ProgramHeaderOffsetBeyondFile: {
        BuiltElf elf = base32();
        putU32(elf.bytes, 28, 5000, false);
        return elf.bytes;
    }
    case ElfDefect::ProgramHeaderTableBeyondFile: {
        BuiltElf elf = base32();
        putU16(elf.bytes, 44, 3, false);
        return elf.bytes;
    }
    case ElfDefect::ProgramRangeBeyondFile: {
        BuiltElf elf = base32();
        patchElfPhdrOffset(elf, 0, 0x1000);
        return elf.bytes;
    }
    case ElfDefect::ProgramSizeHuge: {
        BuiltElf elf = base32();
        patchElfPhdrFilesz(elf, 0, 0x7FFFFFFFULL);
        return elf.bytes;
    }
    case ElfDefect::ProgramAddressOverflow32: {
        BuiltElf elf = base32();
        patchElfPhdrVaddr(elf, 0, 0xFFFFFFF8ULL);
        patchElfPhdrPaddr(elf, 0, 0xFFFFFFF8ULL);
        return elf.bytes;
    }
    case ElfDefect::ProgramAddressOverflow64: {
        BuiltElf elf = base64();
        patchElfPhdrVaddr(elf, 0, std::numeric_limits<quint64>::max() - 4);
        patchElfPhdrPaddr(elf, 0, std::numeric_limits<quint64>::max() - 4);
        return elf.bytes;
    }
    case ElfDefect::NoLoadSegments: {
        const QList<ElfSegmentSpec> noteOnly = {
            {0, 0, patternBytes(8, 2), 0, PtNote, 4, true},
        };
        return buildElf(false, false, EtExecutable, 0, noteOnly).bytes;
    }
    case ElfDefect::OnlyBssSegments: {
        const QList<ElfSegmentSpec> bssOnly = {
            {0x20000000ULL, 0x20000000ULL, QByteArray(), 0x100, PtLoad, 6, false},
        };
        return buildElf(false, false, EtExecutable, 0, bssOnly).bytes;
    }
    case ElfDefect::OverlappingLoadSegments: {
        const QList<ElfSegmentSpec> overlapping = {
            {0x1000, 0x1000, patternBytes(8, 1), 0, PtLoad, 5, true},
            {0x1004, 0x1004, patternBytes(8, 2), 0, PtLoad, 5, true},
        };
        return buildElf(false, false, EtExecutable, 0, overlapping).bytes;
    }
    }
    return {};
}

enum class ElfSectionCase {
    ValidSections,
    NobitsBeyondFile,
    SectionBeyondFile,
    TableBeyondFile,
    InvalidTableOffset,
    InvalidEntrySize,
    CountWithoutTable,
    TooManySections,
    TableOffsetBeyondFile,
    ValidExtendedCount,
};

QByteArray makeElfSectionCase(ElfSectionCase sectionCase, QString* expectedError)
{
    const QList<ElfSegmentSpec> segments = {
        {0x08000000ULL, 0x08000000ULL, patternBytes(16, 4), 0, PtLoad, 5, true},
    };
    BuiltElf elf = buildElf(false, false, EtExecutable, 0x08000101ULL, segments);
    const qsizetype shdrSize = 40;

    auto appendTable = [&](int count) {
        const qsizetype tableOffset = elf.bytes.size();
        elf.bytes.append(QByteArray(count * shdrSize, '\0'));
        setElfSectionTableHeader(elf, static_cast<quint64>(tableOffset), 40, static_cast<quint16>(count));
        return tableOffset;
    };

    switch (sectionCase) {
    case ElfSectionCase::ValidSections: {
        const qsizetype table = appendTable(2);
        writeElfSectionHeader(elf.bytes, elf, table, 1, 1, 52, 4);
        expectedError->clear();
        break;
    }
    case ElfSectionCase::NobitsBeyondFile: {
        const qsizetype table = appendTable(2);
        writeElfSectionHeader(elf.bytes, elf, table, 1, 8, 0x100000, 0x1000);
        expectedError->clear();
        break;
    }
    case ElfSectionCase::SectionBeyondFile: {
        const qsizetype table = appendTable(2);
        writeElfSectionHeader(elf.bytes, elf, table, 1, 1, 0x100000, 16);
        *expectedError = QStringLiteral("section 1");
        break;
    }
    case ElfSectionCase::TableBeyondFile: {
        const qsizetype table = elf.bytes.size();
        elf.bytes.append(QByteArray(shdrSize, '\0'));
        setElfSectionTableHeader(elf, static_cast<quint64>(table), 40, 2);
        *expectedError = QStringLiteral("section header table extends");
        break;
    }
    case ElfSectionCase::InvalidTableOffset:
        setElfSectionTableHeader(elf, 1, 40, 1);
        *expectedError = QStringLiteral("section header table offset");
        break;
    case ElfSectionCase::InvalidEntrySize: {
        const qsizetype table = elf.bytes.size();
        elf.bytes.append(QByteArray(2 * shdrSize, '\0'));
        setElfSectionTableHeader(elf, static_cast<quint64>(table), 0, 2);
        *expectedError = QStringLiteral("section header entry size");
        break;
    }
    case ElfSectionCase::CountWithoutTable:
        setElfSectionTableHeader(elf, 0, 40, 1);
        *expectedError = QStringLiteral("declares section headers");
        break;
    case ElfSectionCase::TooManySections: {
        const qsizetype table = elf.bytes.size();
        elf.bytes.append(QByteArray(2 * shdrSize, '\0'));
        setElfSectionTableHeader(elf, static_cast<quint64>(table), 40, 0);
        putU32(elf.bytes, table + 20, 100000, false);
        *expectedError = QStringLiteral("too many section headers");
        break;
    }
    case ElfSectionCase::TableOffsetBeyondFile:
        setElfSectionTableHeader(elf, static_cast<quint64>(elf.bytes.size() + 100), 40, 1);
        *expectedError = QStringLiteral("section header table offset");
        break;
    case ElfSectionCase::ValidExtendedCount: {
        const qsizetype table = elf.bytes.size();
        elf.bytes.append(QByteArray(2 * shdrSize, '\0'));
        setElfSectionTableHeader(elf, static_cast<quint64>(table), 40, 0);
        putU32(elf.bytes, table + 20, 2, false);
        writeElfSectionHeader(elf.bytes, elf, table, 1, 1, 52, 4);
        expectedError->clear();
        break;
    }
    }
    return elf.bytes;
}

} // namespace

// ---------------------------------------------------------------------------
// Test class
// ---------------------------------------------------------------------------

class TestFirmware : public QObject {
    Q_OBJECT

private slots:
    // Checksums
    void crc32KnownVectors_data();
    void crc32KnownVectors();
    void crc32Incremental();
    void sha256KnownVectors_data();
    void sha256KnownVectors();
    void toHexEncoding();
    void checksumEmptyInputs();

    // Data model and detection
    void formatNames();
    void imageHelpers();
    void detectFormatFromContent_data();
    void detectFormatFromContent();
    void detectFormatFromExtension_data();
    void detectFormatFromExtension();
    void detectFormatConflicts();
    void supportedFiles();

    // Raw binary
    void loadRaw();
    void loadRawCustomBase();
    void rawBaseAddressOverflow_data();
    void rawBaseAddressOverflow();
    void rawEmptyRejected();

    // Intel HEX
    void loadIntelHexBasic();
    void loadIntelHexExtendedLinear();
    void loadIntelHexExtendedSegment();
    void loadIntelHexEntryPoints_data();
    void loadIntelHexEntryPoints();
    void loadIntelHexOutOfOrderAndMerge();
    void loadIntelHexLenientText();
    void loadIntelHexErrors_data();
    void loadIntelHexErrors();
    void loadIntelHexOverlaps_data();
    void loadIntelHexOverlaps();
    void loadIntelHexSegmentLimit();

    // Motorola S-record
    void loadSRecordBasics_data();
    void loadSRecordBasics();
    void loadSRecordEntryPoints_data();
    void loadSRecordEntryPoints();
    void loadSRecordOutOfOrderAndMerge();
    void loadSRecordErrors_data();
    void loadSRecordErrors();
    void loadSRecordOverlaps_data();
    void loadSRecordOverlaps();
    void loadSRecordAddressRanges_data();
    void loadSRecordAddressRanges();

    // UF2
    void loadUf2FamilyBlocksOutOfOrder();
    void loadUf2NonFamilyBlocksSorted();
    void loadUf2SkipsNonMainFlashBlocks();
    void loadUf2NoMainFlashRejected();
    void loadUf2TopOfAddressSpace();
    void loadUf2Errors_data();
    void loadUf2Errors();
    void loadUf2Overlaps_data();
    void loadUf2Overlaps();

    // ELF
    void loadElfValid_data();
    void loadElfValid();
    void loadElfAddressSelection_data();
    void loadElfAddressSelection();
    void loadElfEntryPoint_data();
    void loadElfEntryPoint();
    void loadElfBssAndNonLoadSegments();
    void loadElfOutOfOrderAndMerge();
    void loadElfErrors_data();
    void loadElfErrors();
    void loadElfOverlap();
    void loadElfAddressOverflow_data();
    void loadElfAddressOverflow();
    void loadElfTruncated_data();
    void loadElfTruncated();
    void loadElfSectionValidation_data();
    void loadElfSectionValidation();
    void loadElfPayloadLimit();

    // File loading
    void loadFileAllFormats();
    void loadFilePaths();
    void loadFileUnreadable();
    void loadFileEmpty_data();
    void loadFileEmpty();
    void loadFileTooLarge();
    void loadFileContentOverExtension();
    void loadFileUnknownFormat();

    // Limits and error shape
    void loadDataMaxFileSize_data();
    void loadDataMaxFileSize();
    void emptyInputs_data();
    void emptyInputs();
    void unknownContentRejected();
    void errorImageShape();
};

// ---------------------------------------------------------------------------
// Checksums
// ---------------------------------------------------------------------------

void TestFirmware::crc32KnownVectors_data()
{
    QTest::addColumn<QByteArray>("input");
    QTest::addColumn<quint32>("expected");

    QTest::newRow("empty") << QByteArray() << quint32(0x00000000u);
    QTest::newRow("123456789") << QByteArray("123456789") << quint32(0xCBF43926u);
    QTest::newRow("a") << QByteArray("a") << quint32(0xE8B7BE43u);
    QTest::newRow("abc") << QByteArray("abc") << quint32(0x352441C2u);
    QTest::newRow("quick-brown-fox")
        << QByteArray("The quick brown fox jumps over the lazy dog") << quint32(0x414FA339u);
    QVector<quint8> sequence(32);
    for (int i = 0; i < sequence.size(); ++i)
        sequence[i] = static_cast<quint8>(i);
    QTest::newRow("bytes-0-31")
        << QByteArray(reinterpret_cast<const char*>(sequence.constData()), sequence.size())
        << quint32(0x91267E8Au);
}

void TestFirmware::crc32KnownVectors()
{
    QFETCH(QByteArray, input);
    QFETCH(quint32, expected);

    QCOMPARE(crc32(input), expected);
    QCOMPARE(crc32Update(0, input.constData(), input.size()), expected);
}

void TestFirmware::crc32Incremental()
{
    QByteArray data;
    for (int i = 0; i < 1024; ++i)
        data.append(static_cast<char>((i * 13 + 5) & 0xFF));

    // Whole-buffer and seeded one-shot forms agree.
    const quint32 whole = crc32(data);
    QCOMPARE(crc32Update(0, data.constData(), data.size()), whole);

    // Continuing from the previous return value equals hashing the prefix and
    // suffix as one buffer, regardless of where the stream is split.
    const qsizetype splits[] = {0, 1, 2, 100, 512, 1023, 1024};
    for (qsizetype split : splits) {
        const QByteArray prefix = data.left(split);
        const QByteArray suffix = data.mid(split);
        quint32 seed = crc32(prefix);
        seed = crc32Update(seed, suffix.constData(), suffix.size());
        QCOMPARE(seed, whole);
    }

    // Multi-chunk streaming with tiny chunks.
    quint32 streamed = 0;
    for (qsizetype offset = 0; offset < data.size(); offset += 7) {
        const qsizetype length = qMin<qsizetype>(7, data.size() - offset);
        streamed = crc32Update(streamed, data.constData() + offset, length);
    }
    QCOMPARE(streamed, whole);

    // "123456789" split after four bytes matches the published vector.
    quint32 seeded = crc32(QByteArray("1234"));
    seeded = crc32Update(seeded, "56789", 5);
    QCOMPARE(seeded, quint32(0xCBF43926u));

    // Empty and invalid-length updates leave the seed untouched.
    const quint32 seed = 0x12345678u;
    QCOMPARE(crc32Update(seed, nullptr, 0), seed);
    QCOMPARE(crc32Update(seed, data.constData(), 0), seed);
    QCOMPARE(crc32Update(seed, data.constData(), -3), seed);
    QCOMPARE(crc32(QByteArray()), quint32(0));
}

void TestFirmware::sha256KnownVectors_data()
{
    QTest::addColumn<QByteArray>("input");
    QTest::addColumn<QString>("expectedHex");

    QTest::newRow("empty")
        << QByteArray() << QStringLiteral("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    QTest::newRow("abc")
        << QByteArray("abc") << QStringLiteral("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    QTest::newRow("123456789")
        << QByteArray("123456789") << QStringLiteral("15e2b0d3c33891ebb0f1ef609ec419420c20e320ce94c65fbc8c3312448eb225");
    QTest::newRow("quick-brown-fox")
        << QByteArray("The quick brown fox jumps over the lazy dog")
        << QStringLiteral("d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592");
    QTest::newRow("nist-two-block")
        << QByteArray("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")
        << QStringLiteral("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

void TestFirmware::sha256KnownVectors()
{
    QFETCH(QByteArray, input);
    QFETCH(QString, expectedHex);

    const QByteArray digest = sha256(input);
    QCOMPARE(digest.size(), qsizetype(32));
    QCOMPARE(toHex(digest), expectedHex);
    QCOMPARE(digest.toHex(), expectedHex.toLatin1());
}

void TestFirmware::toHexEncoding()
{
    QCOMPARE(toHex(QByteArray()), QString());
    QCOMPARE(toHex(QByteArray::fromHex("000fa5ff")), QStringLiteral("000fa5ff"));
    QCOMPARE(toHex(QByteArray::fromHex("deadbeef")), QStringLiteral("deadbeef"));
    QCOMPARE(toHex(QByteArray("\xAB\xCD", 2)), QStringLiteral("abcd"));
    QCOMPARE(toHex(sha256(QByteArray("abc"))),
             QStringLiteral("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
}

void TestFirmware::checksumEmptyInputs()
{
    QCOMPARE(crc32(QByteArray()), quint32(0));
    QCOMPARE(crc32Update(0, nullptr, 0), quint32(0));
    QCOMPARE(crc32Update(0, "", 0), quint32(0));
    QCOMPARE(sha256(QByteArray()), QByteArray::fromHex("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    QCOMPARE(toHex(QByteArray()), QString());
}

// ---------------------------------------------------------------------------
// Data model and format detection
// ---------------------------------------------------------------------------

void TestFirmware::formatNames()
{
    QCOMPARE(firmwareFormatKey(FirmwareFormat::Unknown), QStringLiteral("unknown"));
    QCOMPARE(firmwareFormatKey(FirmwareFormat::Raw), QStringLiteral("raw"));
    QCOMPARE(firmwareFormatKey(FirmwareFormat::IntelHex), QStringLiteral("intel-hex"));
    QCOMPARE(firmwareFormatKey(FirmwareFormat::SRecord), QStringLiteral("srec"));
    QCOMPARE(firmwareFormatKey(FirmwareFormat::Uf2), QStringLiteral("uf2"));
    QCOMPARE(firmwareFormatKey(FirmwareFormat::Elf), QStringLiteral("elf"));

    QCOMPARE(firmwareFormatDisplayName(FirmwareFormat::Unknown), QStringLiteral("Unknown"));
    QCOMPARE(firmwareFormatDisplayName(FirmwareFormat::Raw), QStringLiteral("Raw binary"));
    QCOMPARE(firmwareFormatDisplayName(FirmwareFormat::IntelHex), QStringLiteral("Intel HEX"));
    QCOMPARE(firmwareFormatDisplayName(FirmwareFormat::SRecord), QStringLiteral("Motorola S-record"));
    QCOMPARE(firmwareFormatDisplayName(FirmwareFormat::Uf2), QStringLiteral("UF2"));
    QCOMPARE(firmwareFormatDisplayName(FirmwareFormat::Elf), QStringLiteral("ELF"));
}

void TestFirmware::imageHelpers()
{
    FirmwareImage empty;
    QVERIFY(!empty.isValid());
    QVERIFY(!empty.isRaw());
    QCOMPARE(empty.payloadSize(), quint64(0));
    QCOMPARE(empty.minAddress(), quint64(0));
    QCOMPARE(empty.maxAddress(), quint64(0));

    FirmwareSegment segment;
    segment.address = 0x1000;
    segment.data = QByteArray::fromHex("01020304");
    QCOMPARE(segment.endAddress(), quint64(0x1004));

    FirmwareImage image;
    image.format = FirmwareFormat::Raw;
    image.segments = {
        FirmwareSegment{0x2000, QByteArray(4, 'b')},
        FirmwareSegment{0x1000, QByteArray(8, 'a')},
    };
    image.error.clear();
    QVERIFY(image.isValid());
    QVERIFY(image.isRaw());
    QCOMPARE(image.payloadSize(), quint64(12));
    QCOMPARE(image.minAddress(), quint64(0x1000));
    QCOMPARE(image.maxAddress(), quint64(0x2004));

    FirmwareImage invalid = image;
    invalid.error = QStringLiteral("broken");
    QVERIFY(!invalid.isValid());
}

void TestFirmware::detectFormatFromContent_data()
{
    QTest::addColumn<QString>("fileName");
    QTest::addColumn<QByteArray>("data");
    QTest::addColumn<FirmwareFormat>("expected");

    const QByteArray hexText = hexFile({hexData(0, QByteArray::fromHex("0102")), hexEof()});
    const QByteArray srecText = srecFile({srecS1(0x1000, QByteArray::fromHex("0102")), srecS9(0x1000)});
    const QByteArray uf2Bytes = makeUf2File({makeUf2MainBlock(0, 1, 0x1000, patternBytes(256, 1))});
    const QByteArray elfBytes = buildElf(false, false, EtExecutable, 0x1000,
                                         {{0x1000, 0x1000, patternBytes(8, 1), 0, PtLoad, 5, true}}).bytes;

    QTest::newRow("intel-hex-unknown-ext") << QStringLiteral("firmware.dat") << hexText << FirmwareFormat::IntelHex;
    QTest::newRow("intel-hex-bin-ext") << QStringLiteral("firmware.bin") << hexText << FirmwareFormat::IntelHex;
    QTest::newRow("intel-hex-bom") << QStringLiteral("firmware.dat")
                                   << QByteArray("\xEF\xBB\xBF", 3) + hexText << FirmwareFormat::IntelHex;
    QTest::newRow("intel-hex-leading-blank") << QStringLiteral("firmware.dat")
                                             << QByteArray(" \r\n\t") + hexText << FirmwareFormat::IntelHex;
    QTest::newRow("srec-unknown-ext") << QStringLiteral("firmware.dat") << srecText << FirmwareFormat::SRecord;
    QTest::newRow("srec-leading-blank") << QStringLiteral("firmware.dat")
                                        << QByteArray("\n  ") + srecText << FirmwareFormat::SRecord;
    QTest::newRow("uf2-bin-ext") << QStringLiteral("firmware.bin") << uf2Bytes << FirmwareFormat::Uf2;
    QTest::newRow("elf-hex-ext") << QStringLiteral("firmware.hex") << elfBytes << FirmwareFormat::Elf;
    QTest::newRow("plain-text-unknown-ext")
        << QStringLiteral("firmware.txt") << QByteArray("This is not firmware.\n") << FirmwareFormat::Unknown;
    QTest::newRow("s-followed-by-letter") << QStringLiteral("firmware.txt")
                                          << QByteArray("Some notes about firmware\n") << FirmwareFormat::Unknown;
    QTest::newRow("binary-unknown-ext") << QStringLiteral("firmware.dat")
                                        << QByteArray::fromHex("00ff10a5") << FirmwareFormat::Unknown;
    QTest::newRow("empty-bin") << QStringLiteral("firmware.bin") << QByteArray() << FirmwareFormat::Raw;
    QTest::newRow("empty-hex") << QStringLiteral("firmware.hex") << QByteArray() << FirmwareFormat::IntelHex;
    QTest::newRow("empty-uf2") << QStringLiteral("firmware.uf2") << QByteArray() << FirmwareFormat::Uf2;
    QTest::newRow("empty-unknown") << QStringLiteral("firmware.txt") << QByteArray() << FirmwareFormat::Unknown;
}

void TestFirmware::detectFormatFromContent()
{
    QFETCH(QString, fileName);
    QFETCH(QByteArray, data);
    QFETCH(FirmwareFormat, expected);

    QCOMPARE(FirmwareLoader::detectFormat(fileName, data), expected);
}

void TestFirmware::detectFormatFromExtension_data()
{
    QTest::addColumn<QString>("fileName");
    QTest::addColumn<FirmwareFormat>("expected");

    QTest::newRow("bin") << QStringLiteral("firmware.bin") << FirmwareFormat::Raw;
    QTest::newRow("bin-upper") << QStringLiteral("FIRMWARE.BIN") << FirmwareFormat::Raw;
    QTest::newRow("bin-path") << QStringLiteral("/tmp/board/firmware.bin") << FirmwareFormat::Raw;
    QTest::newRow("hex") << QStringLiteral("firmware.hex") << FirmwareFormat::IntelHex;
    QTest::newRow("hex-upper") << QStringLiteral("firmware.HEX") << FirmwareFormat::IntelHex;
    QTest::newRow("ihex") << QStringLiteral("firmware.ihex") << FirmwareFormat::IntelHex;
    QTest::newRow("ihx") << QStringLiteral("firmware.ihx") << FirmwareFormat::IntelHex;
    QTest::newRow("srec") << QStringLiteral("firmware.srec") << FirmwareFormat::SRecord;
    QTest::newRow("srec-upper") << QStringLiteral("firmware.SREC") << FirmwareFormat::SRecord;
    QTest::newRow("s19") << QStringLiteral("firmware.s19") << FirmwareFormat::SRecord;
    QTest::newRow("s28") << QStringLiteral("firmware.s28") << FirmwareFormat::SRecord;
    QTest::newRow("s37") << QStringLiteral("firmware.s37") << FirmwareFormat::SRecord;
    QTest::newRow("uf2") << QStringLiteral("firmware.uf2") << FirmwareFormat::Uf2;
    QTest::newRow("uf2-upper") << QStringLiteral("firmware.UF2") << FirmwareFormat::Uf2;
    QTest::newRow("elf") << QStringLiteral("firmware.elf") << FirmwareFormat::Elf;
    QTest::newRow("axf") << QStringLiteral("firmware.axf") << FirmwareFormat::Elf;
    QTest::newRow("out") << QStringLiteral("firmware.out") << FirmwareFormat::Elf;
    QTest::newRow("txt") << QStringLiteral("firmware.txt") << FirmwareFormat::Unknown;
    QTest::newRow("no-extension") << QStringLiteral("firmware") << FirmwareFormat::Unknown;
    QTest::newRow("double-extension") << QStringLiteral("firmware.hex.bak") << FirmwareFormat::Unknown;
    QTest::newRow("empty-name") << QString() << FirmwareFormat::Unknown;
}

void TestFirmware::detectFormatFromExtension()
{
    QFETCH(QString, fileName);
    QFETCH(FirmwareFormat, expected);

    // Unrecognized content falls back to the extension mapping.
    QCOMPARE(FirmwareLoader::detectFormat(fileName, QByteArray("not a recognized format")), expected);
}

void TestFirmware::detectFormatConflicts()
{
    const QByteArray elfBytes = buildElf(false, false, EtExecutable, 0x1000,
                                         {{0x1000, 0x1000, patternBytes(8, 1), 0, PtLoad, 5, true}}).bytes;
    const QByteArray hexText = hexFile({hexData(0, QByteArray::fromHex("0102")), hexEof()});
    const QByteArray srecText = srecFile({srecS1(0x1000, QByteArray::fromHex("0102")), srecS9(0x1000)});
    const QByteArray uf2Bytes = makeUf2File({makeUf2MainBlock(0, 1, 0x1000, patternBytes(256, 1))});

    // Content wins over a conflicting extension.
    QCOMPARE(FirmwareLoader::detectFormat(QStringLiteral("firmware.hex"), elfBytes), FirmwareFormat::Elf);
    QCOMPARE(FirmwareLoader::detectFormat(QStringLiteral("firmware.elf"), hexText), FirmwareFormat::IntelHex);
    QCOMPARE(FirmwareLoader::detectFormat(QStringLiteral("firmware.srec"), elfBytes), FirmwareFormat::Elf);
    QCOMPARE(FirmwareLoader::detectFormat(QStringLiteral("firmware.elf"), srecText), FirmwareFormat::SRecord);
    QCOMPARE(FirmwareLoader::detectFormat(QStringLiteral("firmware.uf2"), hexText), FirmwareFormat::IntelHex);
    QCOMPARE(FirmwareLoader::detectFormat(QStringLiteral("firmware.hex"), uf2Bytes), FirmwareFormat::Uf2);
    QCOMPARE(FirmwareLoader::detectFormat(QStringLiteral("firmware.bin"), hexText), FirmwareFormat::IntelHex);

    // The parser then validates the bytes according to the detected content.
    const FirmwareImage elfFromHexName = FirmwareLoader::loadData(elfBytes, QStringLiteral("renamed.hex"));
    QVERIFY2(elfFromHexName.isValid(), qPrintable(elfFromHexName.error));
    QCOMPARE(elfFromHexName.format, FirmwareFormat::Elf);

    const FirmwareImage hexFromBinName = FirmwareLoader::loadData(hexText, QStringLiteral("renamed.bin"));
    QVERIFY2(hexFromBinName.isValid(), qPrintable(hexFromBinName.error));
    QCOMPARE(hexFromBinName.format, FirmwareFormat::IntelHex);

    const FirmwareImage uf2FromBinName = FirmwareLoader::loadData(uf2Bytes, QStringLiteral("renamed.bin"));
    QVERIFY2(uf2FromBinName.isValid(), qPrintable(uf2FromBinName.error));
    QCOMPARE(uf2FromBinName.format, FirmwareFormat::Uf2);

    // A conflicting extension never turns garbage into a valid image.
    const FirmwareImage garbageHex = FirmwareLoader::loadData(QByteArray("this is not intel hex"),
                                                               QStringLiteral("garbage.hex"));
    verifyErrorImage(garbageHex, QStringLiteral("garbage.hex"), QStringLiteral("Line 1"));
    const FirmwareImage garbageUf2 = FirmwareLoader::loadData(QByteArray(512, '\0'), QStringLiteral("garbage.uf2"));
    verifyErrorImage(garbageUf2, QStringLiteral("garbage.uf2"), QStringLiteral("start magic"));
    const FirmwareImage garbageElf = FirmwareLoader::loadData(QByteArray("this is not an elf file at all"),
                                                               QStringLiteral("garbage.elf"));
    verifyErrorImage(garbageElf, QStringLiteral("garbage.elf"), QStringLiteral("magic"));
}

void TestFirmware::supportedFiles()
{
    const QStringList extensions = FirmwareLoader::supportedExtensions();
    for (const char* expected : {"bin", "hex", "ihex", "ihx", "srec", "s19", "s28", "s37", "uf2", "elf", "axf", "out"})
        QVERIFY2(extensions.contains(QLatin1String(expected)), expected);
    QCOMPARE(extensions.size(), 12);

    QVERIFY(FirmwareLoader::isSupportedFile(QStringLiteral("firmware.bin")));
    QVERIFY(FirmwareLoader::isSupportedFile(QStringLiteral("firmware.HEX")));
    QVERIFY(FirmwareLoader::isSupportedFile(QStringLiteral("/tmp/firmware.srec")));
    QVERIFY(FirmwareLoader::isSupportedFile(QStringLiteral("firmware.uf2")));
    QVERIFY(FirmwareLoader::isSupportedFile(QStringLiteral("firmware.elf")));
    QVERIFY(!FirmwareLoader::isSupportedFile(QStringLiteral("firmware.txt")));
    QVERIFY(!FirmwareLoader::isSupportedFile(QStringLiteral("firmware")));
    QVERIFY(!FirmwareLoader::isSupportedFile(QString()));
}

// ---------------------------------------------------------------------------
// Raw binary
// ---------------------------------------------------------------------------

void TestFirmware::loadRaw()
{
    const QByteArray data = QByteArray::fromHex("00112233ff");
    const FirmwareImage image = FirmwareLoader::loadData(data, QStringLiteral("blinky.bin"));

    QVERIFY2(image.isValid(), qPrintable(image.error));
    QVERIFY(image.error.isEmpty());
    QCOMPARE(image.format, FirmwareFormat::Raw);
    QVERIFY(image.isRaw());
    QCOMPARE(image.sourcePath, QStringLiteral("blinky.bin"));
    QCOMPARE(image.segments.size(), 1);
    QCOMPARE(image.segments.first().address, quint64(0x08000000));
    QCOMPARE(image.segments.first().data, data);
    QCOMPARE(image.segments.first().endAddress(), quint64(0x08000005));
    QCOMPARE(image.payloadSize(), quint64(5));
    QCOMPARE(image.minAddress(), quint64(0x08000000));
    QCOMPARE(image.maxAddress(), quint64(0x08000005));
    QVERIFY(!image.hasEntryPoint);
    QCOMPARE(image.entryPoint, quint64(0));
    QCOMPARE(image.sourceData, data);
    QCOMPARE(image.sha256, sha256(data));
    QCOMPARE(image.crc32, crc32(data));
}

void TestFirmware::loadRawCustomBase()
{
    FirmwareLoadOptions options;
    options.rawBaseAddress = 0x00001000;
    const QByteArray data = QByteArray::fromHex("010203");
    FirmwareImage image = FirmwareLoader::loadData(data, QStringLiteral("fw.bin"), options);
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.segments.first().address, quint64(0x1000));
    QCOMPARE(image.segments.first().data, data);
    QCOMPARE(image.maxAddress(), quint64(0x1003));

    options.rawBaseAddress = 0;
    image = FirmwareLoader::loadData(data, QStringLiteral("fw.bin"), options);
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.segments.first().address, quint64(0));
    QCOMPARE(image.minAddress(), quint64(0));
    QCOMPARE(image.maxAddress(), quint64(3));

    // Raw payloads are kept byte-for-byte, including zeros and 0xFF runs.
    const QByteArray awkward = QByteArray::fromHex("00000000ffffffff0000");
    image = FirmwareLoader::loadData(awkward, QStringLiteral("fw.bin"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.segments.first().data, awkward);
    QCOMPARE(image.payloadSize(), quint64(awkward.size()));
}

void TestFirmware::rawBaseAddressOverflow_data()
{
    QTest::addColumn<qulonglong>("baseAddress");
    QTest::addColumn<int>("size");
    QTest::addColumn<bool>("valid");
    QTest::addColumn<qulonglong>("expectedEnd");

    const quint64 max = std::numeric_limits<quint64>::max();
    QTest::newRow("end-exactly-2^64-1") << static_cast<qulonglong>(max - 4) << 4 << true
                                        << static_cast<qulonglong>(max);
    QTest::newRow("end-past-2^64-1") << static_cast<qulonglong>(max - 3) << 4 << false
                                     << static_cast<qulonglong>(0);
    QTest::newRow("base-max") << static_cast<qulonglong>(max) << 1 << false << static_cast<qulonglong>(0);
    QTest::newRow("size-one-too-many") << static_cast<qulonglong>(max - 4) << 5 << false
                                       << static_cast<qulonglong>(0);
    QTest::newRow("normal-base") << static_cast<qulonglong>(0x08000000) << 16 << true
                                 << static_cast<qulonglong>(0x08000010);
}

void TestFirmware::rawBaseAddressOverflow()
{
    QFETCH(qulonglong, baseAddress);
    QFETCH(int, size);
    QFETCH(bool, valid);
    QFETCH(qulonglong, expectedEnd);

    FirmwareLoadOptions options;
    options.rawBaseAddress = static_cast<quint64>(baseAddress);
    const QByteArray data = patternBytes(size, 9);
    const FirmwareImage image = FirmwareLoader::loadData(data, QStringLiteral("edge.bin"), options);

    if (!valid) {
        verifyErrorImage(image, QStringLiteral("edge.bin"), QStringLiteral("64-bit"));
        return;
    }
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.segments.size(), 1);
    QCOMPARE(image.segments.first().address, static_cast<quint64>(baseAddress));
    QCOMPARE(image.segments.first().endAddress(), static_cast<quint64>(expectedEnd));
    QCOMPARE(image.maxAddress(), static_cast<quint64>(expectedEnd));
}

void TestFirmware::rawEmptyRejected()
{
    const FirmwareImage image = FirmwareLoader::loadData(QByteArray(), QStringLiteral("empty.bin"));
    verifyErrorImage(image, QStringLiteral("empty.bin"), QStringLiteral("Raw binary file is empty"));
}

// ---------------------------------------------------------------------------
// Intel HEX
// ---------------------------------------------------------------------------

void TestFirmware::loadIntelHexBasic()
{
    const QByteArray first = QByteArray::fromHex("00112233");
    const QByteArray second = QByteArray::fromHex("44556677");
    const QByteArray file = hexFile({
        hexData(0x0000, first),
        hexData(0x0004, second),
        hexEof(),
    });

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("blinky.hex"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.format, FirmwareFormat::IntelHex);
    QCOMPARE(image.sourcePath, QStringLiteral("blinky.hex"));
    QCOMPARE(image.segments.size(), 1);
    QCOMPARE(image.segments.first().address, quint64(0));
    QCOMPARE(image.segments.first().data, first + second);
    QCOMPARE(image.payloadSize(), quint64(8));
    QCOMPARE(image.minAddress(), quint64(0));
    QCOMPARE(image.maxAddress(), quint64(8));
    QVERIFY(!image.hasEntryPoint);
    QCOMPARE(image.entryPoint, quint64(0));
    QCOMPARE(image.sourceData, file);
    QCOMPARE(image.sha256, sha256(file));
    QCOMPARE(image.crc32, crc32(file));
}

void TestFirmware::loadIntelHexExtendedLinear()
{
    const QByteArray low = QByteArray::fromHex("01020304");
    const QByteArray high = QByteArray::fromHex("aabbccdd");
    const QByteArray file = hexFile({
        hexExtendedLinear(0x0800),
        hexData(0x0000, low),
        hexData(0x0004, low),
        hexExtendedLinear(0x0801),
        hexData(0x0000, high),
        hexEof(),
    });

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("blinky.hex"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.segments.size(), 2);
    QCOMPARE(image.segments.at(0).address, quint64(0x08000000));
    QCOMPARE(image.segments.at(0).data, low + low);
    QCOMPARE(image.segments.at(1).address, quint64(0x08010000));
    QCOMPARE(image.segments.at(1).data, high);
    QCOMPARE(image.payloadSize(), quint64(12));
    QCOMPARE(image.minAddress(), quint64(0x08000000));
    QCOMPARE(image.maxAddress(), quint64(0x08010004));
    QVERIFY(!image.hasEntryPoint);
}

void TestFirmware::loadIntelHexExtendedSegment()
{
    const QByteArray data = QByteArray::fromHex("112233");
    const QByteArray file = hexFile({
        hexExtendedSegment(0x1000),
        hexData(0x0010, data),
        hexExtendedSegment(0xFFFF),
        hexData(0xFFFF, QByteArray(1, 'Z')),
        hexEof(),
    });

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("segmented.hex"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.segments.size(), 2);
    QCOMPARE(image.segments.at(0).address, quint64(0x10010));
    QCOMPARE(image.segments.at(0).data, data);
    QCOMPARE(image.segments.at(1).address, quint64(0x10FFEF));
    QCOMPARE(image.segments.at(1).data, QByteArray(1, 'Z'));
}

void TestFirmware::loadIntelHexEntryPoints_data()
{
    QTest::addColumn<QByteArray>("file");
    QTest::addColumn<bool>("hasEntryPoint");
    QTest::addColumn<qulonglong>("entryPoint");

    const QByteArray data = QByteArray::fromHex("01020304");
    QTest::newRow("none") << hexFile({hexData(0, data), hexEof()}) << false << qulonglong(0);
    QTest::newRow("type-03-cs-ip")
        << hexFile({hexData(0, data), hexStartSegment(0x1234, 0x5678), hexEof()}) << true
        << qulonglong(0x179B8);
    QTest::newRow("type-05-linear")
        << hexFile({hexData(0, data), hexStartLinear(0x08000101), hexEof()}) << true
        << qulonglong(0x08000101);
    QTest::newRow("type-03-zero")
        << hexFile({hexData(0, data), hexStartSegment(0, 0), hexEof()}) << true << qulonglong(0);
    QTest::newRow("type-05-zero")
        << hexFile({hexData(0, data), hexStartLinear(0), hexEof()}) << true << qulonglong(0);
    QTest::newRow("linear-preferred-05-first")
        << hexFile({hexData(0, data), hexStartLinear(0x08000200), hexStartSegment(0x1000, 0x0010), hexEof()})
        << true << qulonglong(0x08000200);
    QTest::newRow("linear-preferred-03-first")
        << hexFile({hexData(0, data), hexStartSegment(0x1000, 0x0010), hexStartLinear(0x08000300), hexEof()})
        << true << qulonglong(0x08000300);
    QTest::newRow("start-before-data")
        << hexFile({hexStartLinear(0x08000400), hexData(0, data), hexEof()}) << true
        << qulonglong(0x08000400);
}

void TestFirmware::loadIntelHexEntryPoints()
{
    QFETCH(QByteArray, file);
    QFETCH(bool, hasEntryPoint);
    QFETCH(qulonglong, entryPoint);

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("entry.hex"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.hasEntryPoint, hasEntryPoint);
    QCOMPARE(image.entryPoint, static_cast<quint64>(entryPoint));
}

void TestFirmware::loadIntelHexOutOfOrderAndMerge()
{
    const QByteArray file = hexFile({
        hexExtendedLinear(0x0800),
        hexData(0x0006, QByteArray::fromHex("aabb")),
        hexData(0x0000, QByteArray::fromHex("11223344")),
        hexData(0x0004, QByteArray::fromHex("5566")),
        hexExtendedLinear(0x0801),
        hexData(0x0002, QByteArray::fromHex("ee")),
        hexData(0x0000, QByteArray::fromHex("ccdd")),
        hexEof(),
    });

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("reordered.hex"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.segments.size(), 2);
    QCOMPARE(image.segments.at(0).address, quint64(0x08000000));
    QCOMPARE(image.segments.at(0).data, QByteArray::fromHex("112233445566aabb"));
    QCOMPARE(image.segments.at(1).address, quint64(0x08010000));
    QCOMPARE(image.segments.at(1).data, QByteArray::fromHex("ccddee"));
}

void TestFirmware::loadIntelHexLenientText()
{
    // UTF-8 BOM, CRLF line endings, lowercase hex, blank lines, and padded lines.
    QByteArray file("\xEF\xBB\xBF", 3);
    file.append("\r\n");
    file.append("  ");
    file.append(hexData(0x0010, QByteArray::fromHex("aabb")).toLower());
    file.append("  \r\n");
    file.append("\r\n");
    file.append(hexEof().toLower());
    file.append("\r\n");

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("lenient.hex"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.segments.size(), 1);
    QCOMPARE(image.segments.first().address, quint64(0x10));
    QCOMPARE(image.segments.first().data, QByteArray::fromHex("aabb"));

    // A final record without a trailing newline is still complete.
    QByteArray noTrailingNewline = hexFile({hexData(0x0000, QByteArray::fromHex("0102")), hexEof()});
    noTrailingNewline.chop(1);
    const FirmwareImage image2 = FirmwareLoader::loadData(noTrailingNewline, QStringLiteral("no-newline.hex"));
    QVERIFY2(image2.isValid(), qPrintable(image2.error));
    QCOMPARE(image2.segments.first().data, QByteArray::fromHex("0102"));

    // Bare CR line endings are accepted as well.
    QByteArray bareCr = hexFile({hexData(0x0000, QByteArray::fromHex("0304")), hexEof()});
    bareCr.replace("\n", "\r");
    const FirmwareImage image3 = FirmwareLoader::loadData(bareCr, QStringLiteral("cr.hex"));
    QVERIFY2(image3.isValid(), qPrintable(image3.error));
    QCOMPARE(image3.segments.first().data, QByteArray::fromHex("0304"));

    // Content detection works without any file name.
    const FirmwareImage unnamed = FirmwareLoader::loadData(hexFile({hexData(0, QByteArray::fromHex("05")), hexEof()}));
    QVERIFY2(unnamed.isValid(), qPrintable(unnamed.error));
    QVERIFY(unnamed.sourcePath.isEmpty());
}

void TestFirmware::loadIntelHexErrors_data()
{
    QTest::addColumn<QByteArray>("file");
    QTest::addColumn<QString>("expected");

    const QByteArray data = QByteArray::fromHex("01020304");

    QTest::newRow("empty") << QByteArray() << QStringLiteral("Intel HEX file is empty");
    QTest::newRow("missing-eof")
        << hexFile({hexData(0x1000, data)}) << QStringLiteral("missing an end-of-file record");
    QTest::newRow("data-after-eof")
        << hexFile({hexData(0x1000, data), hexEof(), hexData(0x1010, data)})
        << QStringLiteral("after the end-of-file record");
    QTest::newRow("no-data-records") << hexFile({hexEof()}) << QStringLiteral("no data records");
    QTest::newRow("bad-checksum")
        << hexFile({flipLastChecksumDigit(hexData(0x1000, data)), hexEof()})
        << QStringLiteral("checksum mismatch");
    QTest::newRow("no-colon") << QByteArray("0100000000FF\n") << QStringLiteral("start with ':'");
    QTest::newRow("invalid-hex-digit") << hexFile({QByteArray(":00000001FG"), hexEof()})
                                       << QStringLiteral("hexadecimal");
    QTest::newRow("odd-hex-digits") << hexFile({QByteArray(":00000001FF0"), hexEof()})
                                    << QStringLiteral("odd number");
    QTest::newRow("truncated-record") << hexFile({QByteArray(":0400000011223344"), hexEof()})
                                      << QStringLiteral("truncated");
    QTest::newRow("record-too-long") << hexFile({QByteArray(":0100000011EE00"), hexEof()})
                                     << QStringLiteral("does not match the record length");
    QTest::newRow("unsupported-type")
        << hexFile({hexRecord(0x06, 0, bigEndianBytes(0, 2)), hexEof()})
        << QStringLiteral("unsupported record type");
    QTest::newRow("zero-length-data") << hexFile({hexRecord(0x00, 0x10, QByteArray()), hexEof()})
                                      << QStringLiteral("no data bytes");
    QTest::newRow("eof-wrong-count")
        << hexFile({hexData(0, data), hexRecord(0x01, 0, bigEndianBytes(0, 1))})
        << QStringLiteral("byte count of 0");
    QTest::newRow("eof-nonzero-address")
        << hexFile({hexData(0, data), hexRecord(0x01, 0x1234, QByteArray())})
        << QStringLiteral("address 0000");
    QTest::newRow("type-04-wrong-count")
        << hexFile({hexRecord(0x04, 0, bigEndianBytes(0x0800, 1)), hexData(0, data), hexEof()})
        << QStringLiteral("byte count of 2");
    QTest::newRow("type-04-nonzero-address")
        << hexFile({hexRecord(0x04, 0x1234, bigEndianBytes(0x0800, 2)), hexData(0, data), hexEof()})
        << QStringLiteral("address 0000");
    QTest::newRow("type-03-nonzero-address")
        << hexFile({hexRecord(0x03, 0x1234, bigEndianBytes(0, 4)), hexData(0, data), hexEof()})
        << QStringLiteral("address 0000");
    QTest::newRow("type-05-nonzero-address")
        << hexFile({hexRecord(0x05, 0x1234, bigEndianBytes(0, 4)), hexData(0, data), hexEof()})
        << QStringLiteral("address 0000");
    QTest::newRow("type-02-wrong-count")
        << hexFile({hexRecord(0x02, 0, bigEndianBytes(0x1000, 1)), hexData(0, data), hexEof()})
        << QStringLiteral("byte count of 2");
    QTest::newRow("type-03-wrong-count")
        << hexFile({hexRecord(0x03, 0, bigEndianBytes(0, 2)), hexData(0, data), hexEof()})
        << QStringLiteral("byte count of 4");
    QTest::newRow("type-05-wrong-count")
        << hexFile({hexRecord(0x05, 0, bigEndianBytes(0, 2)), hexData(0, data), hexEof()})
        << QStringLiteral("byte count of 4");
    QTest::newRow("address-overflow")
        << hexFile({hexExtendedLinear(0xFFFF), hexData(0xFFF0, patternBytes(32)), hexEof()})
        << QStringLiteral("32-bit address space");
    QTest::newRow("line-number-reported")
        << QByteArray("\n") + QByteArray(":00000001FG\n") + hexEof() + "\n" << QStringLiteral("Line 2");
    QTest::newRow("record-type-02-unsupported")
        << hexFile({hexRecord(0x07, 0, QByteArray()), hexData(0, data), hexEof()})
        << QStringLiteral("unsupported record type");
}

void TestFirmware::loadIntelHexErrors()
{
    QFETCH(QByteArray, file);
    QFETCH(QString, expected);

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("broken.hex"));
    verifyErrorImage(image, QStringLiteral("broken.hex"), expected);
}

void TestFirmware::loadIntelHexOverlaps_data()
{
    QTest::addColumn<QByteArray>("file");
    QTest::addColumn<QString>("firstLine");
    QTest::addColumn<QString>("secondLine");

    QTest::newRow("duplicate-record")
        << hexFile({hexData(0x1000, QByteArray::fromHex("01020304")),
                    hexData(0x1000, QByteArray::fromHex("01020304")), hexEof()})
        << QStringLiteral("line 1") << QStringLiteral("line 2");
    QTest::newRow("partial-overlap")
        << hexFile({hexData(0x1000, QByteArray::fromHex("01020304")),
                    hexData(0x1002, QByteArray::fromHex("05060708")), hexEof()})
        << QStringLiteral("line 1") << QStringLiteral("line 2");
    QTest::newRow("out-of-order-overlap")
        << hexFile({hexData(0x1004, QByteArray::fromHex("01020304")),
                    hexData(0x1000, QByteArray::fromHex("1122334455667788")), hexEof()})
        << QStringLiteral("line 2") << QStringLiteral("line 1");
    QTest::newRow("contained-overlap")
        << hexFile({hexExtendedLinear(0x0800), hexData(0x0000, patternBytes(8)),
                    hexData(0x0002, patternBytes(2)), hexEof()})
        << QStringLiteral("line 2") << QStringLiteral("line 3");
}

void TestFirmware::loadIntelHexOverlaps()
{
    QFETCH(QByteArray, file);
    QFETCH(QString, firstLine);
    QFETCH(QString, secondLine);

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("overlap.hex"));
    verifyErrorImage(image, QStringLiteral("overlap.hex"), QStringLiteral("overlaps"));
    QVERIFY2(image.error.contains(firstLine), qPrintable(image.error));
    QVERIFY2(image.error.contains(secondLine), qPrintable(image.error));
}

void TestFirmware::loadIntelHexSegmentLimit()
{
    QList<QByteArray> records;
    records.reserve(4097);
    for (int i = 0; i < 4096; ++i)
        records.append(hexData(static_cast<quint16>(i * 2), QByteArray(1, static_cast<char>(i & 0xFF))));
    records.append(hexEof());

    const FirmwareImage atLimit = FirmwareLoader::loadData(hexFile(records), QStringLiteral("many.hex"));
    QVERIFY2(atLimit.isValid(), qPrintable(atLimit.error));
    QCOMPARE(atLimit.segments.size(), 4096);

    records.insert(records.size() - 1, hexData(8192, QByteArray(1, '\x5A')));
    const FirmwareImage overLimit = FirmwareLoader::loadData(hexFile(records), QStringLiteral("many.hex"));
    verifyErrorImage(overLimit, QStringLiteral("many.hex"), QStringLiteral("too many segments"));
}

// ---------------------------------------------------------------------------
// Motorola S-record
// ---------------------------------------------------------------------------

void TestFirmware::loadSRecordBasics_data()
{
    QTest::addColumn<QByteArray>("file");
    QTest::addColumn<qulonglong>("address");
    QTest::addColumn<QByteArray>("data");
    QTest::addColumn<bool>("hasEntryPoint");
    QTest::addColumn<qulonglong>("entryPoint");

    const QByteArray eight = QByteArray::fromHex("0102030405060708");
    const QByteArray four = QByteArray::fromHex("aabbccdd");

    QTest::newRow("s1-merged-with-s5-s9")
        << srecFile({srecHeader(), srecS1(0x1000, QByteArray::fromHex("01020304")),
                     srecS1(0x1004, QByteArray::fromHex("05060708")), srecS5(2), srecS9(0x1000)})
        << qulonglong(0x1000) << eight << true << qulonglong(0x1000);

    QTest::newRow("s2-with-s8")
        << srecFile({srecHeader(), srecS2(0x123456, four), srecS8(0x123456)})
        << qulonglong(0x123456) << four << true << qulonglong(0x123456);

    QTest::newRow("s3-with-s7")
        << srecFile({srecHeader(), srecS3(0x08000000, eight), srecS7(0x08000101)})
        << qulonglong(0x08000000) << eight << true << qulonglong(0x08000101);

    QTest::newRow("s1-entry-zero")
        << srecFile({srecHeader(), srecS1(0x0000, QByteArray::fromHex("00ff")), srecS9(0)})
        << qulonglong(0x0000) << QByteArray::fromHex("00ff") << true << qulonglong(0);

    QTest::newRow("s3-with-s6")
        << srecFile({srecHeader(), srecS3(0x1000, QByteArray::fromHex("0102")),
                     srecS3(0x1002, QByteArray::fromHex("0304")), srecS6(2), srecS7(0x1000)})
        << qulonglong(0x1000) << QByteArray::fromHex("01020304") << true << qulonglong(0x1000);

    QTest::newRow("no-s0-header")
        << srecFile({srecS1(0x2000, QByteArray::fromHex("55aa")), srecS9(0x2000)})
        << qulonglong(0x2000) << QByteArray::fromHex("55aa") << true << qulonglong(0x2000);
}

void TestFirmware::loadSRecordBasics()
{
    QFETCH(QByteArray, file);
    QFETCH(qulonglong, address);
    QFETCH(QByteArray, data);
    QFETCH(bool, hasEntryPoint);
    QFETCH(qulonglong, entryPoint);

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("firmware.srec"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.format, FirmwareFormat::SRecord);
    QCOMPARE(image.sourcePath, QStringLiteral("firmware.srec"));
    QCOMPARE(image.segments.size(), 1);
    QCOMPARE(image.segments.first().address, static_cast<quint64>(address));
    QCOMPARE(image.segments.first().data, data);
    QCOMPARE(image.payloadSize(), static_cast<quint64>(data.size()));
    QCOMPARE(image.hasEntryPoint, hasEntryPoint);
    QCOMPARE(image.entryPoint, static_cast<quint64>(entryPoint));
    QCOMPARE(image.sourceData, file);
    QCOMPARE(image.sha256, sha256(file));
    QCOMPARE(image.crc32, crc32(file));
}

void TestFirmware::loadSRecordEntryPoints_data()
{
    QTest::addColumn<QByteArray>("file");
    QTest::addColumn<qulonglong>("entryPoint");

    const QByteArray payload = QByteArray::fromHex("01020304");
    QTest::newRow("s7-32-bit")
        << srecFile({srecS1(0x1000, payload), srecS7(0xDEADBEEFULL)}) << qulonglong(0xDEADBEEFULL);
    QTest::newRow("s8-24-bit")
        << srecFile({srecS1(0x1000, payload), srecS8(0xABCDEFULL)}) << qulonglong(0xABCDEFULL);
    QTest::newRow("s9-16-bit")
        << srecFile({srecS1(0x1000, payload), srecS9(0x1234)}) << qulonglong(0x1234);
    QTest::newRow("s9-zero")
        << srecFile({srecS1(0x1000, payload), srecS9(0)}) << qulonglong(0);
    QTest::newRow("s7-zero")
        << srecFile({srecS1(0x1000, payload), srecS7(0)}) << qulonglong(0);
}

void TestFirmware::loadSRecordEntryPoints()
{
    QFETCH(QByteArray, file);
    QFETCH(qulonglong, entryPoint);

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("entry.srec"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QVERIFY(image.hasEntryPoint);
    QCOMPARE(image.entryPoint, static_cast<quint64>(entryPoint));
}

void TestFirmware::loadSRecordOutOfOrderAndMerge()
{
    const QByteArray file = srecFile({
        srecHeader("reordered"),
        srecS1(0x0200, QByteArray::fromHex("cc")),
        srecS1(0x0104, QByteArray::fromHex("aabb")),
        srecS1(0x0100, QByteArray::fromHex("11223344")),
        srecS5(3),
        srecS9(0x0100),
    });

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("reordered.srec"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.segments.size(), 2);
    QCOMPARE(image.segments.at(0).address, quint64(0x0100));
    QCOMPARE(image.segments.at(0).data, QByteArray::fromHex("11223344aabb"));
    QCOMPARE(image.segments.at(1).address, quint64(0x0200));
    QCOMPARE(image.segments.at(1).data, QByteArray::fromHex("cc"));
    QCOMPARE(image.payloadSize(), quint64(7));

    // S3 records are sorted and merged the same way, with S6 counting them.
    const QByteArray wide = srecFile({
        srecS3(0x08000004, QByteArray::fromHex("5566")),
        srecS3(0x08000000, QByteArray::fromHex("11223344")),
        srecS6(2),
        srecS7(0x08000000),
    });
    const FirmwareImage wideImage = FirmwareLoader::loadData(wide, QStringLiteral("wide.srec"));
    QVERIFY2(wideImage.isValid(), qPrintable(wideImage.error));
    QCOMPARE(wideImage.segments.size(), 1);
    QCOMPARE(wideImage.segments.first().address, quint64(0x08000000));
    QCOMPARE(wideImage.segments.first().data, QByteArray::fromHex("112233445566"));
}

void TestFirmware::loadSRecordErrors_data()
{
    QTest::addColumn<QByteArray>("file");
    QTest::addColumn<QString>("expected");

    const QByteArray payload = QByteArray::fromHex("01020304");
    const QByteArray validS1 = srecS1(0x1000, payload);

    QTest::newRow("empty") << QByteArray() << QStringLiteral("Motorola S-record file is empty");
    QTest::newRow("missing-termination")
        << srecFile({srecS1(0x1000, payload)}) << QStringLiteral("missing a termination record");
    QTest::newRow("no-data-records")
        << srecFile({srecHeader(), srecS9(0x1000)}) << QStringLiteral("no data records");
    QTest::newRow("bad-checksum")
        << srecFile({flipLastChecksumDigit(srecS1(0x1000, payload)), srecS9(0x1000)})
        << QStringLiteral("checksum mismatch");
    QTest::newRow("no-leading-s") << QByteArray("hello world\n") << QStringLiteral("start with 'S'");
    QTest::newRow("unsupported-s4")
        << srecFile({srecRecord('4', 0, 2), srecS1(0x1000, payload), srecS9(0x1000)})
        << QStringLiteral("unsupported S-record type");
    QTest::newRow("unsupported-sx")
        << srecFile({QByteArray("SX030000FC"), srecS1(0x1000, payload), srecS9(0x1000)})
        << QStringLiteral("unsupported S-record type");
    QTest::newRow("invalid-hex-digit") << srecFile({QByteArray("S1051000GG01020304C8"), srecS9(0x1000)})
                                       << QStringLiteral("hexadecimal");
    QTest::newRow("odd-hex-digits") << srecFile({validS1.left(validS1.size() - 1), srecS9(0x1000)})
                                    << QStringLiteral("odd number");
    QTest::newRow("truncated-record") << srecFile({validS1.left(validS1.size() - 2), srecS9(0x1000)})
                                      << QStringLiteral("truncated");
    QTest::newRow("record-too-long") << srecFile({validS1 + "00", srecS9(0x1000)})
                                     << QStringLiteral("does not match the record length");
    QTest::newRow("count-too-small") << srecFile({QByteArray("S1020000"), srecS9(0x1000)})
                                     << QStringLiteral("too small");
    QTest::newRow("zero-data-record") << srecFile({QByteArray("S1030000FC"), srecS9(0x1000)})
                                      << QStringLiteral("no data bytes");
    QTest::newRow("s9-with-data")
        << srecFile({srecS1(0x1000, payload), srecRecord('9', 0, 2, QByteArray(1, '\0'))})
        << QStringLiteral("S9 record must have a byte count of 3");
    QTest::newRow("s5-with-data")
        << srecFile({srecS1(0x1000, payload), srecRecord('5', 0, 2, QByteArray(1, '\0')), srecS9(0x1000)})
        << QStringLiteral("S5 record must have a byte count of 3");
    QTest::newRow("s5-count-mismatch")
        << srecFile({srecS1(0x1000, payload), srecS1(0x1010, payload), srecS5(1), srecS9(0x1000)})
        << QStringLiteral("declares 1 data records");
    QTest::newRow("s6-count-mismatch")
        << srecFile({srecS2(0x1000, payload), srecS2(0x1010, payload), srecS6(3), srecS8(0x1000)})
        << QStringLiteral("declares 3 data records");
    QTest::newRow("record-after-termination")
        << srecFile({srecS1(0x1000, payload), srecS9(0x1000), srecS1(0x1010, payload)})
        << QStringLiteral("after the termination record");
    QTest::newRow("s5-after-termination")
        << srecFile({srecS1(0x1000, payload), srecS9(0x1000), srecS5(1)})
        << QStringLiteral("after the termination record");
    QTest::newRow("line-number-reported")
        << srecFile({QByteArray(), flipLastChecksumDigit(srecS1(0x1000, payload)), srecS9(0x1000)})
        << QStringLiteral("Line 2");
    QTest::newRow("truncated-header-line") << srecFile({QByteArray("S1"), srecS9(0x1000)})
                                           << QStringLiteral("truncated");
    QTest::newRow("s0-count-too-small") << srecFile({QByteArray("S0020000"), srecS1(0x1000, payload), srecS9(0x1000)})
                                        << QStringLiteral("too small");
}

void TestFirmware::loadSRecordErrors()
{
    QFETCH(QByteArray, file);
    QFETCH(QString, expected);

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("broken.srec"));
    verifyErrorImage(image, QStringLiteral("broken.srec"), expected);
}

void TestFirmware::loadSRecordOverlaps_data()
{
    QTest::addColumn<QByteArray>("file");
    QTest::addColumn<QString>("firstLine");
    QTest::addColumn<QString>("secondLine");

    QTest::newRow("duplicate-record")
        << srecFile({srecS1(0x1000, QByteArray::fromHex("01020304")),
                     srecS1(0x1000, QByteArray::fromHex("01020304")), srecS9(0x1000)})
        << QStringLiteral("line 1") << QStringLiteral("line 2");
    QTest::newRow("partial-overlap")
        << srecFile({srecS1(0x1000, QByteArray::fromHex("01020304")),
                     srecS1(0x1002, QByteArray::fromHex("05060708")), srecS9(0x1000)})
        << QStringLiteral("line 1") << QStringLiteral("line 2");
    QTest::newRow("out-of-order-overlap")
        << srecFile({srecS1(0x1004, QByteArray::fromHex("01020304")),
                     srecS1(0x1000, QByteArray::fromHex("1122334455667788")), srecS9(0x1000)})
        << QStringLiteral("line 2") << QStringLiteral("line 1");
}

void TestFirmware::loadSRecordOverlaps()
{
    QFETCH(QByteArray, file);
    QFETCH(QString, firstLine);
    QFETCH(QString, secondLine);

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("overlap.srec"));
    verifyErrorImage(image, QStringLiteral("overlap.srec"), QStringLiteral("overlaps"));
    QVERIFY2(image.error.contains(firstLine), qPrintable(image.error));
    QVERIFY2(image.error.contains(secondLine), qPrintable(image.error));
}

void TestFirmware::loadSRecordAddressRanges_data()
{
    QTest::addColumn<QByteArray>("file");
    QTest::addColumn<bool>("valid");
    QTest::addColumn<qulonglong>("expectedEnd");
    QTest::addColumn<QString>("expectedError");

    QTest::newRow("s1-crosses-16-bit")
        << srecFile({srecS1(0xFFF0, patternBytes(32)), srecS9(0)}) << false << qulonglong(0)
        << QStringLiteral("address range of S1 records");
    QTest::newRow("s1-exact-16-bit")
        << srecFile({srecS1(0xFFF0, patternBytes(16)), srecS9(0)}) << true << qulonglong(0x10000)
        << QString();
    QTest::newRow("s2-crosses-24-bit")
        << srecFile({srecS2(0xFFFFF0, patternBytes(32)), srecS8(0)}) << false << qulonglong(0)
        << QStringLiteral("address range of S2 records");
    QTest::newRow("s2-exact-24-bit")
        << srecFile({srecS2(0xFFFFF0, patternBytes(16)), srecS8(0)}) << true << qulonglong(0x1000000)
        << QString();
    QTest::newRow("s3-crosses-32-bit")
        << srecFile({srecS3(0xFFFFFFF0ULL, patternBytes(32)), srecS7(0)}) << false << qulonglong(0)
        << QStringLiteral("address range of S3 records");
    QTest::newRow("s3-exact-32-bit")
        << srecFile({srecS3(0xFFFFFFF0ULL, patternBytes(16)), srecS7(0)}) << true << qulonglong(0x100000000ULL)
        << QString();
}

void TestFirmware::loadSRecordAddressRanges()
{
    QFETCH(QByteArray, file);
    QFETCH(bool, valid);
    QFETCH(qulonglong, expectedEnd);
    QFETCH(QString, expectedError);

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("range.srec"));
    if (!valid) {
        verifyErrorImage(image, QStringLiteral("range.srec"), expectedError);
        return;
    }
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.segments.size(), 1);
    QCOMPARE(image.segments.first().endAddress(), static_cast<quint64>(expectedEnd));
    QCOMPARE(image.maxAddress(), static_cast<quint64>(expectedEnd));
}

// ---------------------------------------------------------------------------
// UF2
// ---------------------------------------------------------------------------

void TestFirmware::loadUf2FamilyBlocksOutOfOrder()
{
    const QByteArray data0 = patternBytes(256, 1);
    const QByteArray data1 = patternBytes(256, 2);
    const QByteArray data2 = patternBytes(128, 3);
    const quint32 family = 0xE48BFF56u;
    const QByteArray file = makeUf2File({
        makeUf2Block(1, 3, 0x10000100, data1, 0x2000, family),
        makeUf2Block(2, 3, 0x10000200, data2, 0x2000, family),
        makeUf2Block(0, 3, 0x10000000, data0, 0x2000, family),
    });

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("blinky.uf2"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.format, FirmwareFormat::Uf2);
    QCOMPARE(image.sourcePath, QStringLiteral("blinky.uf2"));
    QCOMPARE(image.segments.size(), 1);
    QCOMPARE(image.segments.first().address, quint64(0x10000000));
    QCOMPARE(image.segments.first().data, data0 + data1 + data2);
    QCOMPARE(image.payloadSize(), quint64(640));
    QCOMPARE(image.minAddress(), quint64(0x10000000));
    QCOMPARE(image.maxAddress(), quint64(0x10000280));
    QVERIFY(!image.hasEntryPoint);
    QCOMPARE(image.entryPoint, quint64(0));
    QCOMPARE(image.sourceData, file);
    QCOMPARE(image.sha256, sha256(file));
    QCOMPARE(image.crc32, crc32(file));
}

void TestFirmware::loadUf2NonFamilyBlocksSorted()
{
    const QByteArray dataLow = patternBytes(64, 4);
    const QByteArray dataMid = patternBytes(32, 5);
    const QByteArray dataHigh = patternBytes(16, 6);
    const QByteArray file = makeUf2File({
        makeUf2Block(2, 3, 0x3000, dataHigh, 0, 1536),
        makeUf2Block(0, 3, 0x1000, dataLow, 0, 1536),
        makeUf2Block(1, 3, 0x2000, dataMid, 0, 1536),
    });

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("sorted.uf2"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.format, FirmwareFormat::Uf2);
    QCOMPARE(image.segments.size(), 3);
    QCOMPARE(image.segments.at(0).address, quint64(0x1000));
    QCOMPARE(image.segments.at(0).data, dataLow);
    QCOMPARE(image.segments.at(1).address, quint64(0x2000));
    QCOMPARE(image.segments.at(1).data, dataMid);
    QCOMPARE(image.segments.at(2).address, quint64(0x3000));
    QCOMPARE(image.segments.at(2).data, dataHigh);
    QCOMPARE(image.payloadSize(), quint64(112));
    QCOMPARE(image.sourceData, file);
}

void TestFirmware::loadUf2SkipsNonMainFlashBlocks()
{
    const QByteArray first = patternBytes(256, 7);
    const QByteArray second = patternBytes(256, 8);
    const QByteArray file = makeUf2File({
        makeUf2Block(1, 4, 0xFFFFFFF0u, patternBytes(32, 9), 0x00000001u), // not main flash
        makeUf2Block(0, 4, 0x1000, first, 0),
        makeUf2Block(3, 4, 0x0000, patternBytes(16, 10), 0x00002001u), // family + not main flash
        makeUf2Block(2, 4, 0x1100, second, 0),
    });

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("mixed.uf2"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.format, FirmwareFormat::Uf2);
    QCOMPARE(image.segments.size(), 1);
    QCOMPARE(image.segments.first().address, quint64(0x1000));
    QCOMPARE(image.segments.first().data, first + second);
    QCOMPARE(image.payloadSize(), quint64(512));
    // The original bytes, including skipped blocks and padding, stay untouched.
    QCOMPARE(image.sourceData, file);
    QCOMPARE(image.sourceData.size(), qsizetype(4 * 512));
    QCOMPARE(image.sha256, sha256(file));
    QCOMPARE(image.crc32, crc32(file));
}

void TestFirmware::loadUf2NoMainFlashRejected()
{
    const QByteArray onlySkipped = makeUf2File({
        makeUf2Block(0, 2, 0x1000, patternBytes(64, 1), 0x00000001u),
        makeUf2Block(1, 2, 0x2000, patternBytes(64, 2), 0x00000001u),
    });
    const FirmwareImage skippedImage = FirmwareLoader::loadData(onlySkipped, QStringLiteral("skipped.uf2"));
    verifyErrorImage(skippedImage, QStringLiteral("skipped.uf2"), QStringLiteral("no main-flash data blocks"));

    const QByteArray zeroPayload = makeUf2File({makeUf2Block(0, 1, 0x1000, QByteArray(), 0)});
    const FirmwareImage zeroImage = FirmwareLoader::loadData(zeroPayload, QStringLiteral("zero.uf2"));
    verifyErrorImage(zeroImage, QStringLiteral("zero.uf2"), QStringLiteral("no main-flash data blocks"));
}

void TestFirmware::loadUf2TopOfAddressSpace()
{
    // A block ending exactly at 2^32 is the last valid address in the 32-bit
    // target space.
    const QByteArray payload = patternBytes(256, 12);
    const QByteArray file = makeUf2File({makeUf2MainBlock(0, 1, 0xFFFFFF00u, payload)});
    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("top.uf2"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.segments.size(), 1);
    QCOMPARE(image.segments.first().address, quint64(0xFFFFFF00));
    QCOMPARE(image.segments.first().data, payload);
    QCOMPARE(image.segments.first().endAddress(), quint64(0x100000000ULL));
    QCOMPARE(image.maxAddress(), quint64(0x100000000ULL));
}

void TestFirmware::loadUf2Errors_data()
{
    QTest::addColumn<QByteArray>("contents");
    QTest::addColumn<QString>("expected");

    const QByteArray payload = patternBytes(64, 11);
    const QByteArray oneBlock = makeUf2File({makeUf2MainBlock(0, 1, 0x1000, payload)});
    const QByteArray twoBlocks = makeUf2File({
        makeUf2MainBlock(0, 2, 0x1000, payload),
        makeUf2MainBlock(1, 2, 0x1100, payload),
    });
    const QByteArray threeBlocks = makeUf2File({
        makeUf2MainBlock(0, 3, 0x1000, payload),
        makeUf2MainBlock(1, 3, 0x1100, payload),
        makeUf2MainBlock(2, 3, 0x1200, payload),
    });

    QTest::newRow("empty") << QByteArray() << QStringLiteral("UF2 file is empty");
    QTest::newRow("truncated-not-multiple") << twoBlocks.left(700) << QStringLiteral("multiple of 512");
    QTest::newRow("garbage-small") << QByteArray("hello") << QStringLiteral("multiple of 512");

    QByteArray badStart0 = oneBlock;
    badStart0[0] = 'X';
    QTest::newRow("bad-start-magic-0") << badStart0 << QStringLiteral("start magic");

    QByteArray badStart1 = oneBlock;
    badStart1[4] = 'X';
    QTest::newRow("bad-start-magic-1") << badStart1 << QStringLiteral("start magic");

    QByteArray badEnd = oneBlock;
    badEnd[508] = 'X';
    QTest::newRow("bad-end-magic") << badEnd << QStringLiteral("end magic");

    QTest::newRow("zero-block") << QByteArray(512, '\0') << QStringLiteral("start magic");

    QTest::newRow("payload-too-large")
        << makeUf2File({makeUf2Block(0, 1, 0x1000, patternBytes(257, 1))})
        << QStringLiteral("invalid payload size");
    QTest::newRow("zero-num-blocks")
        << makeUf2File({makeUf2Block(0, 0, 0x1000, payload)}) << QStringLiteral("zero total blocks");
    QTest::newRow("block-number-out-of-range")
        << makeUf2File({makeUf2Block(2, 2, 0x1000, payload)}) << QStringLiteral("outside the declared block count");
    QTest::newRow("inconsistent-num-blocks")
        << makeUf2File({makeUf2Block(0, 2, 0x1000, payload), makeUf2Block(1, 3, 0x1100, payload)})
        << QStringLiteral("declares 3 total blocks");
    QTest::newRow("duplicate-block-number")
        << makeUf2File({makeUf2Block(0, 2, 0x1000, payload), makeUf2Block(0, 2, 0x1100, payload)})
        << QStringLiteral("repeats block number");
    QTest::newRow("declared-count-too-high") << threeBlocks.left(2 * 512) << QStringLiteral("contains 2 blocks");
    QTest::newRow("extra-block")
        << twoBlocks + makeUf2Block(2, 2, 0x1200, payload) << QStringLiteral("outside the declared block count");
    QTest::newRow("target-overflow")
        << makeUf2File({makeUf2Block(0, 1, 0xFFFFFFF0u, patternBytes(32, 1))})
        << QStringLiteral("32-bit address space");
    QTest::newRow("target-overflow-by-one")
        << makeUf2File({makeUf2Block(0, 1, 0xFFFFFF01u, patternBytes(256, 1))})
        << QStringLiteral("32-bit address space");
    QTest::newRow("non-main-invalid-block-number")
        << makeUf2File({makeUf2Block(5, 2, 0x1000, payload, 0x00000001u)})
        << QStringLiteral("outside the declared block count");
    QTest::newRow("non-main-payload-too-large")
        << makeUf2File({makeUf2Block(0, 1, 0x1000, patternBytes(300, 1), 0x00000001u)})
        << QStringLiteral("invalid payload size");
}

void TestFirmware::loadUf2Errors()
{
    QFETCH(QByteArray, contents);
    QFETCH(QString, expected);

    const FirmwareImage image = FirmwareLoader::loadData(contents, QStringLiteral("broken.uf2"));
    verifyErrorImage(image, QStringLiteral("broken.uf2"), expected);
}

void TestFirmware::loadUf2Overlaps_data()
{
    QTest::addColumn<QByteArray>("file");
    QTest::addColumn<QString>("firstBlock");
    QTest::addColumn<QString>("secondBlock");

    QTest::newRow("partial-overlap")
        << makeUf2File({makeUf2MainBlock(0, 2, 0x1000, patternBytes(256, 1)),
                        makeUf2MainBlock(1, 2, 0x1080, patternBytes(256, 2))})
        << QStringLiteral("block 0") << QStringLiteral("block 1");
    QTest::newRow("duplicate-target")
        << makeUf2File({makeUf2MainBlock(0, 2, 0x1000, patternBytes(32, 1)),
                        makeUf2MainBlock(1, 2, 0x1000, patternBytes(32, 2))})
        << QStringLiteral("block 0") << QStringLiteral("block 1");
    QTest::newRow("out-of-order-overlap")
        << makeUf2File({makeUf2MainBlock(1, 2, 0x2080, patternBytes(256, 2)),
                        makeUf2MainBlock(0, 2, 0x2000, patternBytes(256, 1))})
        << QStringLiteral("block 0") << QStringLiteral("block 1");
}

void TestFirmware::loadUf2Overlaps()
{
    QFETCH(QByteArray, file);
    QFETCH(QString, firstBlock);
    QFETCH(QString, secondBlock);

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("overlap.uf2"));
    verifyErrorImage(image, QStringLiteral("overlap.uf2"), QStringLiteral("overlaps"));
    QVERIFY2(image.error.contains(firstBlock), qPrintable(image.error));
    QVERIFY2(image.error.contains(secondBlock), qPrintable(image.error));
}

// ---------------------------------------------------------------------------
// ELF
// ---------------------------------------------------------------------------

void TestFirmware::loadElfValid_data()
{
    QTest::addColumn<bool>("is64");
    QTest::addColumn<bool>("bigEndian");

    QTest::newRow("elf32-le") << false << false;
    QTest::newRow("elf32-be") << false << true;
    QTest::newRow("elf64-le") << true << false;
    QTest::newRow("elf64-be") << true << true;
}

void TestFirmware::loadElfValid()
{
    QFETCH(bool, is64);
    QFETCH(bool, bigEndian);

    const quint64 base = 0x08000000ULL;
    const QByteArray first = patternBytes(16, 10);
    const QByteArray second = patternBytes(8, 20);
    const QList<ElfSegmentSpec> segments = {
        {base, base, first, 0, PtLoad, 5, true},
        {base + 0x20, base + 0x20, second, 0, PtLoad, 5, true},
    };
    const BuiltElf built = buildElf(is64, bigEndian, EtExecutable, base + 0x101, segments);

    const FirmwareImage image = FirmwareLoader::loadData(built.bytes, QStringLiteral("firmware.elf"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.format, FirmwareFormat::Elf);
    QCOMPARE(image.sourcePath, QStringLiteral("firmware.elf"));
    QCOMPARE(image.segments.size(), 2);
    QCOMPARE(image.segments.at(0).address, base);
    QCOMPARE(image.segments.at(0).data, first);
    QCOMPARE(image.segments.at(1).address, base + 0x20);
    QCOMPARE(image.segments.at(1).data, second);
    QCOMPARE(image.payloadSize(), quint64(24));
    QCOMPARE(image.minAddress(), base);
    QCOMPARE(image.maxAddress(), base + 0x28);
    QVERIFY(image.hasEntryPoint);
    QCOMPARE(image.entryPoint, base + 0x101);
    QCOMPARE(image.sourceData, built.bytes);
    QCOMPARE(image.sha256, sha256(built.bytes));
    QCOMPARE(image.crc32, crc32(built.bytes));
}

void TestFirmware::loadElfAddressSelection_data()
{
    QTest::addColumn<bool>("is64");
    QTest::addColumn<bool>("bigEndian");
    QTest::addColumn<int>("fileType");
    QTest::addColumn<qulonglong>("vaddr");
    QTest::addColumn<qulonglong>("paddr");
    QTest::addColumn<qulonglong>("expectedAddress");

    QTest::newRow("exec-uses-paddr-32")
        << false << false << int(EtExecutable) << qulonglong(0x20000000) << qulonglong(0x08000000)
        << qulonglong(0x08000000);
    QTest::newRow("exec-uses-paddr-64")
        << true << false << int(EtExecutable) << qulonglong(0x20000000) << qulonglong(0x08000000)
        << qulonglong(0x08000000);
    QTest::newRow("exec-uses-paddr-be-64")
        << true << true << int(EtExecutable) << qulonglong(0x20000000) << qulonglong(0x08000000)
        << qulonglong(0x08000000);
    QTest::newRow("exec-falls-back-to-vaddr-32")
        << false << false << int(EtExecutable) << qulonglong(0x08000000) << qulonglong(0) << qulonglong(0x08000000);
    QTest::newRow("exec-falls-back-to-vaddr-64")
        << true << false << int(EtExecutable) << qulonglong(0x08000000) << qulonglong(0) << qulonglong(0x08000000);
    QTest::newRow("dyn-uses-vaddr-32")
        << false << false << int(EtSharedObject) << qulonglong(0x00001000) << qulonglong(0x08000000)
        << qulonglong(0x00001000);
    QTest::newRow("dyn-uses-vaddr-64")
        << true << false << int(EtSharedObject) << qulonglong(0x00001000) << qulonglong(0x08000000)
        << qulonglong(0x00001000);
    QTest::newRow("dyn-zero-vaddr-be-32")
        << false << true << int(EtSharedObject) << qulonglong(0) << qulonglong(0x08000000) << qulonglong(0);
}

void TestFirmware::loadElfAddressSelection()
{
    QFETCH(bool, is64);
    QFETCH(bool, bigEndian);
    QFETCH(int, fileType);
    QFETCH(qulonglong, vaddr);
    QFETCH(qulonglong, paddr);
    QFETCH(qulonglong, expectedAddress);

    const QList<ElfSegmentSpec> segments = {
        {static_cast<quint64>(vaddr), static_cast<quint64>(paddr), patternBytes(8, 3), 0, PtLoad, 5, true},
    };
    const BuiltElf built = buildElf(is64, bigEndian, static_cast<quint16>(fileType), 0x1000ULL, segments);
    const FirmwareImage image = FirmwareLoader::loadData(built.bytes, QStringLiteral("firmware.elf"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.segments.size(), 1);
    QCOMPARE(image.segments.first().address, static_cast<quint64>(expectedAddress));
    QCOMPARE(image.entryPoint, quint64(0x1000));
    QVERIFY(image.hasEntryPoint);
}

void TestFirmware::loadElfEntryPoint_data()
{
    QTest::addColumn<bool>("is64");
    QTest::addColumn<bool>("bigEndian");
    QTest::addColumn<qulonglong>("entry");
    QTest::addColumn<bool>("hasEntryPoint");

    QTest::newRow("zero-32") << false << false << qulonglong(0) << false;
    QTest::newRow("zero-64") << true << false << qulonglong(0) << false;
    QTest::newRow("entry-32") << false << false << qulonglong(0x08000101) << true;
    QTest::newRow("entry-64") << true << false << qulonglong(0x08000101) << true;
    QTest::newRow("entry-be-64") << true << true << qulonglong(0x08000101) << true;
}

void TestFirmware::loadElfEntryPoint()
{
    QFETCH(bool, is64);
    QFETCH(bool, bigEndian);
    QFETCH(qulonglong, entry);
    QFETCH(bool, hasEntryPoint);

    const QList<ElfSegmentSpec> segments = {
        {0x08000000ULL, 0x08000000ULL, patternBytes(8, 3), 0, PtLoad, 5, true},
    };
    const BuiltElf built = buildElf(is64, bigEndian, EtExecutable, static_cast<quint64>(entry), segments);
    const FirmwareImage image = FirmwareLoader::loadData(built.bytes, QStringLiteral("firmware.elf"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.hasEntryPoint, hasEntryPoint);
    QCOMPARE(image.entryPoint, static_cast<quint64>(entry));
}

void TestFirmware::loadElfBssAndNonLoadSegments()
{
    const QByteArray payload = patternBytes(12, 5);
    const QList<ElfSegmentSpec> segments = {
        {0x00000000ULL, 0x00000000ULL, patternBytes(8, 1), 0, PtNote, 4, true},
        {0x20000000ULL, 0x20000000ULL, payload, 0x100, PtLoad, 6, true},
        {0x20001000ULL, 0x20001000ULL, QByteArray(), 0x200, PtLoad, 6, false},
    };
    const BuiltElf built = buildElf(false, false, EtExecutable, 0x20000001ULL, segments);

    const FirmwareImage image = FirmwareLoader::loadData(built.bytes, QStringLiteral("bss.elf"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.segments.size(), 1);
    QCOMPARE(image.segments.first().address, quint64(0x20000000));
    QCOMPARE(image.segments.first().data, payload);
    QCOMPARE(image.payloadSize(), static_cast<quint64>(payload.size()));
    QCOMPARE(image.minAddress(), quint64(0x20000000));
    QCOMPARE(image.maxAddress(), quint64(0x20000000 + payload.size()));
    // The non-loadable note and BSS bytes are still part of the original file.
    QCOMPARE(image.sourceData, built.bytes);
    QCOMPARE(image.sourceData.size(), built.bytes.size());
}

void TestFirmware::loadElfOutOfOrderAndMerge()
{
    const QList<ElfSegmentSpec> segments = {
        {0x08000010ULL, 0x08000010ULL, QByteArray::fromHex("ccdd"), 0, PtLoad, 5, true},
        {0x08000004ULL, 0x08000004ULL, QByteArray::fromHex("aabb"), 0, PtLoad, 5, true},
        {0x08000000ULL, 0x08000000ULL, QByteArray::fromHex("11223344"), 0, PtLoad, 5, true},
        {0x08000006ULL, 0x08000006ULL, QByteArray::fromHex("5566"), 0, PtLoad, 5, true},
    };
    const BuiltElf built = buildElf(false, false, EtExecutable, 0, segments);

    const FirmwareImage image = FirmwareLoader::loadData(built.bytes, QStringLiteral("merge.elf"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.segments.size(), 2);
    QCOMPARE(image.segments.at(0).address, quint64(0x08000000));
    QCOMPARE(image.segments.at(0).data, QByteArray::fromHex("11223344aabb5566"));
    QCOMPARE(image.segments.at(1).address, quint64(0x08000010));
    QCOMPARE(image.segments.at(1).data, QByteArray::fromHex("ccdd"));
    QCOMPARE(image.payloadSize(), quint64(10));
    QVERIFY(!image.hasEntryPoint);
}

void TestFirmware::loadElfErrors_data()
{
    QTest::addColumn<QByteArray>("file");
    QTest::addColumn<QString>("expected");

    struct Row {
        const char* name;
        ElfDefect defect;
        const char* expected;
    };
    const Row rows[] = {
        {"bad-magic", ElfDefect::BadMagic, "magic"},
        {"bad-class", ElfDefect::BadClass, "unsupported class"},
        {"bad-data-encoding", ElfDefect::BadDataEncoding, "data encoding"},
        {"bad-ident-version", ElfDefect::BadIdentVersion, "identification version"},
        {"bad-header-version", ElfDefect::BadHeaderVersion, "ELF version"},
        {"small-header-size", ElfDefect::SmallHeaderSize, "header size"},
        {"header-size-beyond-file", ElfDefect::HeaderSizeBeyondFile, "header extends beyond"},
        {"relocatable-object", ElfDefect::RelocatableObject, "relocatable"},
        {"core-dump", ElfDefect::CoreDump, "core dump"},
        {"unknown-type", ElfDefect::UnknownType, "unsupported type"},
        {"no-program-headers", ElfDefect::NoProgramHeaders, "no program headers"},
        {"too-many-program-headers", ElfDefect::TooManyProgramHeaders, "too many program headers"},
        {"bad-phentsize", ElfDefect::BadProgramHeaderEntrySize, "program header entry size"},
        {"phoff-zero", ElfDefect::ProgramHeaderOffsetZero, "program header table offset"},
        {"phoff-beyond-file", ElfDefect::ProgramHeaderOffsetBeyondFile, "program header table offset"},
        {"phdr-table-beyond-file", ElfDefect::ProgramHeaderTableBeyondFile, "program header table extends"},
        {"program-range-beyond-file", ElfDefect::ProgramRangeBeyondFile, "file range"},
        {"program-size-huge", ElfDefect::ProgramSizeHuge, "file range"},
        {"program-address-overflow-32", ElfDefect::ProgramAddressOverflow32, "32-bit address space"},
        {"program-address-overflow-64", ElfDefect::ProgramAddressOverflow64, "64-bit address space"},
        {"no-load-segments", ElfDefect::NoLoadSegments, "no loadable data segments"},
        {"only-bss-segments", ElfDefect::OnlyBssSegments, "no loadable data segments"},
        {"overlapping-load-segments", ElfDefect::OverlappingLoadSegments, "overlaps"},
    };
    for (const Row& row : rows)
        QTest::newRow(row.name) << makeDefectiveElf(row.defect) << QString::fromLatin1(row.expected);
}

void TestFirmware::loadElfErrors()
{
    QFETCH(QByteArray, file);
    QFETCH(QString, expected);

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("broken.elf"));
    verifyErrorImage(image, QStringLiteral("broken.elf"), expected);
}

void TestFirmware::loadElfOverlap()
{
    const QList<ElfSegmentSpec> segments = {
        {0x1000, 0x1000, patternBytes(8, 1), 0, PtLoad, 5, true},
        {0x1004, 0x1004, patternBytes(8, 2), 0, PtLoad, 5, true},
    };
    const BuiltElf built = buildElf(false, false, EtExecutable, 0, segments);
    const FirmwareImage image = FirmwareLoader::loadData(built.bytes, QStringLiteral("overlap.elf"));
    verifyErrorImage(image, QStringLiteral("overlap.elf"), QStringLiteral("overlaps"));
    QVERIFY2(image.error.contains(QStringLiteral("PT_LOAD segment 0")), qPrintable(image.error));
    QVERIFY2(image.error.contains(QStringLiteral("PT_LOAD segment 1")), qPrintable(image.error));
}

void TestFirmware::loadElfAddressOverflow_data()
{
    QTest::addColumn<bool>("is64");
    QTest::addColumn<qulonglong>("address");
    QTest::addColumn<QString>("expected");

    QTest::newRow("elf32")
        << false << qulonglong(0xFFFFFFF8) << QStringLiteral("32-bit address space");
    QTest::newRow("elf64")
        << true << qulonglong(std::numeric_limits<quint64>::max() - 4) << QStringLiteral("64-bit address space");
}

void TestFirmware::loadElfAddressOverflow()
{
    QFETCH(bool, is64);
    QFETCH(qulonglong, address);
    QFETCH(QString, expected);

    const quint64 target = static_cast<quint64>(address);
    const QList<ElfSegmentSpec> segments = {
        {target, target, patternBytes(16, 1), 0, PtLoad, 5, true},
    };
    const BuiltElf built = buildElf(is64, false, EtExecutable, 0, segments);
    const FirmwareImage image = FirmwareLoader::loadData(built.bytes, QStringLiteral("overflow.elf"));
    verifyErrorImage(image, QStringLiteral("overflow.elf"), expected);
}

void TestFirmware::loadElfTruncated_data()
{
    QTest::addColumn<QByteArray>("file");
    QTest::addColumn<QString>("expected");

    const QList<ElfSegmentSpec> segments = {
        {0x08000000ULL, 0x08000000ULL, patternBytes(16, 1), 0, PtLoad, 5, true},
    };
    const BuiltElf built = buildElf(false, false, EtExecutable, 0x08000101ULL, segments);
    const QByteArray& whole = built.bytes;

    QTest::newRow("empty") << QByteArray() << QStringLiteral("ELF file is empty");
    QTest::newRow("magic-prefix-only") << QByteArray("\x7f" "EL", 3) << QStringLiteral("truncated");
    QTest::newRow("magic-only") << QByteArray("\x7f" "ELF", 4) << QStringLiteral("truncated");
    QTest::newRow("ident-partial") << whole.left(15) << QStringLiteral("truncated");
    QTest::newRow("short-header") << whole.left(40) << QStringLiteral("truncated");
    QTest::newRow("header-only") << whole.left(52) << QStringLiteral("program header table extends");
    QTest::newRow("phdr-partial") << whole.left(52 + 20) << QStringLiteral("program header table extends");
    QTest::newRow("payload-partial") << whole.left(52 + 32 + 8) << QStringLiteral("file range");
    QTest::newRow("payload-short-by-one") << whole.left(whole.size() - 1) << QStringLiteral("file range");
    QTest::newRow("not-elf-text") << QByteArray("this is definitely not an elf file") << QStringLiteral("magic");
    QTest::newRow("not-elf-short") << QByteArray("hello") << QStringLiteral("magic");
}

void TestFirmware::loadElfTruncated()
{
    QFETCH(QByteArray, file);
    QFETCH(QString, expected);

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("broken.elf"));
    verifyErrorImage(image, QStringLiteral("broken.elf"), expected);
}

void TestFirmware::loadElfSectionValidation_data()
{
    QTest::addColumn<QByteArray>("file");
    QTest::addColumn<QString>("expectedError");

    struct Row {
        const char* name;
        ElfSectionCase sectionCase;
    };
    const Row rows[] = {
        {"valid-sections", ElfSectionCase::ValidSections},
        {"nobits-beyond-file", ElfSectionCase::NobitsBeyondFile},
        {"section-beyond-file", ElfSectionCase::SectionBeyondFile},
        {"table-beyond-file", ElfSectionCase::TableBeyondFile},
        {"invalid-table-offset", ElfSectionCase::InvalidTableOffset},
        {"invalid-entry-size", ElfSectionCase::InvalidEntrySize},
        {"count-without-table", ElfSectionCase::CountWithoutTable},
        {"too-many-sections", ElfSectionCase::TooManySections},
        {"table-offset-beyond-file", ElfSectionCase::TableOffsetBeyondFile},
        {"valid-extended-count", ElfSectionCase::ValidExtendedCount},
    };
    for (const Row& row : rows) {
        QString expected;
        const QByteArray file = makeElfSectionCase(row.sectionCase, &expected);
        QTest::newRow(row.name) << file << expected;
    }
}

void TestFirmware::loadElfSectionValidation()
{
    QFETCH(QByteArray, file);
    QFETCH(QString, expectedError);

    const FirmwareImage image = FirmwareLoader::loadData(file, QStringLiteral("sections.elf"));
    if (expectedError.isEmpty()) {
        QVERIFY2(image.isValid(), qPrintable(image.error));
        QCOMPARE(image.format, FirmwareFormat::Elf);
        return;
    }
    verifyErrorImage(image, QStringLiteral("sections.elf"), expectedError);
}

void TestFirmware::loadElfPayloadLimit()
{
    // Two PT_LOAD segments that both map the entire file: each range is valid
    // on its own, but together they would allocate more than maxFileSize.
    const QList<ElfSegmentSpec> segments = {
        {0x1000, 0x1000, patternBytes(32, 1), 0, PtLoad, 5, true},
        {0x2000, 0x2000, patternBytes(32, 2), 0, PtLoad, 5, true},
    };
    BuiltElf built = buildElf(false, false, EtExecutable, 0, segments);
    const quint64 fileSize = static_cast<quint64>(built.bytes.size());
    patchElfPhdrOffset(built, 0, 0);
    patchElfPhdrFilesz(built, 0, fileSize);
    patchElfPhdrOffset(built, 1, 0);
    patchElfPhdrFilesz(built, 1, fileSize);

    FirmwareLoadOptions options;
    options.maxFileSize = static_cast<qsizetype>(fileSize);
    const FirmwareImage image = FirmwareLoader::loadData(built.bytes, QStringLiteral("dup.elf"), options);
    verifyErrorImage(image, QStringLiteral("dup.elf"), QStringLiteral("payload is too large"));
}

// ---------------------------------------------------------------------------
// File loading
// ---------------------------------------------------------------------------

void TestFirmware::loadFileAllFormats()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    // Raw binary, default and custom base address.
    const QByteArray rawData = QByteArray::fromHex("0011223344556677");
    const QString rawPath = dir.filePath("blinky.bin");
    QVERIFY(writeTestFile(rawPath, rawData));
    FirmwareImage raw = FirmwareLoader::loadFile(rawPath);
    QVERIFY2(raw.isValid(), qPrintable(raw.error));
    QCOMPARE(raw.format, FirmwareFormat::Raw);
    QCOMPARE(raw.sourcePath, rawPath);
    QCOMPARE(raw.segments.size(), 1);
    QCOMPARE(raw.segments.first().address, quint64(0x08000000));
    QCOMPARE(raw.segments.first().data, rawData);
    QCOMPARE(raw.sourceData, rawData);
    QCOMPARE(raw.sha256, sha256(rawData));
    QCOMPARE(raw.crc32, crc32(rawData));

    FirmwareLoadOptions customOptions;
    customOptions.rawBaseAddress = 0x00001000;
    const FirmwareImage rawCustom = FirmwareLoader::loadFile(rawPath, customOptions);
    QVERIFY2(rawCustom.isValid(), qPrintable(rawCustom.error));
    QCOMPARE(rawCustom.segments.first().address, quint64(0x1000));

    // Intel HEX.
    const QByteArray hexBytes = hexFile({
        hexExtendedLinear(0x0800),
        hexData(0x0000, QByteArray::fromHex("01020304")),
        hexStartLinear(0x08000101),
        hexEof(),
    });
    const QString hexPath = dir.filePath("blinky.hex");
    QVERIFY(writeTestFile(hexPath, hexBytes));
    const FirmwareImage hex = FirmwareLoader::loadFile(hexPath);
    QVERIFY2(hex.isValid(), qPrintable(hex.error));
    QCOMPARE(hex.format, FirmwareFormat::IntelHex);
    QCOMPARE(hex.sourcePath, hexPath);
    QCOMPARE(hex.segments.first().address, quint64(0x08000000));
    QCOMPARE(hex.segments.first().data, QByteArray::fromHex("01020304"));
    QCOMPARE(hex.entryPoint, quint64(0x08000101));
    QVERIFY(hex.hasEntryPoint);
    QCOMPARE(hex.sourceData, hexBytes);
    QCOMPARE(hex.sha256, sha256(hexBytes));
    QCOMPARE(hex.crc32, crc32(hexBytes));

    // Motorola S-record.
    const QByteArray srecBytes = srecFile({
        srecHeader("blinky"),
        srecS1(0x1000, QByteArray::fromHex("aabbccdd")),
        srecS5(1),
        srecS9(0x1000),
    });
    const QString srecPath = dir.filePath("blinky.srec");
    QVERIFY(writeTestFile(srecPath, srecBytes));
    const FirmwareImage srec = FirmwareLoader::loadFile(srecPath);
    QVERIFY2(srec.isValid(), qPrintable(srec.error));
    QCOMPARE(srec.format, FirmwareFormat::SRecord);
    QCOMPARE(srec.sourcePath, srecPath);
    QCOMPARE(srec.segments.first().address, quint64(0x1000));
    QCOMPARE(srec.segments.first().data, QByteArray::fromHex("aabbccdd"));
    QCOMPARE(srec.entryPoint, quint64(0x1000));
    QVERIFY(srec.hasEntryPoint);
    QCOMPARE(srec.sourceData, srecBytes);

    // UF2.
    const QByteArray uf2Bytes = makeUf2File({
        makeUf2Block(0, 2, 0x1000, patternBytes(256, 1), 0x2000, 0xE48BFF56u),
        makeUf2Block(1, 2, 0x1100, patternBytes(256, 2), 0x2000, 0xE48BFF56u),
    });
    const QString uf2Path = dir.filePath("blinky.uf2");
    QVERIFY(writeTestFile(uf2Path, uf2Bytes));
    const FirmwareImage uf2 = FirmwareLoader::loadFile(uf2Path);
    QVERIFY2(uf2.isValid(), qPrintable(uf2.error));
    QCOMPARE(uf2.format, FirmwareFormat::Uf2);
    QCOMPARE(uf2.sourcePath, uf2Path);
    QCOMPARE(uf2.segments.size(), 1);
    QCOMPARE(uf2.segments.first().address, quint64(0x1000));
    QCOMPARE(uf2.segments.first().data, patternBytes(256, 1) + patternBytes(256, 2));
    QCOMPARE(uf2.sourceData, uf2Bytes);
    QCOMPARE(uf2.sha256, sha256(uf2Bytes));
    QCOMPARE(uf2.crc32, crc32(uf2Bytes));

    // ELF.
    const BuiltElf built = buildElf(false, false, EtExecutable, 0x08000101ULL,
                                     {{0x08000000ULL, 0x08000000ULL, patternBytes(16, 3), 0, PtLoad, 5, true}});
    const QString elfPath = dir.filePath("blinky.elf");
    QVERIFY(writeTestFile(elfPath, built.bytes));
    const FirmwareImage elf = FirmwareLoader::loadFile(elfPath);
    QVERIFY2(elf.isValid(), qPrintable(elf.error));
    QCOMPARE(elf.format, FirmwareFormat::Elf);
    QCOMPARE(elf.sourcePath, elfPath);
    QCOMPARE(elf.segments.first().address, quint64(0x08000000));
    QCOMPARE(elf.segments.first().data, patternBytes(16, 3));
    QCOMPARE(elf.entryPoint, quint64(0x08000101));
    QVERIFY(elf.hasEntryPoint);
    QCOMPARE(elf.sourceData, built.bytes);
}

void TestFirmware::loadFilePaths()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    // Missing file.
    const QString missingPath = dir.filePath("missing.bin");
    const FirmwareImage missing = FirmwareLoader::loadFile(missingPath);
    verifyErrorImage(missing, missingPath, QStringLiteral("not found"));

    // Empty path.
    const FirmwareImage emptyPath = FirmwareLoader::loadFile(QString());
    verifyErrorImage(emptyPath, QString(), QStringLiteral("No firmware file path"));

    // A directory passed as a file.
    const QString directoryPath = dir.filePath("firmware.bin");
    QVERIFY(QDir().mkpath(directoryPath));
    const FirmwareImage directory = FirmwareLoader::loadFile(directoryPath);
    verifyErrorImage(directory, directoryPath, QStringLiteral("directory"));

    // A path whose parent is missing.
    const QString nestedMissing = dir.filePath("no-such-dir/firmware.hex");
    const FirmwareImage nested = FirmwareLoader::loadFile(nestedMissing);
    verifyErrorImage(nested, nestedMissing, QStringLiteral("not found"));
}

void TestFirmware::loadFileUnreadable()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath("locked.bin");
    QVERIFY(writeTestFile(path, patternBytes(8, 1)));
    QVERIFY(QFile::setPermissions(path, QFileDevice::WriteOwner));
    if (QFileInfo(path).isReadable()) {
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        QSKIP("The current user can read files regardless of permission bits (for example, root).");
    }

    const FirmwareImage image = FirmwareLoader::loadFile(path);
    verifyErrorImage(image, path, QStringLiteral("Cannot open"));
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

void TestFirmware::loadFileEmpty_data()
{
    QTest::addColumn<QString>("fileName");
    QTest::addColumn<QString>("expected");

    QTest::newRow("bin") << QStringLiteral("empty.bin") << QStringLiteral("Raw binary file is empty");
    QTest::newRow("hex") << QStringLiteral("empty.hex") << QStringLiteral("Intel HEX file is empty");
    QTest::newRow("srec") << QStringLiteral("empty.srec") << QStringLiteral("Motorola S-record file is empty");
    QTest::newRow("uf2") << QStringLiteral("empty.uf2") << QStringLiteral("UF2 file is empty");
    QTest::newRow("elf") << QStringLiteral("empty.elf") << QStringLiteral("ELF file is empty");
    QTest::newRow("unknown-extension") << QStringLiteral("empty.xyz") << QStringLiteral("The firmware file is empty");
    QTest::newRow("no-extension") << QStringLiteral("empty") << QStringLiteral("The firmware file is empty");
}

void TestFirmware::loadFileEmpty()
{
    QFETCH(QString, fileName);
    QFETCH(QString, expected);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(fileName);
    QVERIFY(writeTestFile(path, QByteArray()));

    const FirmwareImage image = FirmwareLoader::loadFile(path);
    verifyErrorImage(image, path, expected);
}

void TestFirmware::loadFileTooLarge()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath("big.bin");
    const QByteArray data = patternBytes(16, 1);
    QVERIFY(writeTestFile(path, data));

    FirmwareLoadOptions options;
    options.maxFileSize = 15;
    const FirmwareImage tooLarge = FirmwareLoader::loadFile(path, options);
    verifyErrorImage(tooLarge, path, QStringLiteral("too large"));
    QVERIFY2(tooLarge.error.contains(QStringLiteral("16")), qPrintable(tooLarge.error));
    QVERIFY2(tooLarge.error.contains(QStringLiteral("15")), qPrintable(tooLarge.error));

    options.maxFileSize = 16;
    const FirmwareImage exact = FirmwareLoader::loadFile(path, options);
    QVERIFY2(exact.isValid(), qPrintable(exact.error));
    QCOMPARE(exact.segments.first().data, data);
    QCOMPARE(exact.sourcePath, path);

    options.maxFileSize = 0;
    const FirmwareImage zeroLimit = FirmwareLoader::loadFile(path, options);
    verifyErrorImage(zeroLimit, path, QStringLiteral("too large"));

    // An empty file is reported as empty rather than too large, even with a
    // zero-byte limit.
    const QString emptyPath = dir.filePath("empty.bin");
    QVERIFY(writeTestFile(emptyPath, QByteArray()));
    const FirmwareImage empty = FirmwareLoader::loadFile(emptyPath, options);
    verifyErrorImage(empty, emptyPath, QStringLiteral("Raw binary file is empty"));
}

void TestFirmware::loadFileContentOverExtension()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const BuiltElf built = buildElf(false, false, EtExecutable, 0x1000ULL,
                                     {{0x08000000ULL, 0x08000000ULL, patternBytes(8, 2), 0, PtLoad, 5, true}});
    const QByteArray hexBytes = hexFile({hexExtendedLinear(0x0800), hexData(0, QByteArray::fromHex("0102")), hexEof()});
    const QByteArray srecBytes = srecFile({srecS1(0x1000, QByteArray::fromHex("0102")), srecS9(0x1000)});
    const QByteArray uf2Bytes = makeUf2File({makeUf2MainBlock(0, 1, 0x1000, patternBytes(256, 1))});

    // Content wins over the file extension.
    const QString elfAsHex = dir.filePath("elf-content.hex");
    QVERIFY(writeTestFile(elfAsHex, built.bytes));
    FirmwareImage image = FirmwareLoader::loadFile(elfAsHex);
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.format, FirmwareFormat::Elf);

    const QString hexAsBin = dir.filePath("hex-content.bin");
    QVERIFY(writeTestFile(hexAsBin, hexBytes));
    image = FirmwareLoader::loadFile(hexAsBin);
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.format, FirmwareFormat::IntelHex);
    QCOMPARE(image.segments.first().address, quint64(0x08000000));

    const QString uf2AsBin = dir.filePath("uf2-content.bin");
    QVERIFY(writeTestFile(uf2AsBin, uf2Bytes));
    image = FirmwareLoader::loadFile(uf2AsBin);
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.format, FirmwareFormat::Uf2);

    const QString srecAsElf = dir.filePath("srec-content.elf");
    QVERIFY(writeTestFile(srecAsElf, srecBytes));
    image = FirmwareLoader::loadFile(srecAsElf);
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.format, FirmwareFormat::SRecord);

    const QString elfAsTxt = dir.filePath("elf-content.txt");
    QVERIFY(writeTestFile(elfAsTxt, built.bytes));
    image = FirmwareLoader::loadFile(elfAsTxt);
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.format, FirmwareFormat::Elf);

    const QString hexNoExtension = dir.filePath("hex-content");
    QVERIFY(writeTestFile(hexNoExtension, hexBytes));
    image = FirmwareLoader::loadFile(hexNoExtension);
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.format, FirmwareFormat::IntelHex);

    // Garbage with a known extension is rejected, not silently trusted.
    const QString garbageHex = dir.filePath("garbage.hex");
    QVERIFY(writeTestFile(garbageHex, QByteArray("this is not intel hex")));
    image = FirmwareLoader::loadFile(garbageHex);
    verifyErrorImage(image, garbageHex, QStringLiteral("Line 1"));

    const QString garbageSrec = dir.filePath("garbage.srec");
    QVERIFY(writeTestFile(garbageSrec, QByteArray("this is not an s-record")));
    image = FirmwareLoader::loadFile(garbageSrec);
    verifyErrorImage(image, garbageSrec, QStringLiteral("Line 1"));

    const QString garbageUf2 = dir.filePath("garbage.uf2");
    QVERIFY(writeTestFile(garbageUf2, QByteArray(512, '\0')));
    image = FirmwareLoader::loadFile(garbageUf2);
    verifyErrorImage(image, garbageUf2, QStringLiteral("start magic"));

    // Arbitrary bytes in a .bin file remain a valid raw image.
    const QString rawAsTxt = dir.filePath("raw-content.bin");
    const QByteArray rawBytes = QByteArray::fromHex("00ff1020");
    QVERIFY(writeTestFile(rawAsTxt, rawBytes));
    image = FirmwareLoader::loadFile(rawAsTxt);
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(image.format, FirmwareFormat::Raw);
    QCOMPARE(image.segments.first().data, rawBytes);
}

void TestFirmware::loadFileUnknownFormat()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const QString textPath = dir.filePath("readme.txt");
    QVERIFY(writeTestFile(textPath, QByteArray("Some notes that are not firmware.\n")));
    const FirmwareImage text = FirmwareLoader::loadFile(textPath);
    verifyErrorImage(text, textPath, QStringLiteral("Unrecognized firmware format"));
    QVERIFY2(text.error.contains(QStringLiteral(".bin")), qPrintable(text.error));
    QVERIFY2(text.error.contains(QStringLiteral("Intel HEX")), qPrintable(text.error));
    QVERIFY2(text.error.contains(QStringLiteral("UF2")), qPrintable(text.error));
    QVERIFY2(text.error.contains(QStringLiteral("ELF")), qPrintable(text.error));

    const QString binaryPath = dir.filePath("random.dat");
    QVERIFY(writeTestFile(binaryPath, QByteArray::fromHex("8f3a91c4")));
    const FirmwareImage binary = FirmwareLoader::loadFile(binaryPath);
    verifyErrorImage(binary, binaryPath, QStringLiteral("Unrecognized firmware format"));

    const QString noExtensionPath = dir.filePath("mystery");
    QVERIFY(writeTestFile(noExtensionPath, QByteArray("plain text")));
    const FirmwareImage noExtension = FirmwareLoader::loadFile(noExtensionPath);
    verifyErrorImage(noExtension, noExtensionPath, QStringLiteral("Unrecognized firmware format"));
}

// ---------------------------------------------------------------------------
// Limits and error shape
// ---------------------------------------------------------------------------

void TestFirmware::loadDataMaxFileSize_data()
{
    QTest::addColumn<QString>("sourceName");
    QTest::addColumn<QByteArray>("data");
    QTest::addColumn<qlonglong>("limit");
    QTest::addColumn<QString>("expected");

    const QByteArray raw = patternBytes(10, 1);
    const QByteArray hex = hexFile({hexData(0, QByteArray::fromHex("0102")), hexEof()});
    const QByteArray srec = srecFile({srecS1(0x1000, QByteArray::fromHex("0102")), srecS9(0x1000)});
    const QByteArray uf2 = makeUf2File({makeUf2MainBlock(0, 1, 0x1000, patternBytes(256, 1))});
    const BuiltElf built = buildElf(false, false, EtExecutable, 0x1000ULL,
                                     {{0x08000000ULL, 0x08000000ULL, patternBytes(16, 1), 0, PtLoad, 5, true}});

    QTest::newRow("raw-at-limit") << QStringLiteral("fw.bin") << raw << qlonglong(10) << QString();
    QTest::newRow("raw-over-limit") << QStringLiteral("fw.bin") << raw << qlonglong(9)
                                    << QStringLiteral("too large");
    QTest::newRow("raw-zero-limit") << QStringLiteral("fw.bin") << raw << qlonglong(0)
                                    << QStringLiteral("too large");
    QTest::newRow("hex-over-limit") << QStringLiteral("fw.hex") << hex << qlonglong(hex.size() - 1)
                                    << QStringLiteral("too large");
    QTest::newRow("hex-at-limit") << QStringLiteral("fw.hex") << hex << qlonglong(hex.size()) << QString();
    QTest::newRow("srec-over-limit") << QStringLiteral("fw.srec") << srec << qlonglong(srec.size() - 1)
                                     << QStringLiteral("too large");
    QTest::newRow("uf2-over-limit") << QStringLiteral("fw.uf2") << uf2 << qlonglong(uf2.size() - 1)
                                    << QStringLiteral("too large");
    QTest::newRow("uf2-at-limit") << QStringLiteral("fw.uf2") << uf2 << qlonglong(uf2.size()) << QString();
    QTest::newRow("elf-over-limit") << QStringLiteral("fw.elf") << built.bytes << qlonglong(built.bytes.size() - 1)
                                    << QStringLiteral("too large");
    QTest::newRow("empty-over-zero-limit") << QStringLiteral("fw.bin") << QByteArray() << qlonglong(0)
                                           << QStringLiteral("Raw binary file is empty");
}

void TestFirmware::loadDataMaxFileSize()
{
    QFETCH(QString, sourceName);
    QFETCH(QByteArray, data);
    QFETCH(qlonglong, limit);
    QFETCH(QString, expected);

    FirmwareLoadOptions options;
    options.maxFileSize = static_cast<qsizetype>(limit);
    const FirmwareImage image = FirmwareLoader::loadData(data, sourceName, options);
    if (expected.isEmpty()) {
        QVERIFY2(image.isValid(), qPrintable(image.error));
        QCOMPARE(image.sourceData, data);
        return;
    }
    verifyErrorImage(image, sourceName, expected);
}

void TestFirmware::emptyInputs_data()
{
    QTest::addColumn<QString>("sourceName");
    QTest::addColumn<QString>("expected");

    QTest::newRow("bin") << QStringLiteral("fw.bin") << QStringLiteral("Raw binary file is empty");
    QTest::newRow("hex") << QStringLiteral("fw.hex") << QStringLiteral("Intel HEX file is empty");
    QTest::newRow("ihex") << QStringLiteral("fw.ihex") << QStringLiteral("Intel HEX file is empty");
    QTest::newRow("srec") << QStringLiteral("fw.srec") << QStringLiteral("Motorola S-record file is empty");
    QTest::newRow("uf2") << QStringLiteral("fw.uf2") << QStringLiteral("UF2 file is empty");
    QTest::newRow("elf") << QStringLiteral("fw.elf") << QStringLiteral("ELF file is empty");
    QTest::newRow("unknown-extension") << QStringLiteral("fw.txt") << QStringLiteral("The firmware file is empty");
    QTest::newRow("no-name") << QString() << QStringLiteral("The firmware file is empty");
}

void TestFirmware::emptyInputs()
{
    QFETCH(QString, sourceName);
    QFETCH(QString, expected);

    const FirmwareImage image = FirmwareLoader::loadData(QByteArray(), sourceName);
    verifyErrorImage(image, sourceName, expected);
}

void TestFirmware::unknownContentRejected()
{
    const FirmwareImage text = FirmwareLoader::loadData(QByteArray("plain text, not a firmware image"),
                                                         QStringLiteral("notes.txt"));
    verifyErrorImage(text, QStringLiteral("notes.txt"), QStringLiteral("Unrecognized firmware format"));
    QVERIFY2(text.error.contains(QStringLiteral(".bin")), qPrintable(text.error));
    QVERIFY2(text.error.contains(QStringLiteral(".uf2")), qPrintable(text.error));
    QVERIFY2(text.error.contains(QStringLiteral(".elf")), qPrintable(text.error));

    const FirmwareImage noName = FirmwareLoader::loadData(QByteArray("plain text"), QString());
    verifyErrorImage(noName, QString(), QStringLiteral("Unrecognized firmware format"));

    // Raw binaries need a .bin extension or a recognized container header.
    const FirmwareImage rawWithoutExtension = FirmwareLoader::loadData(QByteArray::fromHex("00ff1020"),
                                                                       QStringLiteral("firmware"));
    verifyErrorImage(rawWithoutExtension, QStringLiteral("firmware"), QStringLiteral("Unrecognized firmware format"));

    // A binary whose first byte happens to be ':' is treated as text and
    // rejected by the Intel HEX parser rather than loaded as raw data.
    const FirmwareImage colonBinary = FirmwareLoader::loadData(QByteArray(":\x01\x02\x03", 4),
                                                               QStringLiteral("firmware.bin"));
    verifyErrorImage(colonBinary, QStringLiteral("firmware.bin"), QStringLiteral("Line 1"));
}

void TestFirmware::errorImageShape()
{
    const BuiltElf goodElf = buildElf(false, false, EtExecutable, 0x1000ULL,
                                      {{0x08000000ULL, 0x08000000ULL, patternBytes(8, 1), 0, PtLoad, 5, true}});
    QByteArray badElf = goodElf.bytes;
    badElf[4] = 3;

    QByteArray badUf2 = makeUf2Block(0, 1, 0x1000, patternBytes(16, 1));
    badUf2[0] = 'X';

    const QList<QPair<QString, QByteArray>> failing = {
        {QStringLiteral("fw.bin"), QByteArray()},
        {QStringLiteral("fw.hex"), hexFile({flipLastChecksumDigit(hexData(0, QByteArray("ab"))), hexEof()})},
        {QStringLiteral("fw.srec"), srecFile({flipLastChecksumDigit(srecS1(0x1000, QByteArray("ab"))), srecS9(0x1000)})},
        {QStringLiteral("fw.uf2"), badUf2},
        {QStringLiteral("fw.elf"), badElf},
        {QStringLiteral("notes.txt"), QByteArray("nothing to see here")},
    };
    for (const auto& entry : failing) {
        const FirmwareImage image = FirmwareLoader::loadData(entry.second, entry.first);
        verifyErrorImage(image, entry.first, QString());
        QVERIFY(!image.isRaw());
    }
}

QTEST_MAIN(TestFirmware)
#include "tst_firmware.moc"
