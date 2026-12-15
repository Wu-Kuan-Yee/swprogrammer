// SPDX-License-Identifier: MIT
#include "core/backends/backendkind.h"

#include <QCoreApplication>

namespace swp {

QString backendKindKey(BackendKind kind)
{
    switch (kind) {
    case BackendKind::Simulator:
        return QStringLiteral("simulator");
    case BackendKind::Stm32Serial:
        return QStringLiteral("stm32");
    case BackendKind::Stk500Serial:
        return QStringLiteral("stk500");
    case BackendKind::Uf2:
        return QStringLiteral("uf2");
    case BackendKind::OpenOcd:
        return QStringLiteral("openocd");
    }
    return QStringLiteral("unknown");
}

bool backendKindFromKey(const QString& key, BackendKind* kind)
{
    const QString normalized = key.trimmed().toLower();
    BackendKind result;
    if (normalized == QStringLiteral("simulator"))
        result = BackendKind::Simulator;
    else if (normalized == QStringLiteral("stm32"))
        result = BackendKind::Stm32Serial;
    else if (normalized == QStringLiteral("stk500"))
        result = BackendKind::Stk500Serial;
    else if (normalized == QStringLiteral("uf2"))
        result = BackendKind::Uf2;
    else if (normalized == QStringLiteral("openocd"))
        result = BackendKind::OpenOcd;
    else
        return false;
    if (kind)
        *kind = result;
    return true;
}

QString backendDisplayName(BackendKind kind)
{
    switch (kind) {
    case BackendKind::Simulator:
        return QCoreApplication::translate("Backends", "Virtual target");
    case BackendKind::Stm32Serial:
        return QCoreApplication::translate("Backends", "STM32 UART bootloader");
    case BackendKind::Stk500Serial:
        return QCoreApplication::translate("Backends", "AVR STK500 bootloader");
    case BackendKind::Uf2:
        return QCoreApplication::translate("Backends", "UF2 bootloader");
    case BackendKind::OpenOcd:
        return QCoreApplication::translate("Backends", "OpenOCD debug probe");
    }
    return {};
}

QString backendShortDescription(BackendKind kind)
{
    switch (kind) {
    case BackendKind::Simulator:
        return QCoreApplication::translate("Backends", "Simulated flash target for demos and testing");
    case BackendKind::Stm32Serial:
        return QCoreApplication::translate("Backends", "STM32 system bootloader over serial (AN3155)");
    case BackendKind::Stk500Serial:
        return QCoreApplication::translate("Backends", "AVR optiboot-compatible bootloader over serial");
    case BackendKind::Uf2:
        return QCoreApplication::translate("Backends", "USB mass-storage UF2 bootloader");
    case BackendKind::OpenOcd:
        return QCoreApplication::translate("Backends", "SWD/JTAG target driven by OpenOCD");
    }
    return {};
}

BackendCapabilities backendCapabilities(BackendKind kind)
{
    BackendCapabilities caps;
    switch (kind) {
    case BackendKind::Simulator:
        caps.erase = true;
        caps.verify = true;
        caps.reset = true;
        break;
    case BackendKind::Stm32Serial:
        caps.erase = true;
        caps.verify = true;
        caps.reset = true;
        break;
    case BackendKind::Stk500Serial:
        caps.erase = true;
        caps.verify = true;
        caps.reset = true;
        break;
    case BackendKind::Uf2:
        caps.erase = false;
        caps.verify = false;
        caps.reset = false;
        caps.rawAddress = false;
        caps.requiresUf2 = true;
        break;
    case BackendKind::OpenOcd:
        caps.erase = false;
        caps.verify = true;
        caps.reset = true;
        break;
    }
    return caps;
}

} // namespace swp

