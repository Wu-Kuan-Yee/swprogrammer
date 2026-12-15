// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components"

// Reusable confirmation dialog with destructive styling and keyboard support.
AppDialog {
    id: root

    property string message: ""
    //: Default label for the confirming button
    property string confirmText: qsTr("Confirm")
    //: Label for the button that dismisses a confirmation
    property string cancelText: qsTr("Cancel")
    property bool destructive: false
    property string icon: destructive ? "alert" : "info"

    signal confirmed()

    preferredWidth: 460
    initialFocusItem: cancelButton

    RowLayout {
        Layout.fillWidth: true
        spacing: theme.spaceMd

        Rectangle {
            Layout.alignment: Qt.AlignTop
            width: 36
            height: 36
            radius: 18
            color: root.destructive ? theme.dangerSoft : theme.accentSoft

            AppIcon {
                anchors.centerIn: parent
                name: root.icon
                size: 18
                color: root.destructive ? theme.danger : theme.accentText
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            text: root.message
            color: theme.textSecondary
            font.pixelSize: theme.fontBody
            wrapMode: Text.Wrap
            lineHeight: 1.3
        }
    }

    GridLayout {
        Layout.fillWidth: true
        Layout.topMargin: theme.spaceXs
        columns: root.compact ? 1 : 2
        columnSpacing: theme.spaceSm
        rowSpacing: theme.spaceSm

        AppButton {
            id: cancelButton
            Layout.fillWidth: true
            Layout.column: 0
            Layout.row: 0
            variant: "secondary"
            text: root.cancelText
            onClicked: root.close()
        }

        AppButton {
            Layout.fillWidth: true
            Layout.column: root.compact ? 0 : 1
            Layout.row: root.compact ? 1 : 0
            variant: root.destructive ? "danger" : "primary"
            text: root.confirmText
            onClicked: {
                root.confirmed()
                root.close()
            }
        }
    }
}
