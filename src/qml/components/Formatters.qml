// SPDX-License-Identifier: MIT
import QtQuick

// Shared localization and formatting helpers. Label maps and format templates
// are properties so bindings that call these helpers re-evaluate whenever the
// interface language changes.
QtObject {
    id: root

    readonly property int revision: app ? app.languageRevision : 0
    readonly property bool isMac: app ? app.isMac : false
    readonly property string modifier: app ? app.shortcutModifier : "Ctrl"
    readonly property string placeholder: "—"

    readonly property var formatLabels: {
        void revision
        return {
            //: Firmware image format label
            "raw": qsTr("Raw binary"),
            //: Firmware image format label; keep Intel HEX unchanged
            "intel-hex": qsTr("Intel HEX"),
            //: Firmware image format label; keep Motorola S-record unchanged
            "srec": qsTr("Motorola S-record"),
            //: Firmware image format label; keep UF2 unchanged
            "uf2": qsTr("UF2"),
            //: Firmware image format label; keep ELF unchanged
            "elf": qsTr("ELF"),
            "unknown": qsTr("Unknown")
        }
    }

    readonly property var transportLabels: {
        void revision
        return {
            //: Transport type label for serial ports
            "serial": qsTr("Serial"),
            "uf2": qsTr("UF2"),
            //: Transport type label; keep OpenOCD unchanged
            "openocd": qsTr("OpenOCD"),
            //: Transport type label for the built-in virtual target
            "simulator": qsTr("Simulator")
        }
    }

    readonly property var protocolLabels: {
        void revision
        return {
            //: Serial bootloader protocol name; keep STM32 unchanged
            "stm32": qsTr("STM32 UART bootloader"),
            //: Serial bootloader protocol name; keep AVR STK500 unchanged
            "stk500": qsTr("AVR STK500"),
            //: Protocol name; keep UF2 unchanged
            "uf2": qsTr("UF2 bootloader"),
            "openocd": qsTr("OpenOCD"),
            "simulator": qsTr("Simulator")
        }
    }

    readonly property var phaseLabels: {
        void revision
        return {
            //: Flash session state label
            "idle": qsTr("Idle"),
            //: Flash phase label shown while preparing the session
            "preparing": qsTr("Preparing"),
            //: Flash phase label shown while erasing the target
            "erasing": qsTr("Erasing"),
            //: Flash phase label shown while writing data
            "writing": qsTr("Writing firmware"),
            //: Flash phase label shown while reading back data
            "verifying": qsTr("Verifying"),
            //: Flash phase label shown while restarting the target
            "resetting": qsTr("Resetting target"),
            "completed": qsTr("Completed"),
            //: Flash session result label
            "failed": qsTr("Failed"),
            //: Flash session result label
            "cancelled": qsTr("Cancelled")
        }
    }

    readonly property var statusLabels: {
        void revision
        return {
            "idle": qsTr("Idle"),
            "running": qsTr("Running"),
            //: Flash session result label
            "success": qsTr("Success"),
            "failed": qsTr("Failed"),
            "cancelled": qsTr("Cancelled")
        }
    }

    readonly property var backendLabels: {
        void revision
        return {
            //: Backend name for the built-in virtual target
            "simulator": qsTr("Virtual target"),
            "stm32": qsTr("STM32 UART bootloader"),
            "stk500": qsTr("AVR STK500"),
            "uf2": qsTr("UF2 bootloader"),
            "openocd": qsTr("OpenOCD")
        }
    }

    readonly property var themeModeLabels: {
        void revision
        return {
            //: Appearance mode that follows the system setting
            "auto": qsTr("Auto"),
            //: Light appearance mode
            "light": qsTr("Light"),
            //: Dark appearance mode
            "dark": qsTr("Dark")
        }
    }

    readonly property var densityLabels: {
        void revision
        return {
            //: Interface density with standard spacing
            "comfortable": qsTr("Comfortable"),
            //: Interface density with reduced spacing
            "compact": qsTr("Compact")
        }
    }

    readonly property var textSizeLabels: {
        void revision
        return {
            //: Standard interface text size
            "normal": qsTr("Normal"),
            //: Larger interface text size
            "large": qsTr("Large")
        }
    }

    readonly property var accentLabels: {
        void revision
        return {
            //: Accent colour name
            "blue": qsTr("Blue"),
            //: Accent colour name
            "teal": qsTr("Teal"),
            //: Accent colour name
            "indigo": qsTr("Indigo"),
            //: Accent colour name
            "amber": qsTr("Amber")
        }
    }

    readonly property var stepLabels: {
        void revision
        return {
            //: Step name in the session plan and history details (verb)
            "erase": qsTr("Erase"),
            //: Step name for writing the image (verb)
            "write": qsTr("Write"),
            //: Step name for verifying written data (verb)
            "verify": qsTr("Verify"),
            //: Step name for restarting the target (verb)
            "reset": qsTr("Reset")
        }
    }

    readonly property string unitBytes: qsTr("B")
    readonly property string unitKB: qsTr("KB")
    readonly property string unitMB: qsTr("MB")
    readonly property string unitGB: qsTr("GB")
    readonly property string templateMs: qsTr("%1 ms")
    readonly property string templateSeconds: qsTr("%1 s")
    readonly property string templateMinutesSeconds: qsTr("%1 min %2 s")
    readonly property string templatePercent: qsTr("%1%")
    readonly property string templateSpeed: qsTr("%1/s")
    readonly property string templateAddressRange: qsTr("%1 – %2")
    readonly property string templateBytesProgress: qsTr("%1 of %2")
    readonly property string templateListSeparator: qsTr(", ")
    readonly property string templateLanguageSummary: qsTr("%1 (%2)")
    //: %1 is the number of saved sessions; avoid plural forms
    readonly property string templateSessions: qsTr("Sessions: %1")
    //: %1 is the number of detected targets; avoid plural forms
    readonly property string templateTargets: qsTr("Targets: %1")
    readonly property string templatePort: qsTr("Port: %1")
    readonly property string templateBoard: qsTr("Board: %1")
    readonly property string templateUsb: qsTr("USB %1:%2")
    readonly property string templateTool: qsTr("Tool: %1")
    readonly property string templateSegment: qsTr("Segment %1")
    readonly property string templateAddressRangeRow: qsTr("Address range")
    readonly property string templateSegments: qsTr("Segments: %1")
    readonly property string templateNotAvailable: qsTr("Unavailable")
    readonly property string templateSelected: qsTr("Selected")
    //: Options summary when no erase, verify, or reset step is enabled
    readonly property string templateWriteOnly: qsTr("Write only")
    readonly property string templateNoOptions: qsTr("None")
    //: %1 is a keyboard shortcut such as Ctrl+Enter
    readonly property string templateStartHint: qsTr("Press %1 to start")
    //: %1 is the Escape key name
    readonly property string templateCancelHint: qsTr("Press %1 to cancel")
    //: Short readiness badge when the session can start
    readonly property string readyLabel: qsTr("Ready")
    //: Short readiness badge when target or firmware is missing
    readonly property string notReadyLabel: qsTr("Not ready")
    //: Status line when a target and compatible firmware are ready
    readonly property string readyToFlashLabel: qsTr("Ready to flash")
    readonly property string defaultValidationHint: qsTr("Select a target and load a compatible firmware image to continue.")
    //: Name of the Escape key shown in shortcut hints
    readonly property string escapeKeyLabel: qsTr("Esc")
    //: Label for the selected target device (noun), not the verb
    readonly property string targetLabel: qsTr("Target")
    //: Label for the selected firmware image
    readonly property string firmwareLabel: qsTr("Firmware")
    //: Label for the list of flash steps (erase, write, verify, reset)
    readonly property string stepsLabel: qsTr("Steps")
    //: Label for the number of bytes written
    readonly property string writtenLabel: qsTr("Written")
    readonly property string speedLabel: qsTr("Speed")
    //: Label for elapsed session time
    readonly property string elapsedLabel: qsTr("Elapsed")
    readonly property string etaLabel: qsTr("ETA")
    //: Label for the throughput sparkline
    readonly property string throughputLabel: qsTr("Throughput")
    readonly property string durationLabel: qsTr("Duration")
    //: Label for the verification result row
    readonly property string verificationLabel: qsTr("Verification")
    //: Verification result when read-back data matched
    readonly property string verifiedLabel: qsTr("Passed")
    //: Verification result when verification was not requested
    readonly property string verificationSkippedLabel: qsTr("Not requested")
    //: Screen-reader announcement after choosing a language; %1 is the language name
    readonly property string templateLanguageChanged: qsTr("Language set to %1")

    function localized(map, key) {
        if (!map || key === undefined || key === null)
            return ""
        return map[key] !== undefined ? map[key] : String(key)
    }

    function formatLabel(key) {
        return localized(formatLabels, key)
    }

    function transportLabel(key) {
        return localized(transportLabels, key)
    }

    function protocolLabel(key) {
        return localized(protocolLabels, key)
    }

    function phaseLabel(key) {
        return localized(phaseLabels, key)
    }

    function statusLabel(key) {
        return localized(statusLabels, key)
    }

    function backendLabel(key) {
        return localized(backendLabels, key)
    }

    function transportIcon(key) {
        switch (key) {
        case "serial":
            return "plug"
        case "uf2":
            return "usb"
        case "openocd":
            return "terminal"
        case "simulator":
            return "monitor"
        default:
            return "chip"
        }
    }

    function languageNativeName(code) {
        var languages = app ? (app.languages || []) : []
        for (var i = 0; i < languages.length; ++i) {
            if (languages[i].code === code)
                return languages[i].nativeName
        }
        return code || ""
    }

    function languageSummary(code) {
        var nativeName = languageNativeName(code)
        if (!code || nativeName === code)
            return nativeName
        return templateLanguageSummary.arg(nativeName).arg(code)
    }

    function formatBytes(bytes) {
        var value = Number(bytes)
        if (!isFinite(value) || value < 0)
            value = 0
        if (value < 1024)
            return Math.round(value) + " " + unitBytes
        var kb = value / 1024
        if (kb < 1024)
            return localeNumber(kb, 1) + " " + unitKB
        var mb = kb / 1024
        if (mb < 1024)
            return localeNumber(mb, 1) + " " + unitMB
        return localeNumber(mb / 1024, 2) + " " + unitGB
    }

    function formatSpeed(bytesPerSecond) {
        var value = Number(bytesPerSecond)
        if (!isFinite(value) || value <= 0)
            return placeholder
        if (value < 1024)
            return templateSpeed.arg(Math.round(value) + " " + unitBytes)
        if (value < 1024 * 1024)
            return templateSpeed.arg(Math.round(value / 1024) + " " + unitKB)
        return templateSpeed.arg(localeNumber(value / (1024 * 1024), 1) + " " + unitMB)
    }

    function formatDuration(ms) {
        var value = Number(ms)
        if (!isFinite(value) || value < 0)
            return placeholder
        if (value < 1000)
            return templateMs.arg(Math.round(value))
        var seconds = value / 1000
        if (seconds < 60)
            return templateSeconds.arg(localeNumber(seconds, 1))
        var minutes = Math.floor(seconds / 60)
        var rest = Math.round(seconds - minutes * 60)
        return templateMinutesSeconds.arg(localeInteger(minutes)).arg(localeInteger(rest))
    }

    function formatEta(seconds) {
        var value = Number(seconds)
        if (!isFinite(value) || value < 0)
            return placeholder
        if (value < 60)
            return templateSeconds.arg(Math.max(0, Math.round(value)))
        var minutes = Math.floor(value / 60)
        var rest = Math.round(value - minutes * 60)
        return templateMinutesSeconds.arg(localeInteger(minutes)).arg(localeInteger(rest))
    }

    function formatPercent(fraction) {
        var value = Number(fraction)
        if (!isFinite(value))
            value = 0
        value = Math.max(0, Math.min(1, value))
        return templatePercent.arg(Math.round(value * 100))
    }

    // Decimal separators and digit grouping follow the active UI locale so
    // Flash-page values agree with the C++ HistoryStore formatting.
    function localeNumber(value, precision) {
        void root.revision
        return Number(value).toLocaleString(Qt.locale(), "f", precision)
    }

    function localeInteger(value) {
        void root.revision
        return Number(value).toLocaleString(Qt.locale(), "f", 0)
    }

    function formatAddressRange(segments) {
        if (!segments || segments.length === 0)
            return ""
        var first = segments[0]
        var last = segments[segments.length - 1]
        return templateAddressRange.arg(first.addressHex).arg(last.endHex)
    }

    function formatSegmentRange(segment) {
        if (!segment)
            return ""
        return templateAddressRange.arg(segment.addressHex).arg(segment.endHex)
    }

    function formatProgressBytes(done, total) {
        if (total > 0)
            return templateBytesProgress.arg(formatBytes(done)).arg(formatBytes(total))
        return formatBytes(done)
    }

    function stepSummary(erase, verify, reset) {
        var steps = []
        if (erase)
            steps.push(stepLabels["erase"])
        steps.push(stepLabels["write"])
        if (verify)
            steps.push(stepLabels["verify"])
        if (reset)
            steps.push(stepLabels["reset"])
        return steps.join(templateListSeparator)
    }

    function historyOptionsSummary(erase, verify, reset) {
        var parts = []
        if (erase)
            parts.push(stepLabels["erase"])
        if (verify)
            parts.push(stepLabels["verify"])
        if (reset)
            parts.push(stepLabels["reset"])
        if (parts.length === 0)
            return templateWriteOnly
        return parts.join(templateListSeparator)
    }

    function baseName(path) {
        var value = String(path === undefined || path === null ? "" : path)
        if (value.length === 0)
            return ""
        var normalized = value.replace(/\\/g, "/")
        var index = normalized.lastIndexOf("/")
        return index >= 0 ? normalized.substring(index + 1) : normalized
    }

    function shortcutLabel(key) {
        return isMac ? modifier + key : modifier + "+" + key
    }

    function keyLabel(key) {
        return String(key)
    }
}
