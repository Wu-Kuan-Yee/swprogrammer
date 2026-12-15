// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Navigation entry used by the expanded sidebar, the medium icon rail, and the
// compact bottom bar.
Item {
    id: root

    property string label: ""
    property string icon: "bolt"
    property bool selected: false
    property bool stacked: false
    property bool showLabel: true
    property string shortcutHint: ""

    signal activated()

    readonly property alias hovered: hover.hovered

    implicitWidth: stacked ? 72 : (showLabel ? 180 : 44)
    implicitHeight: stacked ? 58 : Math.max(theme.touchTarget, 44)

    activeFocusOnTab: true
    Accessible.role: Accessible.PageTab
    Accessible.name: label
    Accessible.description: shortcutHint
    Accessible.selected: selected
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

    // Stacked bottom-bar item
    Item {
        visible: root.stacked
        anchors.fill: parent

        Rectangle {
            anchors.fill: parent
            anchors.margins: 3
            radius: theme.radiusMd
            color: root.hovered ? theme.surfaceHover : "transparent"
            visible: root.hovered
        }

        Rectangle {
            id: iconPill
            anchors.horizontalCenter: parent.horizontalCenter
            y: 6
            width: 48
            height: 28
            radius: theme.radiusPill
            color: root.selected ? theme.accentSoft : "transparent"

            Behavior on color {
                ColorAnimation { duration: theme.motionFast }
            }

            AppIcon {
                anchors.centerIn: parent
                name: root.icon
                size: 20
                color: root.selected ? theme.accentText : theme.textSecondary
            }
        }

        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.top: iconPill.bottom
            anchors.topMargin: 2
            text: root.label
            color: root.selected ? theme.accentText : theme.textSecondary
            font.pixelSize: theme.fontCaption
            font.weight: root.selected ? Font.DemiBold : Font.Medium
            width: root.width - 4
            height: Math.ceil(font.pixelSize * 1.3)
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            maximumLineCount: 1
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 9
        }
    }

    // Sidebar / rail item
    Item {
        visible: !root.stacked
        anchors.fill: parent

        Rectangle {
            anchors.fill: parent
            anchors.leftMargin: root.showLabel ? 8 : 6
            anchors.rightMargin: root.showLabel ? 8 : 6
            anchors.topMargin: 2
            anchors.bottomMargin: 2
            radius: theme.radiusMd
            color: root.selected ? theme.accentSoft
                 : root.hovered ? theme.surfaceHover
                 : "transparent"

            Behavior on color {
                ColorAnimation { duration: theme.motionFast }
            }
        }

        AppIcon {
            visible: !root.showLabel
            anchors.centerIn: parent
            name: root.icon
            size: 20
            color: root.selected ? theme.accentText : (root.hovered ? theme.textPrimary : theme.textSecondary)
        }

        RowLayout {
            visible: root.showLabel
            anchors.fill: parent
            anchors.leftMargin: 20
            anchors.rightMargin: 12
            spacing: theme.spaceSm

            AppIcon {
                name: root.icon
                size: 20
                color: root.selected ? theme.accentText : (root.hovered ? theme.textPrimary : theme.textSecondary)
            }

            Label {
                Layout.fillWidth: true
                text: root.label
                color: root.selected ? theme.accentText : theme.textPrimary
                font.pixelSize: theme.fontBody
                font.weight: root.selected ? Font.DemiBold : Font.Medium
                elide: Text.ElideRight
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: root.stacked ? 1 : (root.showLabel ? 6 : 4)
        anchors.rightMargin: root.stacked ? 1 : (root.showLabel ? 6 : 4)
        anchors.topMargin: 0
        anchors.bottomMargin: 0
        radius: theme.radiusMd
        color: "transparent"
        border.width: 2
        border.color: theme.focusRing
        visible: root.activeFocus
    }

    HoverTooltip {
        target: root
        text: root.shortcutHint.length > 0 ? root.label + "  " + root.shortcutHint : root.label
        hovered: root.hovered && !root.showLabel
    }
}
