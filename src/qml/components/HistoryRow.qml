// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Selectable history session row. Opens the session detail dialog.
Item {
    id: root

    Formatters { id: fmt }

    property string firmwareName: ""
    property string targetName: ""
    property string status: ""
    property string whenText: ""
    property string durationText: ""
    property string sizeText: ""

    signal activated()

    readonly property alias hovered: hover.hovered
    readonly property string statusIcon: status === "success" ? "check-circle"
                                        : status === "failed" ? "x-circle"
                                        : "alert-circle"
    readonly property string statusTone: status === "success" ? "success"
                                        : status === "failed" ? "danger"
                                        : "warning"
    readonly property color statusColor: status === "success" ? theme.success
                                        : status === "failed" ? theme.danger
                                        : theme.warning
    readonly property color statusBackground: status === "success" ? theme.successSoft
                                            : status === "failed" ? theme.dangerSoft
                                            : theme.warningSoft
    readonly property string metaLine: {
        var parts = []
        if (whenText.length > 0)
            parts.push(whenText)
        if (durationText.length > 0)
            parts.push(durationText)
        if (sizeText.length > 0)
            parts.push(sizeText)
        return parts.join(" · ")
    }
    readonly property string accessibleText: {
        var parts = [fmt.statusLabel(status)]
        if (firmwareName.length > 0)
            parts.push(firmwareName)
        if (targetName.length > 0)
            parts.push(targetName)
        if (whenText.length > 0)
            parts.push(whenText)
        return parts.join(", ")
    }

    implicitWidth: 280
    implicitHeight: Math.max(theme.touchTarget + 16, rowLayout.implicitHeight + 24)

    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: accessibleText
    //: Screen-reader hint for opening a history row
    Accessible.description: qsTr("Open session details")
    Accessible.focusable: true
    Accessible.focused: activeFocus
    Accessible.onPressAction: root.activate()

    function activate() {
        root.forceActiveFocus()
        root.activated()
    }

    HoverHandler {
        id: hover
        cursorShape: Qt.PointingHandCursor
    }

    TapHandler {
        onTapped: root.activate()
    }

    Keys.onPressed: (event) => {
        if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            event.accepted = true
            root.activate()
        }
    }

    Rectangle {
        anchors.fill: parent
        radius: theme.radiusMd
        color: root.hovered ? theme.surfaceHover : theme.surface
        border.width: 1
        border.color: root.hovered ? theme.borderStrong : theme.border

        Behavior on color {
            ColorAnimation { duration: theme.motionFast }
        }
        Behavior on border.color {
            ColorAnimation { duration: theme.motionFast }
        }
    }

    RowLayout {
        id: rowLayout
        anchors.fill: parent
        anchors.leftMargin: theme.spaceMd
        anchors.rightMargin: theme.spaceSm
        anchors.topMargin: 12
        anchors.bottomMargin: 12
        spacing: theme.spaceMd

        Rectangle {
            Layout.alignment: Qt.AlignTop
            width: 36
            height: 36
            radius: 18
            color: root.statusBackground

            AppIcon {
                anchors.centerIn: parent
                name: root.statusIcon
                size: 18
                color: root.statusColor
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            spacing: 3

            RowLayout {
                Layout.fillWidth: true
                spacing: theme.spaceSm

                Label {
                    Layout.fillWidth: true
                    text: root.firmwareName
                    color: theme.textPrimary
                    font.pixelSize: theme.fontBody
                    font.weight: Font.Medium
                    elide: Text.ElideMiddle
                    maximumLineCount: 1
                }

                Badge {
                    text: fmt.statusLabel(root.status)
                    tone: root.statusTone
                }
            }

            Label {
                Layout.fillWidth: true
                visible: root.targetName.length > 0
                text: root.targetName
                color: theme.textSecondary
                font.pixelSize: theme.fontSmall
                elide: Text.ElideRight
                maximumLineCount: 1
            }

            Label {
                Layout.fillWidth: true
                text: root.metaLine
                color: theme.textMuted
                font.pixelSize: theme.fontCaption
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
                lineHeight: 1.2
            }
        }

        AppIcon {
            Layout.alignment: Qt.AlignVCenter
            name: "chevron-right"
            size: 16
            color: theme.textMuted
        }
    }

    Rectangle {
        anchors.fill: parent
        radius: theme.radiusMd
        color: "transparent"
        border.width: 2
        border.color: theme.focusRing
        visible: root.activeFocus
    }
}
