// SPDX-License-Identifier: MIT
import QtQuick

// 44 px icon-only button with tooltip, accessible name, and focus ring.
Item {
    id: root

    property string icon: ""
    property string tooltip: ""
    property string accessibleName: ""
    property string variant: "ghost" // ghost | secondary
    property bool danger: false
    property bool loading: false
    property real visualSize: 36
    property real iconSize: theme.iconMd

    signal clicked()

    readonly property alias hovered: hover.hovered
    readonly property bool interactive: enabled && !loading
    readonly property color foreground: {
        if (!interactive)
            return theme.textMuted
        if (danger)
            return theme.danger
        if (variant === "secondary")
            return theme.textPrimary
        return hovered ? theme.textPrimary : theme.textSecondary
    }
    readonly property color background: {
        if (danger && (hovered || tap.pressed) && interactive)
            return theme.dangerSoft
        if (variant === "secondary") {
            if (!interactive)
                return theme.surface
            if (tap.pressed)
                return theme.surfaceActive
            if (hovered)
                return theme.surfaceHover
            return theme.surface
        }
        if (!interactive)
            return "transparent"
        if (tap.pressed)
            return theme.surfaceActive
        if (hovered)
            return theme.surfaceHover
        return "transparent"
    }
    readonly property color outline: variant === "secondary" ? (interactive ? theme.borderStrong : theme.border) : "transparent"

    implicitWidth: Math.max(theme.touchTarget, visualSize)
    implicitHeight: Math.max(theme.touchTarget, visualSize)

    activeFocusOnTab: enabled
    Accessible.role: Accessible.Button
    Accessible.name: accessibleName.length > 0 ? accessibleName : (tooltip.length > 0 ? tooltip : icon)
    Accessible.description: tooltip
    Accessible.focusable: enabled
    Accessible.focused: activeFocus
    Accessible.pressed: tap.pressed
    Accessible.onPressAction: root.activate()

    function activate() {
        if (!root.interactive)
            return
        root.forceActiveFocus()
        root.clicked()
    }

    HoverHandler {
        id: hover
        cursorShape: root.interactive ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    TapHandler {
        id: tap
        enabled: root.interactive
        onTapped: root.activate()
    }

    Keys.onPressed: (event) => {
        if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            event.accepted = true
            root.activate()
        }
    }

    Rectangle {
        anchors.centerIn: parent
        width: root.visualSize
        height: root.visualSize
        radius: theme.radiusMd
        color: root.background
        border.width: root.outline.a > 0 ? 1 : 0
        border.color: root.outline

        Behavior on color {
            ColorAnimation { duration: theme.motionFast }
        }
    }

    AppIcon {
        anchors.centerIn: parent
        visible: !root.loading
        name: root.icon
        size: root.iconSize
        color: root.foreground
    }

    Spinner {
        anchors.centerIn: parent
        visible: root.loading
        size: root.iconSize
        color: root.foreground
    }

    Rectangle {
        anchors.centerIn: parent
        width: root.visualSize + 6
        height: root.visualSize + 6
        radius: theme.radiusMd + 3
        color: "transparent"
        border.width: 2
        border.color: theme.focusRing
        visible: root.activeFocus
    }

    HoverTooltip {
        target: root
        text: root.tooltip
        hovered: hover.hovered && root.tooltip.length > 0
    }
}
