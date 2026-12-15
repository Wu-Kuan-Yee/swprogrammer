// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Small caption + value cell used in the session progress summary.
ColumnLayout {
    id: root

    property string label: ""
    property string value: ""
    property color valueColor: theme.textPrimary

    Layout.fillWidth: true
    spacing: 2

    Label {
        Layout.fillWidth: true
        text: root.label
        color: theme.textSecondary
        font.pixelSize: theme.fontCaption
        elide: Text.ElideRight
        maximumLineCount: 1
    }

    Label {
        Layout.fillWidth: true
        text: root.value
        color: root.valueColor
        font.pixelSize: theme.fontSmall
        font.family: theme.monoFontFamily
        font.weight: Font.Medium
        elide: Text.ElideRight
        maximumLineCount: 1
    }
}
