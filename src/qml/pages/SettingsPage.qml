// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components"
import "../dialogs"

Item {
    id: page

    Formatters { id: fmt }

    signal languageDialogRequested()
    signal shortcutsDialogRequested()

    readonly property bool anyDialogOpen: resetDialog.opened
    readonly property bool compact: ApplicationWindow.window ? ApplicationWindow.window.width < 720 : false
    readonly property bool wide: ApplicationWindow.window ? ApplicationWindow.window.width >= 1060 : false
    readonly property bool running: app.flashState === "running"
    readonly property real sidePadding: compact ? 16 : (wide ? theme.pagePadding : 24)
    readonly property real topPadding: compact ? 12 : 24
    readonly property real contentWidth: Math.min(Math.max(0, width - sidePadding * 2), 780)

    readonly property string lockedText: qsTr("Locked while flashing is in progress.")

    function closeDialogs() {
        resetDialog.close()
    }

    function requestReset() {
        resetDialog.open()
    }

    function openLanguage() {
        page.languageDialogRequested()
    }


    AppScrollView {
        id: scroll
        objectName: "settingsScroll"
        anchors.fill: parent

        Item {
            x: Math.round((scroll.availableWidth - width) / 2)
            width: page.contentWidth
            // ScrollView derives contentHeight from this implicitHeight.
            implicitHeight: page.topPadding + column.implicitHeight + 32

            ColumnLayout {
                id: column
                x: 0
                y: page.topPadding
                width: parent.width
                spacing: page.compact ? theme.spaceMd : theme.sectionGap

                PageHeader {
                    Layout.fillWidth: true
                    //: Page title for preferences
                    title: qsTr("Settings")
                    subtitle: qsTr("Appearance, language, and tool preferences.")
                }

                // -------------------------------------------------------------
                // Appearance
                // -------------------------------------------------------------
                Card {
                    Layout.fillWidth: true
                    spacing: theme.spaceSm

                    CardHeader {
                        //: Settings section: appearance
                        title: qsTr("Appearance")
                        description: qsTr("Theme, accent colour, density, and text size.")
                    }

                    SettingRow {
                        Layout.fillWidth: true
                        //: Appearance setting: interface theme
                        title: qsTr("Theme")
                        description: qsTr("Follow the system setting or choose a fixed theme.")
                        stacked: page.compact

                        SegmentedControl {
                            fillWidth: page.compact
                            options: [
                                { value: "auto", label: fmt.themeModeLabels["auto"], icon: "monitor" },
                                { value: "light", label: fmt.themeModeLabels["light"], icon: "sun" },
                                { value: "dark", label: fmt.themeModeLabels["dark"], icon: "moon" }
                            ]
                            selectedValue: theme.mode
                            accessibleName: qsTr("Theme mode")
                            onValueSelected: (value) => theme.mode = String(value)
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 1
                        color: theme.border
                    }

                    SettingRow {
                        Layout.fillWidth: true
                        //: Appearance setting: accent colour
                        title: qsTr("Accent colour")
                        description: qsTr("Used for primary actions and selection.")
                        stacked: page.compact

                        AccentSwatches {
                            onSelected: (id) => theme.accentName = id
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 1
                        color: theme.border
                    }

                    SettingRow {
                        Layout.fillWidth: true
                        //: Appearance setting: spacing density
                        title: qsTr("Density")
                        description: qsTr("Spacing and control height.")
                        stacked: page.compact

                        SegmentedControl {
                            fillWidth: page.compact
                            options: [
                                { value: "comfortable", label: fmt.densityLabels["comfortable"] },
                                { value: "compact", label: fmt.densityLabels["compact"] }
                            ]
                            selectedValue: theme.density
                            accessibleName: qsTr("Density")
                            onValueSelected: (value) => theme.density = String(value)
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 1
                        color: theme.border
                    }

                    SettingRow {
                        Layout.fillWidth: true
                        //: Appearance setting: text size
                        title: qsTr("Text size")
                        description: qsTr("Adjusts body and heading sizes.")
                        stacked: page.compact

                        SegmentedControl {
                            fillWidth: page.compact
                            options: [
                                { value: "normal", label: fmt.textSizeLabels["normal"] },
                                { value: "large", label: fmt.textSizeLabels["large"] }
                            ]
                            selectedValue: theme.textSize
                            accessibleName: qsTr("Text size")
                            onValueSelected: (value) => theme.textSize = String(value)
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 1
                        color: theme.border
                    }

                    ToggleRow {
                        Layout.fillWidth: true
                        //: Appearance setting: minimise animations
                        title: qsTr("Reduce motion")
                        description: qsTr("Minimise transitions and progress animations.")
                        checked: theme.reduceMotion
                        onToggled: (value) => theme.reduceMotion = value
                    }
                }

                // -------------------------------------------------------------
                // Language
                // -------------------------------------------------------------
                Card {
                    Layout.fillWidth: true
                    spacing: theme.spaceSm

                    CardHeader {
                        //: Settings section: interface language
                        title: qsTr("Language")
                        description: qsTr("Interface language. Changes apply immediately.")
                    }

                    Rectangle {
                        id: languageRow
                        Layout.fillWidth: true
                        implicitHeight: 64
                        radius: theme.radiusMd
                        color: langHover.hovered ? theme.surfaceHover : theme.surfaceAlt
                        border.width: 1
                        border.color: langHover.hovered || languageRow.activeFocus ? theme.borderStrong : theme.border

                        activeFocusOnTab: true
                        Accessible.role: Accessible.Button
                        Accessible.name: qsTr("Change language")
                        Accessible.description: fmt.languageSummary(app.language)
                        Accessible.focusable: true
                        Accessible.focused: activeFocus
                        Accessible.onPressAction: page.openLanguage()

                        HoverHandler {
                            id: langHover
                            cursorShape: Qt.PointingHandCursor
                        }

                        TapHandler {
                            onTapped: {
                                languageRow.forceActiveFocus()
                                page.openLanguage()
                            }
                        }

                        Keys.onPressed: (event) => {
                            if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                                event.accepted = true
                                page.openLanguage()
                            }
                        }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: theme.spaceMd
                            anchors.rightMargin: theme.spaceMd
                            spacing: theme.spaceMd

                            Rectangle {
                                Layout.alignment: Qt.AlignVCenter
                                width: 36
                                height: 36
                                radius: theme.radiusMd
                                color: theme.surface
                                border.width: 1
                                border.color: theme.border

                                AppIcon {
                                    anchors.centerIn: parent
                                    name: "globe"
                                    size: 18
                                    color: theme.accentText
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.alignment: Qt.AlignVCenter
                                spacing: 2

                                Label {
                                    Layout.fillWidth: true
                                    //: Row that opens the language picker
                                    text: qsTr("Interface language")
                                    color: theme.textPrimary
                                    font.pixelSize: theme.fontBody
                                    font.weight: Font.Medium
                                    wrapMode: Text.Wrap
                                }

                                Label {
                                    Layout.fillWidth: true
                                    text: fmt.languageSummary(app.language)
                                    color: theme.textSecondary
                                    font.pixelSize: theme.fontSmall
                                    elide: Text.ElideRight
                                    maximumLineCount: 1
                                }
                            }

                            AppIcon {
                                name: "chevron-right"
                                size: 16
                                color: theme.textMuted
                            }
                        }

                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: -3
                            radius: theme.radiusMd + 3
                            color: "transparent"
                            border.width: 2
                            border.color: theme.focusRing
                            visible: languageRow.activeFocus
                        }
                    }
                }

                // -------------------------------------------------------------
                // Flashing defaults
                // -------------------------------------------------------------
                Card {
                    Layout.fillWidth: true
                    spacing: theme.spaceSm

                    CardHeader {
                        //: Settings section: default flash options
                        title: qsTr("Flashing defaults")
                        description: qsTr("Used for new sessions. Changes on the Flash page are saved here.")
                    }

                    ToggleRow {
                        Layout.fillWidth: true
                        //: Default option: erase before writing (verb)
                        title: qsTr("Erase before write")
                        description: page.running ? page.lockedText : qsTr("Erase the target flash before writing.")
                        checked: app.eraseBeforeWrite
                        enabled: !page.running
                        onToggled: (value) => app.eraseBeforeWrite = value
                    }

                    ToggleRow {
                        Layout.fillWidth: true
                        //: Default option: verify after writing (verb)
                        title: qsTr("Verify after write")
                        description: page.running ? page.lockedText : qsTr("Read back the written data and compare it.")
                        checked: app.verifyAfterWrite
                        enabled: !page.running
                        onToggled: (value) => app.verifyAfterWrite = value
                    }

                    ToggleRow {
                        Layout.fillWidth: true
                        //: Default option: reset after flashing (verb)
                        title: qsTr("Reset after flash")
                        description: page.running ? page.lockedText : qsTr("Start the firmware after a successful write.")
                        checked: app.resetAfterFlash
                        enabled: !page.running
                        onToggled: (value) => app.resetAfterFlash = value
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 1
                        color: theme.border
                    }

                    SettingRow {
                        Layout.fillWidth: true
                        //: Default serial port speed
                        title: qsTr("Default baud rate")
                        description: page.running ? page.lockedText : qsTr("Serial speed used to talk to the bootloader.")
                        stacked: page.compact

                        AppComboBox {
                            implicitWidth: 160
                            options: app.baudRates.map(function(rate) {
                                return { value: rate, label: String(rate) }
                            })
                            selectedValue: app.baudRate
                            accessibleName: qsTr("Default baud rate")
                            enabled: !page.running
                            onValueSelected: (value) => app.baudRate = Number(value)
                        }
                    }
                }

                // -------------------------------------------------------------
                // External tools
                // -------------------------------------------------------------
                Card {
                    Layout.fillWidth: true
                    visible: !app.isMobile
                    spacing: theme.spaceSm

                    CardHeader {
                        //: Settings section: external command line tools
                        title: qsTr("External tools")
                        description: qsTr("OpenOCD is used for debug-probe targets.")
                    }

                    SettingRow {
                        Layout.fillWidth: true
                        //: Path to the OpenOCD executable
                        title: qsTr("OpenOCD executable")
                        description: qsTr("Leave empty to detect OpenOCD automatically on PATH.")
                        stacked: page.compact

                        BoundTextField {
                            implicitWidth: page.compact
                                           ? Math.max(160, page.contentWidth - theme.cardPadding * 2)
                                           : 300
                            mono: true
                            boundText: app.openOcdExecutable
                            placeholderText: qsTr("Auto-detect")
                            accessibleName: qsTr("OpenOCD executable path")
                            onCommitted: (value) => app.openOcdExecutable = value
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: theme.spaceSm

                        AppIcon {
                            name: app.openOcdAvailable ? "check-circle" : "alert-circle"
                            size: 16
                            color: app.openOcdAvailable ? theme.success : theme.warning
                        }

                        Label {
                            Layout.fillWidth: true
                            //: Status of the OpenOCD executable detection
                            text: app.openOcdAvailable ? qsTr("OpenOCD detected") : qsTr("OpenOCD not detected")
                            color: theme.textPrimary
                            font.pixelSize: theme.fontSmall
                            font.weight: Font.Medium
                            wrapMode: Text.Wrap
                        }

                        AppButton {
                            variant: "secondary"
                            icon: "refresh"
                            text: qsTr("Rescan")
                            tooltip: qsTr("Rescan for targets and tools (%1)").arg(fmt.shortcutLabel("R"))
                            loading: app.scanning
                            onClicked: app.scanDevices()
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        visible: app.openOcdAvailable && app.openOcdDetectedPath.length > 0
                        text: app.openOcdDetectedPath
                        color: theme.textSecondary
                        font.pixelSize: theme.fontCaption
                        font.family: theme.monoFontFamily
                        wrapMode: Text.WrapAnywhere
                    }

                    Label {
                        Layout.fillWidth: true
                        visible: !app.openOcdAvailable
                        text: qsTr("Install OpenOCD and make sure it is on PATH, or enter the full path to the executable above.")
                        color: theme.textSecondary
                        font.pixelSize: theme.fontSmall
                        wrapMode: Text.Wrap
                        lineHeight: 1.25
                    }
                }

                // -------------------------------------------------------------
                // About
                // -------------------------------------------------------------
                Card {
                    Layout.fillWidth: true
                    spacing: theme.spaceMd

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: theme.spaceMd

                        BrandMark {
                            Layout.alignment: Qt.AlignVCenter
                            size: 44
                            tile: true
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            Label {
                                Layout.fillWidth: true
                                text: "SWProgrammer"
                                color: theme.textPrimary
                                font.pixelSize: theme.fontSection
                                font.weight: Font.DemiBold
                            }

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Cross-platform firmware flashing utility")
                                color: theme.textSecondary
                                font.pixelSize: theme.fontSmall
                                wrapMode: Text.Wrap
                            }
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 1
                        color: theme.border
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: theme.spaceSm

                        DetailRow {
                            Layout.fillWidth: true
                            //: Application version row in the About section
                            label: qsTr("Version")
                            value: app.appVersion
                            mono: true
                        }

                        DetailRow {
                            Layout.fillWidth: true
                            //: Qt runtime version row in the About section
                            label: qsTr("Qt version")
                            value: app.qtVersion
                            mono: true
                        }

                        DetailRow {
                            Layout.fillWidth: true
                            //: CPU architecture row in the About section
                            label: qsTr("Architecture")
                            value: app.buildArch
                            mono: true
                        }

                        DetailRow {
                            Layout.fillWidth: true
                            //: Operating system row in the About section
                            label: qsTr("Platform")
                            value: app.platformName
                        }

                        DetailRow {
                            Layout.fillWidth: true
                            //: License row in the About section
                            label: qsTr("License")
                            value: qsTr("MIT License")
                        }
                    }

                    GridLayout {
                        Layout.fillWidth: true
                        columns: page.compact ? 1 : 2
                        columnSpacing: theme.spaceSm
                        rowSpacing: theme.spaceSm

                        AppButton {
                            Layout.fillWidth: true
                            Layout.column: 0
                            Layout.row: 0
                            variant: "secondary"
                            icon: "keyboard"
                            //: Open the keyboard shortcut reference
                            text: qsTr("Keyboard shortcuts")
                            tooltip: qsTr("Open the keyboard shortcut reference (%1)").arg(fmt.keyLabel("F1"))
                            onClicked: page.shortcutsDialogRequested()
                        }

                        AppButton {
                            Layout.fillWidth: true
                            Layout.column: page.compact ? 0 : 1
                            Layout.row: page.compact ? 1 : 0
                            variant: "dangerGhost"
                            icon: "reset"
                            //: Restore all settings to their defaults (opens a confirmation)
                            text: qsTr("Reset settings")
                            tooltip: qsTr("Restore appearance, language, and tool defaults")
                            onClicked: page.requestReset()
                        }
                    }
                }
            }
        }
    }

    ConfirmDialog {
        id: resetDialog
        //: Confirmation dialog title for restoring defaults
        title: qsTr("Reset settings?")
        message: qsTr("Appearance, language, flashing defaults, and OpenOCD paths return to their defaults. History and the loaded firmware are kept.")
        //: Destructive confirmation button that restores defaults
        confirmText: qsTr("Reset settings")
        cancelText: qsTr("Cancel")
        destructive: true
        icon: "reset"
        onConfirmed: app.resetSettings()
    }
}
