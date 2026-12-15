// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

// ScrollView with a themed vertical scrollbar, positioned for the control
// (direct ScrollView children are not positioned automatically) and no
// horizontal scrolling.
ScrollView {
    id: root

    clip: true
    contentWidth: availableWidth
    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
    ScrollBar.vertical: AppScrollBar {
        parent: root
        x: root.width - width
        y: root.topPadding
        height: root.availableHeight
    }
}
