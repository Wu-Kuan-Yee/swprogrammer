// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Centered empty or placeholder state with an optional primary action.
Item {
    id: root

    property string icon: "info"
    property string title: ""
    property string description: ""
    property string actionText: ""
    property bool actionLoading: false
    signal actionTriggered()

    implicitWidth: 280
    implicitHeight: column.implicitHeight + theme.spaceXl * 2

    ColumnLayout {
        id: column
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        spacing: theme.spaceSm

        Rectangle {
            Layout.alignment: Qt.AlignHCenter
            Layout.bottomMargin: theme.spaceXs
            width: 48
            height: 48
            radius: 24
            color: theme.surfaceAlt
            border.width: 1
            border.color: theme.border

            AppIcon {
                anchors.centerIn: parent
                name: root.icon
                size: theme.iconLg
                color: theme.textSecondary
            }
        }

        Label {
            Layout.fillWidth: true
            text: root.title
            color: theme.textPrimary
            font.pixelSize: theme.fontSection
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
        }

        Label {
            Layout.fillWidth: true
            visible: root.description.length > 0
            text: root.description
            color: theme.textSecondary
            font.pixelSize: theme.fontSmall
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            lineHeight: 1.25
        }

        AppButton {
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: theme.spaceSm
            visible: root.actionText.length > 0
            variant: "secondary"
            text: root.actionText
            loading: root.actionLoading
            onClicked: root.actionTriggered()
        }
    }
}
