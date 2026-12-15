// SPDX-License-Identifier: MIT
#pragma once

#include "core/backends/flashbackend.h"

namespace swp {

// External-programmer adapter that drives OpenOCD for SWD/JTAG targets (ARM,
// RISC-V, MIPS, and other architectures supported by OpenOCD). Runs
// `openocd -f <adapter> -c "transport select <transport>" -f <target>
//  -c "program <image> [0x<address>] [verify] [reset] exit"`.
// The transport is selected between the adapter and target configs because
// target configs may auto-select a transport while loading. ST-LINK adapter
// configs map the SWD/JTAG choice to their HLA or dapdirect transport names;
// all other adapters use the plain `swd`/`jtag` names.
// Progress is parsed from OpenOCD's output where available; otherwise the
// operation is reported as an indeterminate activity.
class OpenOcdBackend final : public FlashBackend {
public:
    OpenOcdBackend() = default;

    BackendKind kind() const override { return BackendKind::OpenOcd; }
    BackendCapabilities capabilities() const override;
    bool supportsImage(const FirmwareImage& image, QString* reason = nullptr) const override;
    FlashResult flash(const FlashContext& context) override;

    // Builds the OpenOCD argument vector for a request. Pure and testable.
    static QStringList buildArguments(const FlashOptions& options,
                                      const FirmwareImage& image,
                                      QString* error = nullptr);
};

} // namespace swp

