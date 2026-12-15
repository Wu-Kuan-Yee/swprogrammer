// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

// Themed single-line text input with optional leading icon, inline clear
// button, and a visible focus ring.
TextField {
    id: root

    property string leadingIcon: ""
    property bool clearButton: false
    property bool invalid: false
    property bool mono: false
    property string accessibleName: ""

    hoverEnabled: true
    selectByMouse: true
    implicitHeight: Math.max(theme.inputHeight, theme.touchTarget)
    implicitWidth: 200
    leftPadding: leadingIcon.length > 0 ? 38 : 12
    rightPadding: clearButton && text.length > 0 ? 44 : 12
    topPadding: 0
    bottomPadding: 0
    verticalAlignment: TextInput.AlignVCenter
    color: enabled ? theme.textPrimary : theme.textMuted
    placeholderTextColor: theme.textMuted
    selectionColor: theme.accent
    selectedTextColor: theme.onAccent
    font.pixelSize: theme.fontBody
    font.family: root.mono ? theme.monoFontFamily : Application.font.family

    Accessible.name: accessibleName.length > 0 ? accessibleName : placeholderText

    background: Rectangle {
        radius: theme.radiusMd
        color: root.enabled ? theme.surface : theme.surfaceAlt
        border.width: root.activeFocus || root.invalid ? 2 : 1
        border.color: root.invalid ? theme.danger
                    : root.activeFocus ? theme.focusRing
                    : root.hovered ? theme.borderStrong
                    : theme.border

        Behavior on border.color {
            ColorAnimation { duration: theme.motionFast }
        }
    }

    AppIcon {
        visible: root.leadingIcon.length > 0
        name: root.leadingIcon
        size: 16
        color: root.activeFocus ? theme.accentText : theme.textMuted
        anchors.left: parent.left
        anchors.leftMargin: 12
        anchors.verticalCenter: parent.verticalCenter
        z: 2
    }

    IconButton {
        visible: root.clearButton && root.text.length > 0
        anchors.right: parent.right
        anchors.rightMargin: 2
        anchors.verticalCenter: parent.verticalCenter
        icon: "close"
        iconSize: 14
        visualSize: 30
        //: Accessible name for the inline clear button of a text field
        accessibleName: qsTr("Clear text")
        tooltip: qsTr("Clear")
        onClicked: {
            root.text = ""
            root.forceActiveFocus()
        }
    }
}
