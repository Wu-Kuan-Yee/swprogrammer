// SPDX-License-Identifier: MIT
#include "core/checksum/checksum.h"

#include <QCryptographicHash>

#include <array>
#include <cstddef>

namespace swp {

namespace {

// Reflected CRC-32/ISO-HDLC lookup table for the reversed polynomial
// 0xEDB88320 (normal form 0x04C11DB7). Generated once at compile time.
constexpr std::array<quint32, 256> makeCrc32Table()
{
    std::array<quint32, 256> table{};
    for (std::size_t index = 0; index < table.size(); ++index) {
        quint32 value = static_cast<quint32>(index);
        for (int bit = 0; bit < 8; ++bit)
            value = (value & 1u) ? (0xEDB88320u ^ (value >> 1)) : (value >> 1);
        table[index] = value;
    }
    return table;
}

constexpr std::array<quint32, 256> kCrc32Table = makeCrc32Table();

} // namespace

quint32 crc32Update(quint32 seed, const char* data, qsizetype size)
{
    if (!data || size <= 0)
        return seed;

    // The published CRC value is the bitwise inverse of the internal register.
    quint32 crc = ~seed;
    const auto* bytes = reinterpret_cast<const quint8*>(data);
    for (qsizetype i = 0; i < size; ++i)
        crc = kCrc32Table[(crc ^ bytes[i]) & 0xFFu] ^ (crc >> 8);
    return ~crc;
}

quint32 crc32(const QByteArray& data)
{
    if (data.isEmpty())
        return 0;
    return crc32Update(0, data.constData(), data.size());
}

QByteArray sha256(const QByteArray& data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}

QString toHex(const QByteArray& bytes)
{
    return QString::fromLatin1(bytes.toHex());
}

} // namespace swp
