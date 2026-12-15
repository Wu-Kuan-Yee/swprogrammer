// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

// Compact status or transport label. Always pairs its tone with text.
Item {
    id: root

    property string text: ""
    property string tone: "neutral"
    property string icon: ""

    readonly property color foreground: {
        switch (tone) {
        case "accent":
            return theme.accentText
        case "success":
            return theme.success
        case "warning":
            return theme.warning
        case "danger":
            return theme.danger
        default:
            return theme.textSecondary
        }
    }
    readonly property color background: {
        switch (tone) {
        case "accent":
            return theme.accentSoft
        case "success":
            return theme.successSoft
        case "warning":
            return theme.warningSoft
        case "danger":
            return theme.dangerSoft
        default:
            return theme.surfaceAlt
        }
    }

    implicitWidth: badgeRow.implicitWidth + 16
    implicitHeight: 24

    Rectangle {
        anchors.fill: parent
        radius: theme.radiusPill
        color: root.background
    }

    Row {
        id: badgeRow
        anchors.centerIn: parent
        spacing: 4

        AppIcon {
            visible: root.icon.length > 0
            name: root.icon
            size: 12
            color: root.foreground
            anchors.verticalCenter: parent.verticalCenter
        }

        Label {
            text: root.text
            color: root.foreground
            font.pixelSize: theme.fontCaption
            font.weight: Font.DemiBold
            anchors.verticalCenter: parent.verticalCenter
        }
    }
}
