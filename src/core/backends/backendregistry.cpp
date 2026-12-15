// SPDX-License-Identifier: MIT
#include "core/backends/backendregistry.h"

#include "core/backends/openocdbackend.h"
#include "core/backends/simulatorbackend.h"
#include "core/backends/stk500backend.h"
#include "core/backends/stm32serialbackend.h"
#include "core/backends/uf2backend.h"

namespace swp {

std::unique_ptr<FlashBackend> BackendRegistry::create(BackendKind kind)
{
    switch (kind) {
    case BackendKind::Simulator:
        return std::make_unique<SimulatorBackend>();
    case BackendKind::Stm32Serial:
        return std::make_unique<Stm32SerialBackend>();
    case BackendKind::Stk500Serial:
        return std::make_unique<Stk500Backend>();
    case BackendKind::Uf2:
        return std::make_unique<Uf2Backend>();
    case BackendKind::OpenOcd:
        return std::make_unique<OpenOcdBackend>();
    }
    return nullptr;
}

BackendCapabilities BackendRegistry::capabilities(BackendKind kind)
{
    return backendCapabilities(kind);
}

bool BackendRegistry::supportsImage(BackendKind kind, const FirmwareImage& image, QString* reason)
{
    const std::unique_ptr<FlashBackend> backend = create(kind);
    if (!backend)
        return false;
    return backend->supportsImage(image, reason);
}

QStringList BackendRegistry::allKeys()
{
    return {
        backendKindKey(BackendKind::Simulator),
        backendKindKey(BackendKind::Stm32Serial),
        backendKindKey(BackendKind::Stk500Serial),
        backendKindKey(BackendKind::Uf2),
        backendKindKey(BackendKind::OpenOcd),
    };
}

} // namespace swp

