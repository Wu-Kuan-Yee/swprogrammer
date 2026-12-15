// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Single accessible toggle row: label and explanation on the left, switch on
// the right. The entire row activates the toggle.
Item {
    id: root

    property string title: ""
    property string description: ""
    property bool checked: false
    property string tooltip: ""

    signal toggled(bool checked)

    readonly property alias hovered: hover.hovered
    readonly property bool interactive: enabled

    implicitWidth: 280
    implicitHeight: Math.max(theme.touchTarget, textColumn.implicitHeight + 20)

    activeFocusOnTab: enabled
    Accessible.role: Accessible.CheckBox
    Accessible.name: title
    Accessible.description: description.length > 0 ? description : tooltip
    Accessible.checkable: true
    Accessible.checked: checked
    Accessible.focusable: enabled
    Accessible.focused: activeFocus
    Accessible.onPressAction: root.userToggle()
    Accessible.onToggleAction: root.userToggle()

    function userToggle() {
        if (!root.enabled)
            return
        root.forceActiveFocus()
        root.toggled(!root.checked)
    }

    HoverHandler {
        id: hover
        cursorShape: root.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    TapHandler {
        enabled: root.enabled
        onTapped: root.userToggle()
    }

    Keys.onPressed: (event) => {
        if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            event.accepted = true
            root.userToggle()
        }
    }

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: -8
        anchors.rightMargin: -8
        anchors.topMargin: -2
        anchors.bottomMargin: -2
        radius: theme.radiusMd
        color: theme.surfaceHover
        visible: root.hovered && root.enabled

        Behavior on color {
            ColorAnimation { duration: theme.motionFast }
        }
    }

    RowLayout {
        anchors.fill: parent
        anchors.topMargin: 10
        anchors.bottomMargin: 10
        spacing: theme.spaceLg

        ColumnLayout {
            id: textColumn
            Layout.fillWidth: true
            spacing: 2

            Label {
                Layout.fillWidth: true
                text: root.title
                color: root.enabled ? theme.textPrimary : theme.textMuted
                font.pixelSize: theme.fontBody
                font.weight: Font.Medium
                wrapMode: Text.Wrap
            }

            Label {
                Layout.fillWidth: true
                visible: root.description.length > 0
                text: root.description
                color: root.enabled ? theme.textSecondary : theme.textMuted
                font.pixelSize: theme.fontSmall
                wrapMode: Text.Wrap
                lineHeight: 1.2
            }
        }

        ToggleSwitch {
            Layout.alignment: Qt.AlignVCenter
            checked: root.checked
            enabled: root.enabled
        }
    }

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: -10
        anchors.rightMargin: -10
        anchors.topMargin: -5
        anchors.bottomMargin: -5
        radius: theme.radiusMd
        color: "transparent"
        border.width: 2
        border.color: theme.focusRing
        visible: root.activeFocus
    }

    HoverTooltip {
        target: root
        text: root.tooltip
        hovered: hover.hovered && root.tooltip.length > 0
    }
}
