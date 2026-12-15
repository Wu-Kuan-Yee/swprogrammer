// SPDX-License-Identifier: MIT
#include "core/backends/uf2backend.h"

namespace swp {

BackendCapabilities Uf2Backend::capabilities() const
{
    return backendCapabilities(BackendKind::Uf2);
}

bool Uf2Backend::supportsImage(const FirmwareImage& image, QString* reason) const
{
    if (!image.isValid()) {
        if (reason)
            *reason = QStringLiteral("The firmware image is not valid.");
        return false;
    }
    return true;
}

bool Uf2Backend::readVolumeInfo(const QString& volumePath, QString* boardId, QString* model)
{
    Q_UNUSED(volumePath)
    Q_UNUSED(boardId)
    Q_UNUSED(model)
    return false;
}

FlashResult Uf2Backend::flash(const FlashContext& context)
{
    Q_UNUSED(context)
    FlashResult result;
    result.error = QStringLiteral("The UF2 backend is not available in this build.");
    return result;
}

} // namespace swp

