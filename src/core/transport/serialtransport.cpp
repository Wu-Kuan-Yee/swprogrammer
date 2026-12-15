// SPDX-License-Identifier: MIT
#include "core/transport/serialtransport.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>

#include <utility>

#if defined(SWP_HAS_SERIALPORT) && SWP_HAS_SERIALPORT
#include <QSerialPort>
#define SWP_SERIAL_TRANSPORT_ENABLED 1
#else
#define SWP_SERIAL_TRANSPORT_ENABLED 0
#endif

namespace swp {

namespace {

#if SWP_SERIAL_TRANSPORT_ENABLED
constexpr int kIoPollSliceMs = 100;
#endif

void setError(QString* error, const QString& message)
{
    if (error)
        *error = message;
}

#if SWP_SERIAL_TRANSPORT_ENABLED
QString serialPortNotOpenForWrite(const QString& portName)
{
    return QCoreApplication::translate("SerialTransport", "Cannot write to serial port %1 because it is not open.").arg(portName);
}

QString serialPortNotOpenForRead(const QString& portName)
{
    return QCoreApplication::translate("SerialTransport", "Cannot read from serial port %1 because it is not open.").arg(portName);
}
#else
QString serialTransportUnavailable()
{
    return QCoreApplication::translate("SerialTransport", "Serial port support is not available in this build.");
}
#endif

} // namespace

// The QSerialPort member is hidden behind the PIMPL so that this header does not
// depend on Qt Serial Port and so the object can be created and used entirely on
// a worker thread without an event loop.
class SerialTransport::Private {
public:
    QString portName;
    qint32 baudRate = 115200;
    bool evenParity = false;

#if SWP_SERIAL_TRANSPORT_ENABLED
    QSerialPort port;
#endif
};

bool isSerialTransportAvailable()
{
#if SWP_SERIAL_TRANSPORT_ENABLED
    return true;
#else
    return false;
#endif
}

std::unique_ptr<ByteTransport> defaultSerialTransportFactory(const QString& port,
                                                             qint32 baudRate,
                                                             bool evenParity)
{
#if SWP_SERIAL_TRANSPORT_ENABLED
    return std::make_unique<SerialTransport>(port, baudRate, evenParity);
#else
    Q_UNUSED(port)
    Q_UNUSED(baudRate)
    Q_UNUSED(evenParity)
    return nullptr;
#endif
}

SerialTransport::SerialTransport(QString port, qint32 baudRate, bool evenParity)
    : d(std::make_unique<Private>())
{
    d->portName = std::move(port);
    d->baudRate = baudRate;
    d->evenParity = evenParity;
}

SerialTransport::~SerialTransport()
{
    close();
}

bool SerialTransport::open(QString* error)
{
#if SWP_SERIAL_TRANSPORT_ENABLED
    if (d->port.isOpen()) {
        if (error)
            error->clear();
        return true;
    }
    if (d->portName.trimmed().isEmpty()) {
        setError(error, QCoreApplication::translate("SerialTransport", "No serial port name was provided."));
        return false;
    }
    if (d->baudRate <= 0) {
        setError(error, QCoreApplication::translate("SerialTransport", "Invalid serial baud rate %1.").arg(d->baudRate));
        return false;
    }

    // 8 data bits, 1 stop bit, no flow control; parity is selected by the
    // protocol (even for STM32 AN3155, none for AVR STK500).
    d->port.setPortName(d->portName);
    if (!d->port.setBaudRate(d->baudRate)) {
        setError(error, QCoreApplication::translate("SerialTransport", "The baud rate %1 is not supported by serial port %2: %3")
                            .arg(d->baudRate)
                            .arg(d->portName, d->port.errorString()));
        return false;
    }
    if (!d->port.setDataBits(QSerialPort::Data8) || !d->port.setStopBits(QSerialPort::OneStop)
        || !d->port.setFlowControl(QSerialPort::NoFlowControl)
        || !d->port.setParity(d->evenParity ? QSerialPort::EvenParity : QSerialPort::NoParity)) {
        setError(error, QCoreApplication::translate("SerialTransport", "Could not configure serial port %1: %2")
                            .arg(d->portName, d->port.errorString()));
        return false;
    }

    if (!d->port.open(QIODevice::ReadWrite)) {
        QString message = QCoreApplication::translate("SerialTransport", "Could not open serial port %1: %2")
                              .arg(d->portName, d->port.errorString());
        // Make the most common failures actionable instead of leaving the user
        // with a raw OS error string.
        switch (d->port.error()) {
        case QSerialPort::DeviceNotFoundError:
            message += QLatin1Char(' ')
                + QCoreApplication::translate("SerialTransport", "Check that the device is connected and that the port name is correct.");
            break;
        case QSerialPort::PermissionError:
            message += QLatin1Char(' ')
                + QCoreApplication::translate("SerialTransport", "Check that the current user has permission to access the port (for example, membership in the dialout group).");
            break;
        case QSerialPort::OpenError:
        case QSerialPort::ResourceError:
            message += QLatin1Char(' ')
                + QCoreApplication::translate("SerialTransport", "The port may be in use by another application.");
            break;
        default:
            break;
        }
        setError(error, message);
        return false;
    }

    d->port.clearError();
    if (error)
        error->clear();
    return true;
#else
    setError(error, serialTransportUnavailable());
    return false;
#endif
}

void SerialTransport::close()
{
#if SWP_SERIAL_TRANSPORT_ENABLED
    if (d->port.isOpen())
        d->port.close();
#else
    // Nothing to release in builds without Qt Serial Port.
#endif
}

bool SerialTransport::isOpen() const
{
#if SWP_SERIAL_TRANSPORT_ENABLED
    return d->port.isOpen();
#else
    return false;
#endif
}

bool SerialTransport::writeAll(const QByteArray& data, QString* error, int timeoutMs)
{
#if SWP_SERIAL_TRANSPORT_ENABLED
    if (!d->port.isOpen()) {
        setError(error, serialPortNotOpenForWrite(d->portName));
        return false;
    }
    if (data.isEmpty()) {
        if (error)
            error->clear();
        return true;
    }

    const int effectiveTimeout = qMax(1, timeoutMs);
    QElapsedTimer timer;
    timer.start();

    const auto remainingMs = [&timer, effectiveTimeout]() {
        return static_cast<qint64>(effectiveTimeout) - timer.elapsed();
    };
    const auto timeoutError = [&]() {
        return QCoreApplication::translate("SerialTransport", "Timed out after %1 ms while writing %2 byte(s) to serial port %3.")
            .arg(effectiveTimeout)
            .arg(data.size())
            .arg(d->portName);
    };
    const auto ioError = [&]() {
        return QCoreApplication::translate("SerialTransport", "Failed to write to serial port %1: %2")
            .arg(d->portName, d->port.errorString());
    };

    qsizetype offset = 0;
    while (offset < data.size() || d->port.bytesToWrite() > 0) {
        if (offset < data.size()) {
            const qint64 written = d->port.write(data.constData() + offset,
                                                 static_cast<qint64>(data.size() - offset));
            if (written < 0) {
                setError(error, ioError());
                return false;
            }
            offset += static_cast<qsizetype>(written);
            if (written == 0 && d->port.bytesToWrite() == 0) {
                // The port accepted nothing and has nothing buffered; back off
                // briefly instead of spinning until the deadline.
                if (remainingMs() <= 0) {
                    setError(error, timeoutError());
                    return false;
                }
                QThread::msleep(1);
            }
        }

        // Flush everything accepted by QSerialPort before returning; a partial
        // write must never be reported as success.
        while (d->port.bytesToWrite() > 0) {
            const qint64 remaining = remainingMs();
            if (remaining <= 0) {
                setError(error, timeoutError());
                return false;
            }
            const int waitMs = static_cast<int>(qMin<qint64>(remaining, kIoPollSliceMs));
            if (!d->port.waitForBytesWritten(waitMs)) {
                const QSerialPort::SerialPortError portError = d->port.error();
                if (portError != QSerialPort::NoError && portError != QSerialPort::TimeoutError) {
                    setError(error, ioError());
                    return false;
                }
                if (remainingMs() <= 0) {
                    setError(error, timeoutError());
                    return false;
                }
            }
        }

        if (offset < data.size() && remainingMs() <= 0) {
            setError(error, timeoutError());
            return false;
        }
    }

    d->port.clearError();
    if (error)
        error->clear();
    return true;
#else
    Q_UNUSED(data)
    Q_UNUSED(timeoutMs)
    setError(error, serialTransportUnavailable());
    return false;
#endif
}

QByteArray SerialTransport::readExact(qsizetype count, int timeoutMs, QString* error)
{
    if (count == 0) {
        if (error)
            error->clear();
        return {};
    }

#if SWP_SERIAL_TRANSPORT_ENABLED
    if (count < 0) {
        setError(error, QCoreApplication::translate("SerialTransport", "Invalid read size %1.").arg(count));
        return {};
    }
    if (!d->port.isOpen()) {
        setError(error, serialPortNotOpenForRead(d->portName));
        return {};
    }

    const int effectiveTimeout = qMax(0, timeoutMs);
    QElapsedTimer timer;
    timer.start();

    const auto timeoutError = [&]() {
        return QCoreApplication::translate("SerialTransport", "Timed out after %1 ms while reading %2 byte(s) from serial port %3.")
            .arg(effectiveTimeout)
            .arg(count)
            .arg(d->portName);
    };
    const auto ioError = [&]() {
        return QCoreApplication::translate("SerialTransport", "Failed to read from serial port %1: %2")
            .arg(d->portName, d->port.errorString());
    };

    QByteArray result;
    result.reserve(count);
    while (result.size() < count) {
        const qint64 available = d->port.bytesAvailable();
        if (available > 0) {
            const QByteArray chunk = d->port.read(static_cast<qint64>(qMin<qint64>(available, count - result.size())));
            if (!chunk.isEmpty()) {
                result.append(chunk);
                continue;
            }
            const QSerialPort::SerialPortError portError = d->port.error();
            if (portError != QSerialPort::NoError && portError != QSerialPort::TimeoutError) {
                setError(error, ioError());
                return {};
            }
        }

        const qint64 remaining = static_cast<qint64>(effectiveTimeout) - timer.elapsed();
        if (remaining <= 0) {
            setError(error, timeoutError());
            return {};
        }
        const int waitMs = static_cast<int>(qMin<qint64>(remaining, kIoPollSliceMs));
        if (!d->port.waitForReadyRead(waitMs)) {
            const QSerialPort::SerialPortError portError = d->port.error();
            if (portError != QSerialPort::NoError && portError != QSerialPort::TimeoutError) {
                setError(error, ioError());
                return {};
            }
            if (static_cast<qint64>(effectiveTimeout) - timer.elapsed() <= 0) {
                setError(error, timeoutError());
                return {};
            }
        }
    }

    // A completed read makes any earlier wait-timeout error stale.
    d->port.clearError();
    if (error)
        error->clear();
    return result;
#else
    Q_UNUSED(timeoutMs)
    setError(error, serialTransportUnavailable());
    return {};
#endif
}

void SerialTransport::clearInput()
{
#if SWP_SERIAL_TRANSPORT_ENABLED
    if (!d->port.isOpen())
        return;
    d->port.clear(QSerialPort::Input);
    d->port.readAll();
    d->port.clearError();
#endif
}

void SerialTransport::setDtrRts(bool dtr, bool rts)
{
#if SWP_SERIAL_TRANSPORT_ENABLED
    if (!d->port.isOpen())
        return;
    // Modem control lines are unavailable on some virtual and USB CDC ports;
    // failures are intentionally ignored so reset pulses remain best effort.
    d->port.setDataTerminalReady(dtr);
    d->port.setRequestToSend(rts);
#else
    Q_UNUSED(dtr)
    Q_UNUSED(rts)
#endif
}

} // namespace swp
