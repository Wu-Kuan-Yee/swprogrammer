// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>
#include <QString>
#include <QtGlobal>

namespace swp {

// CRC-32/ISO-HDLC (the conventional Ethernet/zlib CRC-32).
// crc32("123456789") == 0xCBF43926; the CRC of an empty buffer is 0.
quint32 crc32(const QByteArray& data);

// Incremental variant. Pass the previous return value as `seed` to continue a
// stream; crc32Update(0, data) equals crc32(data) when called on a whole buffer.
// The seed is the finalized CRC value (not the raw internal register), so
// crc32Update(crc32(a), b.constData(), b.size()) equals crc32(a + b).
// A null pointer or a size of zero or less leaves the seed unchanged.
quint32 crc32Update(quint32 seed, const char* data, qsizetype size);

// SHA-256 digest of the supplied bytes. Always 32 bytes; the digest of an
// empty buffer is the standard SHA-256 empty-input vector.
QByteArray sha256(const QByteArray& data);

// Lowercase hexadecimal encoding, for digests and display.
QString toHex(const QByteArray& bytes);

} // namespace swp
