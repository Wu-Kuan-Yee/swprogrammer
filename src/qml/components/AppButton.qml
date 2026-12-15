// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

// Primary, secondary, ghost, and destructive button with optional icon,
// loading spinner, tooltip, and keyboard focus ring.
Item {
    id: root

    property string text: ""
    property string icon: ""
    property string variant: "primary" // primary | secondary | ghost | danger | dangerGhost
    property string tooltip: ""
    property bool loading: false
    property real horizontalPadding: theme.spaceLg
    property string accessibleName: ""

    signal clicked()

    readonly property alias hovered: hover.hovered
    readonly property bool interactive: enabled && !loading
    readonly property bool hasIconSlot: icon.length > 0 || loading
    readonly property real iconSlot: hasIconSlot ? 18 + (text.length > 0 ? theme.spaceSm : 0) : 0

    readonly property color dangerBase: theme.isDark ? Qt.darker(theme.danger, 1.35) : theme.danger

    readonly property color foreground: {
        if (!interactive)
            return theme.textMuted
        switch (variant) {
        case "primary":
            return theme.onAccent
        case "secondary":
            return theme.textPrimary
        case "ghost":
            return hovered ? theme.textPrimary : theme.textSecondary
        case "danger":
            return theme.onAccent
        case "dangerGhost":
            return theme.danger
        default:
            return theme.textPrimary
        }
    }

    readonly property color background: {
        switch (variant) {
        case "primary":
            if (!interactive)
                return theme.surfaceAlt
            if (tap.pressed)
                return theme.accentPressed
            if (hovered)
                return theme.accentHover
            return theme.accent
        case "secondary":
            if (!interactive)
                return theme.surface
            if (tap.pressed)
                return theme.surfaceActive
            if (hovered)
                return theme.surfaceHover
            return theme.surface
        case "ghost":
            if (!interactive)
                return "transparent"
            if (tap.pressed)
                return theme.surfaceActive
            if (hovered)
                return theme.surfaceHover
            return "transparent"
        case "danger":
            if (!interactive)
                return theme.surfaceAlt
            if (tap.pressed)
                return Qt.darker(root.dangerBase, 1.12)
            if (hovered)
                return Qt.lighter(root.dangerBase, 1.08)
            return root.dangerBase
        case "dangerGhost":
            if (!interactive)
                return "transparent"
            if (tap.pressed || hovered)
                return theme.dangerSoft
            return "transparent"
        default:
            return "transparent"
        }
    }

    readonly property color outline: {
        switch (variant) {
        case "primary":
        case "danger":
            return interactive ? "transparent" : theme.border
        case "secondary":
            return interactive ? theme.borderStrong : theme.border
        default:
            return "transparent"
        }
    }

    implicitWidth: Math.max(theme.touchTarget, textMetrics.advanceWidth + iconSlot + horizontalPadding * 2)
    implicitHeight: Math.max(theme.buttonHeight, theme.touchTarget)

    activeFocusOnTab: enabled
    Accessible.role: Accessible.Button
    Accessible.name: accessibleName.length > 0 ? accessibleName : text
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
        anchors.fill: parent
        radius: theme.radiusMd
        color: root.background
        border.width: root.outline.a > 0 ? 1 : 0
        border.color: root.outline

        Behavior on color {
            ColorAnimation { duration: theme.motionFast }
        }
        Behavior on border.color {
            ColorAnimation { duration: theme.motionFast }
        }
    }

    Row {
        anchors.centerIn: parent
        spacing: root.hasIconSlot && root.text.length > 0 ? theme.spaceSm : 0

        AppIcon {
            visible: root.icon.length > 0 && !root.loading
            name: root.icon
            size: 18
            color: root.foreground
            anchors.verticalCenter: parent.verticalCenter
        }

        Spinner {
            visible: root.loading
            size: 16
            color: root.foreground
            anchors.verticalCenter: parent.verticalCenter
        }

        Label {
            id: label
            visible: root.text.length > 0
            text: root.text
            color: root.foreground
            font.pixelSize: theme.fontButton
            font.weight: Font.DemiBold
            elide: Text.ElideRight
            width: Math.min(textMetrics.advanceWidth, Math.max(0, root.width - root.horizontalPadding * 2 - root.iconSlot))
            anchors.verticalCenter: parent.verticalCenter
        }
    }

    TextMetrics {
        id: textMetrics
        font: label.font
        text: root.text
    }

    Rectangle {
        anchors.fill: parent
        anchors.margins: -3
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
