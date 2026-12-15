// SPDX-License-Identifier: MIT
#pragma once

#include "core/transport/bytetransport.h"

#include <QString>
#include <QStringList>
#include <QtGlobal>

#include <functional>
#include <memory>

namespace swp {

// Factory used by serial bootloader backends. Tests inject a fake factory to
// exercise protocol logic without hardware; production code uses
// defaultSerialTransportFactory().
// Arguments: port path, baud rate, even parity (STM32 uses 8E1, AVR uses 8N1).
using TransportFactory =
    std::function<std::unique_ptr<ByteTransport>(const QString& port, qint32 baudRate, bool evenParity)>;

// True when this build has Qt Serial Port support compiled in.
bool isSerialTransportAvailable();

// Returns a transport, or nullptr when serial support is unavailable. The
// caller checks isSerialTransportAvailable() first to produce a clear error.
std::unique_ptr<ByteTransport> defaultSerialTransportFactory(const QString& port,
                                                             qint32 baudRate,
                                                             bool evenParity);

// Opens the platform serial port with 8 data bits, 1 stop bit, no flow control
// and the requested parity. Only available when SWP_HAS_SERIALPORT is defined;
// the implementation file is compiled conditionally.
class SerialTransport final : public ByteTransport {
public:
    SerialTransport(QString port, qint32 baudRate, bool evenParity);
    ~SerialTransport() override;

    bool open(QString* error) override;
    void close() override;
    bool isOpen() const override;
    bool writeAll(const QByteArray& data, QString* error, int timeoutMs) override;
    QByteArray readExact(qsizetype count, int timeoutMs, QString* error) override;
    void clearInput() override;
    void setDtrRts(bool dtr, bool rts) override;

private:
    class Private;
    std::unique_ptr<Private> d;
};

} // namespace swp

