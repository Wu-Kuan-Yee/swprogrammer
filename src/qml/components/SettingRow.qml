// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Settings row with a label and description on the left and a control on the
// right; stacks vertically when `stacked` is true (compact windows).
Item {
    id: root

    property string title: ""
    property string description: ""
    property bool stacked: false

    default property alias control: controlHost.data

    implicitWidth: 280
    implicitHeight: grid.implicitHeight + 12

    GridLayout {
        id: grid
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.topMargin: 6
        anchors.bottomMargin: 6
        columns: root.stacked ? 1 : 2
        columnSpacing: theme.spaceLg
        rowSpacing: theme.spaceSm

        ColumnLayout {
            Layout.fillWidth: true
            Layout.column: 0
            Layout.row: 0
            Layout.alignment: Qt.AlignVCenter
            spacing: 2

            Label {
                Layout.fillWidth: true
                text: root.title
                color: theme.textPrimary
                font.pixelSize: theme.fontBody
                font.weight: Font.Medium
                wrapMode: Text.Wrap
            }

            Label {
                Layout.fillWidth: true
                visible: root.description.length > 0
                text: root.description
                color: theme.textSecondary
                font.pixelSize: theme.fontSmall
                wrapMode: Text.Wrap
                lineHeight: 1.2
            }
        }

        Item {
            id: controlHost
            Layout.column: root.stacked ? 0 : 1
            Layout.row: root.stacked ? 1 : 0
            Layout.alignment: root.stacked ? (Qt.AlignLeft | Qt.AlignVCenter) : (Qt.AlignRight | Qt.AlignVCenter)
            Layout.fillWidth: root.stacked
            implicitWidth: childrenRect.width
            implicitHeight: childrenRect.height
        }
    }
}
