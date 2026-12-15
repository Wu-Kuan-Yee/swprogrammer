// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QtGlobal>

namespace swp {

enum class FirmwareFormat {
    Unknown,
    Raw,
    IntelHex,
    SRecord,
    Uf2,
    Elf,
};

// Stable, lowercase key for UI and logs: "raw", "intel-hex", "srec", "uf2",
// "elf", "unknown".
QString firmwareFormatKey(FirmwareFormat format);
// Human-readable English name, e.g. "Intel HEX".
QString firmwareFormatDisplayName(FirmwareFormat format);

// A contiguous run of payload bytes mapped to an absolute target address.
struct FirmwareSegment {
    quint64 address = 0;
    QByteArray data;

    quint64 endAddress() const
    {
        return address + static_cast<quint64>(data.size());
    }
};

// Parsed firmware plus metadata required by the flash backends. For a
// successfully loaded image, `sourceData` contains the original file bytes so
// container formats such as UF2 can be transferred unchanged. `segments`
// contains normalized payload runs; they are sorted by address, non-overlapping,
// have contiguous runs merged, and never wrap past the end of the 64-bit address
// space.
//
// `entryPoint`/`hasEntryPoint` describe the execution start address when the
// format carries one: Intel HEX type 03/05 and S-record S7/S8/S9 records set
// `hasEntryPoint` whenever the record is present (even for address zero); ELF
// sets it when e_entry is nonzero. Raw binaries and UF2 files leave it unset.
//
// On failure `error` is non-empty, `format` is Unknown, and `segments` is
// empty; `sourcePath` still names the requested file.
struct FirmwareImage {
    QString sourcePath;
    FirmwareFormat format = FirmwareFormat::Unknown;
    QByteArray sourceData;
    QList<FirmwareSegment> segments;
    quint64 entryPoint = 0;
    bool hasEntryPoint = false;
    QByteArray sha256;
    quint32 crc32 = 0;
    QString error;

    bool isValid() const
    {
        return error.isEmpty() && format != FirmwareFormat::Unknown && !segments.isEmpty();
    }

    bool isRaw() const { return format == FirmwareFormat::Raw; }

    quint64 payloadSize() const;
    quint64 minAddress() const;
    quint64 maxAddress() const; // exclusive; 0 for an empty image
};

struct FirmwareLoadOptions {
    // Base address assigned to raw binary images. Addresses embedded in HEX,
    // SREC, UF2, and ELF files always take precedence.
    quint64 rawBaseAddress = 0x08000000ULL;
    // Defensive upper bound for untrusted inputs.
    qsizetype maxFileSize = 256LL * 1024 * 1024;
};

class FirmwareLoader {
public:
    // Format is detected from file contents first and the extension second.
    // Errors are reported through FirmwareImage::error; no exceptions escape.
    static FirmwareImage loadFile(const QString& path, const FirmwareLoadOptions& options = {});
    static FirmwareImage loadData(const QByteArray& data,
                                  const QString& sourceName = {},
                                  const FirmwareLoadOptions& options = {});
    static FirmwareFormat detectFormat(const QString& fileName, const QByteArray& data);
    static bool isSupportedFile(const QString& fileName);
    static QStringList supportedExtensions();
};

} // namespace swp

Q_DECLARE_METATYPE(swp::FirmwareImage)

