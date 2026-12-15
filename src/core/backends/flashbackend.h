// SPDX-License-Identifier: MIT
#pragma once

#include "core/backends/backendkind.h"
#include "core/devices/devicedescriptor.h"
#include "core/firmware/firmwareimage.h"

#include <QMetaType>
#include <QString>
#include <QtGlobal>

#include <functional>

namespace swp {

enum class FlashPhase {
    Idle,
    Preparing,
    Erasing,
    Writing,
    Verifying,
    Resetting,
    Completed,
    Failed,
    Cancelled,
};

// Stable lowercase keys used by the UI and logs.
QString flashPhaseKey(FlashPhase phase);

enum class LogLevel {
    Debug,
    Info,
    Success,
    Warning,
    Error,
};

QString logLevelKey(LogLevel level);

struct FlashOptions {
    bool erase = true;
    bool verify = true;
    bool reset = true;

    // Shared serial baud rate for STM32 and AVR bootloaders.
    qint32 baudRate = 115200;

    // OpenOCD configuration. Adapter/target values are OpenOCD config file
    // names relative to OpenOCD's scripts directory (or absolute paths).
    QString adapterConfig = QStringLiteral("interface/cmsis-dap.cfg");
    QString targetConfig = QStringLiteral("target/stm32f4x.cfg");
    QString transport = QStringLiteral("swd");
    QString openOcdPath;

    // Internal simulator throughput. Not exposed in the UI; tests may lower or
    // raise it to keep runs fast.
    int simulatorSpeedKBps = 160;
};

struct FlashProgress {
    FlashPhase phase = FlashPhase::Idle;
    double overallFraction = 0.0; // 0..1 across erase + write + verify + reset
    double phaseFraction = 0.0;   // 0..1 within the current phase
    quint64 bytesDone = 0;
    quint64 bytesTotal = 0;
    double bytesPerSecond = 0.0;
    qint64 etaSeconds = -1; // -1 when unknown
    bool indeterminate = false;
};

struct LogEntry {
    LogLevel level = LogLevel::Info;
    QString message;
    qint64 timestampMs = 0;
};

struct FlashRequest {
    QString deviceId;
    BackendKind backend = BackendKind::Simulator;
    DeviceDescriptor device;
    FirmwareImage image;
    FlashOptions options;
};

struct FlashResult {
    bool success = false;
    bool cancelled = false;
    QString error;
    quint64 bytesWritten = 0;
    quint64 bytesVerified = 0;
    qint64 elapsedMs = 0;
    QString summary;
};

// Passed to backends for one flash operation. Backends run on a worker thread.
// Callbacks are safe to invoke from that thread; the engine marshals them to
// the GUI thread.
struct FlashContext {
    DeviceDescriptor device;
    FirmwareImage image;
    FlashOptions options;
    std::function<void(const FlashProgress&)> progress;
    std::function<void(LogLevel, const QString&)> log;
    std::function<bool()> isCancelled;

    bool cancellationRequested() const { return isCancelled && isCancelled(); }

    void reportProgress(const FlashProgress& value) const
    {
        if (progress)
            progress(value);
    }

    void reportLog(LogLevel level, const QString& message) const
    {
        if (log)
            log(level, message);
    }
};

class FlashBackend {
public:
    virtual ~FlashBackend() = default;

    virtual BackendKind kind() const = 0;
    virtual BackendCapabilities capabilities() const = 0;

    // Quick, side-effect-free compatibility check for the chosen image. Returns
    // false and fills `reason` with a user-facing explanation when unsupported.
    virtual bool supportsImage(const FirmwareImage& image, QString* reason = nullptr) const = 0;

    // Performs the complete operation described by the image and options.
    // Implementations must never throw; all failures are returned in
    // FlashResult. Cancellation is cooperative and should be checked between
    // short chunks as well as before and after phases.
    virtual FlashResult flash(const FlashContext& context) = 0;
};

} // namespace swp

Q_DECLARE_METATYPE(swp::FlashProgress)
Q_DECLARE_METATYPE(swp::LogEntry)
Q_DECLARE_METATYPE(swp::FlashResult)

