// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts


// Loaded firmware card content: identity, actions, metadata, hash copy, and
// the raw load address editor.
ColumnLayout {
    id: root

    Formatters { id: fmt }

    property string rawError: ""

    signal replaceRequested()
    signal removed()

    spacing: theme.spaceMd

    function commitRaw() {
        if (app.flashState === "running")
            return
        root.rawError = ""
        var ok = app.setRawBaseAddress(rawField.text)
        if (ok) {
            rawField.text = app.rawBaseAddressText
        } else {
            root.rawError = qsTr("Enter a valid hexadecimal load address.")
            rawField.text = app.rawBaseAddressText
        }
    }

    Connections {
        target: app
        function onFirmwareChanged() {
            if (!rawField.activeFocus && rawField.text !== app.rawBaseAddressText)
                rawField.text = app.rawBaseAddressText
        }
    }

    // Identity
    RowLayout {
        Layout.fillWidth: true
        spacing: theme.spaceMd

        Rectangle {
            Layout.alignment: Qt.AlignTop
            width: 40
            height: 40
            radius: theme.radiusMd
            color: theme.surfaceAlt
            border.width: 1
            border.color: theme.border

            AppIcon {
                anchors.centerIn: parent
                name: "file"
                size: 20
                color: theme.textSecondary
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 5

            Label {
                id: nameLabel
                Layout.fillWidth: true
                text: app.firmwareName
                color: theme.textPrimary
                font.pixelSize: theme.fontBody
                font.weight: Font.DemiBold
                elide: Text.ElideMiddle
                maximumLineCount: 1
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: theme.spaceSm

                Badge {
                    text: fmt.formatLabel(app.firmwareFormat)
                    tone: "accent"
                }

                Label {
                    text: fmt.formatBytes(app.firmwareSize)
                    color: theme.textSecondary
                    font.pixelSize: theme.fontSmall
                    font.family: theme.monoFontFamily
                }

                Item { Layout.fillWidth: true }

                Badge {
                    visible: app.firmwareLoaded && !app.firmwareCompatible
                    //: Badge when the loaded image is not supported by the selected target
                    text: qsTr("Incompatible")
                    tone: "warning"
                    icon: "alert"
                }
            }
        }
    }

    // Actions
    GridLayout {
        Layout.fillWidth: true
        columns: root.width < 300 ? 1 : 2
        columnSpacing: theme.spaceSm
        rowSpacing: theme.spaceSm

        AppButton {
            Layout.fillWidth: true
            Layout.column: 0
            Layout.row: 0
            variant: "secondary"
            icon: "folder"
            //: Choose a different firmware image
            text: qsTr("Replace")
            tooltip: qsTr("Choose a different firmware image")
            enabled: app.flashState !== "running"
            onClicked: root.replaceRequested()
        }

        AppButton {
            Layout.fillWidth: root.width < 300
            Layout.column: root.width < 300 ? 0 : 1
            Layout.row: root.width < 300 ? 1 : 0
            variant: "dangerGhost"
            icon: "trash"
            //: Remove the loaded firmware image
            text: qsTr("Remove")
            tooltip: qsTr("Remove the loaded firmware image")
            enabled: app.flashState !== "running"
            onClicked: root.removed()
        }
    }

    Rectangle {
        Layout.fillWidth: true
        implicitHeight: 1
        color: theme.border
    }

    // Compatibility note
    InfoNote {
        Layout.fillWidth: true
        visible: app.firmwareLoaded && !app.firmwareCompatible
        tone: "warning"
        icon: "alert"
        text: app.validationMessage.length > 0
              ? app.validationMessage
              : qsTr("This image is not supported by the selected target.")
    }

    // Metadata
    ColumnLayout {
        Layout.fillWidth: true
        spacing: theme.spaceMd

        DetailRow {
            Layout.fillWidth: true
            //: Memory address range of the loaded image
            label: qsTr("Address range")
            value: fmt.formatAddressRange(app.firmwareSegments)
            mono: true
            emphasize: true
        }

        SegmentList {
            Layout.fillWidth: true
            visible: app.firmwareSegments.length > 1
            segments: app.firmwareSegments
        }

        DetailRow {
            Layout.fillWidth: true
            label: qsTr("SHA-256")
            value: app.firmwareSha256
            mono: true
            wrapAnywhere: true
            copyValue: app.firmwareSha256
            onCopyRequested: app.copyText(app.firmwareSha256)
        }

        DetailRow {
            Layout.fillWidth: true
            label: qsTr("CRC-32")
            value: app.firmwareCrc32
            mono: true
            copyValue: app.firmwareCrc32
            onCopyRequested: app.copyText(app.firmwareCrc32)
        }

        DetailRow {
            Layout.fillWidth: true
            visible: app.firmwareEntryPoint.length > 0
            //: ELF entry point address
            label: qsTr("Entry point")
            value: app.firmwareEntryPoint
            mono: true
            copyValue: app.firmwareEntryPoint
            onCopyRequested: app.copyText(app.firmwareEntryPoint)
        }
    }

    // Raw load address
    Rectangle {
        Layout.fillWidth: true
        visible: app.firmwareIsRaw
        implicitHeight: rawColumn.implicitHeight + 24
        radius: theme.radiusMd
        color: theme.surfaceAlt
        border.width: 1
        border.color: theme.border

        ColumnLayout {
            id: rawColumn
            anchors.fill: parent
            anchors.margins: 12
            spacing: 6

            Label {
                Layout.fillWidth: true
                //: Base address for a raw binary image
                text: qsTr("Load address")
                color: theme.textSecondary
                font.pixelSize: theme.fontSmall
                font.weight: Font.Medium
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: theme.spaceSm

                AppTextField {
                    id: rawField
                    Layout.fillWidth: true
                    mono: true
                    text: app.rawBaseAddressText
                    placeholderText: "0x08000000"
                    accessibleName: qsTr("Load address")
                    invalid: root.rawError.length > 0
                    enabled: app.flashState !== "running"
                    onAccepted: root.commitRaw()
                    onEditingFinished: {
                        if (rawField.text.trim() === app.rawBaseAddressText)
                            root.rawError = ""
                        else
                            root.commitRaw()
                    }
                }

                AppButton {
                    variant: "secondary"
                    //: Apply the edited load address and reload the image
                    text: qsTr("Apply")
                    tooltip: qsTr("Reload the image at this address")
                    enabled: app.flashState !== "running" && !app.firmwareLoading
                    onClicked: root.commitRaw()
                }
            }

            Label {
                Layout.fillWidth: true
                text: root.rawError.length > 0
                      ? root.rawError
                      : qsTr("Hex address, for example 0x08000000.")
                color: root.rawError.length > 0 ? theme.danger : theme.textMuted
                font.pixelSize: theme.fontCaption
                wrapMode: Text.Wrap
                lineHeight: 1.2
            }
        }
    }

    HoverTooltip {
        target: nameLabel
        text: app.firmwarePath.length > 0 ? app.firmwarePath : app.firmwareName
        hovered: nameHover.hovered
    }

    HoverHandler {
        id: nameHover
        target: nameLabel
    }
}
