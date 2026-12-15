// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

// Small key cap used for shortcut hints and the shortcuts dialog.
Item {
    id: root

    property string text: ""

    implicitWidth: label.implicitWidth + 14
    implicitHeight: Math.max(24, label.implicitHeight + 7)

    Rectangle {
        anchors.fill: parent
        radius: theme.radiusSm
        color: theme.surfaceAlt
        border.width: 1
        border.color: theme.borderStrong
    }

    Label {
        id: label
        anchors.centerIn: parent
        text: root.text
        color: theme.textPrimary
        font.pixelSize: theme.fontCaption
        font.family: theme.monoFontFamily
        font.weight: Font.Medium
    }
}
