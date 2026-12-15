// SPDX-License-Identifier: MIT
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components"

Item {
    id: page

    Formatters { id: fmt }

    signal navigateRequested(string page)

    readonly property bool compact: ApplicationWindow.window ? ApplicationWindow.window.width < 720 : false
    readonly property bool wide: ApplicationWindow.window ? ApplicationWindow.window.width >= 1060 : false
    readonly property real sidePadding: compact ? 16 : (wide ? theme.pagePadding : 24)
    readonly property real topPadding: compact ? 12 : 24
    readonly property real contentWidth: Math.min(Math.max(0, width - sidePadding * 2), 880)
    readonly property bool running: app.flashState === "running"

    function metaLine(device) {
        if (!device)
            return ""
        var parts = []
        if (device.portName && String(device.portName).length > 0)
            parts.push(fmt.templatePort.arg(String(device.portName)))
        if (device.boardId && String(device.boardId).length > 0)
            parts.push(fmt.templateBoard.arg(String(device.boardId)))
        if (device.vendorId && device.productId && String(device.vendorId).length > 0 && String(device.productId).length > 0)
            parts.push(fmt.templateUsb.arg(String(device.vendorId)).arg(String(device.productId)))
        if (device.toolPath && String(device.toolPath).length > 0)
            parts.push(fmt.templateTool.arg(fmt.baseName(String(device.toolPath))))
        return parts.join(" · ")
    }

    function metaTooltip(device) {
        if (!device)
            return ""
        var parts = []
        if (device.portName && String(device.portName).length > 0)
            parts.push(fmt.templatePort.arg(String(device.portName)))
        if (device.boardId && String(device.boardId).length > 0)
            parts.push(fmt.templateBoard.arg(String(device.boardId)))
        if (device.vendorId && device.productId && String(device.vendorId).length > 0 && String(device.productId).length > 0)
            parts.push(fmt.templateUsb.arg(String(device.vendorId)).arg(String(device.productId)))
        if (device.toolPath && String(device.toolPath).length > 0)
            parts.push(fmt.templateTool.arg(String(device.toolPath)))
        return parts.join(" · ")
    }

    AppScrollView {
        id: scroll
        objectName: "devicesScroll"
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
                    //: Page title for detected target devices
                    title: qsTr("Devices")
                    subtitle: qsTr("Detected targets, and what each transport expects before flashing.")

                    AppButton {
                        variant: "secondary"
                        icon: "refresh"
                        //: Scan for target devices again
                        text: qsTr("Rescan")
                        tooltip: qsTr("Rescan for targets (%1)").arg(fmt.shortcutLabel("R"))
                        loading: app.scanning
                        onClicked: app.scanDevices()
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: page.compact || app.scanning
                    spacing: theme.spaceSm

                    Spinner {
                        visible: app.scanning
                        size: 14
                        color: theme.accentText
                    }

                    Label {
                        Layout.fillWidth: true
                        //: Status while a device scan is running
                        text: app.scanning ? qsTr("Scanning for targets...")
                                           : fmt.templateTargets.arg(app.devices.length)
                        color: theme.textSecondary
                        font.pixelSize: theme.fontSmall
                        wrapMode: Text.Wrap
                    }
                }

                AppProgressBar {
                    Layout.fillWidth: true
                    visible: app.scanning
                    indeterminate: true
                }

                // Target list
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: app.devices.length > 0
                    spacing: theme.spaceMd

                    Repeater {
                        model: app.devices

                        delegate: Card {
                            id: deviceCard
                            required property var modelData
                            required property int index

                            readonly property string transport: modelData && modelData.transport ? String(modelData.transport) : ""
                            readonly property bool available: modelData && modelData.available !== undefined ? Boolean(modelData.available) : true
                            readonly property bool selected: app.selectedDeviceId === String(modelData.id)
                            readonly property string deviceName: modelData && modelData.name ? String(modelData.name) : ""
                            readonly property string deviceDetail: modelData && modelData.detail ? String(modelData.detail) : ""
                            readonly property string meta: page.metaLine(modelData)
                            readonly property string metaTooltip: page.metaTooltip(modelData)

                            Layout.fillWidth: true
                            spacing: theme.spaceMd
                            borderColor: selected ? theme.accent : theme.border

                            GridLayout {
                                Layout.fillWidth: true
                                columns: page.compact ? 1 : 2
                                columnSpacing: theme.spaceLg
                                rowSpacing: theme.spaceSm

                                RowLayout {
                                    Layout.row: 0
                                    Layout.column: 0
                                    Layout.fillWidth: true
                                    Layout.alignment: Qt.AlignTop
                                    spacing: theme.spaceMd

                                    Rectangle {
                                        Layout.alignment: Qt.AlignTop
                                        width: 40
                                        height: 40
                                        radius: theme.radiusMd
                                        color: deviceCard.available ? theme.accentSoft : theme.surfaceAlt

                                        AppIcon {
                                            anchors.centerIn: parent
                                            name: fmt.transportIcon(deviceCard.transport)
                                            size: 20
                                            color: deviceCard.available ? theme.accentText : theme.textMuted
                                        }
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        Layout.alignment: Qt.AlignTop
                                        spacing: 4

                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: theme.spaceSm

                                            Label {
                                                Layout.fillWidth: true
                                                text: deviceCard.deviceName
                                                color: deviceCard.available ? theme.textPrimary : theme.textMuted
                                                font.pixelSize: theme.fontBody
                                                font.weight: Font.DemiBold
                                                elide: Text.ElideRight
                                                maximumLineCount: 1
                                            }

                                            Badge {
                                                visible: deviceCard.selected
                                                //: Badge on the currently selected target
                                                text: qsTr("Selected")
                                                tone: "accent"
                                                icon: "check"
                                            }

                                            Badge {
                                                visible: !deviceCard.available
                                                text: qsTr("Unavailable")
                                                tone: "warning"
                                                icon: "alert-circle"
                                            }
                                        }

                                        Label {
                                            Layout.fillWidth: true
                                            visible: deviceCard.deviceDetail.length > 0 && deviceCard.deviceDetail !== deviceCard.deviceName
                                            text: deviceCard.deviceDetail
                                            color: theme.textSecondary
                                            font.pixelSize: theme.fontSmall
                                            wrapMode: Text.Wrap
                                            lineHeight: 1.25
                                        }

                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: theme.spaceSm

                                            Badge {
                                                text: fmt.transportLabel(deviceCard.transport)
                                                tone: "neutral"
                                                icon: fmt.transportIcon(deviceCard.transport)
                                            }

                                            Label {
                                                id: deviceMetaLabel
                                                Layout.fillWidth: true
                                                visible: deviceCard.meta.length > 0
                                                text: deviceCard.meta
                                                color: theme.textMuted
                                                font.pixelSize: theme.fontCaption
                                                font.family: theme.monoFontFamily
                                                wrapMode: Text.Wrap
                                                lineHeight: 1.2

                                                HoverHandler {
                                                    id: metaHover
                                                }

                                                HoverTooltip {
                                                    target: deviceMetaLabel
                                                    text: deviceCard.metaTooltip
                                                    hovered: metaHover.hovered && deviceCard.metaTooltip.length > 0
                                                }
                                            }
                                        }
                                    }
                                }

                                AppButton {
                                    Layout.row: page.compact ? 1 : 0
                                    Layout.column: page.compact ? 0 : 1
                                    Layout.fillWidth: page.compact
                                    Layout.alignment: page.compact ? Qt.AlignLeft : (Qt.AlignRight | Qt.AlignVCenter)
                                    variant: "secondary"
                                    icon: "bolt"
                                    //: Select this target and open the Flash page
                                    text: qsTr("Use for flashing")
                                    enabled: deviceCard.available && !page.running
                                    tooltip: !deviceCard.available
                                             ? qsTr("This target is not available.")
                                             : page.running
                                               ? qsTr("Unavailable while flashing is in progress.")
                                               : qsTr("Select this target and open the Flash page")
                                    onClicked: {
                                        app.selectDevice(String(deviceCard.modelData.id))
                                        page.navigateRequested("flash")
                                    }
                                }
                            }
                        }
                    }
                }

                // Empty state
                Card {
                    Layout.fillWidth: true
                    visible: app.devices.length === 0
                    padding: theme.spaceXl

                    EmptyState {
                        Layout.fillWidth: true
                        icon: "chip"
                        title: app.scanning ? qsTr("Scanning for targets...") : qsTr("No targets detected")
                        description: app.scanning
                                     ? qsTr("Looking for serial bootloaders, UF2 volumes, and OpenOCD.")
                                     : qsTr("Connect a target and check the connection checklist below, then rescan.")
                        actionText: app.scanning ? "" : qsTr("Rescan")
                        actionLoading: app.scanning
                        onActionTriggered: app.scanDevices()
                    }
                }

                // OpenOCD guidance
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: !app.openOcdAvailable
                    spacing: theme.spaceSm

                    InfoNote {
                        Layout.fillWidth: true
                        tone: app.isMobile ? "neutral" : "warning"
                        icon: "terminal"
                        text: app.isMobile
                              ? qsTr("OpenOCD targets are not available on this platform.")
                              : qsTr("OpenOCD is not configured. Install OpenOCD or set its executable path in Settings to flash debug-probe targets.")
                    }

                    AppButton {
                        visible: !app.isMobile
                        variant: "secondary"
                        icon: "sliders"
                        //: Open the Settings page to configure OpenOCD
                        text: qsTr("Open settings")
                        onClicked: page.navigateRequested("settings")
                    }
                }

                // Connection checklist
                Card {
                    Layout.fillWidth: true
                    spacing: theme.spaceMd

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2

                        Label {
                            Layout.fillWidth: true
                            //: Heading for transport guidance
                            text: qsTr("Connection checklist")
                            color: theme.textPrimary
                            font.pixelSize: theme.fontSection
                            font.weight: Font.DemiBold
                            Accessible.role: Accessible.Heading
                        }

                        Label {
                            Layout.fillWidth: true
                            text: qsTr("What each transport expects before flashing.")
                            color: theme.textSecondary
                            font.pixelSize: theme.fontSmall
                            wrapMode: Text.Wrap
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: theme.spaceMd

                        Rectangle {
                            Layout.alignment: Qt.AlignTop
                            width: 32
                            height: 32
                            radius: theme.radiusMd
                            color: theme.surfaceAlt

                            AppIcon {
                                anchors.centerIn: parent
                                name: "plug"
                                size: 16
                                color: theme.textSecondary
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Serial bootloaders")
                                color: theme.textPrimary
                                font.pixelSize: theme.fontBody
                                font.weight: Font.Medium
                                wrapMode: Text.Wrap
                            }

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("STM32: hold BOOT0 high (or the BOOT button) while resetting, then connect the USB-UART adapter. AVR: use a board with an optiboot-compatible bootloader; the port resets when flashing starts.")
                                color: theme.textSecondary
                                font.pixelSize: theme.fontSmall
                                wrapMode: Text.Wrap
                                lineHeight: 1.3
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: theme.spaceMd

                        Rectangle {
                            Layout.alignment: Qt.AlignTop
                            width: 32
                            height: 32
                            radius: theme.radiusMd
                            color: theme.surfaceAlt

                            AppIcon {
                                anchors.centerIn: parent
                                name: "usb"
                                size: 16
                                color: theme.textSecondary
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("UF2 volumes")
                                color: theme.textPrimary
                                font.pixelSize: theme.fontBody
                                font.weight: Font.Medium
                                wrapMode: Text.Wrap
                            }

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Put the board into UF2 bootloader mode so its volume mounts. The volume appears here as a target and the image is copied to it.")
                                color: theme.textSecondary
                                font.pixelSize: theme.fontSmall
                                wrapMode: Text.Wrap
                                lineHeight: 1.3
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        visible: !app.isMobile
                        spacing: theme.spaceMd

                        Rectangle {
                            Layout.alignment: Qt.AlignTop
                            width: 32
                            height: 32
                            radius: theme.radiusMd
                            color: theme.surfaceAlt

                            AppIcon {
                                anchors.centerIn: parent
                                name: "terminal"
                                size: 16
                                color: theme.textSecondary
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("OpenOCD probes")
                                color: theme.textPrimary
                                font.pixelSize: theme.fontBody
                                font.weight: Font.Medium
                                wrapMode: Text.Wrap
                            }

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Connect a supported debug probe and set the adapter, target, and transport on the Flash page. OpenOCD targets appear only when the executable is found.")
                                color: theme.textSecondary
                                font.pixelSize: theme.fontSmall
                                wrapMode: Text.Wrap
                                lineHeight: 1.3
                            }
                        }
                    }
                }
            }
        }
    }
}
