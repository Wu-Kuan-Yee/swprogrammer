// SPDX-License-Identifier: MIT
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components"
import "../dialogs"

Item {
    id: page

    Formatters { id: fmt }

    signal navigateRequested(string page)

    property var selectedEntry: ({})
    readonly property bool anyDialogOpen: clearDialog.opened || detailDialog.opened

    readonly property bool compact: ApplicationWindow.window ? ApplicationWindow.window.width < 720 : false
    readonly property bool wide: ApplicationWindow.window ? ApplicationWindow.window.width >= 1060 : false
    readonly property real sidePadding: compact ? 16 : (wide ? theme.pagePadding : 24)
    readonly property real topPadding: compact ? 12 : 24
    readonly property real contentWidth: Math.min(Math.max(0, width - sidePadding * 2), 880)

    function requestClear() {
        if (app.historyCount > 0)
            clearDialog.open()
    }

    function openEntry(entry) {
        page.selectedEntry = entry
        detailDialog.open()
    }

    function closeDialogs() {
        clearDialog.close()
        detailDialog.close()
    }

    Item {
        x: Math.round((page.width - width) / 2)
        width: page.contentWidth
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.topMargin: page.topPadding
        anchors.bottomMargin: 20

        ColumnLayout {
            anchors.fill: parent
            spacing: page.compact ? theme.spaceMd : theme.sectionGap

            PageHeader {
                Layout.fillWidth: true
                //: Page title for saved flash sessions
                title: qsTr("History")
                subtitle: fmt.templateSessions.arg(app.historyCount)

                AppButton {
                    variant: "dangerGhost"
                    icon: "trash"
                    //: Remove all saved history sessions (opens a confirmation)
                    text: qsTr("Clear")
                    tooltip: qsTr("Clear session history")
                    enabled: app.historyCount > 0
                    onClicked: page.requestClear()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                visible: page.compact
                spacing: theme.spaceSm

                Label {
                    Layout.fillWidth: true
                    text: fmt.templateSessions.arg(app.historyCount)
                    color: theme.textSecondary
                    font.pixelSize: theme.fontSmall
                }
            }

            ListView {
                id: historyList
                objectName: "historyList"
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: app.historyCount > 0
                clip: true
                model: app ? app.historyModel : null
                spacing: theme.spaceSm
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: AppScrollBar {}

                delegate: Item {
                    id: historyDelegate
                    required property int index
                    required property string entryId
                    required property string firmwareName
                    required property string targetName
                    required property string backend
                    required property string status
                    required property string timestampIso
                    required property string whenText
                    required property real durationMs
                    required property string durationText
                    required property string sizeText
                    required property string format
                    required property string sha256
                    required property string sha256Short
                    required property string error
                    required property bool erase
                    required property bool verify
                    required property bool reset
                    required property int baudRate

                    width: ListView.view ? ListView.view.width : 0
                    implicitHeight: historyRow.implicitHeight

                    HistoryRow {
                        id: historyRow
                        width: parent.width
                        firmwareName: historyDelegate.firmwareName
                        targetName: historyDelegate.targetName
                        status: historyDelegate.status
                        whenText: historyDelegate.whenText
                        durationText: historyDelegate.durationText
                        sizeText: historyDelegate.sizeText
                        onActivated: page.openEntry({
                            entryId: historyDelegate.entryId,
                            firmwareName: historyDelegate.firmwareName,
                            targetName: historyDelegate.targetName,
                            backend: historyDelegate.backend,
                            status: historyDelegate.status,
                            timestampIso: historyDelegate.timestampIso,
                            whenText: historyDelegate.whenText,
                            durationMs: historyDelegate.durationMs,
                            durationText: historyDelegate.durationText,
                            sizeText: historyDelegate.sizeText,
                            format: historyDelegate.format,
                            sha256: historyDelegate.sha256,
                            sha256Short: historyDelegate.sha256Short,
                            error: historyDelegate.error,
                            erase: historyDelegate.erase,
                            verify: historyDelegate.verify,
                            reset: historyDelegate.reset,
                            baudRate: historyDelegate.baudRate
                        })
                    }
                }
            }

            EmptyState {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: app.historyCount === 0
                icon: "history"
                //: Empty state when no flash sessions have been saved
                title: qsTr("No sessions yet")
                description: qsTr("Completed, failed, and cancelled flash sessions appear here.")
                //: Navigate to the Flash page
                actionText: qsTr("Go to Flash")
                onActionTriggered: page.navigateRequested("flash")
            }
        }
    }

    ConfirmDialog {
        id: clearDialog
        //: Confirmation dialog title for removing saved sessions
        title: qsTr("Clear history?")
        message: qsTr("All %1 saved session records will be removed from this device. This cannot be undone.").arg(app.historyCount)
        //: Destructive confirmation button that removes all saved sessions
        confirmText: qsTr("Clear history")
        cancelText: qsTr("Cancel")
        destructive: true
        icon: "trash"
        onConfirmed: app.clearHistory()
    }

    HistoryDetailDialog {
        id: detailDialog
        entry: page.selectedEntry
    }
}
