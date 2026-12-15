// SPDX-License-Identifier: MIT
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Themed combo box. Options are maps of { value, label }; selection is reported
// through valueSelected so callers do not need to work with model indexes.
ComboBox {
    id: root

    property var options: []
    property var selectedValue
    property string accessibleName: ""
    property string tooltip: ""

    signal valueSelected(var value)

    function optionIndex(value) {
        for (var i = 0; i < options.length; ++i) {
            if (options[i].value === value)
                return i
        }
        return -1
    }

    model: options.map(function(option) { return option.label })
    currentIndex: optionIndex(selectedValue)

    hoverEnabled: true
    implicitWidth: 200
    implicitHeight: Math.max(theme.controlHeight, theme.touchTarget)
    leftPadding: 12
    rightPadding: 36
    topPadding: 0
    bottomPadding: 0
    font.pixelSize: theme.fontBody
    focusPolicy: Qt.StrongFocus
    Accessible.name: accessibleName.length > 0 ? accessibleName : displayText
    Accessible.description: tooltip

    onActivated: (index) => {
        if (index >= 0 && index < root.options.length)
            root.valueSelected(root.options[index].value)
    }

    HoverHandler {
        cursorShape: root.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    indicator: AppIcon {
        x: root.width - width - 12
        y: Math.round((root.height - height) / 2)
        name: "chevron-down"
        size: 16
        color: root.enabled ? theme.textSecondary : theme.textMuted
    }

    contentItem: Label {
        text: root.displayText
        color: root.enabled ? theme.textPrimary : theme.textMuted
        font.pixelSize: theme.fontBody
        font.weight: Font.Normal
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    background: Rectangle {
        implicitWidth: 200
        implicitHeight: 40
        radius: theme.radiusMd
        color: !root.enabled ? theme.surfaceAlt
             : root.popup.visible ? theme.surface
             : root.hovered ? theme.surfaceHover
             : theme.surface
        border.width: root.activeFocus || root.popup.visible ? 2 : 1
        border.color: root.activeFocus || root.popup.visible ? theme.focusRing
                    : root.hovered ? theme.borderStrong
                    : theme.border

        Behavior on color {
            ColorAnimation { duration: theme.motionFast }
        }
        Behavior on border.color {
            ColorAnimation { duration: theme.motionFast }
        }
    }

    delegate: ItemDelegate {
        id: optionDelegate
        required property string modelData
        required property int index

        width: ListView.view ? ListView.view.width : 0
        implicitHeight: Math.max(theme.touchTarget, 40)
        leftPadding: 10
        rightPadding: 10
        topPadding: 0
        bottomPadding: 0
        hoverEnabled: true
        highlighted: root.highlightedIndex === optionDelegate.index

        background: Rectangle {
            radius: theme.radiusSm
            color: optionDelegate.highlighted || optionDelegate.hovered ? theme.surfaceHover : "transparent"
        }

        contentItem: RowLayout {
            spacing: theme.spaceSm

            Label {
                Layout.fillWidth: true
                text: optionDelegate.modelData
                color: root.currentIndex === optionDelegate.index ? theme.accentText : theme.textPrimary
                font.pixelSize: theme.fontBody
                font.weight: root.currentIndex === optionDelegate.index ? Font.Medium : Font.Normal
                elide: Text.ElideRight
            }

            AppIcon {
                visible: root.currentIndex === optionDelegate.index
                name: "check"
                size: 16
                color: theme.accentText
            }
        }
    }

    popup: Popup {
        id: comboPopup
        y: root.height + 4
        width: root.width
        implicitHeight: Math.min(optionList.implicitHeight + 8, 320)
        padding: 4
        topMargin: 8
        bottomMargin: 8
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

        background: Rectangle {
            color: theme.surface
            border.width: 1
            border.color: theme.borderStrong
            radius: theme.radiusMd

            Rectangle {
                z: -1
                anchors.fill: parent
                anchors.margins: -4
                radius: theme.radiusMd + 4
                color: Qt.rgba(theme.shadow.r, theme.shadow.g, theme.shadow.b, theme.shadow.a * 0.45)
            }
        }

        contentItem: ListView {
            id: optionList
            clip: true
            implicitHeight: contentHeight
            model: root.delegateModel
            currentIndex: root.highlightedIndex
            highlightMoveDuration: 0
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: AppScrollBar {}
        }
    }

    HoverTooltip {
        target: root
        text: root.tooltip
        hovered: root.hovered && !root.popup.visible && root.tooltip.length > 0
    }
}
