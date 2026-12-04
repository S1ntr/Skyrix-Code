import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Side panel → Browser: one page with back, forward, reload and an address field.
// Typing "localhost:5173" opens the dev server; words with spaces search the web.
Item {
    id: root
    readonly property bool available: typeof skyrixHasWebEngine !== "undefined" && skyrixHasWebEngine
    readonly property var view: pageLoader.item
    property string pendingUrl: ""

    function urlFor(text) {
        const t = text.trim()
        if (t.length === 0) return ""
        if (/^[a-z][a-z0-9+.-]*:/i.test(t) && !/^localhost:\d/i.test(t)) return t
        if (/\s/.test(t) || (!/[.:]/.test(t) && t !== "localhost"))
            return "https://duckduckgo.com/?q=" + encodeURIComponent(t)
        return (/^(localhost|127\.|\[::1\])/i.test(t) ? "http://" : "https://") + t
    }
    function navigate(text) {
        const u = urlFor(text)
        if (u.length === 0 || !available) return
        if (view) view.url = u
        else { pendingUrl = u; pageLoader.active = true }
    }

    // The address follows the page unless the user is typing in it.
    Connections {
        target: root.view
        function onUrlChanged() {
            if (address.activeFocus) return
            address.text = root.view.url.toString()
            address.cursorPosition = 0 // the start of an address says more than its end
        }
    }

    // Dev hook (--open panel:browser): a local page.
    Connections {
        target: Workspace
        function onDevOpen(what) {
            if (what !== "browser" || !root.available) return
            root.pendingUrl = "data:text/html,<body style='font-family:sans-serif;background:%23fafafa'><h1>Dev server</h1><p>Hello from localhost.</p></body>"
            pageLoader.active = true
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.sizeControlMd + Theme.spaceSm
            Layout.leftMargin: Theme.spaceXs
            Layout.rightMargin: Theme.spaceSm
            spacing: 2
            enabled: root.available
            SxIconButton {
                iconName: "chevron-right"; rotation: 180
                size: Theme.sizeControlSm + 2; iconSize: Theme.sizeIconSm
                tooltip: qsTr("Back")
                enabled: root.view !== null && root.view.canGoBack
                opacity: enabled ? 1 : 0.4
                onClicked: root.view.goBack()
            }
            SxIconButton {
                iconName: "chevron-right"
                size: Theme.sizeControlSm + 2; iconSize: Theme.sizeIconSm
                tooltip: qsTr("Forward")
                enabled: root.view !== null && root.view.canGoForward
                opacity: enabled ? 1 : 0.4
                onClicked: root.view.goForward()
            }
            SxIconButton {
                iconName: root.view && root.view.loading ? "x" : "refresh"
                size: Theme.sizeControlSm + 2; iconSize: Theme.sizeIconSm
                tooltip: root.view && root.view.loading ? qsTr("Stop") : qsTr("Reload")
                enabled: root.view !== null
                opacity: enabled ? 1 : 0.4
                onClicked: root.view.loading ? root.view.stop() : root.view.reload()
            }
            SxTextField {
                id: address
                Layout.fillWidth: true
                implicitHeight: Theme.sizeControlSm + 2
                placeholderText: qsTr("Address or search")
                font.pixelSize: Theme.fontSizeSm
                selectByMouse: true
                onAccepted: { root.navigate(text); focus = false }
            }
        }
        // Page load progress: the signal line.
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            Rectangle { anchors.fill: parent; color: Theme.border }
            SxSignalLine {
                visible: root.view !== null && root.view.loading
                width: parent.width * (root.view ? Math.max(0.08, root.view.loadProgress / 100) : 0)
                height: 2
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Loader {
                id: pageLoader
                anchors.fill: parent
                active: false
                source: root.available ? "WebView.qml" : ""
                onLoaded: if (root.pendingUrl.length > 0) item.url = root.pendingUrl
            }
            Column {
                anchors.centerIn: parent
                visible: !pageLoader.active
                width: Math.min(parent.width - 2 * Theme.spaceXl, 280)
                spacing: Theme.spaceSm
                SxIcon { anchors.horizontalCenter: parent.horizontalCenter; name: "globe"; size: 20; color: Theme.textMuted }
                SxLabel { horizontalAlignment: Text.AlignHCenter;
                    width: parent.width
                    topPadding: Theme.spaceXs
                    font.weight: Theme.fontWeightMedium
                    text: root.available ? qsTr("No page open") : qsTr("This build has no browser")
                }
            }
        }
    }
}
