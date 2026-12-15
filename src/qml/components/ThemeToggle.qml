// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Cycles the appearance mode between Auto, Light, and Dark. Shown as a
// labelled row in the sidebar and as an icon-only button in the rail and
// compact top bar.
Item {
    id: root

    Formatters { id: fmt }

    property bool showLabel: true

    readonly property alias hovered: hover.hovered
    readonly property string nextMode: theme.mode === "auto" ? "light" : (theme.mode === "light" ? "dark" : "auto")
    readonly property string modeIcon: theme.mode === "light" ? "sun" : (theme.mode === "dark" ? "moon" : "monitor")
    readonly property string tooltipText: qsTr("Theme: %1. Switch to %2.").arg(fmt.themeModeLabels[theme.mode] || theme.mode).arg(fmt.themeModeLabels[nextMode] || nextMode)

    implicitWidth: showLabel ? 180 : Math.max(theme.touchTarget, 44)
    implicitHeight: Math.max(theme.touchTarget, 44)

    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    //: Accessible name for the theme toggle button
    Accessible.name: qsTr("Theme")
    Accessible.description: tooltipText
    Accessible.focusable: true
    Accessible.focused: activeFocus
    Accessible.onPressAction: root.cycle()

    function cycle() {
        root.forceActiveFocus()
        theme.mode = root.nextMode
    }

    HoverHandler {
        id: hover
        cursorShape: Qt.PointingHandCursor
    }

    TapHandler {
        onTapped: root.cycle()
    }

    Keys.onPressed: (event) => {
        if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            event.accepted = true
            root.cycle()
        }
    }

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: root.showLabel ? 8 : 6
        anchors.rightMargin: root.showLabel ? 8 : 6
        anchors.topMargin: 2
        anchors.bottomMargin: 2
        radius: theme.radiusMd
        color: root.hovered ? theme.surfaceHover : "transparent"

        Behavior on color {
            ColorAnimation { duration: theme.motionFast }
        }
    }

    RowLayout {
        visible: root.showLabel
        anchors.fill: parent
        anchors.leftMargin: 20
        anchors.rightMargin: 14
        spacing: theme.spaceSm

        AppIcon {
            name: root.modeIcon
            size: 20
            color: root.hovered ? theme.textPrimary : theme.textSecondary
        }

        Label {
            Layout.fillWidth: true
            //: Label for the theme toggle row in the sidebar
            text: qsTr("Theme")
            color: theme.textPrimary
            font.pixelSize: theme.fontBody
            font.weight: Font.Medium
            elide: Text.ElideRight
        }

        Label {
            text: fmt.themeModeLabels[theme.mode] || theme.mode
            color: theme.textSecondary
            font.pixelSize: theme.fontCaption
        }
    }

    AppIcon {
        visible: !root.showLabel
        anchors.centerIn: parent
        name: root.modeIcon
        size: 20
        color: root.hovered ? theme.textPrimary : theme.textSecondary
    }

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: root.showLabel ? 6 : 4
        anchors.rightMargin: root.showLabel ? 6 : 4
        radius: theme.radiusMd
        color: "transparent"
        border.width: 2
        border.color: theme.focusRing
        visible: root.activeFocus
    }

    HoverTooltip {
        target: root
        text: root.tooltipText
        hovered: root.hovered && !root.showLabel
    }
}
