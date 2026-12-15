// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes

// Large keyboard- and touch-accessible target that opens the firmware file
// picker. Files can also be dragged anywhere onto the window.
Item {
    id: root

    signal browseRequested()

    readonly property alias hovered: hover.hovered
    readonly property bool active: hovered || activeFocus

    implicitWidth: 280
    implicitHeight: Math.max(156, dropColumn.implicitHeight + 36)

    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    //: Accessible name for the firmware drop zone
    Accessible.name: qsTr("Browse for firmware image")
    Accessible.description: qsTr("Opens a file picker. You can also drop a firmware file anywhere in the window.")
    Accessible.focusable: true
    Accessible.focused: activeFocus
    Accessible.pressed: tap.pressed
    Accessible.onPressAction: root.activate()

    function activate() {
        root.forceActiveFocus()
        root.browseRequested()
    }

    function roundedRectPath(w, h, r) {
        var radius = Math.min(r, w / 2, h / 2)
        return "M" + (radius + 0.5) + " 0.5"
            + " H" + (w - radius - 0.5)
            + " A" + radius + " " + radius + " 0 0 1 " + (w - 0.5) + " " + (radius + 0.5)
            + " V" + (h - radius - 0.5)
            + " A" + radius + " " + radius + " 0 0 1 " + (w - radius - 0.5) + " " + (h - 0.5)
            + " H" + (radius + 0.5)
            + " A" + radius + " " + radius + " 0 0 1 0.5 " + (h - radius - 0.5)
            + " V" + (radius + 0.5)
            + " A" + radius + " " + radius + " 0 0 1 " + (radius + 0.5) + " 0.5 Z"
    }

    readonly property string zonePath: roundedRectPath(Math.max(4, width - 1), Math.max(4, height - 1), Math.max(2, theme.radiusLg - 1))

    HoverHandler {
        id: hover
        cursorShape: Qt.PointingHandCursor
    }

    TapHandler {
        id: tap
        onTapped: root.activate()
    }

    Keys.onPressed: (event) => {
        if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            event.accepted = true
            root.activate()
        }
    }

    Shape {
        anchors.fill: parent
        antialiasing: true

        ShapePath {
            strokeColor: root.active ? theme.accent : theme.borderStrong
            strokeWidth: root.active ? 1.6 : 1.2
            fillColor: root.active ? theme.surfaceHover : theme.surfaceAlt
            strokeStyle: ShapePath.DashLine
            dashPattern: [6, 4]
            capStyle: ShapePath.FlatCap
            joinStyle: ShapePath.RoundJoin

            PathSvg {
                path: root.zonePath
            }
        }
    }

    Column {
        id: dropColumn
        anchors.centerIn: parent
        width: Math.min(root.width - 32, 420)
        spacing: theme.spaceSm

        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 40
            height: 40
            radius: 20
            color: theme.accentSoft

            AppIcon {
                anchors.centerIn: parent
                name: "upload"
                size: 20
                color: theme.accentText
            }
        }

        Label {
            width: parent.width
            //: Prompt shown in the empty firmware drop zone
            text: qsTr("Drop firmware here, or browse")
            color: theme.textPrimary
            font.pixelSize: theme.fontBody
            font.weight: Font.Medium
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
        }

        Label {
            width: parent.width
            //: Supported firmware formats in the drop zone; keep format names unchanged
            text: qsTr("BIN, HEX, SREC, UF2, and ELF images are supported.")
            color: theme.textSecondary
            font.pixelSize: theme.fontSmall
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            lineHeight: 1.2
        }

        Item {
            anchors.horizontalCenter: parent.horizontalCenter
            width: browsePill.implicitWidth + 30
            height: Math.max(theme.buttonHeight, theme.touchTarget)

            Rectangle {
                id: browsePill
                anchors.centerIn: parent
                width: browseRow.implicitWidth + 30
                height: 36
                radius: theme.radiusMd
                color: theme.surface
                border.width: 1
                border.color: root.active ? theme.accent : theme.borderStrong

                Row {
                    id: browseRow
                    anchors.centerIn: parent
                    spacing: 6

                    AppIcon {
                        name: "folder"
                        size: 16
                        color: root.active ? theme.accentText : theme.textSecondary
                        anchors.verticalCenter: parent.verticalCenter
                    }

                    Label {
                        //: Button label inside the firmware drop zone
                        text: qsTr("Browse files")
                        color: root.active ? theme.accentText : theme.textPrimary
                        font.pixelSize: theme.fontSmall
                        font.weight: Font.DemiBold
                        anchors.verticalCenter: parent.verticalCenter
                    }
                }
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        anchors.margins: -3
        radius: theme.radiusLg + 3
        color: "transparent"
        border.width: 2
        border.color: theme.focusRing
        visible: root.activeFocus
    }
}
