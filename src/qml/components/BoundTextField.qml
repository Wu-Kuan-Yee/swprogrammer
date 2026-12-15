// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

// Text field bound to an external value: edits are committed when editing
// finishes, and external changes are reflected while the field is not focused.
AppTextField {
    id: root

    property string boundText: ""

    signal committed(string value)

    text: boundText

    onBoundTextChanged: {
        if (!activeFocus && text !== boundText)
            text = boundText
    }

    onEditingFinished: {
        if (text !== boundText) {
            root.committed(text)
            // The controller may reject invalid values silently; fall back to
            // the stored value so the field never shows stale text.
            if (text !== boundText)
                text = boundText
        }
    }
}
