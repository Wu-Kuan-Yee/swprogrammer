// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts


// Session plan, progress, result, and collapsible log console.
ColumnLayout {
    id: root

    Formatters { id: fmt }

    signal navigateRequested(string page)

    readonly property string sessionState: app && app.flashState ? String(app.flashState) : "idle"
    readonly property bool running: sessionState === "running"
    readonly property bool success: sessionState === "success"
    readonly property bool failed: sessionState === "failed"
    readonly property bool cancelled: sessionState === "cancelled"
    readonly property bool idle: !running && !success && !failed && !cancelled

    readonly property string targetName: app && app.selectedDevice && app.selectedDevice.name ? String(app.selectedDevice.name) : ""
    readonly property string firmwareName: app && app.firmwareName ? String(app.firmwareName) : ""
    readonly property string contextLine: {
        var parts = []
        if (targetName.length > 0)
            parts.push(targetName)
        if (firmwareName.length > 0)
            parts.push(firmwareName)
        return parts.join(" · ")
    }
    readonly property bool ready: app && app.readyToFlash
    readonly property string badgeText: idle ? (ready ? fmt.readyLabel : fmt.notReadyLabel) : fmt.statusLabel(sessionState)
    readonly property string badgeTone: running ? "accent"
                                          : success ? "success"
                                          : failed ? "danger"
                                          : cancelled ? "warning"
                                          : ready ? "success" : "neutral"
    readonly property string badgeIcon: idle ? (ready ? "check" : "")
                                    : running ? ""
                                    : success ? "check"
                                    : failed ? "x-circle"
                                    : "alert-circle"
    readonly property bool showLog: app && app.logCount > 0 && !idle
    readonly property string verificationText: app && app.verifyAfterWrite && app.canVerify ? fmt.verifiedLabel : fmt.verificationSkippedLabel
    readonly property bool verificationPassed: app && app.verifyAfterWrite && app.canVerify
    readonly property string validationText: app && app.validationMessage && app.validationMessage.length > 0
                                             ? app.validationMessage
                                             : fmt.defaultValidationHint

    property bool logExpanded: false
    property bool cancelRequested: false
    property real startedAt: 0
    property real elapsedMs: 0

    spacing: theme.spaceMd

    onSessionStateChanged: {
        if (root.sessionState === "running" || root.sessionState === "failed" || root.sessionState === "cancelled")
            root.logExpanded = true
        else
            root.logExpanded = false
        if (root.sessionState !== "running")
            root.cancelRequested = false
    }

    onRunningChanged: {
        if (root.running) {
            root.startedAt = Date.now()
            root.elapsedMs = 0
        }
    }

    Component.onCompleted: {
        if (root.running) {
            root.startedAt = Date.now()
            root.elapsedMs = 0
            root.logExpanded = true
        }
    }

    Timer {
        interval: 250
        repeat: true
        running: root.running
        onTriggered: root.elapsedMs = Math.max(0, Date.now() - root.startedAt)
    }

    // Header
    RowLayout {
        Layout.fillWidth: true
        spacing: theme.spaceSm

        Label {
            //: Section heading for the flash session plan and result
            text: qsTr("Session")
            color: theme.textPrimary
            font.pixelSize: theme.fontSection
            font.weight: Font.DemiBold
            Accessible.role: Accessible.Heading
        }

        Item { Layout.fillWidth: true }

        Spinner {
            visible: root.running
            size: 15
            color: theme.accentText
            Layout.alignment: Qt.AlignVCenter
        }

        Badge {
            text: root.badgeText
            tone: root.badgeTone
            icon: root.badgeIcon
        }
    }

    // Idle: plan summary and primary action
    ColumnLayout {
        Layout.fillWidth: true
        visible: root.idle
        spacing: theme.spaceMd

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: planColumn.implicitHeight + 24
            radius: theme.radiusMd
            color: theme.surfaceAlt
            border.width: 1
            border.color: theme.border

            ColumnLayout {
                id: planColumn
                anchors.fill: parent
                anchors.margins: 12
                spacing: 8

                SummaryRow {
                    label: fmt.targetLabel
                    //: Shown when no target device is selected
                    value: root.targetName.length > 0 ? root.targetName : qsTr("Not selected")
                    valueColor: root.targetName.length > 0 ? theme.textPrimary : theme.textMuted
                }

                SummaryRow {
                    label: fmt.firmwareLabel
                    //: Shown when no firmware image is loaded
                    value: root.firmwareName.length > 0 ? root.firmwareName : qsTr("Not loaded")
                    valueColor: root.firmwareName.length > 0 ? theme.textPrimary : theme.textMuted
                }

                SummaryRow {
                    label: fmt.stepsLabel
                    value: fmt.stepSummary(app.eraseBeforeWrite && app.canErase,
                                            app.verifyAfterWrite && app.canVerify,
                                            app.resetAfterFlash && app.canReset)
                    valueColor: theme.textPrimary
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: theme.spaceSm

            AppIcon {
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: 1
                name: root.ready ? "check-circle" : "info"
                size: 16
                color: root.ready ? theme.success : theme.textMuted
            }

            Label {
                Layout.fillWidth: true
                text: root.ready ? fmt.readyToFlashLabel : root.validationText
                color: root.ready ? theme.success : theme.textSecondary
                font.pixelSize: theme.fontSmall
                wrapMode: Text.Wrap
                lineHeight: 1.25
            }
        }

        AppButton {
            Layout.fillWidth: true
            icon: "bolt"
            //: Primary action: write the firmware image (verb)
            text: qsTr("Flash firmware")
            //: %1 is a keyboard shortcut such as Ctrl+Enter
            tooltip: qsTr("Start flashing (%1)").arg(fmt.shortcutLabel("Enter"))
            enabled: root.ready
            onClicked: app.startFlash()
        }

        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: fmt.templateStartHint.arg(fmt.shortcutLabel("Enter"))
            color: theme.textMuted
            font.pixelSize: theme.fontCaption
        }
    }

    // Running: progress and statistics
    ColumnLayout {
        Layout.fillWidth: true
        visible: root.running
        spacing: theme.spaceMd

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 4

            RowLayout {
                Layout.fillWidth: true
                spacing: theme.spaceSm

                Label {
                    Layout.fillWidth: true
                    text: fmt.phaseLabel(app.phase)
                    color: theme.textPrimary
                    font.pixelSize: theme.fontBody
                    font.weight: Font.Medium
                    wrapMode: Text.Wrap
                }

                Label {
                    visible: !app.indeterminate
                    text: fmt.formatPercent(app.progress)
                    color: theme.accentText
                    font.pixelSize: theme.fontBody
                    font.weight: Font.DemiBold
                    font.family: theme.monoFontFamily
                }
            }

            Label {
                Layout.fillWidth: true
                visible: root.contextLine.length > 0
                text: root.contextLine
                color: theme.textSecondary
                font.pixelSize: theme.fontCaption
                elide: Text.ElideMiddle
                maximumLineCount: 1
            }
        }

        AppProgressBar {
            Layout.fillWidth: true
            value: app.progress
            indeterminate: app.indeterminate
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: theme.spaceSm

            Label {
                text: fmt.writtenLabel
                color: theme.textSecondary
                font.pixelSize: theme.fontSmall
            }

            Item { Layout.fillWidth: true }

            Label {
                text: fmt.formatProgressBytes(app.bytesDone, app.bytesTotal)
                color: theme.textPrimary
                font.pixelSize: theme.fontMono
                font.family: theme.monoFontFamily
                font.weight: Font.Medium
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignRight
            }
        }

        GridLayout {
            Layout.fillWidth: true
            columns: 3
            columnSpacing: theme.spaceSm

            StatCell {
                label: fmt.speedLabel
                value: fmt.formatSpeed(app.speedBytesPerSecond)
            }

            StatCell {
                label: fmt.elapsedLabel
                value: fmt.formatDuration(root.elapsedMs)
            }

            StatCell {
                label: fmt.etaLabel
                value: fmt.formatEta(app.etaSeconds)
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2

            Label {
                text: fmt.throughputLabel
                color: theme.textSecondary
                font.pixelSize: theme.fontCaption
            }

            ThroughputSparkline {
                Layout.fillWidth: true
                samples: app.speedHistory ? app.speedHistory : []
                chartHeight: 42
            }
        }

        AppButton {
            Layout.fillWidth: true
            variant: "secondary"
            icon: "stop"
            //: Cancel the running flash session
            text: root.cancelRequested ? qsTr("Cancelling...") : qsTr("Cancel")
            tooltip: qsTr("Cancel flashing (%1)").arg(fmt.escapeKeyLabel)
            loading: root.cancelRequested
            enabled: !root.cancelRequested
            onClicked: {
                root.cancelRequested = true
                app.cancelFlash()
            }
        }

        Label {
            Layout.fillWidth: true
            visible: !root.cancelRequested
            horizontalAlignment: Text.AlignHCenter
            text: fmt.templateCancelHint.arg(fmt.escapeKeyLabel)
            color: theme.textMuted
            font.pixelSize: theme.fontCaption
        }
    }

    // Success
    ColumnLayout {
        Layout.fillWidth: true
        visible: root.success
        spacing: theme.spaceMd

        RowLayout {
            Layout.fillWidth: true
            spacing: theme.spaceMd

            Rectangle {
                Layout.alignment: Qt.AlignTop
                width: 40
                height: 40
                radius: 20
                color: theme.successSoft

                AppIcon {
                    anchors.centerIn: parent
                    name: "check-circle"
                    size: 22
                    color: theme.success
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2

                Label {
                    Layout.fillWidth: true
                    //: Success headline after a completed flash session
                    text: qsTr("Firmware flashed successfully")
                    color: theme.textPrimary
                    font.pixelSize: theme.fontSection
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                    lineHeight: 1.15
                }

                Label {
                    Layout.fillWidth: true
                    visible: root.targetName.length > 0
                    text: root.targetName
                    color: theme.textSecondary
                    font.pixelSize: theme.fontSmall
                    elide: Text.ElideRight
                    maximumLineCount: 1
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: successSummary.implicitHeight + 24
            radius: theme.radiusMd
            color: theme.surfaceAlt
            border.width: 1
            border.color: theme.border

            ColumnLayout {
                id: successSummary
                anchors.fill: parent
                anchors.margins: 12
                spacing: 8

                SummaryRow {
                    label: fmt.targetLabel
                    value: root.targetName.length > 0 ? root.targetName : fmt.placeholder
                }

                SummaryRow {
                    label: fmt.writtenLabel
                    value: fmt.formatBytes(app.lastBytesWritten)
                    mono: true
                }

                SummaryRow {
                    label: fmt.durationLabel
                    value: fmt.formatDuration(app.flashDurationMs)
                    mono: true
                }

                SummaryRow {
                    label: fmt.verificationLabel
                    value: root.verificationText
                    valueColor: root.verificationPassed ? theme.success : theme.textSecondary
                }
            }
        }

        AppButton {
            Layout.fillWidth: true
            icon: "bolt"
            //: Start another flash session with the same selections
            text: qsTr("Flash again")
            tooltip: qsTr("Start another flash session")
            onClicked: app.startFlash()
        }

        AppButton {
            Layout.fillWidth: true
            variant: "secondary"
            icon: "history"
            //: Open the History page
            text: qsTr("View history")
            onClicked: root.navigateRequested("history")
        }
    }

    // Failed
    ColumnLayout {
        Layout.fillWidth: true
        visible: root.failed
        spacing: theme.spaceMd

        RowLayout {
            Layout.fillWidth: true
            spacing: theme.spaceMd

            Rectangle {
                Layout.alignment: Qt.AlignTop
                width: 40
                height: 40
                radius: 20
                color: theme.dangerSoft

                AppIcon {
                    anchors.centerIn: parent
                    name: "x-circle"
                    size: 22
                    color: theme.danger
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2

                Label {
                    Layout.fillWidth: true
                    //: Failure headline for a flash session
                    text: qsTr("Flashing failed")
                    color: theme.textPrimary
                    font.pixelSize: theme.fontSection
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                    lineHeight: 1.15
                }

                Label {
                    Layout.fillWidth: true
                    visible: root.contextLine.length > 0
                    text: root.contextLine
                    color: theme.textSecondary
                    font.pixelSize: theme.fontSmall
                    elide: Text.ElideMiddle
                    maximumLineCount: 1
                }
            }
        }

        InfoNote {
            Layout.fillWidth: true
            tone: "danger"
            icon: "alert-circle"
            text: app.flashError && app.flashError.length > 0
                  ? app.flashError
                  : qsTr("The flash operation did not complete.")
        }

        AppButton {
            Layout.fillWidth: true
            icon: "refresh"
            //: Start the flash session again after a failure or cancellation
            text: qsTr("Retry")
            tooltip: qsTr("Start another flash session")
            onClicked: app.startFlash()
        }

        AppButton {
            Layout.fillWidth: true
            variant: "secondary"
            icon: "history"
            text: qsTr("View history")
            onClicked: root.navigateRequested("history")
        }
    }

    // Cancelled
    ColumnLayout {
        Layout.fillWidth: true
        visible: root.cancelled
        spacing: theme.spaceMd

        RowLayout {
            Layout.fillWidth: true
            spacing: theme.spaceMd

            Rectangle {
                Layout.alignment: Qt.AlignTop
                width: 40
                height: 40
                radius: 20
                color: theme.warningSoft

                AppIcon {
                    anchors.centerIn: parent
                    name: "alert-circle"
                    size: 22
                    color: theme.warning
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2

                Label {
                    Layout.fillWidth: true
                    //: Headline when a flash session was cancelled
                    text: qsTr("Flashing cancelled")
                    color: theme.textPrimary
                    font.pixelSize: theme.fontSection
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                    lineHeight: 1.15
                }

                Label {
                    Layout.fillWidth: true
                    visible: root.contextLine.length > 0
                    text: root.contextLine
                    color: theme.textSecondary
                    font.pixelSize: theme.fontSmall
                    elide: Text.ElideMiddle
                    maximumLineCount: 1
                }
            }
        }

        Label {
            Layout.fillWidth: true
            text: qsTr("The transfer stopped before it completed. The target may contain partial data.")
            color: theme.textSecondary
            font.pixelSize: theme.fontSmall
            wrapMode: Text.Wrap
            lineHeight: 1.3
        }

        AppButton {
            Layout.fillWidth: true
            icon: "refresh"
            text: qsTr("Retry")
            tooltip: qsTr("Start another flash session")
            onClicked: app.startFlash()
        }

        AppButton {
            Layout.fillWidth: true
            variant: "secondary"
            icon: "history"
            text: qsTr("View history")
            onClicked: root.navigateRequested("history")
        }
    }

    // Log section
    ColumnLayout {
        Layout.fillWidth: true
        visible: root.showLog
        spacing: theme.spaceSm

        RowLayout {
            Layout.fillWidth: true
            spacing: theme.spaceXs

            AppButton {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                horizontalPadding: theme.spaceSm
                variant: "ghost"
                icon: root.logExpanded ? "chevron-up" : "chevron-down"
                //: Toggle the session log console
                text: root.logExpanded ? qsTr("Hide log") : qsTr("Show log")
                tooltip: root.logExpanded ? qsTr("Hide the session log") : qsTr("Show the session log")
                onClicked: root.logExpanded = !root.logExpanded
            }

            AppButton {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                horizontalPadding: theme.spaceSm
                variant: "ghost"
                icon: "copy"
                //: Copy the session log to the clipboard
                text: qsTr("Copy log")
                tooltip: qsTr("Copy the full session log")
                onClicked: app.copyLog()
            }
        }

        LogConsole {
            Layout.fillWidth: true
            visible: root.logExpanded
            viewHeight: 200
        }
    }
}
