// SPDX-License-Identifier: MIT
#pragma once

#include "core/backends/flashbackend.h"

#include <QString>
#include <QStringList>

#include <memory>

namespace swp {

// Creates backends by kind. All backends are stateless-ish factories; a new
// instance is created for every flash operation. Serial backends accept an
// injectable transport factory through their constructors for tests; this
// registry always uses the platform serial transport.
class BackendRegistry {
public:
    static std::unique_ptr<FlashBackend> create(BackendKind kind);
    static BackendCapabilities capabilities(BackendKind kind);
    static bool supportsImage(BackendKind kind, const FirmwareImage& image, QString* reason = nullptr);
    static QStringList allKeys();
};

} // namespace swp

