// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>
#include <QString>
#include <QtGlobal>

namespace swp {

// CRC-32/ISO-HDLC (the conventional Ethernet/zlib CRC-32).
// crc32("123456789") == 0xCBF43926.
quint32 crc32(const QByteArray& data);

// Incremental variant. Pass the previous return value as `seed` to continue a
// stream; crc32Update(0, data) equals crc32(data) when called on a whole buffer.
quint32 crc32Update(quint32 seed, const char* data, qsizetype size);

// SHA-256 digest of the supplied bytes. Always 32 bytes.
QByteArray sha256(const QByteArray& data);

// Lowercase hexadecimal encoding, for digests and display.
QString toHex(const QByteArray& bytes);

} // namespace swp

