// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Section title and one-line explanation used at the top of settings cards.
ColumnLayout {
    id: root

    property string title: ""
    property string description: ""

    Layout.fillWidth: true
    spacing: 2

    Label {
        Layout.fillWidth: true
        text: root.title
        color: theme.textPrimary
        font.pixelSize: theme.fontSection
        font.weight: Font.DemiBold
        wrapMode: Text.Wrap
        Accessible.role: Accessible.Heading
    }

    Label {
        Layout.fillWidth: true
        visible: root.description.length > 0
        text: root.description
        color: theme.textSecondary
        font.pixelSize: theme.fontSmall
        wrapMode: Text.Wrap
        lineHeight: 1.25
    }
}
