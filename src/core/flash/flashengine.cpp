// SPDX-License-Identifier: MIT
#include "core/flash/flashengine.h"

#include "core/backends/backendregistry.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QMetaObject>
#include <QMetaType>
#include <QThread>

#include <exception>
#include <memory>
#include <utility>

namespace swp {

namespace {

QString unexpectedFailureMessage(const std::exception& exception)
{
    const QString detail = QString::fromLocal8Bit(exception.what()).trimmed();
    if (detail.isEmpty())
        return QCoreApplication::translate("Backends", "The flash operation failed unexpectedly.");
    return QCoreApplication::translate("Backends", "The flash operation failed unexpectedly: %1").arg(detail);
}

} // namespace

FlashEngine::FlashEngine(QObject* parent)
    : QObject(parent)
{
    qRegisterMetaType<FlashProgress>("swp::FlashProgress");
    qRegisterMetaType<LogEntry>("swp::LogEntry");
    qRegisterMetaType<FlashResult>("swp::FlashResult");
}

FlashEngine::~FlashEngine()
{
    cancel();
    QThread* thread = m_thread;
    m_thread = nullptr;
    if (thread) {
        // The worker only polls the atomic cancellation flag and never waits on
        // this object, so joining here cannot deadlock. Callbacks that are still
        // queued for delivery to this engine are discarded by QObject's
        // destructor once this body returns.
        thread->wait();
        delete thread;
    }
    m_running.store(false);
}

bool FlashEngine::isRunning() const
{
    return m_running.load();
}

bool FlashEngine::start(const FlashRequest& request)
{
    if (!request.image.isValid())
        return false;

    // Resolve the backend before claiming the engine so an unknown kind fails
    // cleanly and synchronously, without emitting any signals.
    std::shared_ptr<FlashBackend> backend;
    try {
        std::unique_ptr<FlashBackend> created = BackendRegistry::create(request.backend);
        if (!created)
            return false;
        backend = std::move(created);
    } catch (...) {
        return false;
    }

    bool expected = false;
    if (!m_running.compare_exchange_strong(expected, true))
        return false;
    m_cancelRequested.store(false);

    const std::atomic_bool* cancelFlag = &m_cancelRequested;

    // The worker runs the backend on a dedicated thread and marshals every
    // callback back to the thread that owns this engine. The engine outlives
    // the worker in every path: the destructor joins the thread before the
    // QObject base is destroyed.
    QThread* thread = nullptr;
    try {
        thread = QThread::create([this, request, backend, cancelFlag]() {
            FlashResult result;
            QElapsedTimer timer;
            timer.start();

            auto postLog = [this](LogLevel level, const QString& message) {
                LogEntry entry;
                entry.level = level;
                entry.message = message;
                entry.timestampMs = QDateTime::currentMSecsSinceEpoch();
                QMetaObject::invokeMethod(
                    this, [this, entry]() { emit this->log(entry); }, Qt::QueuedConnection);
            };

            try {
                FlashContext context;
                context.device = request.device;
                context.image = request.image;
                context.options = request.options;
                context.isCancelled = [cancelFlag]() {
                    return cancelFlag->load(std::memory_order_relaxed);
                };
                context.progress = [this](const FlashProgress& progress) {
                    QMetaObject::invokeMethod(
                        this,
                        [this, progress]() { emit this->progress(progress); },
                        Qt::QueuedConnection);
                };
                // Copy the logging callback; it captures only `this`, so it
                // stays valid for as long as the worker owns the context.
                context.log = postLog;
                result = backend->flash(context);
            } catch (const std::exception& exception) {
                result = FlashResult{};
                result.error = unexpectedFailureMessage(exception);
                postLog(LogLevel::Error, result.error);
            } catch (...) {
                result = FlashResult{};
                result.error = QCoreApplication::translate("Backends", "The flash operation failed unexpectedly.");
                postLog(LogLevel::Error, result.error);
            }

            if (result.elapsedMs <= 0)
                result.elapsedMs = timer.elapsed();

            QMetaObject::invokeMethod(
                this,
                [this, result]() { finishOnOwnerThread(result); },
                Qt::QueuedConnection);
        });
    } catch (...) {
        thread = nullptr;
    }

    if (!thread) {
        m_running.store(false);
        return false;
    }

    m_thread = thread;
    emit started();
    emit runningChanged();
    thread->start();
    return true;
}

void FlashEngine::cancel()
{
    m_cancelRequested.store(true);
}

void FlashEngine::waitForFinished()
{
    // Safe while a job is running on the engine's thread: the worker never
    // blocks on the owner thread, so it exits after observing cancellation or
    // finishing the operation. The queued finished() signal is delivered by the
    // event loop after this call returns.
    if (m_thread)
        m_thread->wait();
}

void FlashEngine::finishOnOwnerThread(const FlashResult& result)
{
    QThread* thread = m_thread;
    m_thread = nullptr;
    if (thread) {
        // The worker posts the result as its last action; join the (already
        // exiting) thread before reporting completion so a new start() from a
        // finished() slot can create a fresh worker immediately.
        thread->wait();
        delete thread;
    }

    m_running.store(false);
    emit finished(result);
    emit runningChanged();
}

} // namespace swp
