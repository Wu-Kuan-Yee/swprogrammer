// SPDX-License-Identifier: MIT
#include "core/backends/openocdbackend.h"

namespace swp {

BackendCapabilities OpenOcdBackend::capabilities() const
{
    return backendCapabilities(BackendKind::OpenOcd);
}

bool OpenOcdBackend::supportsImage(const FirmwareImage& image, QString* reason) const
{
    if (!image.isValid()) {
        if (reason)
            *reason = QStringLiteral("The firmware image is not valid.");
        return false;
    }
    return true;
}

QStringList OpenOcdBackend::buildArguments(const FlashOptions& options,
                                           const FirmwareImage& image,
                                           QString* error)
{
    Q_UNUSED(options)
    Q_UNUSED(image)
    if (error)
        *error = QStringLiteral("The OpenOCD backend is not available in this build.");
    return {};
}

FlashResult OpenOcdBackend::flash(const FlashContext& context)
{
    Q_UNUSED(context)
    FlashResult result;
    result.error = QStringLiteral("The OpenOCD backend is not available in this build.");
    return result;
}

} // namespace swp

