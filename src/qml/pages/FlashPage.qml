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
    signal browseFirmwareRequested()

    readonly property bool compact: ApplicationWindow.window ? ApplicationWindow.window.width < 720 : false
    readonly property bool wide: ApplicationWindow.window ? ApplicationWindow.window.width >= 1060 : false
    readonly property real sidePadding: compact ? 16 : (wide ? theme.pagePadding : 24)
    readonly property real topPadding: compact ? 12 : 24
    readonly property real availableWidth: Math.max(0, width - sidePadding * 2)
    readonly property bool twoColumn: wide && availableWidth >= 860
    readonly property real contentWidth: Math.min(availableWidth, twoColumn ? 1400 : 760)
    readonly property bool running: app.flashState === "running"

    readonly property string selectedTransport: app.selectedDevice && app.selectedDevice.transport
                                               ? String(app.selectedDevice.transport) : ""
    readonly property bool hasDevice: selectedTransport.length > 0
    readonly property bool serialSelected: selectedTransport === "serial"
    readonly property bool openOcdSelected: selectedTransport === "openocd" || app.protocol === "openocd"
    readonly property bool uf2Selected: selectedTransport === "uf2" || app.protocol === "uf2"
    readonly property bool simulatorSelected: selectedTransport === "simulator" || app.protocol === "simulator"

    readonly property string optionUnsupportedText: qsTr("Not supported by this target.")
    readonly property string optionLockedText: qsTr("Locked while flashing is in progress.")
    readonly property string eraseDescription: !app.canErase ? optionUnsupportedText
                                              : running ? optionLockedText
                                              : qsTr("Erase the target flash before writing.")
    readonly property string verifyDescription: !app.canVerify ? optionUnsupportedText
                                               : running ? optionLockedText
                                               : qsTr("Read back the written data and compare it.")
    readonly property string resetDescription: !app.canReset ? optionUnsupportedText
                                              : running ? optionLockedText
                                              : qsTr("Start the firmware after a successful write.")
    readonly property string openOcdPath: app.openOcdDetectedPath.length > 0
                                          ? app.openOcdDetectedPath
                                          : (app.selectedDevice && app.selectedDevice.toolPath ? String(app.selectedDevice.toolPath) : "")

    function syncTargetList() {
        var devices = app.devices || []
        var index = -1
        for (var i = 0; i < devices.length; ++i) {
            if (String(devices[i].id) === String(app.selectedDeviceId)) {
                index = i
                break
            }
        }
        if (index >= 0)
            deviceList.positionViewAtIndex(index, ListView.Contain)
    }

    Component.onCompleted: Qt.callLater(page.syncTargetList)

    Connections {
        target: app
        function onDevicesChanged() {
            Qt.callLater(page.syncTargetList)
        }
        function onSelectionChanged() {
            Qt.callLater(page.syncTargetList)
        }
    }

    AppScrollView {
        id: scroll
        objectName: "flashScroll"
        anchors.fill: parent

        Item {
            x: Math.round((scroll.availableWidth - width) / 2)
            width: page.contentWidth
            // ScrollView derives its scrollable contentHeight from this
            // item's implicitHeight; a plain height binding would leave
            // contentHeight at -1 and prevent wheel/touch scrolling.
            implicitHeight: page.topPadding + pageColumn.implicitHeight + 32

            ColumnLayout {
                id: pageColumn
                x: 0
                y: page.topPadding
                width: parent.width
                spacing: page.compact ? theme.spaceMd : theme.sectionGap

                PageHeader {
                    Layout.fillWidth: true
                    title: qsTr("Flash")
                    subtitle: qsTr("Choose a target and a firmware image, then write the image to the device.")
                }

                GridLayout {
                    Layout.fillWidth: true
                    columns: page.twoColumn ? 2 : 1
                    columnSpacing: 24
                    rowSpacing: theme.sectionGap

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.column: 0
                        Layout.row: 0
                        Layout.alignment: Qt.AlignTop
                        spacing: theme.sectionGap

                        // -----------------------------------------------------
                        // Target
                        // -----------------------------------------------------
                        Card {
                            Layout.fillWidth: true
                            spacing: theme.spaceMd

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: theme.spaceSm

                                Label {
                                    Layout.fillWidth: true
                                    //: Heading for the target device card (noun)
                                    text: qsTr("Target")
                                    color: theme.textPrimary
                                    font.pixelSize: theme.fontSection
                                    font.weight: Font.DemiBold
                                    elide: Text.ElideRight
                                    Accessible.role: Accessible.Heading
                                }

                                AppButton {
                                    visible: !page.compact
                                    variant: "secondary"
                                    icon: "refresh"
                                    //: Scan for target devices again
                                    text: qsTr("Rescan")
                                    //: %1 is a keyboard shortcut such as Ctrl+R
                                    tooltip: qsTr("Rescan for targets (%1)").arg(fmt.shortcutLabel("R"))
                                    loading: app.scanning
                                    enabled: !page.running
                                    onClicked: app.scanDevices()
                                }

                                IconButton {
                                    visible: page.compact
                                    icon: "refresh"
                                    loading: app.scanning
                                    enabled: !page.running
                                    //: Scan for target devices again
                                    accessibleName: qsTr("Rescan")
                                    //: %1 is a keyboard shortcut such as Ctrl+R
                                    tooltip: qsTr("Rescan for targets (%1)").arg(fmt.shortcutLabel("R"))
                                    onClicked: app.scanDevices()
                                }
                            }

                            Label {
                                Layout.fillWidth: true
                                text: app.scanning ? qsTr("Scanning for targets...") : qsTr("Select the device to program.")
                                color: theme.textSecondary
                                font.pixelSize: theme.fontSmall
                                wrapMode: Text.Wrap
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                visible: app.devices.length === 0 && app.scanning
                                spacing: theme.spaceSm

                                Spinner {
                                    size: 16
                                    color: theme.accentText
                                }

                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Scanning for targets...")
                                    color: theme.textSecondary
                                    font.pixelSize: theme.fontSmall
                                }
                            }

                            EmptyState {
                                Layout.fillWidth: true
                                visible: app.devices.length === 0 && !app.scanning
                                icon: "chip"
                                title: qsTr("No targets found")
                                description: qsTr("Connect a target or check the connection checklist on the Devices page, then rescan.")
                                actionText: qsTr("Rescan")
                                onActionTriggered: app.scanDevices()
                            }

                            ListView {
                                id: deviceList
                                Layout.fillWidth: true
                                visible: app.devices.length > 0
                                implicitHeight: Math.min(contentHeight, 316)
                                clip: true
                                model: app.devices
                                spacing: theme.spaceSm
                                boundsBehavior: Flickable.StopAtBounds
                                interactive: contentHeight > height
                                ScrollBar.vertical: AppScrollBar {}

                                delegate: DeviceRow {
                                    required property var modelData
                                    required property int index

                                    width: ListView.view ? ListView.view.width : 0
                                    device: modelData
                                    selected: app.selectedDeviceId === String(modelData.id)
                                    selectable: !page.running
                                    onActivated: app.selectDevice(String(modelData.id))
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                visible: page.hasDevice
                                implicitHeight: 1
                                color: theme.border
                            }

                            // Serial connection settings
                            GridLayout {
                                Layout.fillWidth: true
                                visible: page.hasDevice && page.serialSelected
                                columns: page.compact ? 1 : 2
                                columnSpacing: theme.spaceLg
                                rowSpacing: theme.spaceMd

                                FormField {
                                    Layout.fillWidth: true
                                    //: Serial bootloader protocol selector
                                    title: qsTr("Protocol")
                                    helper: qsTr("Bootloader protocol used by the selected serial target.")

                                    AppComboBox {
                                        Layout.fillWidth: true
                                        options: app.protocolOptions.map(function(key) {
                                            return { value: key, label: fmt.protocolLabel(key) }
                                        })
                                        selectedValue: app.protocol
                                        accessibleName: qsTr("Protocol")
                                        enabled: !page.running
                                        onValueSelected: (value) => app.protocol = String(value)
                                    }
                                }

                                FormField {
                                    Layout.fillWidth: true
                                    //: Serial port speed selector
                                    title: qsTr("Baud rate")
                                    helper: qsTr("Serial speed used to talk to the bootloader.")

                                    AppComboBox {
                                        Layout.fillWidth: true
                                        options: app.baudRates.map(function(rate) {
                                            return { value: rate, label: String(rate) }
                                        })
                                        selectedValue: app.baudRate
                                        accessibleName: qsTr("Baud rate")
                                        enabled: !page.running
                                        onValueSelected: (value) => app.baudRate = Number(value)
                                    }
                                }
                            }

                            // UF2 helper
                            InfoNote {
                                Layout.fillWidth: true
                                visible: page.hasDevice && page.uf2Selected
                                icon: "usb"
                                tone: "neutral"
                                text: qsTr("The target is mounted as a USB drive. The UF2 image is copied to the volume, and the bootloader verifies and restarts the device.")
                            }

                            // OpenOCD connection settings
                            ColumnLayout {
                                Layout.fillWidth: true
                                visible: page.hasDevice && page.openOcdSelected
                                spacing: theme.spaceMd

                                GridLayout {
                                    Layout.fillWidth: true
                                    columns: page.compact ? 1 : 2
                                    columnSpacing: theme.spaceLg
                                    rowSpacing: theme.spaceMd

                                    FormField {
                                        Layout.fillWidth: true
                                        //: OpenOCD interface configuration file
                                        title: qsTr("Adapter config")
                                        helper: qsTr("OpenOCD interface config, for example interface/cmsis-dap.cfg.")

                                        BoundTextField {
                                            Layout.fillWidth: true
                                            boundText: app.openOcdAdapter
                                            placeholderText: "interface/cmsis-dap.cfg"
                                            accessibleName: qsTr("Adapter config")
                                            enabled: !page.running
                                            onCommitted: (value) => app.openOcdAdapter = value
                                        }
                                    }

                                    FormField {
                                        Layout.fillWidth: true
                                        //: OpenOCD target configuration file (noun)
                                        title: qsTr("Target config")
                                        helper: qsTr("OpenOCD target config, for example target/stm32f4x.cfg.")

                                        BoundTextField {
                                            Layout.fillWidth: true
                                            boundText: app.openOcdTarget
                                            placeholderText: "target/stm32f4x.cfg"
                                            accessibleName: qsTr("Target config")
                                            enabled: !page.running
                                            onCommitted: (value) => app.openOcdTarget = value
                                        }
                                    }

                                    FormField {
                                        Layout.fillWidth: true
                                        //: OpenOCD debug transport (SWD or JTAG)
                                        title: qsTr("Transport")
                                        helper: qsTr("Debug transport selected for the probe.")

                                        AppComboBox {
                                            Layout.fillWidth: true
                                            options: app.openOcdTransports.map(function(key) {
                                                return { value: key, label: String(key).toUpperCase() }
                                            })
                                            selectedValue: app.openOcdTransport
                                            accessibleName: qsTr("Transport")
                                            enabled: !page.running
                                            onValueSelected: (value) => app.openOcdTransport = String(value)
                                        }
                                    }
                                }

                                InfoNote {
                                    Layout.fillWidth: true
                                    visible: app.openOcdAvailable
                                    icon: "terminal"
                                    tone: "neutral"
                                    tooltip: page.openOcdPath
                                    text: page.openOcdPath.length > 0
                                          ? qsTr("OpenOCD: %1").arg(fmt.baseName(page.openOcdPath))
                                          : qsTr("OpenOCD is available on this system.")
                                }

                                InfoNote {
                                    Layout.fillWidth: true
                                    visible: !app.openOcdAvailable
                                    icon: "alert-circle"
                                    tone: "warning"
                                    text: qsTr("OpenOCD was not found. Install OpenOCD or set the executable path in Settings.")
                                }

                                AppButton {
                                    visible: !app.openOcdAvailable
                                    variant: "secondary"
                                    icon: "sliders"
                                    //: Open the Settings page to configure OpenOCD
                                    text: qsTr("Open settings")
                                    onClicked: page.navigateRequested("settings")
                                }
                            }

                            // Simulator helper
                            InfoNote {
                                Layout.fillWidth: true
                                visible: page.hasDevice && page.simulatorSelected
                                icon: "monitor"
                                tone: "neutral"
                                text: qsTr("The virtual target runs the full flash sequence without hardware. Progress, timing, and logs are simulated.")
                            }
                        }

                        // -----------------------------------------------------
                        // Firmware
                        // -----------------------------------------------------
                        Card {
                            Layout.fillWidth: true
                            spacing: theme.spaceMd

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                Label {
                                    Layout.fillWidth: true
                                    //: Heading for the firmware image card
                                    text: qsTr("Firmware")
                                    color: theme.textPrimary
                                    font.pixelSize: theme.fontSection
                                    font.weight: Font.DemiBold
                                    Accessible.role: Accessible.Heading
                                }

                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Load the image to write to the target.")
                                    color: theme.textSecondary
                                    font.pixelSize: theme.fontSmall
                                    wrapMode: Text.Wrap
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                visible: app.firmwareLoading
                                spacing: theme.spaceSm

                                Spinner {
                                    size: 16
                                    color: theme.accentText
                                }

                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Reading firmware...")
                                    color: theme.textSecondary
                                    font.pixelSize: theme.fontSmall
                                }
                            }

                            InfoNote {
                                Layout.fillWidth: true
                                visible: app.firmwareError.length > 0
                                tone: "danger"
                                icon: "alert-circle"
                                text: app.firmwareError
                            }

                            FileDropZone {
                                Layout.fillWidth: true
                                visible: !app.firmwareLoaded && !app.firmwareLoading
                                onBrowseRequested: page.browseFirmwareRequested()
                            }

                            FirmwareSummary {
                                Layout.fillWidth: true
                                visible: app.firmwareLoaded
                                onReplaceRequested: page.browseFirmwareRequested()
                                onRemoved: app.clearFirmware()
                            }
                        }

                        // -----------------------------------------------------
                        // Options
                        // -----------------------------------------------------
                        Card {
                            Layout.fillWidth: true
                            spacing: theme.spaceSm

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                Label {
                                    Layout.fillWidth: true
                                    //: Heading for flash options (erase, verify, reset)
                                    text: qsTr("Options")
                                    color: theme.textPrimary
                                    font.pixelSize: theme.fontSection
                                    font.weight: Font.DemiBold
                                    Accessible.role: Accessible.Heading
                                }

                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Applied to this session and saved as the default.")
                                    color: theme.textSecondary
                                    font.pixelSize: theme.fontSmall
                                    wrapMode: Text.Wrap
                                }
                            }

                            ToggleRow {
                                Layout.fillWidth: true
                                //: Option to erase target flash before writing (verb)
                                title: qsTr("Erase before write")
                                description: page.eraseDescription
                                checked: app.eraseBeforeWrite
                                enabled: app.canErase && !page.running
                                onToggled: (value) => app.eraseBeforeWrite = value
                            }

                            ToggleRow {
                                Layout.fillWidth: true
                                //: Option to verify written data (verb)
                                title: qsTr("Verify after write")
                                description: page.verifyDescription
                                checked: app.verifyAfterWrite
                                enabled: app.canVerify && !page.running
                                onToggled: (value) => app.verifyAfterWrite = value
                            }

                            ToggleRow {
                                Layout.fillWidth: true
                                //: Option to restart the target after flashing (verb)
                                title: qsTr("Reset after flash")
                                description: page.resetDescription
                                checked: app.resetAfterFlash
                                enabled: app.canReset && !page.running
                                onToggled: (value) => app.resetAfterFlash = value
                            }
                        }
                    }

                    // ---------------------------------------------------------
                    // Session
                    // ---------------------------------------------------------
                    Card {
                        Layout.column: page.twoColumn ? 1 : 0
                        Layout.row: page.twoColumn ? 0 : 1
                        Layout.fillWidth: !page.twoColumn
                        Layout.preferredWidth: page.twoColumn ? 352 : -1
                        Layout.maximumWidth: page.twoColumn ? 352 : -1
                        Layout.alignment: Qt.AlignTop

                        SessionCard {
                            Layout.fillWidth: true
                            onNavigateRequested: (target) => page.navigateRequested(target)
                        }
                    }
                }
            }
        }
    }
}
