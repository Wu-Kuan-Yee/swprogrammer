// SPDX-License-Identifier: MIT
#pragma once

#include <QString>
#include <QtGlobal>

namespace swp {

// Logical flashing backends exposed to the application. The numeric values are
// private implementation details; string keys are used at API and settings
// boundaries so they remain stable across releases.
enum class BackendKind {
    Simulator,
    Stm32Serial,
    Stk500Serial,
    Uf2,
    OpenOcd,
};

struct BackendCapabilities {
    bool erase = false;       // Backend can erase the target flash before writing.
    bool verify = false;      // Backend can read back and compare written data.
    bool reset = false;       // Backend can reset/start the target after flashing.
    bool rawAddress = true;   // Raw binaries need an explicit load address.
    bool requiresUf2 = false; // Backend only accepts UF2 containers.
};

QString backendKindKey(BackendKind kind);
bool backendKindFromKey(const QString& key, BackendKind* kind);

// Human-readable backend name. Translated in the active UI language; callers
// that cache the result should refresh it when the language changes.
QString backendDisplayName(BackendKind kind);
QString backendShortDescription(BackendKind kind);
BackendCapabilities backendCapabilities(BackendKind kind);

} // namespace swp

