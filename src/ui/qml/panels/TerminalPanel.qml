import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Side panel → Terminal: shells in tabs. A shell starts when its tab is first shown
// and keeps running while the panel is hidden or another panel is in front.
Item {
    id: root
    property bool active: false
    readonly property string projectPath: Workspace.currentProject ? Workspace.currentProject.path : ""
    property int current: 0
    property int serial: 0
    readonly property var palette: [
        Theme.termBlack, Theme.termRed, Theme.termGreen, Theme.termYellow,
        Theme.termBlue, Theme.termMagenta, Theme.termCyan, Theme.termWhite,
        Theme.termBrightBlack, Theme.termBrightRed, Theme.termBrightGreen, Theme.termBrightYellow,
        Theme.termBrightBlue, Theme.termBrightMagenta, Theme.termBrightCyan, Theme.termBrightWhite]

    ListModel { id: tabs }

    function newTab() {
        serial += 1
        tabs.append({ number: serial, cwd: projectPath })
        current = tabs.count - 1
    }
    function closeTab(i) {
        tabs.remove(i)
        if (current >= tabs.count) current = tabs.count - 1
    }
    onActiveChanged: if (active && tabs.count === 0) newTab()
    Component.onCompleted: if (active && tabs.count === 0) newTab()
    function focusTerminal() {
        const v = views.itemAt(current)
        if (v) v.forceActiveFocus()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        visible: tabs.count > 0

        // Tab strip
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.sizeControlMd + 2
            Layout.maximumHeight: Theme.sizeControlMd + 2
            Flickable {
                anchors.left: parent.left
                anchors.right: plusButton.left
                height: parent.height
                contentWidth: tabRow.implicitWidth
                flickableDirection: Flickable.HorizontalFlick
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                Row {
                    id: tabRow
                    height: parent.height
                    Repeater {
                        model: tabs
                        delegate: T.AbstractButton {
                            id: tabBtn
                            required property int index
                            required property int number
                            readonly property bool selected: index === root.current
                            readonly property var view: views.itemAt(index)
                            // A program path as the title (conhost style) becomes the program's name.
                            readonly property string label: {
                                const t = view ? view.title : ""
                                if (t.length === 0) return qsTr("Terminal %1").arg(number)
                                return /\.exe$/i.test(t) ? t.replace(/^.*[\\/]/, "").replace(/\.exe$/i, "") : t
                            }
                            height: tabRow.height
                            implicitWidth: Math.min(180, tabContent.implicitWidth + Theme.spaceMd + Theme.spaceXs)
                            hoverEnabled: true
                            onClicked: { root.current = index; root.focusTerminal() }
                            Accessible.name: label
                            contentItem: Item {
                                Row {
                                    id: tabContent
                                    anchors.verticalCenter: parent.verticalCenter
                                    x: Theme.spaceMd
                                    spacing: Theme.spaceXs + 2
                                    SxIcon {
                                        anchors.verticalCenter: parent.verticalCenter
                                        name: "terminal"
                                        size: 12
                                        color: tabBtn.selected ? Theme.textPrimary : Theme.textMuted
                                    }
                                    SxLabel {
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: Math.min(implicitWidth, 110)
                                        text: tabBtn.label
                                        elide: Text.ElideRight
                                        font.pixelSize: Theme.fontSizeSm
                                        color: tabBtn.selected ? Theme.textPrimary : Theme.textSecondary
                                    }
                                    Item {
                                        width: 16; height: 16
                                        anchors.verticalCenter: parent.verticalCenter
                                        T.AbstractButton {
                                            id: closeBtn
                                            anchors.fill: parent
                                            visible: tabBtn.hovered || hovered || tabBtn.selected
                                            hoverEnabled: true
                                            onClicked: root.closeTab(tabBtn.index)
                                            contentItem: SxIcon { name: "x"; size: 12; color: closeBtn.hovered ? Theme.textPrimary : Theme.textMuted }
                                            background: Rectangle { radius: Theme.radiusXs; color: closeBtn.hovered ? Theme.bgHover : "transparent" }
                                            SxToolTip { visible: closeBtn.hovered; text: qsTr("Close") }
                                        }
                                    }
                                }
                            }
                            background: Rectangle {
                                color: tabBtn.selected ? Theme.bgApp : tabBtn.hovered ? Theme.bgHover : Theme.bgSidebar
                                Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.border }
                                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border; visible: !tabBtn.selected }
                            }
                        }
                    }
                }
            }
            // New terminal, at the end of the strip.
            Rectangle {
                id: plusButton
                anchors.right: parent.right
                height: parent.height
                width: Theme.sizeControlMd + 2
                color: Theme.bgSidebar
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
                SxIconButton {
                    anchors.centerIn: parent
                    iconName: "plus"
                    size: Theme.sizeControlSm + 2
                    iconSize: Theme.sizeIconSm
                    tooltip: qsTr("New terminal")
                    onClicked: { root.newTab(); Qt.callLater(root.focusTerminal) }
                }
            }
        }

        // The shells: all alive, one shown.
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Rectangle { anchors.fill: parent; color: Theme.bgApp }
            Repeater {
                id: views
                model: tabs
                delegate: TerminalView {
                    id: term
                    required property int index
                    required property string cwd
                    anchors.fill: parent
                    anchors.margins: Theme.spaceSm
                    anchors.rightMargin: Theme.spaceXs
                    visible: index === root.current
                    active: visible && root.active
                    fontFamily: Theme.fontMonoResolved
                    fontPixelSize: Theme.fontSizeMd
                    foreground: Theme.textPrimary
                    background: Theme.bgApp
                    cursorColor: Theme.textPrimary
                    selectionColor: Theme.termSelection
                    palette: root.palette
                    onVisibleChanged: if (visible && root.active) forceActiveFocus()
                    onActiveChanged: if (active) forceActiveFocus()
                    onFinished: (code) => {}
                    onContextMenuRequested: (x, y) => { menu.view = term; menu.popup(term, x, y) }
                }
            }
        }
    }

    SxMenu {
        id: menu
        property var view: null
        SxMenuItem { text: qsTr("Copy"); iconName: "copy"; shortcutText: "Ctrl+Shift+C"; enabled: menu.view && menu.view.hasSelection; onTriggered: menu.view.copy() }
        SxMenuItem { text: qsTr("Paste"); iconName: "clipboard"; shortcutText: "Ctrl+V"; onTriggered: menu.view.paste() }
        SxMenuItem { text: qsTr("Select all"); iconName: "file"; shortcutText: "Ctrl+Shift+A"; onTriggered: menu.view.selectAll() }
        SxMenuSeparator {}
        SxMenuItem { text: qsTr("Restart shell"); iconName: "refresh"; onTriggered: menu.view.restart() }
    }

    // Every terminal was closed.
    Column {
        anchors.centerIn: parent
        visible: tabs.count === 0
        width: Math.min(parent.width - 2 * Theme.spaceXl, 280)
        spacing: Theme.spaceSm
        SxIcon { anchors.horizontalCenter: parent.horizontalCenter; name: "terminal"; size: 20; color: Theme.textMuted }
        SxLabel {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            topPadding: Theme.spaceXs
            font.weight: Theme.fontWeightMedium
            text: qsTr("No terminal running")
        }
        SxButton {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("New terminal")
            onClicked: { root.newTab(); Qt.callLater(root.focusTerminal) }
        }
    }

    // Dev hook (--open panel:terminal:demo): colours, a long list and a selection.
    Connections {
        target: Workspace
        function onDevOpen(what) {
            if (what === "terminal:demo") demoTimer.start()
        }
    }
    Timer {
        id: demoTimer
        interval: 1800
        onTriggered: {
            const v = views.itemAt(0)
            if (v) v.sendText("Write-Host 'red' -ForegroundColor Red -NoNewline; Write-Host ' green' -ForegroundColor Green -NoNewline; Write-Host ' blue' -BackgroundColor Blue; 1..4 | % { \"line $_ é漢\" }" + String.fromCharCode(13))
        }
    }
}
