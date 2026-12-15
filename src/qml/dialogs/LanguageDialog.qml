// SPDX-License-Identifier: MIT
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components"

// Searchable language picker. Selection applies immediately and keeps the
// dialog open so several languages can be previewed.
AppDialog {
    id: root

    Formatters { id: fmt }

    property string query: ""
    property int highlightedIndex: 0

    readonly property var filtered: {
        var all = app ? (app.languages || []) : []
        var term = root.query.trim().toLowerCase()
        if (term.length === 0)
            return all
        var scored = []
        for (var i = 0; i < all.length; ++i) {
            var item = all[i]
            var nativeName = item.nativeName ? String(item.nativeName).toLowerCase() : ""
            var englishName = item.englishName ? String(item.englishName).toLowerCase() : ""
            var code = item.code ? String(item.code).toLowerCase() : ""
            var score = -1
            if (code === term || nativeName === term || englishName === term)
                score = 0
            else if (code.indexOf(term) === 0 || nativeName.indexOf(term) === 0 || englishName.indexOf(term) === 0)
                score = 1
            else if (nativeName.indexOf(term) !== -1 || englishName.indexOf(term) !== -1 || code.indexOf(term) !== -1)
                score = 2
            if (score >= 0)
                scored.push({ item: item, score: score, order: i })
        }
        // Exact matches first, then prefix matches, then substring matches.
        scored.sort(function(a, b) {
            return a.score !== b.score ? a.score - b.score : a.order - b.order
        })
        var result = []
        for (var j = 0; j < scored.length; ++j)
            result.push(scored[j].item)
        return result
    }

    function indexOfCode(code) {
        var list = root.filtered
        for (var i = 0; i < list.length; ++i) {
            if (String(list[i].code) === String(code))
                return i
        }
        return 0
    }

    function selectLanguage(code) {
        if (code === undefined || code === null || String(code).length === 0)
            return
        var value = String(code)
        app.language = value
        root.highlightedIndex = root.indexOfCode(value)
        announcer.announce(fmt.templateLanguageChanged.arg(fmt.languageNativeName(value)))
    }

    function moveHighlight(delta) {
        var count = root.filtered.length
        if (count === 0)
            return
        root.highlightedIndex = Math.max(0, Math.min(count - 1, root.highlightedIndex + delta))
        langList.positionViewAtIndex(root.highlightedIndex, ListView.Contain)
    }

    function commitHighlighted() {
        var count = root.filtered.length
        if (count === 0)
            return
        var index = Math.max(0, Math.min(count - 1, root.highlightedIndex))
        root.selectLanguage(root.filtered[index].code)
    }

    preferredWidth: 520
    preferredHeight: 620
    //: Language picker dialog title
    title: qsTr("Language")
    subtitle: qsTr("Select the interface language. Changes apply immediately.")
    initialFocusItem: searchField

    onAboutToShow: {
        root.query = ""
        searchField.text = ""
        root.highlightedIndex = Math.max(0, root.indexOfCode(app.language))
    }

    onQueryChanged: {
        root.highlightedIndex = root.indexOfCode(app.language)
        Qt.callLater(function() {
            langList.positionViewAtIndex(root.highlightedIndex, ListView.Contain)
        })
    }

    onShown: {
        Qt.callLater(function() {
            langList.positionViewAtIndex(root.highlightedIndex, ListView.Contain)
        })
    }

    // Screen-reader live announcement for language changes.
    Item {
        id: announcer
        visible: false
        function announce(message) {
            Accessible.announce(message)
        }
    }

    AppTextField {
        id: searchField
        Layout.fillWidth: true
        leadingIcon: "search"
        clearButton: true
        //: Search field placeholder in the language picker
        placeholderText: qsTr("Search languages")
        accessibleName: qsTr("Search languages")
        onTextChanged: {
            if (text !== root.query)
                root.query = text
        }
        onAccepted: root.commitHighlighted()
        Keys.onPressed: (event) => {
            if (event.key === Qt.Key_Down) {
                event.accepted = true
                root.moveHighlight(1)
            } else if (event.key === Qt.Key_Up) {
                event.accepted = true
                root.moveHighlight(-1)
            }
        }
    }

    ListView {
        id: langList
        Layout.fillWidth: true
        Layout.fillHeight: true
        visible: root.filtered.length > 0
        clip: true
        model: root.filtered
        spacing: 2
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: AppScrollBar {}

        delegate: Item {
            id: languageDelegate
            required property var modelData
            required property int index

            readonly property string code: modelData && modelData.code !== undefined ? String(modelData.code) : ""
            readonly property string nativeName: modelData && modelData.nativeName !== undefined ? String(modelData.nativeName) : ""
            readonly property string englishName: modelData && modelData.englishName !== undefined ? String(modelData.englishName) : ""
            readonly property bool selected: app.language === code
            readonly property bool highlighted: root.highlightedIndex === index
            readonly property alias hovered: rowHover.hovered

            width: ListView.view ? ListView.view.width : 0
            implicitHeight: Math.max(theme.touchTarget + 8, 54)
            activeFocusOnTab: true

            Accessible.role: Accessible.RadioButton
            Accessible.name: nativeName
            Accessible.description: englishName + " · " + code
            Accessible.checkable: true
            Accessible.checked: selected
            Accessible.focusable: true
            Accessible.focused: activeFocus
            Accessible.onPressAction: root.selectLanguage(code)

            onActiveFocusChanged: {
                if (activeFocus) {
                    root.highlightedIndex = languageDelegate.index
                    langList.positionViewAtIndex(languageDelegate.index, ListView.Contain)
                }
            }

            HoverHandler {
                id: rowHover
                cursorShape: Qt.PointingHandCursor
            }

            TapHandler {
                onTapped: {
                    languageDelegate.forceActiveFocus()
                    root.selectLanguage(languageDelegate.code)
                }
            }

            Keys.onPressed: (event) => {
                if (event.key === Qt.Key_Down) {
                    event.accepted = true
                    var next = langList.itemAtIndex(Math.min(root.filtered.length - 1, languageDelegate.index + 1))
                    if (next)
                        next.forceActiveFocus()
                } else if (event.key === Qt.Key_Up) {
                    event.accepted = true
                    var previous = langList.itemAtIndex(Math.max(0, languageDelegate.index - 1))
                    if (previous)
                        previous.forceActiveFocus()
                } else if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                    event.accepted = true
                    root.selectLanguage(languageDelegate.code)
                }
            }

            Rectangle {
                anchors.fill: parent
                radius: theme.radiusMd
                color: languageDelegate.selected ? theme.accentSoft
                     : (languageDelegate.highlighted || languageDelegate.hovered) ? theme.surfaceHover
                     : "transparent"
                border.width: languageDelegate.selected ? 1 : 0
                border.color: languageDelegate.selected ? theme.accent : "transparent"

                Behavior on color {
                    ColorAnimation { duration: theme.motionFast }
                }
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: theme.spaceMd
                anchors.rightMargin: theme.spaceMd
                spacing: theme.spaceMd

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignVCenter
                    spacing: 1

                    Label {
                        Layout.fillWidth: true
                        text: languageDelegate.nativeName
                        color: languageDelegate.selected ? theme.accentText : theme.textPrimary
                        font.pixelSize: theme.fontBody
                        font.weight: languageDelegate.selected ? Font.DemiBold : Font.Medium
                        elide: Text.ElideRight
                        maximumLineCount: 1
                    }

                    Label {
                        Layout.fillWidth: true
                        text: languageDelegate.englishName + " · " + languageDelegate.code
                        color: theme.textSecondary
                        font.pixelSize: theme.fontCaption
                        elide: Text.ElideRight
                        maximumLineCount: 1
                    }
                }

                AppIcon {
                    visible: languageDelegate.selected
                    name: "check"
                    size: 18
                    color: theme.accentText
                }
            }

            Rectangle {
                anchors.fill: parent
                radius: theme.radiusMd
                color: "transparent"
                border.width: 2
                border.color: theme.focusRing
                visible: languageDelegate.activeFocus
            }
        }
    }

    Item {
        Layout.fillWidth: true
        Layout.fillHeight: true
        visible: root.filtered.length === 0

        ColumnLayout {
            anchors.centerIn: parent
            width: Math.min(parent.width, 280)
            spacing: theme.spaceSm

            AppIcon {
                Layout.alignment: Qt.AlignHCenter
                name: "search"
                size: 24
                color: theme.textMuted
            }

            Label {
                Layout.fillWidth: true
                //: Empty search result in the language picker
                text: qsTr("No languages found")
                color: theme.textPrimary
                font.pixelSize: theme.fontBody
                font.weight: Font.Medium
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
            }

            Label {
                Layout.fillWidth: true
                text: qsTr("Try a language name or code, such as German or de.")
                color: theme.textSecondary
                font.pixelSize: theme.fontSmall
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
            }

            AppButton {
                Layout.alignment: Qt.AlignHCenter
                variant: "secondary"
                //: Clear the language search query
                text: qsTr("Clear search")
                onClicked: {
                    searchField.text = ""
                    searchField.forceActiveFocus()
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
            Layout.fillWidth: root.compact
            variant: "secondary"
            text: qsTr("Close")
            onClicked: root.close()
        }
    }
}
