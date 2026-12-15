// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Shapes

// Self-contained line icon set drawn on a 24x24 grid. Icons inherit their
// colour from `color`, so they follow the active theme automatically.
Item {
    id: root

    property string name: "bolt"
    property color color: theme.textPrimary
    property real size: theme.iconMd
    property bool filled: false

    readonly property real scaleFactor: Math.max(0.01, size / 24)
    readonly property real visualStroke: Math.max(1.5, 1.9 * scaleFactor)
    readonly property string path: iconPaths[name] !== undefined ? iconPaths[name] : ""

    implicitWidth: size
    implicitHeight: size

    Shape {
        width: 24
        height: 24
        scale: root.scaleFactor
        transformOrigin: Item.TopLeft
        antialiasing: true

        ShapePath {
            strokeColor: root.filled ? "transparent" : root.color
            fillColor: root.filled ? root.color : "transparent"
            strokeWidth: root.visualStroke / root.scaleFactor
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin

            PathSvg {
                path: root.path
            }
        }
    }

    readonly property var iconPaths: ({
        "bolt": "M13 2.8 L5.2 13.4 H11 L10.1 21.2 L18.8 10.6 H12.9 Z",
        "chip": "M7 7 H17 V17 H7 Z M10 3.5 V7 M14 3.5 V7 M10 17 V20.5 M14 17 V20.5 M3.5 10 H7 M3.5 14 H7 M17 10 H20.5 M17 14 H20.5 M10.5 10.5 H13.5 V13.5 H10.5 Z",
        "plug": "M9 3.2 V7 M15 3.2 V7 M6.6 7 H17.4 V11 A5.4 5.4 0 0 1 6.6 11 Z M12 16.4 V20.8",
        "usb": "M10 3.2 H14 V7 H10 Z M8 7 H16 V18.8 A2.2 2.2 0 0 1 13.8 21 H10.2 A2.2 2.2 0 0 1 8 18.8 Z M10.8 12 H13.2",
        "history": "M3.6 12 A8.4 8.4 0 1 0 6.3 5.9 M3.6 4.4 V8.6 H7.8 M12 7.6 V12.1 L15.2 14",
        "sliders": "M4 7 H6.6 M11.4 7 H20 M4 12 H12.6 M17.4 12 H20 M4 17 H6.6 M11.4 17 H20 M9 4.6 A2.4 2.4 0 1 0 9 9.4 A2.4 2.4 0 1 0 9 4.6 M15 9.6 A2.4 2.4 0 1 0 15 14.4 A2.4 2.4 0 1 0 15 9.6 M9 14.6 A2.4 2.4 0 1 0 9 19.4 A2.4 2.4 0 1 0 9 14.6",
        "sun": "M12 8 A4 4 0 1 0 12 16 A4 4 0 1 0 12 8 M12 2.6 V4.4 M12 19.6 V21.4 M2.6 12 H4.4 M19.6 12 H21.4 M5.4 5.4 L6.7 6.7 M17.3 17.3 L18.6 18.6 M18.6 5.4 L17.3 6.7 M6.7 17.3 L5.4 18.6",
        "moon": "M20 14.2 A8.5 8.5 0 1 1 9.8 4 A6.8 6.8 0 0 0 20 14.2 Z",
        "monitor": "M3.5 5 H20.5 V16 H3.5 Z M8 20 H16 M12 16 V20",
        "folder": "M3.5 7 A1.5 1.5 0 0 1 5 5.5 H9 L11 8 H19 A1.5 1.5 0 0 1 20.5 9.5 V17.5 A1.5 1.5 0 0 1 19 19 H5 A1.5 1.5 0 0 1 3.5 17.5 Z",
        "refresh": "M20 12 A8 8 0 0 0 6 6.4 L3.5 9 M3.5 4.5 V9 H8 M4 12 A8 8 0 0 0 18 17.6 L20.5 15 M20.5 19.5 V15 H16",
        "play": "M8.5 5.5 L18 12 L8.5 18.5 Z",
        "stop": "M7 7 H17 V17 H7 Z",
        "check": "M5 12.5 L9.8 17.3 L19.2 7.2",
        "check-circle": "M12 3.5 A8.5 8.5 0 1 0 12 20.5 A8.5 8.5 0 1 0 12 3.5 M8.2 12.2 L10.9 14.9 L15.8 9.5",
        "x-circle": "M12 3.5 A8.5 8.5 0 1 0 12 20.5 A8.5 8.5 0 1 0 12 3.5 M9.2 9.2 L14.8 14.8 M14.8 9.2 L9.2 14.8",
        "alert": "M12 4 L21 20 H3 Z M12 10 V14.2 M12 17 V17.1",
        "alert-circle": "M12 3.5 A8.5 8.5 0 1 0 12 20.5 A8.5 8.5 0 1 0 12 3.5 M12 7.8 V13 M12 16.2 V16.3",
        "info": "M12 3.5 A8.5 8.5 0 1 0 12 20.5 A8.5 8.5 0 1 0 12 3.5 M12 11 V16.2 M12 7.8 V7.9",
        "close": "M6 6 L18 18 M18 6 L6 18",
        "trash": "M4 7 H20 M9.5 7 V4.6 H14.5 V7 M6.5 7 L7.5 19.6 H16.5 L17.5 7 M10 10.6 V16 M14 10.6 V16",
        "copy": "M9 9 H19.5 V19.5 H9 Z M5 15 H4.5 V4.5 H15 V5",
        "globe": "M12 3.5 A8.5 8.5 0 1 0 12 20.5 A8.5 8.5 0 1 0 12 3.5 M3.5 12 H20.5 M12 3.5 C8.2 7.4 8.2 16.6 12 20.5 M12 3.5 C15.8 7.4 15.8 16.6 12 20.5",
        "keyboard": "M3 6.5 H21 V17.5 H3 Z M6.5 10 H7.5 M10 10 H11 M13.5 10 H14.5 M17 10 H18 M7.5 14 H16.5",
        "chevron-down": "M6 9 L12 15 L18 9",
        "chevron-up": "M6 15 L12 9 L18 15",
        "chevron-left": "M15 6 L9 12 L15 18",
        "chevron-right": "M9 6 L15 12 L9 18",
        "upload": "M12 16 V4.5 M7.2 9.3 L12 4.5 L16.8 9.3 M4.5 15.5 V18.5 A1 1 0 0 0 5.5 19.5 H18.5 A1 1 0 0 0 19.5 18.5 V15.5",
        "shield": "M12 3 L20 6 V11.5 C20 16 16.4 19.6 12 21 C7.6 19.6 4 16 4 11.5 V6 Z M8.5 12 L11 14.5 L15.5 9.5",
        "erase": "M7.8 20.5 L3.5 16.2 A1.5 1.5 0 0 1 3.5 14.1 L12.6 5 A1.5 1.5 0 0 1 14.7 5 L20.1 10.4 A1.5 1.5 0 0 1 20.1 12.5 L12.3 20.5 Z M9.6 11.3 L15.8 17.5 M12.7 20.5 H20.5",
        "reset": "M12 3.6 V11.2 M7.4 6.6 A8 8 0 1 0 16.6 6.6",
        "file": "M6.5 3.5 H13.5 L18.5 8.5 V20.5 H6.5 Z M13.5 3.5 V8.5 H18.5",
        "terminal": "M3.5 5 H20.5 V19 H3.5 Z M7 9.5 L10 12 L7 14.5 M12.5 15 H16.5",
        "search": "M10.5 4 A6.5 6.5 0 1 0 10.5 17 A6.5 6.5 0 1 0 10.5 4 M15.3 15.3 L20 20",
        "arrow-left": "M20 12 H4 M10 6 L4 12 L10 18",
        "arrow-right": "M4 12 H20 M14 6 L20 12 L14 18",
        "external": "M14 4.5 H19.5 V10 M19.5 4.5 L11 13 M9.5 6.5 H5.5 A1 1 0 0 0 4.5 7.5 V18.5 A1 1 0 0 0 5.5 19.5 H16.5 A1 1 0 0 0 17.5 18.5 V14.5"
    })
}
