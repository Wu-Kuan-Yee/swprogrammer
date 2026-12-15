// SPDX-License-Identifier: MIT
#pragma once

#include "core/backends/flashbackend.h"
#include "core/transport/serialtransport.h"

namespace swp {

// STK500v1 protocol over serial, targeting optiboot-style AVR bootloaders such
// as the Arduino Uno/Leonardo/Mega bootloaders. Supports sync, signature
// detection, chip erase, page programming, read-back verification, and leaving
// programming mode. DTR/RTS is pulsed on open to reset Arduino-compatible
// boards into their bootloader.
class Stk500Backend final : public FlashBackend {
public:
    explicit Stk500Backend(TransportFactory factory = {});

    BackendKind kind() const override { return BackendKind::Stk500Serial; }
    BackendCapabilities capabilities() const override;
    bool supportsImage(const FirmwareImage& image, QString* reason = nullptr) const override;
    FlashResult flash(const FlashContext& context) override;

private:
    TransportFactory m_factory;
};

} // namespace swp

