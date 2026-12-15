// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Shapes

// Small indeterminate activity indicator. Stays still when reduced motion is
// requested so that no continuous animation is shown.
Item {
    id: root

    property real size: theme.iconMd
    property color color: theme.accentText

    implicitWidth: size
    implicitHeight: size
    Accessible.ignored: true

    Shape {
        width: 24
        height: 24
        scale: root.size / 24
        transformOrigin: Item.TopLeft
        antialiasing: true

        ShapePath {
            strokeColor: root.color
            fillColor: "transparent"
            strokeWidth: 2.6
            capStyle: ShapePath.RoundCap

            PathSvg {
                path: "M12 3 A9 9 0 1 1 3 12"
            }
        }
    }

    RotationAnimator {
        target: root
        from: 0
        to: 360
        duration: 900
        loops: Animation.Infinite
        running: root.visible && theme.motionDuration > 0
    }
}
