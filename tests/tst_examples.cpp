// SPDX-License-Identifier: MIT
//
// Verifies the checked-in synthetic example firmware under examples/firmware/:
// file sizes and hashes, cross-format payload agreement, container internals,
// the real FirmwareLoader parsing path, and the integrity table in the example
// README. The images are deterministic (scripts/generate-examples.py); this
// test catches accidental edits to the binary files or their documentation.

#include <QtTest>

#include "core/checksum/checksum.h"
#include "core/firmware/firmwareimage.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QStringList>
#include <QtEndian>

using namespace swp;

namespace {

constexpr qsizetype kPayloadSize = 256 * 1024;
constexpr quint64 kStm32Base = 0x08000000ULL;
constexpr quint64 kRp2040Base = 0x10000000ULL;
constexpr quint64 kElfEntry = 0x08000101ULL;
constexpr int kUf2BlockSize = 512;
constexpr int kUf2PayloadSize = 256;
constexpr int kUf2BlockCount = 1024;
constexpr quint32 kUf2MagicStart0 = 0x0A324655u;
constexpr quint32 kUf2MagicStart1 = 0x9E5D5157u;
constexpr quint32 kUf2MagicEnd = 0x0AB16F30u;
constexpr quint32 kUf2FlagsFamilyId = 0x00002000u;
constexpr quint32 kUf2FamilyRp2040 = 0xE48BFF56u;

struct ExampleFile {
    const char* name;
    const char* formatKey;
    quint64 baseAddress;
    bool hasEntry;
    quint64 entryPoint;
    qint64 fileSize;
    const char* sha256;
    quint32 crc32;
};

constexpr ExampleFile kFiles[] = {
    {"demo_blinky.bin", "raw", kStm32Base, false, 0, 262144,
     "4b07409b18204effbaa6c19593a9745019097ce9c1860acc33f13b00d8f277f0", 0x11026CE2u},
    {"demo_blinky.hex", "intel-hex", kStm32Base, true, kStm32Base, 622688,
     "48d6b1189a7ad5c05340dd0c8a6821add8ba1bcd521fe5ef6b60092371d0faef", 0xA02AE36Cu},
    {"demo_blinky.srec", "srec", kStm32Base, true, kStm32Base, 585831,
     "1a4c159fcd97b20817146be882ff0ae7a5a5c7ca94e1612e7ce77c5ce6ae0cf4", 0x4FB4160Bu},
    {"demo_blinky.elf", "elf", kStm32Base, true, kElfEntry, 266240,
     "4095d95824ecc7b754dd4dea3a2f909b784671319f52c3e8dbec8bd9f85aba21", 0x473EBB18u},
    {"demo_blinky.uf2", "uf2", kRp2040Base, false, 0, 524288,
     "ba7a9a9a38f91a2a271223d9ffe878b300e7d4120640e38d57ce231592eeceb5", 0xA7979296u},
};

constexpr const char* kStm32PayloadSha256 =
    "4b07409b18204effbaa6c19593a9745019097ce9c1860acc33f13b00d8f277f0";
constexpr quint32 kStm32PayloadCrc32 = 0x11026CE2u;
constexpr const char* kRp2040PayloadSha256 =
    "3a77c53699177eb59bd6901d8074a461d9091690bd91d60fadb0262c646b09ea";
constexpr quint32 kRp2040PayloadCrc32 = 0x521FFF9Cu;

QString locateExamplesDir()
{
    const QStringList candidates = {
        QStringLiteral("examples/firmware"),
        QFINDTESTDATA("../examples/firmware"),
    };
    for (const QString& candidate : candidates) {
        if (!candidate.isEmpty() && QDir(candidate).exists())
            return QDir(candidate).absolutePath();
    }
    return {};
}

QByteArray readBytes(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

quint16 u16le(const QByteArray& data, qsizetype offset)
{
    return qFromLittleEndian<quint16>(data.constData() + offset);
}

quint32 u32le(const QByteArray& data, qsizetype offset)
{
    return qFromLittleEndian<quint32>(data.constData() + offset);
}

const FirmwareSegment* singleSegment(const FirmwareImage& image)
{
    return image.segments.size() == 1 ? &image.segments.first() : nullptr;
}

QString withThousands(qint64 value)
{
    const QString digits = QString::number(value);
    QString out;
    out.reserve(digits.size() + digits.size() / 3);
    for (int index = 0; index < digits.size(); ++index) {
        if (index > 0 && (digits.size() - index) % 3 == 0)
            out += QLatin1Char(',');
        out += digits.at(index);
    }
    return out;
}

QString crc32Text(quint32 value)
{
    return QStringLiteral("0x")
        + QString::number(value, 16).rightJustified(8, QLatin1Char('0')).toUpper();
}

} // namespace

class TestExamples : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void everyFileParsesAsExpected_data();
    void everyFileParsesAsExpected();
    void rawBinaryStructure();
    void intelHexStructure();
    void sRecordStructure();
    void elfStructure();
    void uf2Structure();
    void stm32FormatsAgree();
    void contentDetectionIgnoresExtension();
    void readmeRecordsHashes();

private:
    QString path(const char* name) const
    {
        return m_dir + QLatin1Char('/') + QLatin1String(name);
    }

    QString m_dir;
};

void TestExamples::initTestCase()
{
    m_dir = locateExamplesDir();
    QVERIFY2(!m_dir.isEmpty(),
             "examples/firmware was not found; run the test from the project source directory");
    for (const ExampleFile& expected : kFiles) {
        const QFileInfo info(path(expected.name));
        QVERIFY2(info.exists() && info.isFile(), qPrintable(QStringLiteral("missing %1").arg(QLatin1String(expected.name))));
        QCOMPARE(info.size(), expected.fileSize);
    }
    QVERIFY2(QFileInfo::exists(path("README.md")), "examples/firmware/README.md is missing");
}

void TestExamples::everyFileParsesAsExpected_data()
{
    QTest::addColumn<QString>("name");
    for (const ExampleFile& expected : kFiles)
        QTest::newRow(expected.name) << QString::fromLatin1(expected.name);
}

void TestExamples::everyFileParsesAsExpected()
{
    QFETCH(QString, name);
    const ExampleFile* expected = nullptr;
    for (const ExampleFile& candidate : kFiles) {
        if (QLatin1String(candidate.name) == name) {
            expected = &candidate;
            break;
        }
    }
    QVERIFY(expected != nullptr);

    const QByteArray fileBytes = readBytes(path(expected->name));
    QCOMPARE(fileBytes.size(), qsizetype(expected->fileSize));

    const FirmwareImage image = FirmwareLoader::loadFile(path(expected->name));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(firmwareFormatKey(image.format), QString::fromLatin1(expected->formatKey));
    QCOMPARE(image.sourcePath, path(expected->name));
    QCOMPARE(image.sourceData, fileBytes);
    QCOMPARE(image.segments.size(), 1);

    const FirmwareSegment* segment = singleSegment(image);
    QVERIFY(segment != nullptr);
    QCOMPARE(segment->address, expected->baseAddress);
    QCOMPARE(segment->data.size(), kPayloadSize);
    QCOMPARE(segment->endAddress(), expected->baseAddress + quint64(kPayloadSize));
    QCOMPARE(image.payloadSize(), quint64(kPayloadSize));
    QCOMPARE(image.minAddress(), expected->baseAddress);
    QCOMPARE(image.maxAddress(), expected->baseAddress + quint64(kPayloadSize));

    QCOMPARE(image.hasEntryPoint, expected->hasEntry);
    QCOMPARE(image.entryPoint, expected->entryPoint);
    if (expected->hasEntry) {
        QVERIFY(image.entryPoint >= image.minAddress());
        QVERIFY(image.entryPoint < image.maxAddress());
    }

    // Loader-provided hashes describe the file on disk.
    QCOMPARE(image.sha256, swp::sha256(fileBytes));
    QCOMPARE(image.crc32, swp::crc32(fileBytes));
    QCOMPARE(toHex(image.sha256), QString::fromLatin1(expected->sha256));
    QCOMPARE(image.crc32, expected->crc32);
}

void TestExamples::rawBinaryStructure()
{
    const QByteArray fileBytes = readBytes(path("demo_blinky.bin"));
    const FirmwareImage image = FirmwareLoader::loadFile(path("demo_blinky.bin"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QVERIFY(image.isRaw());
    QVERIFY(!image.hasEntryPoint);
    QCOMPARE(image.entryPoint, quint64(0));
    QCOMPARE(image.sourceData, fileBytes);

    const FirmwareSegment* segment = singleSegment(image);
    QVERIFY(segment != nullptr);
    const QByteArray& payload = segment->data;
    QCOMPARE(payload.size(), kPayloadSize);

    // Cortex-M vector table: initial SP and reset vector (Thumb bit set).
    QCOMPARE(u32le(payload, 0), quint32(0x20020000));
    QCOMPARE(u32le(payload, 4), quint32(0x08000101));
    QCOMPARE(u32le(payload, 8), quint32(0x08000101));   // NMI
    QCOMPARE(u32le(payload, 12), quint32(0x08000101));  // HardFault
    for (int word = 7; word <= 10; ++word)             // reserved core exceptions
        QCOMPARE(u32le(payload, word * 4), quint32(0));
    QCOMPARE(u32le(payload, 11 * 4), quint32(0x08000101));  // SVCall
    QCOMPARE(u32le(payload, 14 * 4), quint32(0x08000101));  // PendSV
    QCOMPARE(u32le(payload, 15 * 4), quint32(0x08000101));  // SysTick
    QCOMPARE(u32le(payload, 16 * 4), quint32(0x08000101));  // first external interrupt
    QCOMPARE(u32le(payload, 31 * 4), quint32(0x08000101));  // last populated IRQ entry
    for (int word = 32; word < 64; ++word)                  // unused IRQ entries
        QCOMPARE(u32le(payload, word * 4), quint32(0));

    // Synthetic banner at the reset entry (0x100) and its NUL padding.
    const QByteArray banner("SWProgrammer synthetic demo image | STM32 @ 0x08000000 | NOT bootable");
    QCOMPARE(banner.size(), qsizetype(69));
    QCOMPARE(payload.mid(0x100, banner.size()), banner);
    QCOMPARE(payload.mid(0x100 + banner.size(), 96 - banner.size()), QByteArray(96 - banner.size(), '\0'));

    // Per-4 KiB-block trailers with magic, index, counts, base, and address.
    for (int block = 0; block < 64; ++block) {
        const qsizetype trailer = (block + 1) * 4096 - 32;
        QCOMPARE(payload.mid(trailer, 8), QByteArrayLiteral("SWP-DEMO"));
        QCOMPARE(u32le(payload, trailer + 8), quint32(block));
        QCOMPARE(u32le(payload, trailer + 12), quint32(64));
        QCOMPARE(u32le(payload, trailer + 16), quint32(kPayloadSize));
        QCOMPARE(u32le(payload, trailer + 20), quint32(kStm32Base));
        QCOMPARE(u32le(payload, trailer + 24), quint32(kStm32Base + block * 4096));
        QCOMPARE(payload.mid(trailer + 28, 4), QByteArrayLiteral("DMO1"));
    }
}

void TestExamples::intelHexStructure()
{
    const QByteArray fileBytes = readBytes(path("demo_blinky.hex"));
    QVERIFY(!fileBytes.contains('\r'));
    QVERIFY(fileBytes.startsWith(":020000040800F2\n"));
    QVERIFY(fileBytes.endsWith(":0400000508000000EF\n:00000001FF\n"));
    QCOMPARE(fileBytes.count('\n'), qsizetype(8198));

    const FirmwareImage hexImage = FirmwareLoader::loadFile(path("demo_blinky.hex"));
    QVERIFY2(hexImage.isValid(), qPrintable(hexImage.error));
    QCOMPARE(firmwareFormatKey(hexImage.format), QStringLiteral("intel-hex"));
    QVERIFY(hexImage.hasEntryPoint);
    QCOMPARE(hexImage.entryPoint, kStm32Base);

    const FirmwareImage rawImage = FirmwareLoader::loadFile(path("demo_blinky.bin"));
    QVERIFY2(rawImage.isValid(), qPrintable(rawImage.error));
    const FirmwareSegment* hexSegment = singleSegment(hexImage);
    const FirmwareSegment* rawSegment = singleSegment(rawImage);
    QVERIFY(hexSegment != nullptr);
    QVERIFY(rawSegment != nullptr);
    QCOMPARE(hexSegment->address, kStm32Base);
    QCOMPARE(hexSegment->data, rawSegment->data);
    QCOMPARE(toHex(swp::sha256(hexSegment->data)), QString::fromLatin1(kStm32PayloadSha256));
    QCOMPARE(swp::crc32(hexSegment->data), kStm32PayloadCrc32);
    QCOMPARE(swp::crc32(hexSegment->data), swp::crc32(rawSegment->data));
}

void TestExamples::sRecordStructure()
{
    const QByteArray fileBytes = readBytes(path("demo_blinky.srec"));
    QVERIFY(!fileBytes.contains('\r'));
    QVERIFY(fileBytes.startsWith("S02400005357502D44454D4F"));
    QVERIFY(fileBytes.contains("\nS5031000EC\n"));
    QVERIFY(fileBytes.endsWith("S70508000000F2\n"));
    QCOMPARE(fileBytes.count('\n'), qsizetype(4099));

    const FirmwareImage srecImage = FirmwareLoader::loadFile(path("demo_blinky.srec"));
    QVERIFY2(srecImage.isValid(), qPrintable(srecImage.error));
    QCOMPARE(firmwareFormatKey(srecImage.format), QStringLiteral("srec"));
    QVERIFY(srecImage.hasEntryPoint);
    QCOMPARE(srecImage.entryPoint, kStm32Base);

    const FirmwareImage rawImage = FirmwareLoader::loadFile(path("demo_blinky.bin"));
    QVERIFY2(rawImage.isValid(), qPrintable(rawImage.error));
    const FirmwareSegment* srecSegment = singleSegment(srecImage);
    const FirmwareSegment* rawSegment = singleSegment(rawImage);
    QVERIFY(srecSegment != nullptr);
    QVERIFY(rawSegment != nullptr);
    QCOMPARE(srecSegment->address, kStm32Base);
    QCOMPARE(srecSegment->data, rawSegment->data);
    QCOMPARE(toHex(swp::sha256(srecSegment->data)), QString::fromLatin1(kStm32PayloadSha256));
    QCOMPARE(swp::crc32(srecSegment->data), kStm32PayloadCrc32);
}

void TestExamples::elfStructure()
{
    const QByteArray fileBytes = readBytes(path("demo_blinky.elf"));
    QCOMPARE(fileBytes.size(), qsizetype(0x1000 + kPayloadSize));
    QCOMPARE(fileBytes.left(4), QByteArrayLiteral("\x7f" "ELF"));
    QCOMPARE(int(fileBytes.at(4)), 1);  // ELFCLASS32
    QCOMPARE(int(fileBytes.at(5)), 1);  // ELFDATA2LSB
    QCOMPARE(int(fileBytes.at(6)), 1);  // EV_CURRENT
    QCOMPARE(u16le(fileBytes, 16), quint16(2));   // ET_EXEC
    QCOMPARE(u16le(fileBytes, 18), quint16(40));  // EM_ARM
    QCOMPARE(u32le(fileBytes, 20), quint32(1));   // e_version
    QCOMPARE(u32le(fileBytes, 24), quint32(kElfEntry));
    QCOMPARE(u32le(fileBytes, 28), quint32(52));  // e_phoff
    QCOMPARE(u32le(fileBytes, 32), quint32(0));   // e_shoff
    QCOMPARE(u32le(fileBytes, 36), quint32(0x05000000));  // EF_ARM_EABI_VER5
    QCOMPARE(u16le(fileBytes, 40), quint16(52));  // e_ehsize
    QCOMPARE(u16le(fileBytes, 42), quint16(32));  // e_phentsize
    QCOMPARE(u16le(fileBytes, 44), quint16(1));   // e_phnum
    QCOMPARE(u16le(fileBytes, 46), quint16(40));  // e_shentsize
    QCOMPARE(u16le(fileBytes, 48), quint16(0));   // e_shnum
    QCOMPARE(u16le(fileBytes, 50), quint16(0));   // e_shstrndx
    QCOMPARE(fileBytes.mid(84, 0x1000 - 84), QByteArray(0x1000 - 84, '\0'));

    // Single PT_LOAD program header at offset 52.
    const qsizetype ph = 52;
    QCOMPARE(u32le(fileBytes, ph + 0), quint32(1));            // PT_LOAD
    QCOMPARE(u32le(fileBytes, ph + 4), quint32(0x1000));       // p_offset
    QCOMPARE(u32le(fileBytes, ph + 8), quint32(kStm32Base));   // p_vaddr
    QCOMPARE(u32le(fileBytes, ph + 12), quint32(kStm32Base));  // p_paddr
    QCOMPARE(u32le(fileBytes, ph + 16), quint32(kPayloadSize)); // p_filesz
    QCOMPARE(u32le(fileBytes, ph + 20), quint32(kPayloadSize)); // p_memsz
    QCOMPARE(u32le(fileBytes, ph + 24), quint32(5));           // R | X
    QCOMPARE(u32le(fileBytes, ph + 28), quint32(0x1000));      // p_align

    const FirmwareImage elfImage = FirmwareLoader::loadFile(path("demo_blinky.elf"));
    QVERIFY2(elfImage.isValid(), qPrintable(elfImage.error));
    QCOMPARE(firmwareFormatKey(elfImage.format), QStringLiteral("elf"));
    QVERIFY(elfImage.hasEntryPoint);
    QCOMPARE(elfImage.entryPoint, kElfEntry);
    QVERIFY((elfImage.entryPoint & 1ULL) == 1ULL);

    const FirmwareImage rawImage = FirmwareLoader::loadFile(path("demo_blinky.bin"));
    QVERIFY2(rawImage.isValid(), qPrintable(rawImage.error));
    const FirmwareSegment* elfSegment = singleSegment(elfImage);
    const FirmwareSegment* rawSegment = singleSegment(rawImage);
    QVERIFY(elfSegment != nullptr);
    QVERIFY(rawSegment != nullptr);
    QCOMPARE(elfSegment->address, kStm32Base);
    QCOMPARE(elfSegment->data, rawSegment->data);
    QCOMPARE(elfSegment->data, fileBytes.mid(0x1000));
}

void TestExamples::uf2Structure()
{
    const QByteArray fileBytes = readBytes(path("demo_blinky.uf2"));
    QCOMPARE(fileBytes.size(), qsizetype(kUf2BlockSize * kUf2BlockCount));

    for (int block = 0; block < kUf2BlockCount; ++block) {
        const qsizetype base = qsizetype(block) * kUf2BlockSize;
        const bool ok = u32le(fileBytes, base + 0) == kUf2MagicStart0
            && u32le(fileBytes, base + 4) == kUf2MagicStart1
            && u32le(fileBytes, base + 8) == kUf2FlagsFamilyId
            && u32le(fileBytes, base + 12) == quint32(kRp2040Base + quint64(block) * kUf2PayloadSize)
            && u32le(fileBytes, base + 16) == quint32(kUf2PayloadSize)
            && u32le(fileBytes, base + 20) == quint32(block)
            && u32le(fileBytes, base + 24) == quint32(kUf2BlockCount)
            && u32le(fileBytes, base + 28) == kUf2FamilyRp2040
            && u32le(fileBytes, base + 508) == kUf2MagicEnd
            && fileBytes.mid(base + 288, 220) == QByteArray(220, '\0');
        QVERIFY2(ok, qPrintable(QStringLiteral("unexpected UF2 block %1").arg(block)));
    }

    const FirmwareImage image = FirmwareLoader::loadFile(path("demo_blinky.uf2"));
    QVERIFY2(image.isValid(), qPrintable(image.error));
    QCOMPARE(firmwareFormatKey(image.format), QStringLiteral("uf2"));
    QVERIFY(!image.hasEntryPoint);
    QCOMPARE(image.entryPoint, quint64(0));
    // Container formats preserve the original file bytes for the UF2 backend.
    QCOMPARE(image.sourceData, fileBytes);
    QCOMPARE(image.sourceData.size(), qsizetype(524288));

    const FirmwareSegment* segment = singleSegment(image);
    QVERIFY(segment != nullptr);
    QCOMPARE(segment->address, kRp2040Base);
    QCOMPARE(segment->data.size(), kPayloadSize);

    // The UF2 payload is the RP2040-flavoured image, not the STM32 bytes.
    QCOMPARE(toHex(swp::sha256(segment->data)), QString::fromLatin1(kRp2040PayloadSha256));
    QCOMPARE(swp::crc32(segment->data), kRp2040PayloadCrc32);

    const QByteArray& payload = segment->data;
    QCOMPARE(u32le(payload, 0), quint32(0x20042000));  // initial SP
    QCOMPARE(u32le(payload, 4), quint32(0x10000101));  // reset vector (Thumb)
    QCOMPARE(u32le(payload, 8), quint32(0x10000101));  // NMI
    QVERIFY(payload.mid(0x100, 70)
            == QByteArray("SWProgrammer synthetic demo image | RP2040 @ 0x10000000 | NOT bootable"));
    QCOMPARE(payload.mid(64 * 4096 - 32, 8), QByteArrayLiteral("SWP-DEMO"));
    QCOMPARE(u32le(payload, 64 * 4096 - 32 + 20), quint32(kRp2040Base));

    // The two payloads are distinct (different vector table, base, seed).
    const FirmwareImage rawImage = FirmwareLoader::loadFile(path("demo_blinky.bin"));
    QVERIFY2(rawImage.isValid(), qPrintable(rawImage.error));
    QVERIFY(segment->data != rawImage.segments.first().data);
}

void TestExamples::stm32FormatsAgree()
{
    const FirmwareImage rawImage = FirmwareLoader::loadFile(path("demo_blinky.bin"));
    const FirmwareImage hexImage = FirmwareLoader::loadFile(path("demo_blinky.hex"));
    const FirmwareImage srecImage = FirmwareLoader::loadFile(path("demo_blinky.srec"));
    const FirmwareImage elfImage = FirmwareLoader::loadFile(path("demo_blinky.elf"));
    for (const FirmwareImage* image : {&rawImage, &hexImage, &srecImage, &elfImage})
        QVERIFY2(image->isValid(), qPrintable(image->error));

    for (const FirmwareImage* image : {&rawImage, &hexImage, &srecImage, &elfImage}) {
        const FirmwareSegment* segment = singleSegment(*image);
        QVERIFY(segment != nullptr);
        QCOMPARE(segment->address, kStm32Base);
        QCOMPARE(segment->data, rawImage.segments.first().data);
        QCOMPARE(image->payloadSize(), quint64(kPayloadSize));
        QCOMPARE(image->minAddress(), kStm32Base);
        QCOMPARE(image->maxAddress(), kStm32Base + quint64(kPayloadSize));
        QCOMPARE(toHex(swp::sha256(segment->data)), QString::fromLatin1(kStm32PayloadSha256));
        QCOMPARE(image->sha256, swp::sha256(image->sourceData));
        QCOMPARE(image->crc32, swp::crc32(image->sourceData));
    }

    QVERIFY(!rawImage.hasEntryPoint);
    QCOMPARE(hexImage.entryPoint, kStm32Base);
    QCOMPARE(srecImage.entryPoint, kStm32Base);
    QCOMPARE(elfImage.entryPoint, kElfEntry);

    const QStringList extensions = FirmwareLoader::supportedExtensions();
    for (const char* name : {"demo_blinky.bin", "demo_blinky.hex", "demo_blinky.srec",
                             "demo_blinky.elf", "demo_blinky.uf2"}) {
        QVERIFY2(FirmwareLoader::isSupportedFile(QString::fromLatin1(name)), name);
        const QByteArray bytes = readBytes(path(name));
        QVERIFY2(FirmwareLoader::detectFormat(QString::fromLatin1(name), bytes)
                     != FirmwareFormat::Unknown,
                 name);
    }
    QVERIFY(extensions.contains(QStringLiteral("bin")));
    QVERIFY(extensions.contains(QStringLiteral("hex")));
    QVERIFY(extensions.contains(QStringLiteral("srec")));
    QVERIFY(extensions.contains(QStringLiteral("elf")));
    QVERIFY(extensions.contains(QStringLiteral("uf2")));
}

void TestExamples::contentDetectionIgnoresExtension()
{
    // Container/text magic wins over a misleading extension, just as it does
    // when a user renames a file. Each result must still equal the real file.
    const QByteArray hexBytes = readBytes(path("demo_blinky.hex"));
    const QByteArray srecBytes = readBytes(path("demo_blinky.srec"));
    const QByteArray elfBytes = readBytes(path("demo_blinky.elf"));
    const QByteArray uf2Bytes = readBytes(path("demo_blinky.uf2"));

    const FirmwareImage hexAsBin = FirmwareLoader::loadData(hexBytes, QStringLiteral("renamed.bin"));
    QVERIFY2(hexAsBin.isValid(), qPrintable(hexAsBin.error));
    QCOMPARE(firmwareFormatKey(hexAsBin.format), QStringLiteral("intel-hex"));
    QCOMPARE(hexAsBin.segments.first().data.size(), kPayloadSize);

    const FirmwareImage srecAsBin = FirmwareLoader::loadData(srecBytes, QStringLiteral("renamed.bin"));
    QVERIFY2(srecAsBin.isValid(), qPrintable(srecAsBin.error));
    QCOMPARE(firmwareFormatKey(srecAsBin.format), QStringLiteral("srec"));
    QCOMPARE(srecAsBin.segments.first().data.size(), kPayloadSize);

    const FirmwareImage elfAsBin = FirmwareLoader::loadData(elfBytes, QStringLiteral("renamed.bin"));
    QVERIFY2(elfAsBin.isValid(), qPrintable(elfAsBin.error));
    QCOMPARE(firmwareFormatKey(elfAsBin.format), QStringLiteral("elf"));
    QCOMPARE(elfAsBin.entryPoint, kElfEntry);

    const FirmwareImage uf2AsBin = FirmwareLoader::loadData(uf2Bytes, QStringLiteral("renamed.bin"));
    QVERIFY2(uf2AsBin.isValid(), qPrintable(uf2AsBin.error));
    QCOMPARE(firmwareFormatKey(uf2AsBin.format), QStringLiteral("uf2"));
    QCOMPARE(uf2AsBin.segments.first().address, kRp2040Base);

    QCOMPARE(firmwareFormatKey(FirmwareLoader::detectFormat(
                 QStringLiteral("demo_blinky.bin"), readBytes(path("demo_blinky.bin")))),
             QStringLiteral("raw"));
}

void TestExamples::readmeRecordsHashes()
{
    const QByteArray readmeBytes = readBytes(path("README.md"));
    QVERIFY(!readmeBytes.isEmpty());
    const QString readme = QString::fromUtf8(readmeBytes);

    // The warning must stay prominent and unambiguous.
    QVERIFY(readme.contains(QStringLiteral("synthetic test images"), Qt::CaseInsensitive));
    QVERIFY(readme.contains(QStringLiteral("not bootable"), Qt::CaseInsensitive));
    QVERIFY(readme.contains(QStringLiteral("do not flash"), Qt::CaseInsensitive));
    QVERIFY(readme.contains(QStringLiteral("MIT License")));

    for (const ExampleFile& expected : kFiles) {
        const QString name = QString::fromLatin1(expected.name);
        QVERIFY2(readme.contains(name), qPrintable(QStringLiteral("README does not list %1").arg(name)));
        QVERIFY2(readme.contains(QString::fromLatin1(expected.sha256)),
                 qPrintable(QStringLiteral("README does not record the SHA-256 of %1").arg(name)));
        const QString crc = crc32Text(expected.crc32);
        QVERIFY2(readme.contains(crc),
                 qPrintable(QStringLiteral("README does not record the CRC-32 %1 of %2").arg(crc, name)));
        const QString fileSize = withThousands(expected.fileSize);
        QVERIFY2(readme.contains(fileSize),
                 qPrintable(QStringLiteral("README does not record the size of %1").arg(name)));
    }

    QVERIFY(readme.contains(QString::fromLatin1(kStm32PayloadSha256)));
    QVERIFY(readme.contains(QString::fromLatin1(kRp2040PayloadSha256)));
    QVERIFY(readme.contains(crc32Text(kStm32PayloadCrc32)));
    QVERIFY(readme.contains(crc32Text(kRp2040PayloadCrc32)));
}

QTEST_GUILESS_MAIN(TestExamples)

#include "tst_examples.moc"
