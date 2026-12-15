// SPDX-License-Identifier: MIT
import QtQuick

// Determinate or indeterminate progress bar. The indeterminate sweep is
// replaced by a static segment when reduced motion is active.
Item {
    id: root

    property real value: 0
    property bool indeterminate: false

    readonly property real clamped: Math.max(0, Math.min(1, value))

    implicitWidth: 200
    implicitHeight: 8
    Accessible.role: Accessible.ProgressBar
    //: Accessible name for a progress bar
    Accessible.name: qsTr("Progress")
    //: Accessible description when progress is indeterminate
    Accessible.description: root.indeterminate ? qsTr("In progress") : Math.round(root.clamped * 100) + "%"

    Rectangle {
        id: track
        anchors.fill: parent
        radius: height / 2
        color: theme.surfaceAlt
        border.width: 1
        border.color: theme.border
    }

    Rectangle {
        visible: !root.indeterminate
        height: parent.height - 2
        y: 1
        radius: height / 2
        color: theme.accent
        width: root.clamped <= 0 ? 0 : Math.max(4, (track.width - 2) * root.clamped)
        x: 1

        Behavior on width {
            NumberAnimation {
                duration: theme.motionFast
                easing.type: Easing.OutCubic
            }
        }
    }

    Rectangle {
        id: sweep
        visible: root.indeterminate && theme.motionDuration > 0
        height: parent.height - 2
        y: 1
        width: Math.max(28, root.width * 0.34)
        radius: height / 2
        color: theme.accent
        opacity: 0.9

        NumberAnimation on x {
            from: -root.width * 0.34
            to: root.width
            duration: 1250
            loops: Animation.Infinite
            running: root.indeterminate && root.visible && theme.motionDuration > 0
            easing.type: Easing.InOutQuad
        }
    }

    Rectangle {
        visible: root.indeterminate && theme.motionDuration === 0
        height: parent.height - 2
        y: 1
        width: Math.max(28, root.width * 0.34)
        x: Math.round((root.width - width) / 2)
        radius: height / 2
        color: theme.accent
        opacity: 0.75
    }
}
