// SPDX-License-Identifier: MIT
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Bounded, auto-scrolling log console bound to app.logModel.
Rectangle {
    id: root

    property real viewHeight: 200

    implicitWidth: 240
    implicitHeight: viewHeight
    radius: theme.radiusMd
    color: theme.logBackground
    border.width: 1
    border.color: theme.border
    clip: true

    function levelColor(level) {
        switch (level) {
        case "error":
            return theme.isDark ? theme.danger : Qt.lighter(theme.danger, 1.85)
        case "warning":
            return theme.isDark ? theme.warning : Qt.lighter(theme.warning, 1.8)
        case "success":
            return theme.isDark ? theme.success : Qt.lighter(theme.success, 1.9)
        default:
            return theme.logMuted
        }
    }

    function messageColor(level) {
        switch (level) {
        case "error":
        case "warning":
        case "success":
            return levelColor(level)
        case "debug":
            return theme.logMuted
        default:
            return theme.logText
        }
    }

    function scrollToEnd() {
        if (logList.count > 0)
            logList.positionViewAtEnd()
    }

    onVisibleChanged: {
        if (visible)
            Qt.callLater(root.scrollToEnd)
    }

    Connections {
        target: app
        function onLogCountChanged() {
            Qt.callLater(root.scrollToEnd)
        }
    }

    ListView {
        id: logList
        anchors.fill: parent
        anchors.margins: 1
        clip: true
        model: app ? app.logModel : null
        boundsBehavior: Flickable.StopAtBounds
        spacing: 0
        ScrollBar.vertical: AppScrollBar {}

        delegate: Item {
            id: logDelegate
            required property string level
            required property string message
            required property string timeText

            width: ListView.view ? ListView.view.width : 0
            implicitHeight: logRow.implicitHeight + 6

            RowLayout {
                id: logRow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: 10
                anchors.rightMargin: 14
                anchors.topMargin: 3
                spacing: 8

                Label {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 1
                    text: logDelegate.timeText
                    color: theme.logMuted
                    font.pixelSize: theme.fontCaption
                    font.family: theme.monoFontFamily
                }

                Rectangle {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 6
                    width: 6
                    height: 6
                    radius: 3
                    color: root.levelColor(logDelegate.level)
                }

                Label {
                    Layout.fillWidth: true
                    text: logDelegate.message
                    color: root.messageColor(logDelegate.level)
                    font.pixelSize: theme.fontMono
                    font.family: theme.monoFontFamily
                    wrapMode: Text.Wrap
                    lineHeight: 1.15
                }
            }
        }
    }

    Label {
        anchors.centerIn: parent
        visible: logList.count === 0
        //: Placeholder while the session log is empty
        text: qsTr("Waiting for log output...")
        color: theme.logMuted
        font.pixelSize: theme.fontSmall
    }
}
