import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Settings: section nav on the left, page on the right.
T.Dialog {
    id: root
    property string page: "appearance"

    parent: T.Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(980, parent ? parent.width - 2 * Theme.spaceXl : 980)
    height: Math.min(680, parent ? parent.height - 2 * Theme.spaceXl : 680)
    modal: true
    focus: true
    padding: 0
    margins: Theme.spaceSm
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside

    function openPage(p) { page = p; open() }

    T.Overlay.modal: Rectangle { color: Theme.bgOverlay }
    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
            NumberAnimation { property: "scale"; from: 0.98; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
        }
    }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast } }

    readonly property var pages: [
        { id: "appearance",    label: qsTr("Appearance"),    icon: "palette" },
        { id: "providers",     label: qsTr("Models"),        icon: "cpu" },
        { id: "subscriptions", label: qsTr("Subscriptions"), icon: "key" },
        { id: "search",        label: qsTr("Web search"),    icon: "globe" },
        { id: "agent",         label: qsTr("Agent"),         icon: "bot" },
        { id: "statusbar",     label: qsTr("Status bar"),    icon: "panel-bottom" },
        { id: "statistics",    label: qsTr("Usage"),         icon: "chart" }
    ]

    contentItem: RowLayout {
        spacing: 0

        // Nav
        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: 208
            color: Theme.bgSidebar
            radius: Theme.radiusXl
            Rectangle { anchors.right: parent.right; width: Theme.radiusXl; height: parent.height; color: parent.color }
            Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.border }

            Column {
                anchors.fill: parent
                anchors.margins: Theme.spaceSm
                anchors.topMargin: Theme.spaceLg
                spacing: Theme.spaceXxs
                SxLabel {
                    text: qsTr("Settings")
                    font.pixelSize: Theme.fontSizeXl
                    font.weight: Theme.fontWeightSemibold
                    leftPadding: Theme.spaceSm + 2
                    bottomPadding: Theme.spaceMd
                }
                Repeater {
                    model: root.pages
                    delegate: SidebarRow {
                        required property var modelData
                        width: parent.width
                        iconName: modelData.icon
                        text: modelData.label
                        active: root.page === modelData.id
                        onClicked: root.page = modelData.id
                    }
                }
            }
        }

        // Page
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            SxIconButton {
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: Theme.spaceMd
                iconName: "x"
                tooltip: qsTr("Close (Esc)")
                onClicked: root.close()
                z: 2
            }

            Loader {
                anchors.fill: parent
                anchors.margins: Theme.spaceXl
                anchors.topMargin: Theme.spaceLg + 2
                anchors.rightMargin: Theme.spaceXl + Theme.sizeControlMd + Theme.spaceXs // room for the close button
                sourceComponent: root.page === "appearance" ? appearancePage
                               : root.page === "statusbar" ? statusPage
                               : root.page === "providers" ? providersPage
                               : root.page === "search" ? searchPage
                               : root.page === "agent" ? agentPage
                               : root.page === "statistics" ? statisticsPage : subscriptionsPage
            }
        }
    }

    background: SxPopupBackground { radius: Theme.radiusXl }

    component PageTitle: Column {
        property string title
        property string subtitle
        spacing: Theme.spaceXs
        width: parent ? parent.width : 0
        SxLabel { text: parent.title; font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
        SxLabel { visible: text.length > 0; width: parent.width; text: parent.subtitle; secondary: true; wrapMode: Text.Wrap; elide: Text.ElideNone }
    }

    // --- Appearance -------------------------------------------------------
    Component {
        id: appearancePage
        Column {
            spacing: Theme.spaceXl
            PageTitle { title: qsTr("Appearance") }
            Row {
                spacing: Theme.spaceMd
                Repeater {
                    model: [
                        { id: "dark", label: qsTr("Dark"), bg: "#0D0D0D", side: "#090909", line: "#2B2B2B", text: "#EDEDED" },
                        { id: "light", label: qsTr("Light"), bg: "#FFFFFF", side: "#F7F7F7", line: "#D9D9D9", text: "#111111" },
                        { id: "highContrast", label: qsTr("High contrast"), bg: "#000000", side: "#000000", line: "#8F8F8F", text: "#FFFFFF" }
                    ]
                    delegate: T.AbstractButton {
                        id: card
                        required property var modelData
                        readonly property bool selected: Theme.mode === modelData.id
                        width: 168
                        height: 132
                        hoverEnabled: true
                        onClicked: { Theme.mode = modelData.id; LayoutState.setGlobalValue("theme", modelData.id) }
                        contentItem: Column {
                            spacing: Theme.spaceSm
                            Rectangle {
                                width: card.width
                                height: 100
                                radius: Theme.radiusLg
                                color: card.modelData.bg
                                border.width: card.selected ? 2 : 1
                                border.color: card.selected ? Theme.focusRing : Theme.borderStrong
                                clip: true
                                Rectangle { x: 1; y: 1; width: 44; height: parent.height - 2; radius: Theme.radiusLg - 1; color: card.modelData.side }
                                Rectangle { x: 44; y: 1; width: 1; height: parent.height - 2; color: card.modelData.line }
                                Column {
                                    x: 56; y: 18; spacing: 7
                                    Rectangle { width: 70; height: 6; radius: 3; color: card.modelData.text }
                                    Rectangle { width: 92; height: 4; radius: 2; color: card.modelData.text; opacity: 0.45 }
                                    Rectangle { width: 80; height: 4; radius: 2; color: card.modelData.text; opacity: 0.45 }
                                }
                                Rectangle {
                                    x: 56; y: 66; width: 96; height: 20; radius: 6
                                    color: "transparent"; border.width: 1; border.color: card.modelData.line
                                    Rectangle {
                                        x: 6; y: 0; width: parent.width - 12; height: 1.5
                                        gradient: Gradient { orientation: Gradient.Horizontal
                                            GradientStop { position: 0; color: Theme.signalStart } GradientStop { position: 1; color: Theme.signalEnd } }
                                    }
                                }
                            }
                            SxLabel {
                                text: card.modelData.label
                                font.weight: card.selected ? Theme.fontWeightMedium : Theme.fontWeightRegular
                                color: card.selected || card.hovered ? Theme.textPrimary : Theme.textSecondary
                            }
                        }
                    }
                }
            }
        }
    }

    // --- Status bar --------------------------------------------------------
    component WindowToggle: T.AbstractButton {
        id: wt
        checkable: false // `checked` follows the model; clicks decide
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        implicitHeight: Theme.sizeControlSm - 4
        implicitWidth: Math.max(implicitHeight + 8, wtLabel.implicitWidth + 2 * Theme.spaceSm)
        Accessible.role: Accessible.CheckBox
        contentItem: SxLabel {
            id: wtLabel
            text: wt.text
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            font.pixelSize: Theme.fontSizeSm
            font.weight: wt.checked ? Theme.fontWeightMedium : Theme.fontWeightRegular
            color: wt.checked ? Theme.textPrimary : Theme.textMuted
        }
        background: Rectangle {
            radius: Theme.radiusSm
            color: wt.checked ? Theme.bgActive : wt.hovered ? Theme.bgHover : "transparent"
            border.width: wt.visualFocus ? 2 : 1
            border.color: wt.visualFocus ? Theme.focusRing : wt.checked ? Theme.borderStrong : Theme.border
        }
    }

    // --- Agent ------------------------------------------------------------
    Component {
        id: agentPage
        Column {
            spacing: Theme.spaceXl
            PageTitle { title: qsTr("Agent") }
            RowLayout {
                width: parent.width
                spacing: Theme.spaceLg
                Column {
                    Layout.fillWidth: true
                    spacing: 2
                    SxLabel { text: qsTr("Compact the conversation at"); font.weight: Theme.fontWeightMedium }
                    SxLabel { text: qsTr("of the model's context window"); muted: true; font.pixelSize: Theme.fontSizeSm }
                }
                SxSegmented {
                    readonly property real at: Sessions.autoCompactAt
                    options: [{ id: "0", label: qsTr("Off") }, { id: "0.75", label: "75%" },
                              { id: "0.85", label: "85%" }, { id: "0.95", label: "95%" }]
                    currentId: at <= 0 ? "0" : at < 0.8 ? "0.75" : at < 0.9 ? "0.85" : "0.95"
                    onPicked: (id) => Sessions.autoCompactAt = Number(id)
                }
            }
        }
    }

    Component {
        id: statusPage
        ColumnLayout {
            id: sp
            spacing: Theme.spaceLg

            ListModel { id: itemsModel }
            function load() {
                itemsModel.clear()
                for (const i of Prefs.statusItems)
                    itemsModel.append({ itemId: i.id, shown: i.visible, fiveHour: i.fiveHour !== false, weekly: i.weekly !== false })
            }
            function save() {
                const out = []
                for (let i = 0; i < itemsModel.count; ++i)
                {
                    const r = itemsModel.get(i)
                    const item = { id: r.itemId, visible: r.shown }
                    if (Prefs.catalogEntry(r.itemId) && Prefs.catalogEntry(r.itemId).windows) {
                        item.fiveHour = r.fiveHour
                        item.weekly = r.weekly
                    }
                    out.push(item)
                }
                Prefs.setStatusItems(out)
            }
            Component.onCompleted: load()

            PageTitle {
                Layout.fillWidth: true
                title: qsTr("Status bar")
            }

            // Live preview
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: Theme.sizeStatusBar + 2
                radius: Theme.radiusSm
                color: Theme.bgSidebar
                border.width: 1
                border.color: Theme.border
                clip: true
                StatusBar {
                    anchors.fill: parent
                    anchors.margins: 1
                    preview: true
                    color: "transparent"
                    onMoveRequested: (from, to) => { itemsModel.move(from, to, 1); sp.save() }
                }
            }

            ListView {
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                model: itemsModel
                clip: true
                interactive: false
                spacing: 0
                readonly property int rowH: 48
                moveDisplaced: Transition { NumberAnimation { properties: "y"; duration: Theme.motionNormal; easing.type: Easing.OutCubic } }

                delegate: Rectangle {
                    id: row
                    required property int index
                    required property string itemId
                    required property bool shown
                    required property bool fiveHour
                    required property bool weekly
                    readonly property var entry: Prefs.catalogEntry(itemId)
                    width: list.width
                    height: list.rowH
                    radius: Theme.radiusSm
                    color: grip.pressed ? Theme.bgActive : rowHover.hovered ? Theme.bgHover : "transparent"
                    HoverHandler { id: rowHover }

                    Item {
                        id: gripBox
                        x: Theme.spaceXs
                        width: 24; height: parent.height
                        SxIcon { anchors.centerIn: parent; name: "grip"; size: Theme.sizeIconMd; color: grip.pressed ? Theme.textPrimary : Theme.textMuted }
                        MouseArea {
                            id: grip
                            anchors.fill: parent
                            cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                            preventStealing: true
                            onPositionChanged: (mouse) => {
                                if (!pressed) return
                                const y = mapToItem(list.contentItem, mouse.x, mouse.y).y
                                const to = Math.max(0, Math.min(itemsModel.count - 1, Math.floor(y / list.rowH)))
                                if (to !== row.index) itemsModel.move(row.index, to, 1)
                            }
                            onReleased: sp.save()
                        }
                    }
                    Column {
                        anchors.left: gripBox.right
                        anchors.leftMargin: Theme.spaceSm
                        anchors.right: windows.visible ? windows.left : sw.left
                        anchors.rightMargin: Theme.spaceMd
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 1
                        SxLabel { width: parent.width; text: row.entry ? row.entry.label : row.itemId; color: row.shown ? Theme.textPrimary : Theme.textSecondary }
                        SxLabel { width: parent.width; text: row.entry ? row.entry.hint : ""; muted: true; font.pixelSize: Theme.fontSizeSm }
                    }
                    // Usage items: which limit windows to show (at least one).
                    Row {
                        id: windows
                        visible: row.entry && row.entry.windows === true
                        enabled: row.shown
                        opacity: row.shown ? 1 : 0.5
                        anchors.right: sw.left
                        anchors.rightMargin: Theme.spaceLg
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Theme.spaceXs
                        WindowToggle {
                            text: qsTr("5h")
                            checked: row.fiveHour
                            onClicked: { itemsModel.setProperty(row.index, "fiveHour", !row.fiveHour || !row.weekly); sp.save() }
                        }
                        WindowToggle {
                            text: qsTr("Week")
                            checked: row.weekly
                            onClicked: { itemsModel.setProperty(row.index, "weekly", !row.weekly || !row.fiveHour); sp.save() }
                        }
                    }
                    SxSwitch {
                        id: sw
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.spaceMd
                        anchors.verticalCenter: parent.verticalCenter
                        checked: row.shown
                        onToggled: { itemsModel.setProperty(row.index, "shown", checked); sp.save() }
                    }
                    Rectangle {
                        anchors.bottom: parent.bottom
                        x: Theme.spaceSm; width: parent.width - 2 * Theme.spaceSm; height: 1
                        color: Theme.border
                        visible: row.index < itemsModel.count - 1
                    }
                }
            }

            SxButton {
                text: qsTr("Restore defaults")
                variant: "ghost"
                onClicked: { Prefs.resetStatusItems(); sp.load() }
            }
        }
    }

    Component { id: providersPage; ProvidersPage { kind: "model" } }
    Component { id: searchPage; ProvidersPage { kind: "search" } }
    Component { id: statisticsPage; StatisticsPage {} }
    Component { id: subscriptionsPage; AccountsPage {} }
}
