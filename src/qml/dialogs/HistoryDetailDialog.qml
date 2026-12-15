// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components"

// Full metadata for a single saved flash session.
AppDialog {
    id: root

    Formatters { id: fmt }

    property var entry: ({})

    readonly property string status: String(field("status", ""))
    readonly property string firmwareName: String(field("firmwareName", ""))
    readonly property string targetName: String(field("targetName", ""))
    readonly property string backend: String(field("backend", ""))
    readonly property string format: String(field("format", ""))
    readonly property string sha256: String(field("sha256", ""))
    readonly property string error: String(field("error", ""))
    readonly property bool erase: Boolean(field("erase", false))
    readonly property bool verify: Boolean(field("verify", false))
    readonly property bool reset: Boolean(field("reset", false))
    readonly property int baudRate: Number(field("baudRate", 0))

    readonly property string statusIcon: status === "success" ? "check-circle"
                                        : status === "failed" ? "x-circle"
                                        : "alert-circle"
    readonly property color statusColor: status === "success" ? theme.success
                                        : status === "failed" ? theme.danger
                                        : theme.warning
    readonly property color statusBackground: status === "success" ? theme.successSoft
                                            : status === "failed" ? theme.dangerSoft
                                            : theme.warningSoft
    readonly property string headline: status === "success" ? qsTr("Firmware flashed successfully")
                                     : status === "failed" ? qsTr("Flashing failed")
                                     : status === "cancelled" ? qsTr("Flashing cancelled")
                                     : qsTr("Session")
    readonly property bool serialSession: backend === "stm32" || backend === "stk500"

    preferredWidth: 560
    // Constrains the detail body so the dialog scrolls instead of pushing the
    // footer Close button off short compact windows.
    preferredHeight: 640
    //: Title of the dialog showing one saved flash session
    title: qsTr("Session details")
    subtitle: String(field("whenText", ""))
    initialFocusItem: closeButton

    function field(key, fallback) {
        var data = root.entry
        if (!data || data[key] === undefined || data[key] === null)
            return fallback === undefined ? "" : fallback
        return data[key]
    }

    AppScrollView {
        id: detailScroll
        objectName: "historyDetailScroll"
        Layout.fillWidth: true
        Layout.fillHeight: true

        ColumnLayout {
            width: detailScroll.availableWidth
            spacing: theme.spaceMd

            RowLayout {
                Layout.fillWidth: true
                spacing: theme.spaceMd

                Rectangle {
                    Layout.alignment: Qt.AlignTop
                    width: 40
                    height: 40
                    radius: 20
                    color: root.statusBackground

                    AppIcon {
                        anchors.centerIn: parent
                        name: root.statusIcon
                        size: 22
                        color: root.statusColor
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2

                    Label {
                        Layout.fillWidth: true
                        text: root.headline
                        color: theme.textPrimary
                        font.pixelSize: theme.fontSection
                        font.weight: Font.DemiBold
                        wrapMode: Text.Wrap
                        lineHeight: 1.15
                    }

                    Label {
                        Layout.fillWidth: true
                        text: fmt.statusLabel(root.status)
                        color: root.statusColor
                        font.pixelSize: theme.fontSmall
                        font.weight: Font.Medium
                    }
                }
            }

            InfoNote {
                Layout.fillWidth: true
                visible: root.error.length > 0
                tone: "danger"
                icon: "alert-circle"
                text: root.error
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: theme.spaceSm

                DetailRow {
                    Layout.fillWidth: true
                    //: Firmware image name row in session details
                    label: qsTr("Firmware")
                    value: root.firmwareName
                    emphasize: true
                }

                DetailRow {
                    Layout.fillWidth: true
                    //: Target device row in session details (noun)
                    label: qsTr("Target")
                    value: root.targetName
                }

                DetailRow {
                    Layout.fillWidth: true
                    //: Firmware image format row in session details
                    label: qsTr("Format")
                    value: fmt.formatLabel(root.format)
                }

                DetailRow {
                    Layout.fillWidth: true
                    //: Firmware image size row in session details
                    label: qsTr("Size")
                    value: String(field("sizeText", ""))
                    mono: true
                }

                DetailRow {
                    Layout.fillWidth: true
                    //: Flash session duration row in session details
                    label: qsTr("Duration")
                    value: String(field("durationText", ""))
                    mono: true
                }

                DetailRow {
                    Layout.fillWidth: true
                    //: Protocol backend row in session details
                    label: qsTr("Backend")
                    value: fmt.backendLabel(root.backend)
                }

                DetailRow {
                    Layout.fillWidth: true
                    visible: root.serialSession && root.baudRate > 0
                    label: qsTr("Baud rate")
                    value: String(root.baudRate)
                    mono: true
                }

                DetailRow {
                    Layout.fillWidth: true
                    //: Flash options summary row in session details
                    label: qsTr("Options")
                    value: fmt.historyOptionsSummary(root.erase, root.verify, root.reset)
                }

                DetailRow {
                    Layout.fillWidth: true
                    label: qsTr("SHA-256")
                    value: root.sha256
                    mono: true
                    wrapAnywhere: true
                }
            }

            AppButton {
                Layout.fillWidth: true
                visible: root.sha256.length > 0
                variant: "secondary"
                icon: "copy"
                //: Copy the image SHA-256 checksum to the clipboard
                text: qsTr("Copy SHA-256")
                tooltip: qsTr("Copy the image SHA-256 checksum")
                onClicked: app.copyText(root.sha256)
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true

        Item {
            visible: !root.compact
            Layout.fillWidth: true
        }

        AppButton {
            id: closeButton
            Layout.fillWidth: root.compact
            variant: "secondary"
            text: qsTr("Close")
            onClicked: root.close()
        }
    }
}
