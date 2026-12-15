// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

// Slim themed scrollbar used by scroll views and lists.
ScrollBar {
    id: root

    policy: ScrollBar.AsNeeded
    visible: policy !== ScrollBar.AlwaysOff && (size < 0.999 || active || pressed)
    minimumSize: 0.08
    implicitWidth: 10
    implicitHeight: 10
    padding: 2

    contentItem: Rectangle {
        implicitWidth: 6
        implicitHeight: 6
        radius: 3
        color: root.pressed ? theme.borderStrong : theme.border
        opacity: root.active || root.pressed ? 1.0 : 0.7

        Behavior on opacity {
            NumberAnimation { duration: theme.motionFast }
        }
    }

    background: Item {}
}
