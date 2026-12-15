// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Compact label/value row used in the session plan and result summaries.
RowLayout {
    id: root

    property string label: ""
    property string value: ""
    property bool mono: false
    property color valueColor: theme.textPrimary

    Layout.fillWidth: true
    spacing: theme.spaceSm

    Label {
        Layout.preferredWidth: 88
        Layout.alignment: Qt.AlignTop
        text: root.label
        color: theme.textSecondary
        font.pixelSize: theme.fontSmall
        wrapMode: Text.Wrap
    }

    Label {
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        text: root.value
        color: root.valueColor
        font.pixelSize: root.mono ? theme.fontMono : theme.fontSmall
        font.family: root.mono ? theme.monoFontFamily : Application.font.family
        font.weight: Font.Medium
        wrapMode: Text.Wrap
        elide: Text.ElideRight
        maximumLineCount: 2
        lineHeight: 1.2
    }
}
