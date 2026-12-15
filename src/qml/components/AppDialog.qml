// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Shared modal dialog base: themed scrim, surface with hairline border and
// restrained shadow, header with close button, body content, focus management,
// Esc and scrim dismissal, and bottom-sheet presentation on compact windows.
Popup {
    id: root

    property string title: ""
    property string subtitle: ""
    property real preferredWidth: 520
    property real preferredHeight: -1
    property bool showCloseButton: true
    property Item initialFocusItem: null
    property alias body: bodyColumn
    default property alias content: bodyColumn.data

    readonly property real winW: ApplicationWindow.window ? ApplicationWindow.window.width : 1024
    readonly property real winH: ApplicationWindow.window ? ApplicationWindow.window.height : 768
    readonly property bool compact: winW < 720
    readonly property real pageMargin: compact ? 12 : 40
    readonly property real sidePadding: compact ? 16 : 24
    readonly property real headerTop: compact ? 16 : 20
    readonly property real footerBottom: compact ? 16 : 20

    property Item previousFocus: null

    signal shown()

    parent: Overlay.overlay
    modal: true
    focus: true
    padding: 0
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    width: Math.min(preferredWidth, winW - pageMargin * 2)
    height: preferredHeight > 0
            ? Math.min(preferredHeight, winH - pageMargin * 2)
            : Math.min(implicitHeight, winH - pageMargin * 2)
    x: Math.round((winW - width) / 2)
    y: compact ? Math.round(winH - height - 12) : Math.round((winH - height) / 2)

    Overlay.modal: Rectangle {
        color: theme.overlay
    }

    background: Rectangle {
        color: theme.surface
        radius: theme.radiusLg
        border.width: 1
        border.color: theme.border

        Rectangle {
            z: -1
            anchors.fill: parent
            anchors.leftMargin: -10
            anchors.rightMargin: -10
            anchors.topMargin: -6
            anchors.bottomMargin: -14
            radius: theme.radiusLg + 12
            color: Qt.rgba(theme.shadow.r, theme.shadow.g, theme.shadow.b, theme.shadow.a * 0.45)
        }

        Rectangle {
            z: -2
            anchors.fill: parent
            anchors.leftMargin: -4
            anchors.rightMargin: -4
            anchors.topMargin: -2
            anchors.bottomMargin: -7
            radius: theme.radiusLg + 5
            color: Qt.rgba(theme.shadow.r, theme.shadow.g, theme.shadow.b, theme.shadow.a * 0.5)
        }
    }

    onAboutToShow: {
        var win = ApplicationWindow.window
        root.previousFocus = win ? win.activeFocusItem : null
    }

    onOpened: {
        Qt.callLater(function() {
            if (root.initialFocusItem) {
                root.initialFocusItem.forceActiveFocus()
            } else if (closeButton.visible) {
                closeButton.forceActiveFocus()
            }
            root.shown()
        })
    }

    onClosed: {
        var previous = root.previousFocus
        root.previousFocus = null
        if (previous) {
            Qt.callLater(function() {
                try {
                    if (previous.visible)
                        previous.forceActiveFocus()
                } catch (error) {
                }
            })
        }
    }

    contentItem: ColumnLayout {
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: root.sidePadding
            Layout.rightMargin: Math.max(4, root.sidePadding - 10)
            Layout.topMargin: root.headerTop
            Layout.bottomMargin: root.subtitle.length > 0 ? theme.spaceMd : theme.spaceSm
            spacing: theme.spaceSm

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 3

                Label {
                    Layout.fillWidth: true
                    text: root.title
                    color: theme.textPrimary
                    font.pixelSize: theme.fontSection
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                    Accessible.role: Accessible.Heading
                }

                Label {
                    Layout.fillWidth: true
                    visible: root.subtitle.length > 0
                    text: root.subtitle
                    color: theme.textSecondary
                    font.pixelSize: theme.fontSmall
                    wrapMode: Text.Wrap
                    lineHeight: 1.2
                }
            }

            IconButton {
                id: closeButton
                visible: root.showCloseButton
                Layout.alignment: Qt.AlignTop
                icon: "close"
                iconSize: 18
                visualSize: 32
                //: Accessible name for the dialog close button
                accessibleName: qsTr("Close dialog")
                tooltip: qsTr("Close")
                onClicked: root.close()
            }
        }

        ColumnLayout {
            id: bodyColumn
            Layout.fillWidth: true
            Layout.fillHeight: root.preferredHeight > 0
            Layout.leftMargin: root.sidePadding
            Layout.rightMargin: root.sidePadding
            Layout.bottomMargin: root.footerBottom
            spacing: theme.spaceMd
        }
    }
}
