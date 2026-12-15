// SPDX-License-Identifier: MIT
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls

// Single-choice row of accent colour swatches.
Row {
    id: root

    Formatters { id: fmt }

    property var swatches: theme.accentSwatches
    property string selectedId: theme.accentName

    signal selected(string id)

    property var items: []

    spacing: 2

    function register(index, item) {
        items[index] = item
    }

    function choose(index, focusItem) {
        if (index < 0 || index >= swatches.length)
            return
        var entry = swatches[index]
        if (!entry)
            return
        if (focusItem) {
            var item = items[index]
            if (item)
                item.forceActiveFocus()
        }
        root.selected(String(entry.id))
    }

    Repeater {
        model: root.swatches

        delegate: Item {
            id: swatch
            required property var modelData
            required property int index

            readonly property string swatchId: modelData && modelData.id !== undefined ? String(modelData.id) : ""
            readonly property bool isSelected: root.selectedId === swatchId
            readonly property alias hovered: swatchHover.hovered

            width: theme.touchTarget
            height: theme.touchTarget
            activeFocusOnTab: true

            Accessible.role: Accessible.RadioButton
            Accessible.name: fmt.accentLabels[swatchId] !== undefined
                             //: %1 is a colour name such as Blue
                             ? qsTr("Accent colour: %1").arg(fmt.accentLabels[swatchId])
                             : swatchId
            Accessible.checkable: true
            Accessible.checked: swatch.isSelected
            Accessible.focusable: true
            Accessible.focused: activeFocus
            Accessible.onPressAction: root.choose(swatch.index, true)

            Component.onCompleted: root.register(swatch.index, swatch)

            HoverHandler {
                id: swatchHover
                cursorShape: Qt.PointingHandCursor
            }

            TapHandler {
                onTapped: root.choose(swatch.index, true)
            }

            Keys.onPressed: (event) => {
                if (event.key === Qt.Key_Left || event.key === Qt.Key_Up) {
                    event.accepted = true
                    root.choose(swatch.index - 1, true)
                } else if (event.key === Qt.Key_Right || event.key === Qt.Key_Down) {
                    event.accepted = true
                    root.choose(swatch.index + 1, true)
                } else if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                    event.accepted = true
                    root.choose(swatch.index, true)
                }
            }

            Rectangle {
                anchors.centerIn: parent
                width: 36
                height: 36
                radius: 18
                color: "transparent"
                border.width: swatch.isSelected ? 2 : (swatch.hovered ? 1 : 0)
                border.color: swatch.isSelected ? theme.textPrimary : theme.borderStrong

                Behavior on border.color {
                    ColorAnimation { duration: theme.motionFast }
                }
            }

            Rectangle {
                anchors.centerIn: parent
                width: 26
                height: 26
                radius: 13
                color: swatch.modelData && swatch.modelData.color !== undefined
                       ? swatch.modelData.color : theme.accent

                AppIcon {
                    anchors.centerIn: parent
                    visible: swatch.isSelected
                    name: "check"
                    size: 14
                    color: theme.onAccent
                }
            }

            Rectangle {
                anchors.centerIn: parent
                width: 42
                height: 42
                radius: 21
                color: "transparent"
                border.width: 2
                border.color: theme.focusRing
                visible: swatch.activeFocus
            }
        }
    }
}
