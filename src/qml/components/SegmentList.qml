// SPDX-License-Identifier: MIT
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts


// Bounded, scrollable list of image memory segments.
Rectangle {
    id: root

    Formatters { id: fmt }

    property var segments: []
    property real maximumHeight: 164

    implicitWidth: 240
    implicitHeight: Math.min(segmentList.contentHeight, maximumHeight) + 22
    radius: theme.radiusMd
    color: theme.surfaceAlt
    border.width: 1
    border.color: theme.border
    clip: true

    ListView {
        id: segmentList
        anchors.fill: parent
        anchors.margins: 10
        clip: true
        model: root.segments
        boundsBehavior: Flickable.StopAtBounds
        spacing: 0
        ScrollBar.vertical: AppScrollBar {}

        delegate: ColumnLayout {
            id: segmentDelegate
            required property var modelData
            required property int index

            width: ListView.view ? ListView.view.width : 0
            spacing: 2

            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: segmentDelegate.index > 0 ? 8 : 0
                spacing: theme.spaceSm

                Label {
                    text: qsTr("Segment %1").arg(segmentDelegate.index + 1)
                    color: theme.textSecondary
                    font.pixelSize: theme.fontCaption
                    font.weight: Font.Medium
                }

                Item { Layout.fillWidth: true }

                Label {
                    text: fmt.formatBytes(segmentDelegate.modelData.size)
                    color: theme.textSecondary
                    font.pixelSize: theme.fontCaption
                    font.family: theme.monoFontFamily
                }
            }

            Label {
                Layout.fillWidth: true
                text: fmt.formatSegmentRange(segmentDelegate.modelData)
                color: theme.textPrimary
                font.pixelSize: theme.fontMono
                font.family: theme.monoFontFamily
                wrapMode: Text.Wrap
            }
        }
    }
}
