import QtQuick
import Skyrix

// Stack of toasts in bottom-right corner. Call show(text, kind) where kind is
// "info" | "success" | "warning" | "danger". notify(...) is a notice that stays until it is
// answered: a title, a line, an action button and "Later".
Item {
    id: root
    property int maxToasts: 4
    // A notice's button (actionTriggered) or its "Later"/close (actionDismissed), by its id.
    signal actionTriggered(string id)
    signal actionDismissed(string id)

    function show(text, kind, timeoutMs) {
        if (toasts.count >= maxToasts)
            toasts.remove(0)
        toasts.append({ title: "", text: text, kind: kind || "info", timeout: timeoutMs || 4000,
                        actionText: "", actionId: "" })
    }
    function notify(title, text, actionText, actionId) {
        for (let i = 0; i < toasts.count; ++i)
            if (toasts.get(i).actionId === actionId) toasts.remove(i--) // one notice per id
        if (toasts.count >= maxToasts)
            toasts.remove(0)
        toasts.append({ title: title, text: text, kind: "info", timeout: 0,
                        actionText: actionText, actionId: actionId })
    }

    ListModel { id: toasts }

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
                    if (id.length > 0) answered ? root.actionTriggered(id) : root.actionDismissed(id)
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
