// SPDX-License-Identifier: MIT
#include "core/backends/stm32serialbackend.h"

namespace swp {

Stm32SerialBackend::Stm32SerialBackend(TransportFactory factory)
    : m_factory(std::move(factory))
{
}

BackendCapabilities Stm32SerialBackend::capabilities() const
{
    return backendCapabilities(BackendKind::Stm32Serial);
}

bool Stm32SerialBackend::supportsImage(const FirmwareImage& image, QString* reason) const
{
    if (!image.isValid()) {
        if (reason)
            *reason = QStringLiteral("The firmware image is not valid.");
        return false;
    }
    return true;
}

FlashResult Stm32SerialBackend::flash(const FlashContext& context)
{
    Q_UNUSED(context)
    FlashResult result;
    result.error = QStringLiteral("The STM32 bootloader backend is not available in this build.");
    return result;
}

} // namespace swp

