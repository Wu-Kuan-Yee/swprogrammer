// SPDX-License-Identifier: MIT
#include "core/backends/simulatorbackend.h"

namespace swp {

BackendCapabilities SimulatorBackend::capabilities() const
{
    return backendCapabilities(BackendKind::Simulator);
}

bool SimulatorBackend::supportsImage(const FirmwareImage& image, QString* reason) const
{
    if (!image.isValid()) {
        if (reason)
            *reason = QStringLiteral("The firmware image is not valid.");
        return false;
    }
    return true;
}

FlashResult SimulatorBackend::flash(const FlashContext& context)
{
    Q_UNUSED(context)
    FlashResult result;
    result.error = QStringLiteral("The simulator backend is not available in this build.");
    return result;
}

} // namespace swp

