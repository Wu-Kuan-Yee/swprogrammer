// SPDX-License-Identifier: MIT
#include "core/checksum/checksum.h"

#include <QByteArray>

namespace swp {

// Placeholder implementation replaced by the firmware/checksum feature work.
quint32 crc32(const QByteArray& data)
{
    Q_UNUSED(data)
    return 0;
}

quint32 crc32Update(quint32 seed, const char* data, qsizetype size)
{
    Q_UNUSED(seed)
    Q_UNUSED(data)
    Q_UNUSED(size)
    return 0;
}

QByteArray sha256(const QByteArray& data)
{
    Q_UNUSED(data)
    return QByteArray(32, '\0');
}

QString toHex(const QByteArray& bytes)
{
    return QString::fromLatin1(bytes.toHex());
}

} // namespace swp

