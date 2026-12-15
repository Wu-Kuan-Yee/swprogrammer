// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

// Lightweight themed tooltip shown after a short hover delay. Positioned next
// to its target item (above when there is room, otherwise below) and kept
// inside the window bounds.
Popup {
    id: root

    property Item target: null
    property string text: ""
    property bool hovered: false

    function showTip() {
        if (!root.target || root.text.length === 0)
            return
        var origin = root.target.mapToItem(null, 0, 0)
        var win = ApplicationWindow.window
        var windowWidth = win ? win.width : 1024
        var windowHeight = win ? win.height : 768
        var tipWidth = root.width
        var tipHeight = root.height
        var windowX = Math.max(8, Math.min(windowWidth - tipWidth - 8,
                                           origin.x + root.target.width / 2 - tipWidth / 2))
        var above = origin.y - tipHeight - 8
        var windowY = above >= 8
                ? above
                : Math.min(windowHeight - tipHeight - 8, origin.y + root.target.height + 8)
        root.x = Math.round(windowX - origin.x)
        root.y = Math.round(windowY - origin.y)
        root.open()
    }

    parent: target
    padding: 10
    modal: false
    focus: false
    closePolicy: Popup.NoAutoClose
    visible: false
    width: Math.min(metrics.advanceWidth + 20, 280)
    height: tooltipLabel.implicitHeight + 20

    background: Rectangle {
        color: theme.textPrimary
        radius: theme.radiusSm
    }

    contentItem: Label {
        id: tooltipLabel
        text: root.text
        color: theme.bg
        font.pixelSize: theme.fontCaption
        wrapMode: Text.Wrap
    }

    TextMetrics {
        id: metrics
        font: tooltipLabel.font
        text: root.text
    }

    Timer {
        id: showTimer
        interval: 500
        repeat: false
        onTriggered: {
            if (root.hovered && root.text.length > 0)
                root.showTip()
        }
    }

    onHoveredChanged: {
        if (hovered && text.length > 0) {
            showTimer.restart()
        } else {
            showTimer.stop()
            close()
        }
    }

    onTextChanged: {
        if (!hovered)
            close()
    }
}
