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
    // Esc with a search typed clears it (the field handles it), the next Esc closes.
    closePolicy: searching ? T.Popup.CloseOnPressOutside : T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside

    function openPage(p) { page = p; open() }

    // --- Search ----------------------------------------------------------------
    // Results come from the C++ index (SettingsSearch); a hit opens its page and
    // flashes the option it names (objectName "settings:<anchor>" on the page).
    property var results: []
    property int resultIndex: 0
    readonly property bool searching: searchField.text.trim().length > 0
    property string pendingAnchor: ""
    onClosed: searchField.text = ""
    // Installed or removed skills change what the search can find.
    Connections {
        target: Skills
        function onChanged() { if (root.searching) root.results = SettingsSearch.search(searchField.text) }
    }

    function openResult(hit) {
        if (page === hit.page) { // reload: a filter typed on the page could hide the option
            pageLoader.active = false
            pageLoader.active = true
        }
        page = hit.page
        pendingAnchor = hit.anchor
        revealTimer.restart() // after the page has loaded and laid out
    }
    function findNamed(item, name) {
        if (!item) return null
        if (item.objectName === name) return item
        for (let i = 0; i < item.children.length; ++i) {
            const found = findNamed(item.children[i], name)
            if (found) return found
        }
        return null
    }
    function reveal() {
        if (pendingAnchor.length === 0) return
        const target = findNamed(pageLoader.item, "settings:" + pendingAnchor)
        pendingAnchor = ""
        if (!target) return
        // Scroll the nearest Flickable so the option sits near the top.
        flash.flick = null
        for (let p = target.parent; p; p = p.parent) {
            if (p.contentY !== undefined && p.contentHeight !== undefined && p.contentItem) {
                const y = target.mapToItem(p.contentItem, 0, 0).y
                const maxY = Math.max(0, p.contentHeight - p.height)
                scrollAnim.target = p
                scrollAnim.to = Math.max(0, Math.min(maxY, y - Theme.spaceLg))
                scrollAnim.restart()
                flash.flick = p
                break
            }
        }
        flash.target = target
        flash.restart()
    }
    Timer { id: revealTimer; interval: 40; onTriggered: root.reveal() }
    NumberAnimation { id: scrollAnim; property: "contentY"; duration: Theme.motionSlow; easing.type: Easing.OutCubic }

    component SearchResultRow: T.ItemDelegate {
        id: hitRow
        property var hit
        property bool active: false
        readonly property var pageInfo: root.pages.find(p => p.id === hit.page)
        implicitHeight: hit.isPage ? Theme.sizeControlMd + 2 : Theme.sizeControlMd + 14
        leftPadding: Theme.spaceSm + 2
        rightPadding: Theme.spaceSm
        topPadding: 0
        bottomPadding: 0
        hoverEnabled: true
        contentItem: Item {
            SxIcon {
                id: hitIcon
                name: hitRow.pageInfo ? hitRow.pageInfo.icon : "search"
                size: Theme.sizeIconSm + 1
                anchors.verticalCenter: parent.verticalCenter
                color: hitRow.active || hitRow.hovered ? Theme.textPrimary : Theme.textSecondary
            }
            Column {
                anchors.left: hitIcon.right
                anchors.leftMargin: Theme.spaceSm + 2
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: 0
                SxLabel {
                    width: parent.width
                    text: hitRow.hit.label
                    color: hitRow.active || hitRow.hovered ? Theme.textPrimary : Theme.textSecondary
                }
                SxLabel {
                    visible: !hitRow.hit.isPage
                    width: parent.width
                    text: hitRow.hit.pageLabel
                    muted: true
                    font.pixelSize: Theme.fontSizeXs
                }
            }
        }
        background: Rectangle {
            radius: Theme.radiusSm
            color: hitRow.active ? Theme.bgActive : hitRow.hovered ? Theme.bgHover : "transparent"
        }
    }

    T.Overlay.modal: Rectangle { color: Theme.bgOverlay }
    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
            NumberAnimation { property: "scale"; from: 0.98; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
        }
    }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast } }

    // The pages in sections of what belongs together, in the order of the navigation.
    readonly property var sections: [
        { label: qsTr("General"), pages: [
            { id: "appearance",    label: qsTr("Appearance"),    icon: "palette" },
            { id: "statusbar",     label: qsTr("Status bar"),    icon: "panel-bottom" },
            { id: "shortcuts",     label: qsTr("Keyboard shortcuts"), icon: "command" },
            { id: "voice",         label: qsTr("Voice input"),   icon: "mic" }
        ] },
        { label: qsTr("AI models"), pages: [
            { id: "providers",     label: qsTr("Models"),        icon: "cpu" },
            { id: "subscriptions", label: qsTr("Subscriptions"), icon: "key" },
            { id: "statistics",    label: qsTr("Usage"),         icon: "chart" }
        ] },
        { label: qsTr("Agents"), pages: [
            { id: "permissions",   label: qsTr("Permissions"),   icon: "shield" },
            { id: "skills",        label: qsTr("Skills"),        icon: "sparkle" },
            { id: "plugins",       label: qsTr("Plugins"),       icon: "layers" },
            { id: "mcp",           label: qsTr("MCP servers"),   icon: "plug" },
            { id: "search",        label: qsTr("Web search"),    icon: "globe" }
        ] },
        { label: qsTr("System"), pages: [
            { id: "updates",       label: qsTr("Updates"),       icon: "download" },
            { id: "advanced",      label: qsTr("Advanced"),      icon: "settings" }
        ] }
    ]
    readonly property var pages: sections.reduce((all, s) => all.concat(s.pages), [])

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
                id: nav
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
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
                SxTextField {
                    id: searchField
                    objectName: "settingsSearchField"
                    width: parent.width
                    iconName: "search"
                    placeholderText: qsTr("Search settings")
                    onTextChanged: { root.results = SettingsSearch.search(text); root.resultIndex = 0 }
                    Keys.onDownPressed: root.resultIndex = Math.min(root.resultIndex + 1, root.results.length - 1)
                    Keys.onUpPressed: root.resultIndex = Math.max(root.resultIndex - 1, 0)
                    Keys.onReturnPressed: if (root.results.length > 0) root.openResult(root.results[root.resultIndex])
                    Keys.onEnterPressed: if (root.results.length > 0) root.openResult(root.results[root.resultIndex])
                    // First Esc clears the search, the next one closes Settings.
                    Keys.onEscapePressed: (event) => {
                        if (text.length > 0) { text = ""; event.accepted = true }
                        else { event.accepted = false }
                    }
                }
            }

            // Sections, or what the search found. Scrolls when the window is too short for it.
            Flickable {
                id: navList
                anchors.top: nav.bottom
                anchors.topMargin: Theme.spaceMd
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Theme.spaceSm
                contentHeight: navColumn.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                T.ScrollBar.vertical: SxScrollBar {}

                // Brings the open page's row (or the chosen search result) into view.
                property Item current: null
                function show(row) { current = row; Qt.callLater(reveal) }
                onHeightChanged: Qt.callLater(reveal)
                onContentHeightChanged: Qt.callLater(reveal)
                function reveal() {
                    const row = current
                    if (!row) return
                    const top = row.mapToItem(navColumn, 0, 0).y
                    contentY = Math.max(0, Math.min(Math.max(contentY, top + row.height - height), top))
                }

                Column {
                    id: navColumn
                    x: Theme.spaceSm
                    width: navList.width - 2 * Theme.spaceSm
                    spacing: Theme.spaceXxs

                    Repeater {
                        model: root.searching ? [] : root.sections
                        delegate: Column {
                            id: section
                            required property var modelData
                            required property int index
                            width: parent.width
                            spacing: Theme.spaceXxs
                            Item {
                                visible: section.index > 0
                                width: parent.width
                                height: 2 * Theme.spaceSm - 1
                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    x: Theme.spaceSm + 2
                                    width: parent.width - 2 * x
                                    height: 1
                                    color: Theme.border
                                }
                            }
                            SxLabel {
                                width: parent.width
                                leftPadding: Theme.spaceSm + 2
                                bottomPadding: Theme.spaceXxs
                                text: section.modelData.label
                                muted: true
                                font.pixelSize: Theme.fontSizeXs
                                font.weight: Theme.fontWeightMedium
                            }
                            Repeater {
                                model: section.modelData.pages
                                delegate: SidebarRow {
                                    id: navRow
                                    required property var modelData
                                    width: parent.width
                                    iconName: modelData.icon
                                    text: modelData.label
                                    active: root.page === modelData.id
                                    onActiveChanged: if (active) navList.show(navRow)
                                    Component.onCompleted: if (active) navList.show(navRow)
                                    onClicked: root.page = modelData.id
                                }
                            }
                        }
                    }
                    Repeater {
                        model: root.searching ? root.results : []
                        delegate: SearchResultRow {
                            id: resultRow
                            required property var modelData
                            required property int index
                            width: parent.width
                            hit: modelData
                            active: index === root.resultIndex
                            onActiveChanged: if (active) navList.show(resultRow)
                            onClicked: { root.resultIndex = index; root.openResult(modelData) }
                        }
                    }
                    SxLabel {
                        visible: root.searching && root.results.length === 0
                        width: parent.width
                        leftPadding: Theme.spaceSm + 2
                        topPadding: Theme.spaceXs
                        text: qsTr("Nothing found")
                        muted: true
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
                id: pageLoader
                anchors.fill: parent
                anchors.margins: Theme.spaceXl
                anchors.topMargin: Theme.spaceLg + 2
                anchors.rightMargin: Theme.spaceXl + Theme.sizeControlMd + Theme.spaceXs // room for the close button
                sourceComponent: root.page === "appearance" ? appearancePage
                               : root.page === "statusbar" ? statusPage
                               : root.page === "providers" ? providersPage
                               : root.page === "search" ? searchPage
                               : root.page === "skills" ? skillsPage
                               : root.page === "plugins" ? pluginsPage
                               : root.page === "mcp" ? mcpPage
                               : root.page === "permissions" ? permissionsPage
                               : root.page === "advanced" ? advancedPage
                               : root.page === "voice" ? voicePage
                               : root.page === "updates" ? updatesPage
                               : root.page === "shortcuts" ? shortcutsPage
                               : root.page === "statistics" ? statisticsPage : subscriptionsPage
            }
            // The found option: a soft tonal box with a signal edge that fades out.
            Rectangle {
                id: flash
                visible: opacity > 0
                opacity: 0
                z: 100
                // Drawn over the page, not inside the option: options can live in
                // positioners (Row, Column) that would lay it out as a sibling.
                property Item target: null
                property Item flick: null
                function place() {
                    if (!target) return
                    const p = target.mapToItem(parent, 0, 0)
                    x = p.x; y = p.y; width = target.width; height = target.height
                }
                Connections {
                    target: flash.flick
                    function onContentYChanged() { flash.place() }
                }
                radius: Theme.radiusMd
                color: Qt.rgba(Theme.focusRing.r, Theme.focusRing.g, Theme.focusRing.b, 0.08)
                border.width: 1
                border.color: Theme.focusRing
                function restart() { place(); flashAnim.restart() }
                SequentialAnimation {
                    id: flashAnim
                    NumberAnimation { target: flash; property: "opacity"; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
                    PauseAnimation { duration: Theme.motionSlow * 4 }
                    NumberAnimation { target: flash; property: "opacity"; to: 0; duration: Theme.motionSlow * 3; easing.type: Easing.InOutQuad }
                }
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
    // Settings in groups: a muted label over a card; inside, rows split by hairlines, each
    // with its name and what it does on the left and its control on the right.
    component SettingsGroup: Column {
        id: group
        property string title
        default property alias rows: groupRows.data
        width: parent ? parent.width : 0
        spacing: Theme.spaceSm
        SxLabel {
            text: group.title
            muted: true
            font.pixelSize: Theme.fontSizeSm
            font.weight: Theme.fontWeightMedium
        }
        Rectangle {
            width: parent.width
            height: groupRows.implicitHeight
            radius: Theme.radiusLg
            color: Theme.bgSurface
            border.width: 1
            border.color: Theme.border
            Column {
                id: groupRows
                width: parent.width
            }
        }
    }
    // A hairline above every row but the first one shown in its card.
    component RowDivider: Rectangle {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: Theme.spaceLg
        anchors.rightMargin: Theme.spaceLg
        height: 1
        color: Theme.border
        visible: parent.y > 0
    }
    component SettingRow: Item {
        id: setting
        property string title
        property string description
        default property alias control: slot.data
        width: parent ? parent.width : 0
        implicitHeight: Math.max(Theme.sizeControlLg + Theme.spaceLg, rowLayout.implicitHeight + 2 * Theme.spaceMd)
        RowDivider {}
        RowLayout {
            id: rowLayout
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: Theme.spaceLg
            anchors.rightMargin: Theme.spaceLg
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.spaceXl
            Column {
                Layout.fillWidth: true
                spacing: 2
                SxLabel { width: parent.width; text: setting.title; font.weight: Theme.fontWeightMedium; wrapMode: Text.Wrap; elide: Text.ElideNone }
                SxLabel {
                    visible: text.length > 0
                    width: parent.width
                    text: setting.description
                    secondary: true
                    font.pixelSize: Theme.fontSizeSm
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }
            Row {
                id: slot
                Layout.alignment: Qt.AlignVCenter
                spacing: Theme.spaceSm
            }
        }
    }
    // Free content in a card (the theme cards, a sample), with the row padding.
    component SettingBlock: Item {
        default property alias content: blockCol.data
        property alias spacing: blockCol.spacing
        width: parent ? parent.width : 0
        implicitHeight: blockCol.implicitHeight + 2 * Theme.spaceLg
        RowDivider {}
        Column {
            id: blockCol
            x: Theme.spaceLg
            y: Theme.spaceLg
            width: parent.width - 2 * Theme.spaceLg
            spacing: Theme.spaceMd
        }
    }

    Component {
        id: appearancePage
        // Scrolls when the window is short (the page is longer than the dialog).
        Flickable {
            contentWidth: width - Theme.sizeScrollGutter // the scroll bar keeps its own lane
            contentHeight: appearanceCol.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            T.ScrollBar.vertical: SxScrollBar {}
            Column {
                id: appearanceCol
                width: Math.min(parent.width, 760)
                spacing: Theme.spaceXl
                PageTitle {
                    title: qsTr("Appearance")
                    subtitle: qsTr("How Skyrix looks and reads. Every change applies at once.")
                }

                // Mode (dark / light), then the theme in that mode; high contrast overrides both.
                SettingsGroup {
                    id: themeSection
                    objectName: "settings:theme"
                    title: qsTr("Colors")
                    readonly property bool highContrast: Theme.mode === "highContrast"
                    function apply(id) { Theme.mode = id; LayoutState.setGlobalValue("theme", id) }
                    // Theme names come from the design tokens; listed here for translation.
                    readonly property var names: [QT_TRANSLATE_NOOP("Theme", "Classic"), QT_TRANSLATE_NOOP("Theme", "Midnight"),
                        QT_TRANSLATE_NOOP("Theme", "Ember"), QT_TRANSLATE_NOOP("Theme", "Forest"),
                        QT_TRANSLATE_NOOP("Theme", "Aurora"), QT_TRANSLATE_NOOP("Theme", "Sakura"),
                        QT_TRANSLATE_NOOP("Theme", "Brass"), QT_TRANSLATE_NOOP("Theme", "Volt"),
                        QT_TRANSLATE_NOOP("Theme", "High contrast")]

                    SettingRow {
                        title: qsTr("Mode")
                        description: qsTr("Dark or light. Every theme has both.")
                        SxSegmented {
                            options: [{ id: "dark", label: qsTr("Dark") }, { id: "light", label: qsTr("Light") }]
                            currentId: Theme.isDark ? "dark" : "light"
                            onPicked: id => themeSection.apply(Theme.themeId(
                                themeSection.highContrast ? "classic" : Theme.motif, id === "dark"))
                        }
                    }
                    SettingBlock {
                        id: themeBlock
                        readonly property real cardWidth: Math.floor((width - 2 * Theme.spaceLg - 3 * Theme.spaceMd) / 4)
                        Column {
                            width: parent.width
                            spacing: 2
                            SxLabel { text: qsTr("Theme"); font.weight: Theme.fontWeightMedium }
                            SxLabel {
                                width: parent.width
                                text: themeSection.highContrast ? qsTr("High contrast is on and replaces the theme.")
                                                                : qsTr("The colors of the whole app, in the mode above.")
                                secondary: true
                                font.pixelSize: Theme.fontSizeSm
                                wrapMode: Text.Wrap
                                elide: Text.ElideNone
                            }
                        }
                        Flow {
                            width: parent.width
                            spacing: Theme.spaceMd
                            opacity: themeSection.highContrast ? 0.55 : 1
                            Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
                            Repeater {
                                model: Theme.themes.filter(t => t.dark === Theme.isDark && t.motif !== "highContrast")
                                delegate: T.AbstractButton {
                                    id: card
                                    required property var modelData
                                    readonly property bool selected: Theme.mode === modelData.id
                                    width: themeBlock.cardWidth
                                    height: 112
                                    hoverEnabled: true
                                    Accessible.name: qsTranslate("Theme", card.modelData.label)
                                    onClicked: themeSection.apply(modelData.id)
                                    contentItem: Column {
                                        spacing: Theme.spaceSm
                                        Rectangle {
                                            width: card.width
                                            height: 82
                                            radius: Theme.radiusLg
                                            color: card.modelData.bg
                                            border.width: card.selected ? 2 : 1
                                            border.color: card.selected ? Theme.focusRing
                                                                        : card.hovered ? Theme.textMuted : Theme.borderStrong
                                            clip: true
                                            Behavior on border.color { ColorAnimation { duration: Theme.motionFast } }
                                            Rectangle {
                                                readonly property int bw: parent.border.width
                                                x: bw; y: bw; width: 30 - bw; height: parent.height - 2 * bw
                                                radius: Theme.radiusLg - bw; color: card.modelData.side
                                            }
                                            Rectangle { x: 30; y: parent.border.width; width: 1; height: parent.height - 2 * parent.border.width; color: card.modelData.line }
                                            Column {
                                                x: 42; y: 14; spacing: 6
                                                readonly property real w: card.width - 42 - 12
                                                Rectangle { width: parent.w * 0.62; height: 6; radius: 3; color: card.modelData.text }
                                                Rectangle { width: parent.w * 0.9; height: 4; radius: 2; color: card.modelData.text; opacity: 0.45 }
                                                Rectangle { width: parent.w * 0.76; height: 4; radius: 2; color: card.modelData.text; opacity: 0.45 }
                                            }
                                            Rectangle {
                                                x: 42; y: 52; width: card.width - 42 - 12; height: 18; radius: 6
                                                color: "transparent"; border.width: 1; border.color: card.modelData.line
                                                Rectangle {
                                                    x: 6; y: 0; width: parent.width - 12; height: 1.5
                                                    gradient: Gradient { orientation: Gradient.Horizontal
                                                        GradientStop { position: 0; color: card.modelData.accent }
                                                        GradientStop { position: 1; color: card.modelData.accentAlt } }
                                                }
                                            }
                                        }
                                        SxLabel {
                                            width: card.width
                                            text: qsTranslate("Theme", card.modelData.label)
                                            font.weight: card.selected ? Theme.fontWeightMedium : Theme.fontWeightRegular
                                            color: card.selected || card.hovered ? Theme.textPrimary : Theme.textSecondary
                                        }
                                    }
                                }
                            }
                        }
                    }
                    SettingRow {
                        objectName: "settings:high-contrast"
                        title: qsTr("High contrast")
                        description: qsTr("Pure black and white with the strongest borders. Replaces the theme.")
                        SxSwitch {
                            checked: themeSection.highContrast
                            onToggled: themeSection.apply(checked ? "highContrast" : "dark")
                        }
                    }
                }

                // Text size and spacing: the whole app follows at once.
                SettingsGroup {
                    title: qsTr("Text and layout")
                    SettingRow {
                        objectName: "settings:text-size"
                        title: qsTr("Text size")
                        description: qsTr("How large the text is everywhere in Skyrix.")
                        SxSegmented {
                            options: [{ id: "0.92", label: qsTr("Small", "text size") }, { id: "1", label: qsTr("Default", "text size") },
                                      { id: "1.08", label: qsTr("Large", "text size") }, { id: "1.16", label: qsTr("Larger", "text size") }]
                            currentId: String(Prefs.fontScale)
                            onPicked: id => Prefs.setFontScale(Number(id))
                        }
                    }
                    SettingRow {
                        objectName: "settings:density"
                        title: qsTr("Density")
                        description: qsTr("Spacing and the height of rows and controls; the text stays the same size.")
                        SxSegmented {
                            options: [{ id: "0.85", label: qsTr("Compact", "density") }, { id: "1", label: qsTr("Default", "density") },
                                      { id: "1.15", label: qsTr("Comfortable", "density") }]
                            currentId: String(Prefs.density)
                            onPicked: id => Prefs.setDensity(Number(id))
                        }
                    }
                }

                SettingsGroup {
                    title: qsTr("Behavior")
                    SettingRow {
                        objectName: "settings:reduce-motion"
                        title: qsTr("Reduce motion")
                        description: qsTr("No transitions or pulsing; changes appear at once.")
                        SxSwitch {
                            checked: Prefs.reduceMotion
                            onToggled: Prefs.setReduceMotion(checked)
                        }
                    }
                    SettingRow {
                        objectName: "settings:sidebar-active"
                        title: qsTr("Show active sessions of collapsed projects")
                        description: qsTr("A collapsed project in the sidebar still lists the sessions where an agent is working or waiting for you.")
                        SxSwitch {
                            checked: Prefs.sidebarActiveSessions
                            onToggled: Prefs.setSidebarActiveSessions(checked)
                        }
                    }
                }

                // The user: the name the agents use, and the introduction again.
                SettingsGroup {
                    title: qsTr("You")
                    SettingRow {
                        objectName: "settings:nickname"
                        title: qsTr("Your name")
                        description: qsTr("What the agents call you. Empty: no name.")
                        SxTextField {
                            width: 220
                            text: Sessions.nickname
                            placeholderText: qsTr("Your name or nickname")
                            onEditingFinished: Sessions.nickname = text
                        }
                    }
                    SettingRow {
                        objectName: "settings:onboarding"
                        title: qsTr("Introduction")
                        description: qsTr("The walk through the main things in Skyrix, as on the first start.")
                        SxButton {
                            text: qsTr("Show the introduction")
                            iconName: "sparkle"
                            onClicked: Workspace.onboardingRequested()
                        }
                    }
                }

                // Language of the interface (applies on the next start) and privacy.
                SettingsGroup {
                    title: qsTr("Language and privacy")
                    SettingRow {
                        objectName: "settings:language"
                        title: qsTr("Language")
                        description: qsTr("The language of the interface.")
                        SxSegmented {
                            options: Language.languages
                            currentId: Language.language
                            onPicked: id => Language.language = id
                        }
                    }
                    SettingBlock {
                        id: restartRow
                        // A restart stops agents at work: say so first.
                        property int working: 0
                        visible: Language.restartNeeded
                        RowLayout {
                            width: parent.width
                            spacing: Theme.spaceMd
                            SxLabel {
                                Layout.fillWidth: true
                                text: restartRow.working > 0
                                      ? qsTr("An agent is working in %n session(s). Restarting stops it.", "", restartRow.working)
                                      : qsTr("Restart Skyrix Code to switch the language.")
                                color: restartRow.working > 0 ? Theme.warning : Theme.textSecondary
                                wrapMode: Text.Wrap
                                elide: Text.ElideNone
                            }
                            SxButton {
                                text: restartRow.working > 0 ? qsTr("Restart anyway") : qsTr("Restart now")
                                onClicked: {
                                    const n = Sessions.activeRunCount()
                                    if (n > 0 && restartRow.working === 0) restartRow.working = n
                                    else Language.restart()
                                }
                            }
                        }
                    }
                    // Addresses masked wherever accounts show (Subscriptions, status bar).
                    SettingRow {
                        objectName: "settings:hide-emails"
                        title: qsTr("Hide email addresses")
                        description: qsTr("Accounts show as j*****@e*****.com, for screen sharing and recordings.")
                        SxSwitch {
                            checked: Accounts.hideEmails
                            onToggled: Accounts.hideEmails = checked
                        }
                    }
                }

                // Terminal: text size, with a live sample.
                SettingsGroup {
                    objectName: "settings:terminal-font"
                    title: qsTr("Terminal")
                    SettingRow {
                        title: qsTr("Terminal text size")
                        description: qsTr("Only the terminal panel; the rest follows Text size above.")
                        SxButton {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Default")
                            variant: "ghost"
                            visible: Prefs.terminalFontSize !== Prefs.terminalFontDefault
                            onClicked: Prefs.setTerminalFontSize(Prefs.terminalFontDefault)
                        }
                        SxIconButton {
                            anchors.verticalCenter: parent.verticalCenter
                            iconName: "minus"
                            size: Theme.sizeControlSm; iconSize: Theme.sizeIconSm
                            tooltip: qsTr("Smaller")
                            enabled: Prefs.terminalFontSize > 9
                            onClicked: Prefs.setTerminalFontSize(Prefs.terminalFontSize - 1)
                        }
                        SxLabel {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 44
                            horizontalAlignment: Text.AlignHCenter
                            text: qsTr("%1 px").arg(Prefs.terminalFontSize)
                            font.features: { "tnum": 1 }
                        }
                        SxIconButton {
                            anchors.verticalCenter: parent.verticalCenter
                            iconName: "plus"
                            size: Theme.sizeControlSm; iconSize: Theme.sizeIconSm
                            tooltip: qsTr("Larger")
                            enabled: Prefs.terminalFontSize < 24
                            onClicked: Prefs.setTerminalFontSize(Prefs.terminalFontSize + 1)
                        }
                    }
                    SettingBlock {
                        Rectangle {
                            width: parent.width
                            height: sample.implicitHeight + 2 * Theme.spaceMd
                            radius: Theme.radiusMd
                            color: Theme.bgApp
                            border.width: 1
                            border.color: Theme.border
                            SxLabel {
                                id: sample
                                x: Theme.spaceMd
                                y: Theme.spaceMd
                                width: parent.width - 2 * Theme.spaceMd
                                text: "PS C:\\projects\\skyrix> ctest --preset dev\n100% tests passed out of 31"
                                mono: true
                                font.pixelSize: Prefs.terminalFontSize
                                elide: Text.ElideRight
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
                // Longer texts (Czech) or a narrow window: shrink the whole bar instead of cutting it off.
                StatusBar {
                    id: previewBar
                    readonly property real avail: parent.width - 2
                    x: 1
                    y: 1
                    width: Math.max(avail, contentWidth)
                    height: parent.height - 2
                    scale: contentWidth > avail ? avail / contentWidth : 1
                    transformOrigin: Item.Left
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
                    objectName: "settings:status:" + itemId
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
                objectName: "settings:restore"
                text: qsTr("Restore defaults")
                variant: "ghost"
                onClicked: { Prefs.resetStatusItems(); sp.load() }
            }
        }
    }

    Component { id: providersPage; ProvidersPage { kind: "model" } }
    Component { id: searchPage; ProvidersPage { kind: "search" } }
    Component { id: skillsPage; SkillsPage {} }
    Component { id: pluginsPage; PluginsPage {} }
    Component { id: mcpPage; McpPage {} }
    Component { id: permissionsPage; PermissionsPage {} }
    Component { id: advancedPage; AdvancedPage {} }
    Component { id: voicePage; VoicePage {} }
    Component { id: updatesPage; UpdatesPage {} }
    Component { id: shortcutsPage; ShortcutsPage {} }
    Component { id: statisticsPage; StatisticsPage {} }
    Component { id: subscriptionsPage; AccountsPage {} }
}
