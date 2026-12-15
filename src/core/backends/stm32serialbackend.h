// SPDX-License-Identifier: MIT
#pragma once

#include "core/backends/flashbackend.h"
#include "core/transport/serialtransport.h"

namespace swp {

// STM32 system bootloader over UART/USART, implementing the command set from
// ST AN3155: synchronization, GET/GET ID, extended erase, write memory, read
// memory, and GO. The target must be started in system bootloader mode (BOOT0
// high, or the board's bootloader button held) before flashing.
//
// The backend is transport-agnostic; tests inject a fake TransportFactory that
// speaks the AN3155 wire protocol.
class Stm32SerialBackend final : public FlashBackend {
public:
    explicit Stm32SerialBackend(TransportFactory factory = {});

    BackendKind kind() const override { return BackendKind::Stm32Serial; }
    BackendCapabilities capabilities() const override;
    bool supportsImage(const FirmwareImage& image, QString* reason = nullptr) const override;
    FlashResult flash(const FlashContext& context) override;

private:
    TransportFactory m_factory;
};

} // namespace swp

