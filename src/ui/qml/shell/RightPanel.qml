import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Side panel: one pane, or two stacked (e.g. terminal above, browser below). Each
// panel is created once and moved into the pane that shows it, and the whole panel
// is reparented between the SplitView slot and the drawer, so state survives.
Rectangle {
    id: root
    property string tab: "browser"      // upper pane
    property string bottomTab: ""        // lower pane, "" = not split
    signal tabPicked(string pane, string tab) // pane: "top" | "bottom"
    signal panelClicked(string tab)            // an icon in the top bar
    signal splitRequested()
    signal splitClosed()
    color: Theme.bgApp

    readonly property var tabs: ({
        browser:  { title: qsTr("Browser"),  icon: "globe",    empty: qsTr("No page open") },
        terminal: { title: qsTr("Terminal"), icon: "terminal", empty: qsTr("No terminal running") },
        files:    { title: qsTr("Files"),    icon: "folder" },
        editor:   { title: qsTr("Editor"),   icon: "file" },
        session:  { title: qsTr("Session"),  icon: "activity" }
    })
    readonly property var order: ["browser", "terminal", "files", "editor", "session"]
    function shown(t) { return t === root.tab || t === root.bottomTab }
    function slotFor(t) { return t === root.tab ? topPane.body : t === root.bottomTab ? bottomPane.body : holder }

    // Split ratio survives restarts.
    function saveState() { return split.saveState() }
    function restoreState(s) { split.restoreState(s) }

    Rectangle { width: 1; height: parent.height; color: Theme.border }

    // Top bar: the panel icons, Split.
    RowLayout {
        id: topBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: 1 + Theme.spaceSm
        anchors.rightMargin: Theme.spaceSm
        height: Theme.sizeTitleBar
        spacing: Theme.spaceXs
        PanelSwitcher {
            Layout.alignment: Qt.AlignVCenter
            currentTab: root.tab
            bottomTab: root.bottomTab
            panelOpen: true
            onTabClicked: (tab) => root.panelClicked(tab)
            onTabPlaced: (pane, tab) => root.tabPicked(pane, tab)
        }
        Item { Layout.fillWidth: true }
        SxIconButton {
            visible: root.bottomTab.length === 0
            iconName: "panel-bottom"
            tooltip: qsTr("Split")
            onClicked: root.splitRequested()
        }
    }
    Rectangle { anchors.top: topBar.bottom; anchors.left: parent.left; anchors.leftMargin: 1; anchors.right: parent.right; height: 1; color: Theme.border }

    SplitView {
        id: split
        anchors.fill: parent
        anchors.topMargin: Theme.sizeTitleBar + 1
        anchors.leftMargin: 1
        orientation: Qt.Vertical
        handle: Rectangle {
            implicitHeight: 1
            color: SplitHandle.pressed ? Theme.focusRing : SplitHandle.hovered ? Theme.borderStrong : Theme.border
            containmentMask: Item { y: -3; height: 7; width: split.width }
        }
        Pane {
            id: topPane
            which: "top"
            tab: root.tab
            SplitView.fillHeight: true
            SplitView.minimumHeight: 140
        }
        Pane {
            id: bottomPane
            which: "bottom"
            tab: root.bottomTab
            visible: root.bottomTab.length > 0
            SplitView.preferredHeight: split.height / 2
            SplitView.minimumHeight: 140
        }
    }

    // Panels live here when no pane shows them.
    Item {
        id: holder
        visible: false
        BrowserPanel { parent: root.slotFor("browser"); anchors.fill: parent }
        EmptyPanel { parent: root.slotFor("terminal"); info: root.tabs.terminal }
        FilesPanel { id: filesPanel; parent: root.slotFor("files"); anchors.fill: parent; active: root.shown("files") && root.visible }
        EditorPanel { parent: root.slotFor("editor"); anchors.fill: parent }
        SessionPanel { parent: root.slotFor("session"); anchors.fill: parent }
    }

    component Pane: Item {
        id: pane
        property string which
        property string tab
        readonly property alias body: bodyItem
        readonly property var info: root.tabs[tab] || root.tabs.browser

        ColumnLayout {
            anchors.fill: parent
            spacing: 0
            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.sizeControlMd + Theme.spaceSm
                Layout.leftMargin: Theme.spaceSm
                Layout.rightMargin: Theme.spaceSm
                spacing: Theme.spaceXs

                // Which panel this pane shows.
                T.AbstractButton {
                    id: picker
                    implicitHeight: Theme.sizeControlSm + 2
                    implicitWidth: pickRow.implicitWidth + 2 * Theme.spaceSm
                    hoverEnabled: true
                    Accessible.name: pane.info.title
                    onClicked: pickMenu.popup(picker, 0, picker.height + Theme.spaceXs)
                    contentItem: Item {
                        Row {
                            id: pickRow
                            anchors.centerIn: parent
                            spacing: Theme.spaceXs + 1
                            SxIcon { name: pane.info.icon; size: Theme.sizeIconSm; color: Theme.textMuted; anchors.verticalCenter: parent.verticalCenter }
                            SxLabel { text: pane.info.title; font.weight: Theme.fontWeightMedium; anchors.verticalCenter: parent.verticalCenter }
                            SxIcon { name: "chevron-down"; size: 12; color: Theme.textMuted; anchors.verticalCenter: parent.verticalCenter }
                        }
                    }
                    background: Rectangle {
                        radius: Theme.radiusSm
                        color: pickMenu.visible ? Theme.bgActive : picker.hovered ? Theme.bgHover : "transparent"
                    }
                }
                SxMenu {
                    id: pickMenu
                    SxMenuItem { text: root.tabs.browser.title; iconName: root.tabs.browser.icon; choice: true; selected: pane.tab === "browser"; onTriggered: root.tabPicked(pane.which, "browser") }
                    SxMenuItem { text: root.tabs.terminal.title; iconName: root.tabs.terminal.icon; choice: true; selected: pane.tab === "terminal"; onTriggered: root.tabPicked(pane.which, "terminal") }
                    SxMenuItem { text: root.tabs.files.title; iconName: root.tabs.files.icon; choice: true; selected: pane.tab === "files"; onTriggered: root.tabPicked(pane.which, "files") }
                    SxMenuItem { text: root.tabs.editor.title; iconName: root.tabs.editor.icon; choice: true; selected: pane.tab === "editor"; onTriggered: root.tabPicked(pane.which, "editor") }
                    SxMenuItem { text: root.tabs.session.title; iconName: root.tabs.session.icon; choice: true; selected: pane.tab === "session"; onTriggered: root.tabPicked(pane.which, "session") }
                }

                Item { Layout.fillWidth: true }

                SxIconButton {
                    visible: pane.tab === "files" && Files.root.length > 0
                    iconName: "refresh"
                    size: Theme.sizeControlSm + 2
                    iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Refresh")
                    onClicked: filesPanel.refresh()
                }
                SxIconButton {
                    visible: pane.which === "bottom"
                    iconName: "x"
                    size: Theme.sizeControlSm + 2
                    iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Close pane")
                    onClicked: root.splitClosed()
                }
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }
            Item {
                id: bodyItem
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
            }
        }
    }

    component EmptyPanel: Item {
        id: empty
        property var info
        anchors.fill: parent
        Column {
            anchors.centerIn: parent
            width: Math.min(parent.width - 2 * Theme.spaceXl, 280)
            spacing: Theme.spaceSm
            SxIcon { name: empty.info.icon; size: 20; color: Theme.textMuted }
            SxLabel {
                width: parent.width
                text: empty.info.empty
                font.weight: Theme.fontWeightMedium
                topPadding: Theme.spaceXs
            }
        }
    }
}
