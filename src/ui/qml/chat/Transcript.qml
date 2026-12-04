import QtQuick
import QtQuick.Layouts
import Skyrix

// Session transcript: user bubbles, assistant Markdown, collapsible thinking,
// tool rows, errors with Retry, notices. Sticks to the bottom while streaming
// unless the user scrolls up.
Flickable {
    id: root
    property var model: null
    property bool running: false
    property string status: ""
    property bool canRetry: false
    signal retryRequested()

    property bool pinned: true
    contentHeight: msgs.implicitHeight + 2 * Theme.spaceXl
    clip: true
    boundsBehavior: Flickable.StopAtBounds

    function scrollToEnd() { contentY = Math.max(0, contentHeight - height) }
    onContentHeightChanged: if (pinned) scrollToEnd()
    onHeightChanged: if (pinned) scrollToEnd()
    onMovementEnded: pinned = atYEnd
    onFlickEnded: pinned = atYEnd
    onModelChanged: { pinned = true; Qt.callLater(scrollToEnd) }

    Column {
        id: msgs
        y: Theme.spaceXl
        x: (root.width - width) / 2
        width: Math.min(root.width - 2 * Theme.spaceXl, Theme.sizeChatMaxWidth)
        spacing: Theme.spaceMd

        Repeater {
            id: rep
            model: root.model
            delegate: Loader {
                required property int index
                required property string kind
                required property string text
                required property bool streaming
                required property string title
                required property string meta
                required property string icon
                readonly property bool isLast: index === rep.count - 1
                width: msgs.width
                sourceComponent: kind === "user" ? userMsg
                               : kind === "assistant" ? agentMsg
                               : kind === "thinking" ? thinkingMsg
                               : kind === "tool" ? toolRow
                               : kind === "error" ? errorBox
                               : noticeRow
            }
        }

        // Live state of the running agent.
        Row {
            visible: root.running
            spacing: Theme.spaceSm
            height: Theme.sizeControlSm
            SxSignalDot { running: parent.visible; anchors.verticalCenter: parent.verticalCenter }
            SxLabel {
                anchors.verticalCenter: parent.verticalCenter
                text: root.status
                secondary: true
            }
        }
    }

    Component {
        id: userMsg
        Item {
            id: u
            readonly property var d: parent
            implicitHeight: bubble.height
            Rectangle {
                id: bubble
                anchors.right: parent.right
                width: Math.min(parent.width * 0.8, txt.implicitWidth + 2 * Theme.spaceLg)
                height: txt.implicitHeight + 2 * Theme.spaceMd
                radius: Theme.radiusLg
                color: Theme.bgSurface
                border.width: 1
                border.color: Theme.border
                SxLabel {
                    id: txt
                    anchors.fill: parent
                    anchors.margins: Theme.spaceMd
                    anchors.leftMargin: Theme.spaceLg
                    anchors.rightMargin: Theme.spaceLg
                    text: u.d ? u.d.text : ""
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    font.pixelSize: Theme.fontSizeLg
                    lineHeight: 1.45
                }
            }
        }
    }

    Component {
        id: agentMsg
        MarkdownView {
            markdown: parent ? parent.text : ""
        }
    }

    Component {
        id: thinkingMsg
        Column {
            id: th
            readonly property var d: parent
            readonly property bool live: d ? d.streaming : false
            readonly property bool hasText: d ? d.text.length > 0 : false
            property bool open: false
            spacing: Theme.spaceXs

            MouseArea {
                width: head.implicitWidth
                height: Theme.sizeControlSm
                enabled: th.hasText
                cursorShape: th.hasText ? Qt.PointingHandCursor : Qt.ArrowCursor
                hoverEnabled: true
                onClicked: th.open = !th.open
                Row {
                    id: head
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.spaceXs
                    SxIcon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: th.hasText ? (th.open ? "chevron-down" : "chevron-right") : "sparkle"
                        size: Theme.sizeIconSm
                        color: parent.parent.containsMouse ? Theme.textSecondary : Theme.textMuted
                    }
                    SxLabel {
                        anchors.verticalCenter: parent.verticalCenter
                        text: th.live ? qsTr("Thinking…") : qsTr("Thought")
                        muted: !parent.parent.containsMouse
                        secondary: parent.parent.containsMouse
                    }
                }
            }
            Item {
                visible: th.open && th.hasText
                width: parent.width
                height: visible ? thinkText.implicitHeight : 0
                Rectangle {
                    x: Theme.sizeIconSm / 2 - 0.5
                    width: 1
                    height: parent.height
                    color: Theme.border
                }
                SxLabel {
                    id: thinkText
                    x: Theme.sizeIconSm + Theme.spaceXs
                    width: parent.width - x
                    text: th.d ? th.d.text : ""
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    muted: true
                    lineHeight: 1.45
                }
            }
        }
    }

    Component {
        id: toolRow
        Rectangle {
            id: t
            readonly property var d: parent
            implicitHeight: 34
            radius: Theme.radiusSm
            color: "transparent"
            border.width: 1
            border.color: Theme.border
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.spaceMd
                anchors.rightMargin: Theme.spaceMd
                spacing: Theme.spaceSm
                SxIcon { name: t.d && t.d.icon ? t.d.icon : "terminal"; size: Theme.sizeIconSm; color: Theme.textMuted }
                SxLabel { text: t.d ? t.d.title : ""; mono: true; font.pixelSize: Theme.fontSizeSm; secondary: true; Layout.fillWidth: true }
                SxLabel { text: t.d ? t.d.meta : ""; mono: true; muted: true; font.pixelSize: Theme.fontSizeSm }
            }
        }
    }

    Component {
        id: errorBox
        Rectangle {
            id: e
            readonly property var d: parent
            readonly property bool canRetry: d ? d.isLast && root.canRetry : false
            implicitHeight: row.implicitHeight + 2 * Theme.spaceMd
            radius: Theme.radiusMd
            color: Qt.rgba(Theme.danger.r, Theme.danger.g, Theme.danger.b, 0.07)
            border.width: 1
            border.color: Qt.rgba(Theme.danger.r, Theme.danger.g, Theme.danger.b, 0.35)
            RowLayout {
                id: row
                anchors.fill: parent
                anchors.margins: Theme.spaceMd
                spacing: Theme.spaceMd
                SxIcon {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 1
                    name: "alert"
                    size: Theme.sizeIconMd
                    color: Theme.danger
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spaceXxs
                    SxLabel {
                        Layout.fillWidth: true
                        text: e.d ? e.d.title : ""
                        font.weight: Theme.fontWeightMedium
                    }
                    MarkdownView {
                        Layout.fillWidth: true
                        markdown: e.d ? e.d.text : ""
                        fontSize: Theme.fontSizeMd
                        textColor: Theme.textSecondary
                    }
                }
                SxButton {
                    Layout.alignment: Qt.AlignTop
                    visible: e.canRetry
                    text: qsTr("Retry")
                    iconName: "refresh"
                    onClicked: root.retryRequested()
                }
            }
        }
    }

    Component {
        id: noticeRow
        Item {
            readonly property var d: parent
            implicitHeight: Theme.sizeControlSm
            SxLabel {
                anchors.verticalCenter: parent.verticalCenter
                text: parent.d ? parent.d.text : ""
                muted: true
                font.pixelSize: Theme.fontSizeSm
            }
        }
    }
}
