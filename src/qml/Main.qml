// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import "components"
import "pages"
import "dialogs"

ApplicationWindow {
    id: window

    width: 1180
    height: 760
    minimumWidth: 320
    minimumHeight: 480
    visible: true
    title: "SWProgrammer"
    color: theme.bg

    Formatters { id: fmt }

    // ---------------------------------------------------------------------
    // Navigation state and helpers used by the shell and the capture tool
    // ---------------------------------------------------------------------
    property string currentPage: "flash"
    readonly property bool compactMode: width < 720
    readonly property bool mediumMode: width >= 720 && width < 1060
    readonly property bool wideMode: width >= 1060

    readonly property int languageRevision: app ? app.languageRevision : 0
    readonly property var navItems: {
        void languageRevision
        return [
            //: Navigation item and page title for writing firmware to a target (verb)
            { page: "flash", label: qsTr("Flash"), icon: "bolt", shortcut: "1" },
            //: Navigation item and page title for detected targets
            { page: "devices", label: qsTr("Devices"), icon: "chip", shortcut: "2" },
            //: Navigation item and page title for saved flash sessions
            { page: "history", label: qsTr("History"), icon: "history", shortcut: "3" },
            //: Navigation item and page title for preferences
            { page: "settings", label: qsTr("Settings"), icon: "sliders", shortcut: "4" }
        ]
    }
    readonly property string pageTitle: {
        void languageRevision
        switch (currentPage) {
        case "devices":
            //: Page title shown in the compact top bar
            return qsTr("Devices")
        case "history":
            //: Page title shown in the compact top bar
            return qsTr("History")
        case "settings":
            //: Page title shown in the compact top bar
            return qsTr("Settings")
        default:
            //: Page title shown in the compact top bar
            return qsTr("Flash")
        }
    }
    readonly property bool anyDialogOpen: languageDialog.opened
                                           || shortcutsDialog.opened
                                           || historyPage.anyDialogOpen
                                           || settingsPage.anyDialogOpen
                                           || firmwareDialog.visible

    function navigate(page) {
        var target = String(page === undefined || page === null ? "" : page).toLowerCase()
        if (target === "flash" || target === "devices" || target === "history" || target === "settings")
            currentPage = target
    }

    function openFirmwareDialog() {
        if (window.anyDialogOpen)
            return
        firmwareDialog.open()
    }

    function openLanguageDialog() {
        window.closeDialogs()
        languageDialog.open()
    }

    function openShortcutsDialog() {
        window.closeDialogs()
        shortcutsDialog.open()
    }

    function openHistoryDetail(entry) {
        window.closeDialogs()
        historyPage.openEntry(entry && typeof entry === "object" ? entry : ({}))
    }

    function closeDialogs() {
        languageDialog.close()
        shortcutsDialog.close()
        historyPage.closeDialogs()
        settingsPage.closeDialogs()
        if (firmwareDialog.visible)
            firmwareDialog.close()
    }

    function modShortcut(key) {
        return app.isMac ? "Meta+" + key : "Ctrl+" + key
    }

    // ---------------------------------------------------------------------
    // Shell
    // ---------------------------------------------------------------------
    Item {
        id: shell
        anchors.fill: parent

        // Sidebar (expanded) / icon rail (medium)
        Rectangle {
            id: sideNav
            visible: !window.compactMode
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: window.wideMode ? 224 : 68
            color: theme.surface

            Rectangle {
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                width: 1
                color: theme.border
            }

            ColumnLayout {
                anchors.fill: parent
                spacing: 0

                Item {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 64

                    RowLayout {
                        visible: window.wideMode
                        anchors.fill: parent
                        anchors.leftMargin: 20
                        anchors.rightMargin: 16
                        spacing: theme.spaceSm

                        BrandMark { size: 26 }

                        Label {
                            Layout.fillWidth: true
                            text: "SWProgrammer"
                            color: theme.textPrimary
                            font.pixelSize: theme.fontSection
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                    }

                    BrandMark {
                        visible: !window.wideMode
                        anchors.centerIn: parent
                        size: 26
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: theme.spaceSm
                    spacing: 4

                    Repeater {
                        model: window.navItems

                        delegate: NavItem {
                            required property var modelData
                            Layout.fillWidth: true
                            label: modelData.label
                            icon: modelData.icon
                            showLabel: window.wideMode
                            selected: window.currentPage === modelData.page
                            shortcutHint: fmt.shortcutLabel(modelData.shortcut)
                            onActivated: window.navigate(modelData.page)
                        }
                    }
                }

                Item { Layout.fillHeight: true }

                ThemeToggle {
                    Layout.fillWidth: window.wideMode
                    Layout.alignment: window.wideMode ? Qt.AlignLeft : Qt.AlignHCenter
                    showLabel: window.wideMode
                }

                Label {
                    visible: window.wideMode
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: theme.spaceSm
                    Layout.bottomMargin: theme.spaceMd
                    text: qsTr("Version %1").arg(app.appVersion)
                    color: theme.textMuted
                    font.pixelSize: theme.fontCaption
                }

                Item {
                    visible: !window.wideMode
                    Layout.preferredHeight: theme.spaceSm
                }
            }
        }

        // Compact top bar
        Rectangle {
            id: topBar
            visible: window.compactMode
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: 56
            color: theme.surface

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: theme.border
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 8
                spacing: theme.spaceSm

                BrandMark { size: 24 }

                Label {
                    Layout.fillWidth: true
                    text: window.pageTitle
                    color: theme.textPrimary
                    font.pixelSize: theme.fontSection
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                    Accessible.role: Accessible.Heading
                }

                IconButton {
                    visible: window.currentPage === "devices"
                    icon: "refresh"
                    loading: app.scanning
                    accessibleName: qsTr("Rescan targets")
                    tooltip: qsTr("Rescan for targets (%1)").arg(fmt.shortcutLabel("R"))
                    onClicked: app.scanDevices()
                }

                IconButton {
                    visible: window.currentPage === "history"
                    icon: "trash"
                    danger: true
                    enabled: app.historyCount > 0
                    accessibleName: qsTr("Clear history")
                    tooltip: qsTr("Clear session history")
                    onClicked: historyPage.requestClear()
                }

                ThemeToggle {
                    showLabel: false
                }
            }
        }

        // Page host
        Item {
            id: contentHost
            anchors.left: window.compactMode ? parent.left : sideNav.right
            anchors.right: parent.right
            anchors.top: window.compactMode ? topBar.bottom : parent.top
            anchors.bottom: window.compactMode ? bottomNav.top : parent.bottom
            clip: true

            FlashPage {
                id: flashPage
                anchors.fill: parent
                visible: window.currentPage === "flash"
                onNavigateRequested: (target) => window.navigate(target)
                onBrowseFirmwareRequested: window.openFirmwareDialog()
            }

            DevicesPage {
                id: devicesPage
                anchors.fill: parent
                visible: window.currentPage === "devices"
                onNavigateRequested: (target) => window.navigate(target)
            }

            HistoryPage {
                id: historyPage
                anchors.fill: parent
                visible: window.currentPage === "history"
                onNavigateRequested: (target) => window.navigate(target)
            }

            SettingsPage {
                id: settingsPage
                anchors.fill: parent
                visible: window.currentPage === "settings"
                onLanguageDialogRequested: window.openLanguageDialog()
                onShortcutsDialogRequested: window.openShortcutsDialog()
            }
        }

        // Compact bottom navigation
        Rectangle {
            id: bottomNav
            visible: window.compactMode
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 64
            color: theme.surface

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                height: 1
                color: theme.border
            }

            Row {
                anchors.fill: parent

                Repeater {
                    model: window.navItems

                    delegate: NavItem {
                        required property var modelData
                        width: bottomNav.width / 4
                        height: bottomNav.height
                        stacked: true
                        label: modelData.label
                        icon: modelData.icon
                        selected: window.currentPage === modelData.page
                        shortcutHint: fmt.shortcutLabel(modelData.shortcut)
                        onActivated: window.navigate(modelData.page)
                    }
                }
            }
        }

        // Drag-and-drop target for the whole window
        DropArea {
            id: dropArea
            anchors.fill: parent
            z: 80
            keys: ["text/uri-list"]

            onDropped: (drop) => {
                if (window.anyDialogOpen || app.flashState === "running")
                    return
                if (!drop.hasUrls || !drop.urls || drop.urls.length === 0)
                    return
                for (var i = 0; i < drop.urls.length; ++i) {
                    var url = drop.urls[i]
                    if (!url)
                        continue
                    var text = String(url)
                    if (text.indexOf("file:") === 0) {
                        app.loadFirmwareFromUrl(url)
                        window.navigate("flash")
                        return
                    }
                }
            }
        }

        Item {
            id: dropOverlay
            anchors.fill: parent
            z: 85
            visible: dropArea.containsDrag && !window.anyDialogOpen && app.flashState !== "running"
            Accessible.role: Accessible.AlertMessage
            Accessible.name: qsTr("Drop firmware image to load")

            Rectangle {
                anchors.fill: parent
                color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.10)
            }

            Rectangle {
                anchors.centerIn: parent
                width: Math.min(parent.width - 48, 380)
                height: dropColumn.implicitHeight + 56
                radius: theme.radiusLg
                color: theme.surface
                border.width: 2
                border.color: theme.accent

                Column {
                    id: dropColumn
                    anchors.centerIn: parent
                    width: parent.width - 48
                    spacing: theme.spaceSm

                    Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: 44
                        height: 44
                        radius: 22
                        color: theme.accentSoft

                        AppIcon {
                            anchors.centerIn: parent
                            name: "upload"
                            size: 22
                            color: theme.accentText
                        }
                    }

                    Label {
                        width: parent.width
                        //: Overlay shown while dragging a firmware file over the window
                        text: qsTr("Drop firmware image to load")
                        color: theme.textPrimary
                        font.pixelSize: theme.fontSection
                        font.weight: Font.DemiBold
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                    }

                    Label {
                        width: parent.width
                        //: Supported firmware file formats; keep format names unchanged
                        text: qsTr("BIN, HEX, SREC, UF2, and ELF images are supported.")
                        color: theme.textSecondary
                        font.pixelSize: theme.fontSmall
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        lineHeight: 1.25
                    }
                }
            }
        }

        Toast {
            id: toast
            z: 90
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: window.compactMode ? 78 : 24
            maximumWidth: Math.min(440, window.width - 32)
        }
    }

    // ---------------------------------------------------------------------
    // Dialogs
    // ---------------------------------------------------------------------
    LanguageDialog {
        id: languageDialog
    }

    ShortcutsDialog {
        id: shortcutsDialog
    }

    FileDialog {
        id: firmwareDialog
        //: Native file dialog title
        title: qsTr("Open firmware image")
        nameFilters: [
            //: File dialog filter. Keep the extension patterns (*.bin ...) unchanged.
            qsTr("Firmware images (*.bin *.hex *.ihex *.ihx *.srec *.s19 *.s28 *.s37 *.uf2 *.elf *.axf *.out)"),
            //: File dialog filter. Keep (*) unchanged.
            qsTr("All files (*)")
        ]

        onAccepted: {
            if (String(selectedFile).length > 0) {
                app.loadFirmwareFromUrl(selectedFile)
                window.navigate("flash")
            }
        }
    }

    // ---------------------------------------------------------------------
    // Global shortcuts
    // ---------------------------------------------------------------------
    Shortcut {
        sequence: window.modShortcut("O")
        enabled: !window.anyDialogOpen
        onActivated: window.openFirmwareDialog()
    }

    Shortcut {
        sequence: window.modShortcut("R")
        enabled: !window.anyDialogOpen
        onActivated: app.scanDevices()
    }

    Shortcut {
        sequence: window.modShortcut("Return")
        enabled: window.currentPage === "flash" && !window.anyDialogOpen && app.flashState !== "running"
        onActivated: app.startFlash()
    }

    Shortcut {
        sequence: window.modShortcut("Enter")
        enabled: window.currentPage === "flash" && !window.anyDialogOpen && app.flashState !== "running"
        onActivated: app.startFlash()
    }

    Shortcut {
        sequence: "Esc"
        enabled: app.flashState === "running" && window.currentPage === "flash" && !window.anyDialogOpen
        onActivated: app.cancelFlash()
    }

    Shortcut {
        sequence: window.modShortcut("1")
        enabled: !window.anyDialogOpen
        onActivated: window.navigate("flash")
    }

    Shortcut {
        sequence: window.modShortcut("2")
        enabled: !window.anyDialogOpen
        onActivated: window.navigate("devices")
    }

    Shortcut {
        sequence: window.modShortcut("3")
        enabled: !window.anyDialogOpen
        onActivated: window.navigate("history")
    }

    Shortcut {
        sequence: window.modShortcut("4")
        enabled: !window.anyDialogOpen
        onActivated: window.navigate("settings")
    }

    Shortcut {
        sequence: window.modShortcut(",")
        enabled: !window.anyDialogOpen
        onActivated: window.navigate("settings")
    }

    Shortcut {
        sequence: "F1"
        enabled: !window.anyDialogOpen
        onActivated: window.openShortcutsDialog()
    }

    // ---------------------------------------------------------------------
    // Toast bridge
    // ---------------------------------------------------------------------
    Connections {
        target: app
        function onToastRequested(message) {
            toast.show(message)
        }
    }

}
