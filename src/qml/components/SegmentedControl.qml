// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Single-choice segmented control. Options are maps of { value, label } with
// an optional icon name. Each segment is an accessible radio button.
Item {
    id: root

    property var options: []
    property var selectedValue
    property string accessibleName: ""
    property bool fillWidth: false

    signal valueSelected(var value)

    property var segmentItems: []

    function registerSegment(index, item) {
        segmentItems[index] = item
    }

    function focusSegment(index) {
        if (index < 0 || index >= options.length)
            return
        var item = segmentItems[index]
        if (item)
            item.forceActiveFocus()
        root.valueSelected(options[index].value)
    }

    implicitWidth: segmentRow.implicitWidth + 6
    implicitHeight: Math.max(theme.controlHeight, theme.touchTarget)
    width: root.fillWidth && parent ? parent.width : implicitWidth

    Rectangle {
        anchors.fill: parent
        radius: theme.radiusMd
        color: theme.surfaceAlt
        border.width: 1
        border.color: theme.border
    }

    RowLayout {
        id: segmentRow
        anchors.fill: parent
        anchors.margins: 3
        spacing: 2

        Repeater {
            model: root.options

            delegate: Item {
                id: segment
                required property var modelData
                required property int index

                readonly property bool selected: root.selectedValue === modelData.value
                readonly property alias hovered: segHover.hovered
                readonly property bool hasIcon: modelData.icon !== undefined && String(modelData.icon).length > 0
                // When a stacked setting row stretches the control to a narrow
                // width, drop the decorative icons and tighten padding so long
                // labels (for example German "Automatisch" at 320 px) fit.
                readonly property bool showIcon: hasIcon && (!root.fillWidth || width >= 104)
                readonly property real iconSlot: showIcon ? 21 : 0

                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredWidth: iconSlot + segmentMetrics.advanceWidth + 28
                implicitHeight: theme.touchTarget - 6

                activeFocusOnTab: true
                Accessible.role: Accessible.RadioButton
                Accessible.name: modelData.label
                Accessible.description: root.accessibleName
                Accessible.checkable: true
                Accessible.checked: segment.selected
                Accessible.focusable: true
                Accessible.focused: activeFocus
                Accessible.onPressAction: root.focusSegment(segment.index)

                Component.onCompleted: root.registerSegment(segment.index, segment)

                HoverHandler {
                    id: segHover
                    cursorShape: Qt.PointingHandCursor
                }

                TapHandler {
                    onTapped: root.focusSegment(segment.index)
                }

                Keys.onPressed: (event) => {
                    if (event.key === Qt.Key_Left || event.key === Qt.Key_Up) {
                        event.accepted = true
                        root.focusSegment(segment.index - 1)
                    } else if (event.key === Qt.Key_Right || event.key === Qt.Key_Down) {
                        event.accepted = true
                        root.focusSegment(segment.index + 1)
                    } else if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                        event.accepted = true
                        root.focusSegment(segment.index)
                    }
                }

                Rectangle {
                    anchors.fill: parent
                    radius: theme.radiusSm + 1
                    color: segment.selected ? theme.surface
                         : segment.hovered ? theme.surfaceHover
                         : "transparent"
                    border.width: segment.selected ? 1 : 0
                    border.color: theme.borderStrong

                    Behavior on color {
                        ColorAnimation { duration: theme.motionFast }
                    }
                }

                Row {
                    id: segmentContent
                    anchors.centerIn: parent
                    spacing: 6

                    AppIcon {
                        visible: segment.showIcon
                        name: segment.showIcon ? String(segment.modelData.icon) : ""
                        size: 15
                        color: segment.selected ? theme.textPrimary : theme.textSecondary
                        anchors.verticalCenter: parent.verticalCenter
                    }

                    Label {
                        id: segmentLabel
                        text: segment.modelData.label
                        color: segment.selected ? theme.textPrimary : theme.textSecondary
                        font.pixelSize: segment.width < 104 ? theme.fontCaption : theme.fontSmall
                        font.weight: segment.selected ? Font.DemiBold : Font.Medium
                        elide: Text.ElideRight
                        width: Math.min(segmentMetrics.advanceWidth,
                                        Math.max(0, segment.width - (segment.showIcon ? 24 : 8) - segment.iconSlot))
                        anchors.verticalCenter: parent.verticalCenter
                    }
                }

                TextMetrics {
                    id: segmentMetrics
                    font: segmentLabel.font
                    text: segment.modelData.label
                }

                Rectangle {
                    anchors.fill: parent
                    anchors.margins: -1
                    radius: theme.radiusSm + 2
                    color: "transparent"
                    border.width: 2
                    border.color: theme.focusRing
                    visible: segment.activeFocus
                }
            }
        }
    }
}
