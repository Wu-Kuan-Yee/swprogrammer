// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Label, control, and helper or error text arranged vertically.
Item {
    id: root

    property string title: ""
    property string helper: ""
    property string error: ""

    default property alias control: controlColumn.data

    implicitWidth: 200
    implicitHeight: fieldColumn.implicitHeight

    ColumnLayout {
        id: fieldColumn
        anchors.left: parent.left
        anchors.right: parent.right
        spacing: 5

        Label {
            Layout.fillWidth: true
            visible: root.title.length > 0
            text: root.title
            color: theme.textSecondary
            font.pixelSize: theme.fontSmall
            font.weight: Font.Medium
        }

        ColumnLayout {
            id: controlColumn
            Layout.fillWidth: true
            spacing: 4
        }

        Label {
            Layout.fillWidth: true
            visible: root.error.length > 0 || root.helper.length > 0
            text: root.error.length > 0 ? root.error : root.helper
            color: root.error.length > 0 ? theme.danger : theme.textMuted
            font.pixelSize: theme.fontCaption
            wrapMode: Text.Wrap
            lineHeight: 1.2
        }
    }
}
