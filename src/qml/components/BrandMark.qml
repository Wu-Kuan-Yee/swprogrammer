// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Shapes

// Brand mark: a compact chip outline with a write/bolt stroke.
Item {
    id: root

    property real size: 28
    property bool tile: false

    implicitWidth: size
    implicitHeight: size

    readonly property real scaleFactor: Math.max(0.01, size / 24)
    readonly property real visualStroke: Math.max(1.6, 1.9 * scaleFactor)

    Rectangle {
        visible: root.tile
        anchors.fill: parent
        radius: Math.round(root.size * 0.26)
        color: theme.accentSoft
        border.width: 1
        border.color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.28)
    }

    Shape {
        width: 24
        height: 24
        scale: root.scaleFactor
        transformOrigin: Item.TopLeft
        antialiasing: true

        ShapePath {
            strokeColor: theme.accent
            fillColor: "transparent"
            strokeWidth: root.visualStroke / root.scaleFactor
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin

            PathSvg {
                path: "M6.5 6.5 H17.5 V17.5 H6.5 Z M9.6 3.2 V6.5 M14.4 3.2 V6.5 M9.6 17.5 V20.8 M14.4 17.5 V20.8 M3.2 9.6 H6.5 M3.2 14.4 H6.5 M17.5 9.6 H20.8 M17.5 14.4 H20.8"
            }
        }

        ShapePath {
            strokeColor: "transparent"
            fillColor: theme.accent
            strokeWidth: 0
            fillRule: ShapePath.WindingFill

            PathSvg {
                path: "M13.1 7.7 L8.9 12.8 H11.5 L10.9 16.4 L15.3 11.2 H12.5 Z"
            }
        }
    }
}
