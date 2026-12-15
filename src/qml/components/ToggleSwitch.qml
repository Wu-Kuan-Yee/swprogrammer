// SPDX-License-Identifier: MIT
import QtQuick

// Visual-only switch; the surrounding ToggleRow owns interaction and
// accessibility so the whole row is a single 44 px target.
Item {
    id: root

    property bool checked: false

    implicitWidth: 40
    implicitHeight: 24
    Accessible.ignored: true

    Rectangle {
        id: track
        anchors.fill: parent
        radius: height / 2
        color: !root.enabled ? theme.surfaceAlt : (root.checked ? theme.accent : theme.border)
        border.width: root.checked || !root.enabled ? 0 : 1
        border.color: theme.borderStrong

        Behavior on color {
            ColorAnimation { duration: theme.motionFast }
        }
    }

    Rectangle {
        id: knob
        width: 18
        height: 18
        radius: 9
        y: 3
        x: root.checked ? root.width - width - 3 : 3
        color: !root.enabled ? theme.textMuted : (root.checked ? theme.onAccent : theme.surface)
        border.width: root.checked || !root.enabled ? 0 : 1
        border.color: theme.borderStrong

        Behavior on x {
            NumberAnimation {
                duration: theme.motionFast
                easing.type: Easing.OutCubic
            }
        }
        Behavior on color {
            ColorAnimation { duration: theme.motionFast }
        }
    }
}
