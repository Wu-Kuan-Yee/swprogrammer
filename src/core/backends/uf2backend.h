// SPDX-License-Identifier: MIT
#pragma once

#include "core/backends/flashbackend.h"

namespace swp {

// UF2 USB mass-storage bootloader backend (RP2040, nRF52, SAMD, ESP32-S2/S3,
// and other UF2-compatible bootloaders). Copies the UF2 container to the
// mounted bootloader volume in bounded chunks. The bootloader validates each
// 512-byte block and reboots automatically once the copy completes.
class Uf2Backend final : public FlashBackend {
public:
    Uf2Backend() = default;

    BackendKind kind() const override { return BackendKind::Uf2; }
    BackendCapabilities capabilities() const override;
    bool supportsImage(const FirmwareImage& image, QString* reason = nullptr) const override;
    FlashResult flash(const FlashContext& context) override;

    // Utility shared with device discovery and tests. Reads INFO_UF2.TXT from a
    // mounted volume root and returns true if it looks like a UF2 bootloader.
    static bool readVolumeInfo(const QString& volumePath,
                               QString* boardId = nullptr,
                               QString* model = nullptr);
};

} // namespace swp

