// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: window
    width: 1180
    height: 760
    minimumWidth: 320
    minimumHeight: 480
    visible: true
    title: "SWProgrammer"
    color: theme.bg

    ColumnLayout {
        anchors.centerIn: parent
        spacing: theme.spaceLg

        Label {
            text: "SWProgrammer"
            color: theme.textPrimary
            font.pixelSize: theme.fontDisplay
            font.bold: true
        }
        Label {
            text: qsTr("Cross-platform firmware flashing utility")
            color: theme.textSecondary
            font.pixelSize: theme.fontBody
        }
    }
}

