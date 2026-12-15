// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Label/value pair used for firmware metadata and session details. Stacks the
// label above the value on narrow rows and offers an inline copy action.
Item {
    id: root

    property string label: ""
    property string value: ""
    property bool mono: false
    property string copyValue: ""
    property bool wrapAnywhere: false
    property bool emphasize: false

    readonly property bool stacked: width < 340
    readonly property alias hovered: hover.hovered

    signal copyRequested()

    implicitWidth: 240
    implicitHeight: grid.implicitHeight

    HoverHandler {
        id: hover
    }

    GridLayout {
        id: grid
        anchors.left: parent.left
        anchors.right: parent.right
        columns: root.stacked ? 1 : 2
        columnSpacing: theme.spaceLg
        rowSpacing: 3

        Label {
            Layout.fillWidth: root.stacked
            Layout.preferredWidth: root.stacked ? -1 : Math.min(112, grid.width * 0.3)
            Layout.column: 0
            Layout.row: 0
            Layout.alignment: Qt.AlignTop
            text: root.label
            color: theme.textSecondary
            font.pixelSize: theme.fontSmall
            font.weight: Font.Medium
            wrapMode: Text.Wrap
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.column: root.stacked ? 0 : 1
            Layout.row: root.stacked ? 1 : 0
            Layout.alignment: Qt.AlignTop
            spacing: theme.spaceXs

            Label {
                id: valueLabel
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                text: root.value
                color: root.value.length > 0 ? theme.textPrimary : theme.textMuted
                font.pixelSize: root.mono ? theme.fontMono : theme.fontSmall
                font.family: root.mono ? theme.monoFontFamily : Application.font.family
                font.weight: root.emphasize ? Font.Medium : Font.Normal
                wrapMode: root.wrapAnywhere ? Text.WrapAnywhere : Text.Wrap
                lineHeight: 1.25
            }

            IconButton {
                visible: root.copyValue.length > 0
                Layout.alignment: Qt.AlignVCenter
                icon: "copy"
                iconSize: 15
                visualSize: 30
                //: %1 is the name of the field being copied
                accessibleName: qsTr("Copy %1").arg(root.label)
                tooltip: qsTr("Copy %1").arg(root.label)
                onClicked: root.copyRequested()
            }
        }
    }
}
