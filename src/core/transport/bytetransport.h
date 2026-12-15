// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>
#include <QString>

namespace swp {

// Minimal blocking byte-stream abstraction shared by serial bootloader
// protocols. Operations are expected to be called from a worker thread; they
// never touch QML or the GUI thread. Implementations must honour timeouts and
// report human-friendly errors through `error`.
class ByteTransport {
public:
    virtual ~ByteTransport() = default;

    virtual bool open(QString* error) = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;

    // Writes every byte or fails. timeoutMs applies to the whole call.
    virtual bool writeAll(const QByteArray& data, QString* error, int timeoutMs = 2000) = 0;

    // Reads exactly `count` bytes or fails on timeout/error. Returns an empty
    // array and sets `error` on failure. A zero count succeeds immediately.
    virtual QByteArray readExact(qsizetype count, int timeoutMs, QString* error) = 0;

    // Discards any pending input. Used before synchronization and after errors.
    virtual void clearInput() = 0;

    // Sets DTR/RTS lines where the underlying transport supports it. Default is
    // a no-op so test doubles and transports without modem lines stay simple.
    virtual void setDtrRts(bool dtr, bool rts)
    {
        Q_UNUSED(dtr)
        Q_UNUSED(rts)
    }
};

} // namespace swp

