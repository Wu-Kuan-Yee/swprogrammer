// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Shapes

// Compact throughput history line chart drawn with vector shapes.
Item {
    id: root

    property var samples: []
    property real chartHeight: 44

    implicitWidth: 200
    implicitHeight: chartHeight
    clip: true

    readonly property string linePath: buildPath(false)
    readonly property string fillPath: buildPath(true)

    function buildPath(closed) {
        var list = samples || []
        var count = list.length
        if (count === 0)
            return ""
        var w = Math.max(1, width)
        var h = Math.max(1, chartHeight)
        var top = 5
        var bottom = h - 5
        var maxValue = 0
        var i
        for (i = 0; i < count; ++i) {
            var sample = Number(list[i])
            if (isFinite(sample) && sample > maxValue)
                maxValue = sample
        }
        if (maxValue <= 0)
            maxValue = 1
        var points = []
        for (i = 0; i < count; ++i) {
            var value = Number(list[i])
            if (!isFinite(value) || value < 0)
                value = 0
            var x = count === 1 ? w / 2 : (i / (count - 1)) * w
            var y = bottom - (value / maxValue) * (bottom - top)
            points.push(x.toFixed(1) + " " + y.toFixed(1))
        }
        var line = "M" + points.join(" L")
        if (!closed)
            return line
        return line + " L" + w.toFixed(1) + " " + h.toFixed(1) + " L0 " + h.toFixed(1) + " Z"
    }

    // Baseline
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 1
        color: theme.border
    }

    Shape {
        anchors.fill: parent
        antialiasing: true

        ShapePath {
            strokeColor: "transparent"
            fillColor: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, theme.isDark ? 0.22 : 0.12)
            strokeWidth: 0
            fillRule: ShapePath.WindingFill

            PathSvg {
                path: root.fillPath
            }
        }

        ShapePath {
            strokeColor: theme.accent
            fillColor: "transparent"
            strokeWidth: 1.8
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin

            PathSvg {
                path: root.linePath
            }
        }
    }
}
