import QtQuick
import Skyrix

// Stack of toasts in bottom-right corner. Call show(text, kind) where kind is
// "info" | "success" | "warning" | "danger".
Item {
    id: root
    property int maxToasts: 4

    function show(text, kind, timeoutMs) {
        if (toasts.count >= maxToasts)
            toasts.remove(0)
        toasts.append({ text: text, kind: kind || "info", timeout: timeoutMs || 4000 })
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
                required property string text
                required property string kind
                required property int timeout

                readonly property color kindColor: kind === "success" ? Theme.success
                                                 : kind === "warning" ? Theme.warning
                                                 : kind === "danger" ? Theme.danger : Theme.info
                width: Math.min(360, root.width - 2 * Theme.spaceLg)
                height: msg.implicitHeight + 2 * Theme.spaceMd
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
                SxLabel {
                    id: msg
                    text: toast.text
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    anchors { left: parent.left; right: closeBtn.left; verticalCenter: parent.verticalCenter
                              leftMargin: Theme.spaceLg; rightMargin: Theme.spaceSm }
                }
                SxIconButton {
                    id: closeBtn
                    iconName: "x"
                    size: Theme.sizeControlSm
                    iconSize: Theme.sizeIconSm
                    anchors { right: parent.right; verticalCenter: parent.verticalCenter; rightMargin: Theme.spaceSm }
                    onClicked: toasts.remove(toast.index)
                }
                Timer {
                    interval: toast.timeout
                    running: true
                    onTriggered: if (toast.index >= 0 && toast.index < toasts.count) toasts.remove(toast.index)
                }
            }
        }
    }
}
