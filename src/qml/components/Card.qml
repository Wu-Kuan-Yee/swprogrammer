// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Layouts

// Surface card with a hairline border and subtle corner radius.
Item {
    id: root

    property real padding: theme.cardPadding
    property real spacing: theme.spaceMd
    property color fillColor: theme.surface
    property color borderColor: theme.border

    default property alias content: contentColumn.data

    implicitWidth: 320
    implicitHeight: contentColumn.implicitHeight + padding * 2

    Rectangle {
        anchors.fill: parent
        radius: theme.radiusLg
        color: root.fillColor
        border.width: 1
        border.color: root.borderColor
    }

    ColumnLayout {
        id: contentColumn
        anchors.fill: parent
        anchors.margins: root.padding
        spacing: root.spacing
    }
}
