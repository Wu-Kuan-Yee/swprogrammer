// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Page title, subtitle, and trailing actions. On compact windows the title
// collapses into the shell top bar, so the header is hidden entirely.
Item {
    id: root

    property string title: ""
    property string subtitle: ""

    default property alias actions: actionsRow.data

    readonly property bool compact: ApplicationWindow.window ? ApplicationWindow.window.width < 720 : false

    visible: !compact
    implicitWidth: 320
    implicitHeight: headerRow.implicitHeight

    RowLayout {
        id: headerRow
        anchors.left: parent.left
        anchors.right: parent.right
        spacing: theme.spaceLg

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 4

            Label {
                Layout.fillWidth: true
                text: root.title
                color: theme.textPrimary
                font.pixelSize: theme.fontTitle
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
                Accessible.role: Accessible.Heading
            }

            Label {
                Layout.fillWidth: true
                visible: root.subtitle.length > 0
                text: root.subtitle
                color: theme.textSecondary
                font.pixelSize: theme.fontSmall
                wrapMode: Text.Wrap
                lineHeight: 1.25
            }
        }

        Row {
            id: actionsRow
            visible: children.length > 0
            spacing: theme.spaceSm
            Layout.alignment: Qt.AlignVCenter
        }
    }
}
