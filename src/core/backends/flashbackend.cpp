// SPDX-License-Identifier: MIT
#include "core/backends/flashbackend.h"

namespace swp {

QString flashPhaseKey(FlashPhase phase)
{
    switch (phase) {
    case FlashPhase::Idle:
        return QStringLiteral("idle");
    case FlashPhase::Preparing:
        return QStringLiteral("preparing");
    case FlashPhase::Erasing:
        return QStringLiteral("erasing");
    case FlashPhase::Writing:
        return QStringLiteral("writing");
    case FlashPhase::Verifying:
        return QStringLiteral("verifying");
    case FlashPhase::Resetting:
        return QStringLiteral("resetting");
    case FlashPhase::Completed:
        return QStringLiteral("completed");
    case FlashPhase::Failed:
        return QStringLiteral("failed");
    case FlashPhase::Cancelled:
        return QStringLiteral("cancelled");
    }
    return QStringLiteral("idle");
}

QString logLevelKey(LogLevel level)
{
    switch (level) {
    case LogLevel::Debug:
        return QStringLiteral("debug");
    case LogLevel::Info:
        return QStringLiteral("info");
    case LogLevel::Success:
        return QStringLiteral("success");
    case LogLevel::Warning:
        return QStringLiteral("warning");
    case LogLevel::Error:
        return QStringLiteral("error");
    }
    return QStringLiteral("info");
}

} // namespace swp

