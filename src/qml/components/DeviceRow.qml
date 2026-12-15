// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts


// Selectable target row used on the Flash page. Shows transport icon, name,
// detail, selected indicator, and an unavailable state.
Item {
    id: root

    Formatters { id: fmt }

    property var device: ({})
    property bool selected: false
    property bool selectable: true

    readonly property bool available: device && device.available !== undefined ? device.available : true
    readonly property bool interactive: selectable && available
    readonly property string transport: device && device.transport ? String(device.transport) : ""
    readonly property string deviceName: device && device.name ? String(device.name) : ""
    readonly property string deviceDetail: device && device.detail ? String(device.detail) : ""
    readonly property string tooltipText: deviceDetail.length > 0 && deviceDetail !== deviceName ? deviceName + " — " + deviceDetail : deviceName
    readonly property alias hovered: hover.hovered

    signal activated()

    implicitWidth: 280
    implicitHeight: Math.max(theme.touchTarget + 12, rowLayout.implicitHeight + 24)
    opacity: selectable ? 1.0 : 0.62

    activeFocusOnTab: interactive
    Accessible.role: Accessible.RadioButton
    Accessible.name: deviceName
    Accessible.description: {
        var parts = []
        if (deviceDetail.length > 0)
            parts.push(deviceDetail)
        parts.push(fmt.transportLabel(transport))
        if (!available)
            parts.push(qsTr("Unavailable"))
        return parts.join(", ")
    }
    Accessible.checkable: true
    Accessible.checked: selected
    Accessible.focusable: interactive
    Accessible.focused: activeFocus
    Accessible.onPressAction: root.activate()

    function activate() {
        if (!root.interactive)
            return
        root.forceActiveFocus()
        root.activated()
    }

    HoverHandler {
        id: hover
        cursorShape: root.interactive ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    TapHandler {
        enabled: root.interactive
        onTapped: root.activate()
    }

    Keys.onPressed: (event) => {
        if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            event.accepted = true
            root.activate()
        }
    }

    Rectangle {
        anchors.fill: parent
        radius: theme.radiusMd
        color: root.selected ? theme.accentSoft
             : !root.available ? theme.surfaceAlt
             : root.hovered ? theme.surfaceHover
             : theme.surface
        border.width: root.selected ? 1 : 1
        border.color: root.selected ? theme.accent
                    : root.hovered && root.interactive ? theme.borderStrong
                    : theme.border

        Behavior on color {
            ColorAnimation { duration: theme.motionFast }
        }
        Behavior on border.color {
            ColorAnimation { duration: theme.motionFast }
        }
    }

    RowLayout {
        id: rowLayout
        anchors.fill: parent
        anchors.leftMargin: theme.spaceMd
        anchors.rightMargin: theme.spaceMd
        anchors.topMargin: 12
        anchors.bottomMargin: 12
        spacing: theme.spaceMd

        Rectangle {
            Layout.alignment: Qt.AlignVCenter
            width: 36
            height: 36
            radius: theme.radiusMd
            color: root.selected ? theme.surface : theme.surfaceAlt
            border.width: 1
            border.color: root.selected ? theme.border : "transparent"

            AppIcon {
                anchors.centerIn: parent
                name: fmt.transportIcon(root.transport)
                size: 18
                color: !root.available ? theme.textMuted : (root.selected ? theme.accentText : theme.textSecondary)
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            spacing: 2

            Label {
                Layout.fillWidth: true
                text: root.deviceName
                color: root.available ? theme.textPrimary : theme.textMuted
                font.pixelSize: theme.fontBody
                font.weight: Font.Medium
                elide: Text.ElideRight
                maximumLineCount: 1
            }

            Label {
                Layout.fillWidth: true
                visible: root.deviceDetail.length > 0 && root.deviceDetail !== root.deviceName
                text: root.deviceDetail
                color: root.available ? theme.textSecondary : theme.textMuted
                font.pixelSize: theme.fontSmall
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
                lineHeight: 1.2
            }
        }

        Badge {
            visible: !root.available
            Layout.alignment: Qt.AlignVCenter
            //: Badge on a target device that is currently unavailable
            text: qsTr("Unavailable")
            tone: "neutral"
            icon: "alert-circle"
        }

        Item {
            visible: root.available
            Layout.alignment: Qt.AlignVCenter
            width: 20
            height: 20

            Rectangle {
                anchors.centerIn: parent
                width: 20
                height: 20
                radius: 10
                color: "transparent"
                border.width: root.selected ? 2 : 1
                border.color: root.selected ? theme.accent : theme.borderStrong
            }

            Rectangle {
                visible: root.selected
                anchors.centerIn: parent
                width: 10
                height: 10
                radius: 5
                color: theme.accent
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        radius: theme.radiusMd
        color: "transparent"
        border.width: 2
        border.color: theme.focusRing
        visible: root.activeFocus && root.interactive
    }

    HoverTooltip {
        target: root
        text: root.tooltipText
        hovered: root.hovered && root.tooltipText.length > 0
    }
}
