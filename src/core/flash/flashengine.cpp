// SPDX-License-Identifier: MIT
#include "core/flash/flashengine.h"

#include <QMetaType>
#include <QThread>

namespace swp {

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
    waitForFinished();
}

bool FlashEngine::isRunning() const
{
    return m_running.load();
}

bool FlashEngine::start(const FlashRequest& request)
{
    Q_UNUSED(request)
    return false;
}

void FlashEngine::cancel()
{
    m_cancelRequested.store(true);
}

void FlashEngine::waitForFinished()
{
    if (m_thread)
        m_thread->wait();
}

void FlashEngine::finishOnOwnerThread(const FlashResult& result)
{
    m_running.store(false);
    emit finished(result);
    emit runningChanged();
}

} // namespace swp

