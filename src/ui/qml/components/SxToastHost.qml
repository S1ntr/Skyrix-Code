import QtQuick
import Skyrix

// Stack of toasts in bottom-right corner. Call show(text, kind) where kind is
// "info" | "success" | "warning" | "danger". notify(...) is a notice that stays until it is
// answered: a title, a line, an action button and "Later". Every toast and notice also goes
// into `history` (newest first, this run only) for the status bar's notification centre.
Item {
    id: root
    property int maxToasts: 4
    property int maxHistory: 100
    // Newest first: title, text, kind, time (ms), actionText, actionId, pending (action not answered).
    readonly property alias history: history
    // Shown since the centre was last open; the bell's dot.
    property int unread: 0
    // While the centre is open, new ones go only into it, not into the corner.
    property bool centerOpen: false
    onCenterOpenChanged: if (centerOpen) { unread = 0; toasts.clear() }
    // A notice's button (actionTriggered) or its "Later"/close (actionDismissed), by its id.
    signal actionTriggered(string id)
    signal actionDismissed(string id)

    function record(title, text, kind, actionText, actionId) {
        if (actionId.length > 0) // a repeated notice replaces its older entry
            for (let i = 0; i < history.count; ++i)
                if (history.get(i).actionId === actionId) history.remove(i--)
        history.insert(0, { title: title, text: text, kind: kind, time: Date.now(),
                            actionText: actionText, actionId: actionId, pending: actionId.length > 0 })
        while (history.count > maxHistory) history.remove(history.count - 1)
        if (!centerOpen) ++unread
    }
    function settle(actionId) {
        for (let i = 0; i < history.count; ++i)
            if (history.get(i).actionId === actionId) history.setProperty(i, "pending", false)
    }
    // From the centre: the notice's button or its dismissal, as if answered in the corner.
    function answer(actionId, triggered) {
        for (let i = 0; i < toasts.count; ++i)
            if (toasts.get(i).actionId === actionId) toasts.remove(i--)
        settle(actionId)
        triggered ? actionTriggered(actionId) : actionDismissed(actionId)
    }
    function removeAt(i) {
        const e = history.get(i)
        if (e.pending) answer(e.actionId, false)
        history.remove(i)
    }
    function clearHistory() {
        for (let i = 0; i < history.count; ++i)
            if (history.get(i).pending) answer(history.get(i).actionId, false)
        history.clear()
        unread = 0
    }

    function show(text, kind, timeoutMs) {
        record("", text, kind || "info", "", "")
        if (centerOpen) return
        if (toasts.count >= maxToasts)
            toasts.remove(0)
        toasts.append({ title: "", text: text, kind: kind || "info", timeout: timeoutMs || 4000,
                        actionText: "", actionId: "" })
    }
    function notify(title, text, actionText, actionId) {
        for (let i = 0; i < toasts.count; ++i)
            if (toasts.get(i).actionId === actionId) toasts.remove(i--) // one notice per id
        record(title, text, "info", actionText, actionId)
        if (centerOpen) return
        if (toasts.count >= maxToasts)
            toasts.remove(0)
        toasts.append({ title: title, text: text, kind: "info", timeout: 0,
                        actionText: actionText, actionId: actionId })
    }

    ListModel { id: toasts }
    ListModel { id: history }

    Column {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.spaceLg
        spacing: Theme.spaceSm

        Repeater {
            model: toasts
            delegate: Rectangle {
                id: toast
                required property int index
                required property string title
                required property string text
                required property string kind
                required property int timeout
                required property string actionText
                required property string actionId
                function close(answered) {
                    // Signal first: removing the toast destroys this delegate and its scope.
                    const id = toast.actionId, i = toast.index
                    if (id.length > 0) { root.settle(id); answered ? root.actionTriggered(id) : root.actionDismissed(id) }
                    toasts.remove(i)
                }

                readonly property color kindColor: kind === "success" ? Theme.success
                                                 : kind === "warning" ? Theme.warning
                                                 : kind === "danger" ? Theme.danger : Theme.info
                width: Math.min(360, root.width - 2 * Theme.spaceLg)
                height: body.implicitHeight + 2 * Theme.spaceMd
                radius: Theme.radiusLg
                color: Theme.bgElevated
                border.width: 1
                border.color: Theme.borderStrong
                opacity: 0
                Component.onCompleted: opacity = 1
                Behavior on opacity { NumberAnimation { duration: Theme.motionNormal } }

                Rectangle {
                    width: 3
                    radius: 2
                    color: toast.kindColor
                    anchors { left: parent.left; top: parent.top; bottom: parent.bottom; margins: Theme.spaceSm }
                }
                Column {
                    id: body
                    spacing: Theme.spaceXs
                    anchors { left: parent.left; right: closeBtn.left; verticalCenter: parent.verticalCenter
                              leftMargin: Theme.spaceLg; rightMargin: Theme.spaceSm }
                    SxLabel {
                        visible: toast.title.length > 0
                        width: parent.width
                        text: toast.title
                        font.weight: Theme.fontWeightSemibold
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                    SxLabel {
                        width: parent.width
                        text: toast.text
                        secondary: toast.title.length > 0
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                    Row {
                        visible: toast.actionText.length > 0
                        topPadding: Theme.spaceSm
                        spacing: Theme.spaceSm
                        SxButton { text: toast.actionText; variant: "primary"; onClicked: toast.close(true) }
                        SxButton { text: qsTr("Later"); variant: "ghost"; onClicked: toast.close(false) }
                    }
                }
                SxIconButton {
                    id: closeBtn
                    iconName: "x"
                    size: Theme.sizeControlSm
                    iconSize: Theme.sizeIconSm
                    anchors { right: parent.right; rightMargin: Theme.spaceSm }
                    // A notice keeps it in the corner, beside its title.
                    y: toast.title.length > 0 ? Theme.spaceSm : Math.round((parent.height - height) / 2)
                    onClicked: toast.close(false)
                }
                Timer {
                    interval: toast.timeout
                    running: toast.timeout > 0
                    onTriggered: if (toast.index >= 0 && toast.index < toasts.count) toasts.remove(toast.index)
                }
            }
        }
    }
}
