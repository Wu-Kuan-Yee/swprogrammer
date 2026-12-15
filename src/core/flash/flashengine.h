// SPDX-License-Identifier: MIT
#pragma once

#include "core/backends/flashbackend.h"

#include <QObject>
#include <QString>

#include <atomic>

class QThread;

namespace swp {

class FlashEngine : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ isRunning NOTIFY runningChanged)

public:
    explicit FlashEngine(QObject* parent = nullptr);
    ~FlashEngine() override;

    bool isRunning() const;

    // Starts one flash operation on a dedicated worker thread. Returns false
    // without emitting anything if a job is already running or the request is
    // invalid. Signals are delivered on the thread that owns the engine.
    bool start(const FlashRequest& request);

    // Requests cooperative cancellation. Safe to call from any thread.
    void cancel();

    // Blocks until the worker has finished. Intended for tests and shutdown;
    // the worker still emits its signals through the event loop, so callers
    // that need signals should use QSignalSpy::wait() instead.
    void waitForFinished();

signals:
    void started();
    void progress(const swp::FlashProgress& progress);
    void log(const swp::LogEntry& entry);
    void finished(const swp::FlashResult& result);
    void runningChanged();

private:
    void finishOnOwnerThread(const FlashResult& result);

    // Owned by the engine's thread. Cleared before finished() is emitted.
    QThread* m_thread = nullptr;
    std::atomic_bool m_running{false};
    std::atomic_bool m_cancelRequested{false};
};

} // namespace swp

