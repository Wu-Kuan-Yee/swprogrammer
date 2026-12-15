// SPDX-License-Identifier: MIT
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components"

// Platform-aware keyboard shortcut reference.
AppDialog {
    id: root

    Formatters { id: fmt }

    readonly property var groups: [
        {
            title: qsTr("Firmware and session"),
            items: [
                //: Shortcut action: open a firmware image file
                { label: qsTr("Open firmware"), keys: [fmt.shortcutLabel("O")] },
                //: Shortcut action: scan for target devices again
                { label: qsTr("Rescan targets"), keys: [fmt.shortcutLabel("R")] },
                //: Shortcut action: start the flash session
                { label: qsTr("Start flashing"), keys: [fmt.shortcutLabel("Enter")] },
                //: Shortcut action: cancel the running flash session
                { label: qsTr("Cancel flashing"), keys: [fmt.keyLabel("Esc")] }
            ]
        },
        {
            title: qsTr("Navigation"),
            items: [
                //: Shortcut action: navigate to the Flash page (verb)
                { label: qsTr("Flash page"), keys: [fmt.shortcutLabel("1")] },
                //: Shortcut action: navigate to the Devices page
                { label: qsTr("Devices page"), keys: [fmt.shortcutLabel("2")] },
                //: Shortcut action: navigate to the History page
                { label: qsTr("History page"), keys: [fmt.shortcutLabel("3")] },
                //: Shortcut action: navigate to the Settings page
                { label: qsTr("Settings page"), keys: [fmt.shortcutLabel("4")] },
                //: Shortcut action: open preferences (Settings page)
                { label: qsTr("Preferences"), keys: [fmt.shortcutLabel(",")] },
                //: Shortcut action: open this shortcut reference
                { label: qsTr("Keyboard shortcuts"), keys: [fmt.keyLabel("F1")] }
            ]
        },
        {
            title: qsTr("Dialogs"),
            items: [
                //: Shortcut action: close the open dialog
                { label: qsTr("Close dialog"), keys: [fmt.keyLabel("Esc")] }
            ]
        }
    ]

    preferredWidth: 520
    // Keeps the scrolling shortcut list bounded so the footer Close button
    // stays visible on short compact windows (for example 360x640).
    preferredHeight: 560
    //: Keyboard shortcut reference dialog title
    title: qsTr("Keyboard shortcuts")
    subtitle: qsTr("Shortcuts are inactive while a dialog is open.")
    initialFocusItem: closeButton

    AppScrollView {
        id: shortcutsScroll
        objectName: "shortcutsScroll"
        Layout.fillWidth: true
        Layout.fillHeight: true

        ColumnLayout {
            width: shortcutsScroll.availableWidth
            spacing: theme.spaceMd

            Repeater {
                model: root.groups

                delegate: ColumnLayout {
                    id: groupDelegate
                    required property var modelData
                    required property int index

                    Layout.fillWidth: true
                    spacing: theme.spaceXs

                    Label {
                        Layout.fillWidth: true
                        Layout.topMargin: groupDelegate.index > 0 ? theme.spaceSm : 0
                        text: groupDelegate.modelData.title
                        color: theme.textSecondary
                        font.pixelSize: theme.fontSmall
                        font.weight: Font.DemiBold
                        wrapMode: Text.Wrap
                    }

                    Repeater {
                        model: groupDelegate.modelData.items

                        delegate: Item {
                            id: shortcutRow
                            required property var modelData
                            required property int index

                            Layout.fillWidth: true
                            implicitHeight: Math.max(40, shortcutLayout.implicitHeight + 10)

                            RowLayout {
                                id: shortcutLayout
                                anchors.fill: parent
                                spacing: theme.spaceMd

                                Label {
                                    Layout.fillWidth: true
                                    text: shortcutRow.modelData.label
                                    color: theme.textPrimary
                                    font.pixelSize: theme.fontBody
                                    wrapMode: Text.Wrap
                                }

                                Row {
                                    spacing: theme.spaceXs
                                    Layout.alignment: Qt.AlignVCenter

                                    Repeater {
                                        model: shortcutRow.modelData.keys

                                        delegate: KeyCap {
                                            required property string modelData
                                            text: modelData
                                        }
                                    }
                                }
                            }

                            Rectangle {
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                height: 1
                                color: theme.border
                                visible: shortcutRow.index < groupDelegate.modelData.items.length - 1
                            }
                        }
                    }
                }
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true

        Item {
            visible: !root.compact
            Layout.fillWidth: true
        }

        AppButton {
            id: closeButton
            Layout.fillWidth: root.compact
            variant: "secondary"
            text: qsTr("Close")
            onClicked: root.close()
        }
    }
}
