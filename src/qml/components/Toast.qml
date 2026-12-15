// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Transient bottom-centre confirmation message with an accessible live
// announcement. Never blocks input.
Item {
    id: root

    property string message: ""
    property int duration: 2600
    property real maximumWidth: 440
    property bool active: false

    readonly property alias hovered: hover.hovered
    readonly property real textWidth: Math.max(120, Math.min(metrics.advanceWidth, Math.max(120, maximumWidth - 58)))

    function show(text) {
        if (text === undefined || text === null)
            return
        var value = String(text)
        if (value.length === 0)
            return
        root.message = value
        root.active = true
        hideTimer.restart()
        Accessible.announce(value)
    }

    function dismiss() {
        hideTimer.stop()
        root.active = false
    }

    visible: opacity > 0
    opacity: active ? 1 : 0
    implicitWidth: textWidth + 58
    implicitHeight: Math.max(44, toastLabel.implicitHeight + 24)

    Accessible.role: Accessible.AlertMessage
    Accessible.name: root.message
    Accessible.ignored: !root.active

    Behavior on opacity {
        NumberAnimation { duration: theme.motionFast }
    }

    HoverHandler {
        id: hover
    }

    Timer {
        id: hideTimer
        interval: root.duration
        repeat: false
        onTriggered: root.active = false
    }

    onHoveredChanged: {
        if (hovered && active)
            hideTimer.stop()
        else if (!hovered && active)
            hideTimer.restart()
    }

    Rectangle {
        anchors.fill: parent
        anchors.topMargin: 2
        anchors.bottomMargin: -8
        anchors.leftMargin: -8
        anchors.rightMargin: -8
        radius: theme.radiusMd + 8
        color: Qt.rgba(theme.shadow.r, theme.shadow.g, theme.shadow.b, theme.shadow.a * 0.5)
        visible: root.active
    }

    Rectangle {
        anchors.fill: parent
        radius: theme.radiusMd
        color: theme.surface
        border.width: 1
        border.color: theme.borderStrong
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 16
        anchors.rightMargin: 16
        spacing: theme.spaceSm

        AppIcon {
            name: "info"
            size: 18
            color: theme.accentText
            Layout.alignment: Qt.AlignVCenter
        }

        Label {
            id: toastLabel
            Layout.fillWidth: true
            text: root.message
            color: theme.textPrimary
            font.pixelSize: theme.fontSmall
            wrapMode: Text.Wrap
            lineHeight: 1.2
        }
    }

    TextMetrics {
        id: metrics
        font: toastLabel.font
        text: root.message
    }
}
