// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Inline informational or warning note with a semantic icon and optional
// action slot.
Item {
    id: root

    property string text: ""
    property string icon: "info"
    property string tone: "neutral"
    property string tooltip: ""
    property alias action: actionRow.data

    readonly property color foreground: {
        switch (tone) {
        case "warning":
            return theme.warning
        case "danger":
            return theme.danger
        case "success":
            return theme.success
        case "accent":
            return theme.accentText
        default:
            return theme.textSecondary
        }
    }
    readonly property color background: {
        switch (tone) {
        case "warning":
            return theme.warningSoft
        case "danger":
            return theme.dangerSoft
        case "success":
            return theme.successSoft
        case "accent":
            return theme.accentSoft
        default:
            return theme.surfaceAlt
        }
    }

    implicitWidth: 240
    implicitHeight: noteRow.implicitHeight + 20

    HoverHandler {
        id: noteHover
    }

    Rectangle {
        anchors.fill: parent
        radius: theme.radiusMd
        color: root.background
    }

    RowLayout {
        id: noteRow
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: theme.spaceMd
        anchors.rightMargin: theme.spaceMd
        spacing: theme.spaceSm

        AppIcon {
            name: root.icon
            size: theme.iconSm + 2
            color: root.foreground
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: 1
        }

        Label {
            Layout.fillWidth: true
            text: root.text
            color: tone === "neutral" ? theme.textSecondary : root.foreground
            font.pixelSize: theme.fontSmall
            wrapMode: Text.Wrap
            lineHeight: 1.25
        }

        Row {
            id: actionRow
            visible: children.length > 0
            spacing: theme.spaceXs
            Layout.alignment: Qt.AlignVCenter
        }
    }

    HoverTooltip {
        target: root
        text: root.tooltip
        hovered: noteHover.hovered && root.tooltip.length > 0
    }
}
