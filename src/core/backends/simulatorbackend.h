// SPDX-License-Identifier: MIT
#pragma once

#include "core/backends/flashbackend.h"

namespace swp {

// Deterministic virtual target used for demos, UI development, and end-to-end
// tests. It performs the same phases as real hardware (erase, write, verify,
// reset) with realistic progress reporting and never touches an I/O device.
class SimulatorBackend final : public FlashBackend {
public:
    SimulatorBackend() = default;

    BackendKind kind() const override { return BackendKind::Simulator; }
    BackendCapabilities capabilities() const override;
    bool supportsImage(const FirmwareImage& image, QString* reason = nullptr) const override;
    FlashResult flash(const FlashContext& context) override;
};

} // namespace swp

