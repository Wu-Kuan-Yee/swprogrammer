// SPDX-License-Identifier: MIT
#include "core/backends/stk500backend.h"

namespace swp {

Stk500Backend::Stk500Backend(TransportFactory factory)
    : m_factory(std::move(factory))
{
}

BackendCapabilities Stk500Backend::capabilities() const
{
    return backendCapabilities(BackendKind::Stk500Serial);
}

bool Stk500Backend::supportsImage(const FirmwareImage& image, QString* reason) const
{
    if (!image.isValid()) {
        if (reason)
            *reason = QStringLiteral("The firmware image is not valid.");
        return false;
    }
    return true;
}

FlashResult Stk500Backend::flash(const FlashContext& context)
{
    Q_UNUSED(context)
    FlashResult result;
    result.error = QStringLiteral("The STK500 backend is not available in this build.");
    return result;
}

} // namespace swp

