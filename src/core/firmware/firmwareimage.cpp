// SPDX-License-Identifier: MIT
#include "core/firmware/firmwareimage.h"

namespace swp {

QString firmwareFormatKey(FirmwareFormat format)
{
    switch (format) {
    case FirmwareFormat::Raw:
        return QStringLiteral("raw");
    case FirmwareFormat::IntelHex:
        return QStringLiteral("intel-hex");
    case FirmwareFormat::SRecord:
        return QStringLiteral("srec");
    case FirmwareFormat::Uf2:
        return QStringLiteral("uf2");
    case FirmwareFormat::Elf:
        return QStringLiteral("elf");
    case FirmwareFormat::Unknown:
        break;
    }
    return QStringLiteral("unknown");
}

QString firmwareFormatDisplayName(FirmwareFormat format)
{
    switch (format) {
    case FirmwareFormat::Raw:
        return QStringLiteral("Raw binary");
    case FirmwareFormat::IntelHex:
        return QStringLiteral("Intel HEX");
    case FirmwareFormat::SRecord:
        return QStringLiteral("Motorola S-record");
    case FirmwareFormat::Uf2:
        return QStringLiteral("UF2");
    case FirmwareFormat::Elf:
        return QStringLiteral("ELF");
    case FirmwareFormat::Unknown:
        break;
    }
    return QStringLiteral("Unknown");
}

quint64 FirmwareImage::payloadSize() const
{
    quint64 total = 0;
    for (const FirmwareSegment& segment : segments)
        total += static_cast<quint64>(segment.data.size());
    return total;
}

quint64 FirmwareImage::minAddress() const
{
    quint64 result = 0;
    bool first = true;
    for (const FirmwareSegment& segment : segments) {
        if (first || segment.address < result) {
            result = segment.address;
            first = false;
        }
    }
    return first ? 0 : result;
}

quint64 FirmwareImage::maxAddress() const
{
    quint64 result = 0;
    for (const FirmwareSegment& segment : segments) {
        if (segment.endAddress() > result)
            result = segment.endAddress();
    }
    return result;
}

} // namespace swp
