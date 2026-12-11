import QtQuick
import QtQuick.Templates as T
import Skyrix

// Fenced code block: language label, copy button, highlighted monospace body.
// Long lines wrap at the block's width (between words where they can, else anywhere),
// so nothing is ever hidden past the edge; very tall blocks scroll.
Rectangle {
    id: root
    property string language
    property string code

    readonly property var colors: ({
        text: "" + Theme.synText, keyword: "" + Theme.synKeyword, type: "" + Theme.synType,
        string: "" + Theme.synString, number: "" + Theme.synNumber, comment: "" + Theme.synComment,
        function: "" + Theme.synFunction, punctuation: "" + Theme.synPunct,
        added: "" + Theme.synAdded, removed: "" + Theme.synRemoved
    })
    readonly property string html: Markdown.highlight(code, language, colors)
    property bool copied: false

    implicitHeight: header.height + body.height
    radius: Theme.radiusLg
    color: Theme.codeBg
    border.width: 1
    border.color: Theme.border

    Item {
        id: header
        width: parent.width
        height: 32
        SxLabel {
            x: Theme.spaceMd
            anchors.verticalCenter: parent.verticalCenter
            text: root.language.length > 0 ? Markdown.languageName(root.language) : qsTr("Text")
            muted: true
            font.pixelSize: Theme.fontSizeXs
            font.weight: Theme.fontWeightMedium
        }
        T.AbstractButton {
            id: copyBtn
            anchors.right: parent.right
            anchors.rightMargin: Theme.spaceXs
            anchors.verticalCenter: parent.verticalCenter
            implicitHeight: 24
            implicitWidth: copyRow.implicitWidth + 2 * Theme.spaceSm
            hoverEnabled: true
            onClicked: { Markdown.copy(root.code); root.copied = true; resetTimer.restart() }
            contentItem: Item {
                Row {
                    id: copyRow
                    anchors.centerIn: parent
                    spacing: Theme.spaceXs
                    SxIcon { name: root.copied ? "check" : "copy"; size: 12; color: copyBtn.hovered ? Theme.textPrimary : Theme.textMuted; anchors.verticalCenter: parent.verticalCenter }
                    SxLabel { text: root.copied ? qsTr("Copied") : qsTr("Copy"); font.pixelSize: Theme.fontSizeXs; color: copyBtn.hovered ? Theme.textPrimary : Theme.textMuted }
                }
            }
            background: Rectangle { radius: Theme.radiusSm; color: copyBtn.hovered ? Theme.bgHover : "transparent" }
            Timer { id: resetTimer; interval: 1600; onTriggered: root.copied = false }
        }
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
    }

    Flickable {
        id: body
        y: header.height
        x: 1
        width: parent.width - 2
        height: Math.min(text.implicitHeight + 2 * Theme.spaceMd, 560)
        contentWidth: width
        contentHeight: text.implicitHeight + 2 * Theme.spaceMd
        flickableDirection: Flickable.VerticalFlick
        interactive: contentHeight > height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        SxNestedWheel { flickable: body }

        TextEdit {
            id: text
            x: Theme.spaceMd
            y: Theme.spaceMd
            width: body.width - 2 * Theme.spaceMd
            textFormat: TextEdit.RichText
            text: root.html
            readOnly: true
            selectByMouse: true
            wrapMode: TextEdit.WrapAtWordBoundaryOrAnywhere
            color: Theme.synText
            selectionColor: Theme.accentMuted
            font.family: Theme.fontMonoResolved
            font.pixelSize: Theme.fontSizeMd - 0.5
        }
    }
}
