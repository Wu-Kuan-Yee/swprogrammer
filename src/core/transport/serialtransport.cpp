// SPDX-License-Identifier: MIT
#include "core/transport/serialtransport.h"

namespace swp {

bool isSerialTransportAvailable()
{
    return false;
}

std::unique_ptr<ByteTransport> defaultSerialTransportFactory(const QString& port,
                                                             qint32 baudRate,
                                                             bool evenParity)
{
    Q_UNUSED(port)
    Q_UNUSED(baudRate)
    Q_UNUSED(evenParity)
    return nullptr;
}

class SerialTransport::Private {};

SerialTransport::SerialTransport(QString port, qint32 baudRate, bool evenParity)
    : d(std::make_unique<Private>())
{
    Q_UNUSED(port)
    Q_UNUSED(baudRate)
    Q_UNUSED(evenParity)
}

SerialTransport::~SerialTransport() = default;

bool SerialTransport::open(QString* error)
{
    if (error)
        *error = QStringLiteral("Serial transport support is not available in this build.");
    return false;
}

void SerialTransport::close() {}

bool SerialTransport::isOpen() const
{
    return false;
}

bool SerialTransport::writeAll(const QByteArray& data, QString* error, int timeoutMs)
{
    Q_UNUSED(data)
    Q_UNUSED(timeoutMs)
    if (error)
        *error = QStringLiteral("Serial transport support is not available in this build.");
    return false;
}

QByteArray SerialTransport::readExact(qsizetype count, int timeoutMs, QString* error)
{
    Q_UNUSED(count)
    Q_UNUSED(timeoutMs)
    if (error)
        *error = QStringLiteral("Serial transport support is not available in this build.");
    return {};
}

void SerialTransport::clearInput() {}

void SerialTransport::setDtrRts(bool dtr, bool rts)
{
    Q_UNUSED(dtr)
    Q_UNUSED(rts)
}

} // namespace swp

