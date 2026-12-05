import QtQuick
import QtQuick.Templates as T
import Skyrix

// Model chip with a popover: browse by provider on the left, or type to search
// every model at once. providers: [{id,label}], models: [{id,provider,context,hint}]
T.Button {
    id: root
    property var providers: []
    property var models: []
    property string currentId: ""
    property bool compact: false
    signal picked(string id)

    property string browse: "all"
    property string query: ""

    readonly property var filtered: {
        const q = query.trim().toLowerCase()
        return models.filter(m => {
            if (q.length > 0)
                return (m.id + " " + (m.label || "") + " " + providerLabel(m.provider) + " " + (m.hint || "")).toLowerCase().indexOf(q) >= 0
            return browse === "all" || m.provider === browse
        })
    }
    // filtered + provider header rows when more than one provider is listed.
    readonly property var rows: {
        const grouped = query.trim().length > 0 || browse === "all"
        const out = []
        let last = ""
        for (const m of filtered) {
            if (grouped && m.provider !== last) { out.push({ header: true, provider: m.provider }); last = m.provider }
            out.push(m)
        }
        return out
    }
    function providerLabel(id) {
        for (const p of providers) if (p.id === id) return p.label
        return id
    }
    readonly property var current: models.find(m => m.id === currentId) || null
    function countFor(id) { return models.filter(m => id === "all" || m.provider === id).length }

    implicitHeight: Theme.sizeControlSm + 2
    implicitWidth: chipRow.implicitWidth + 2 * Theme.spaceSm
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    Accessible.name: qsTr("Model: %1").arg(current ? current.label : currentId)
    onClicked: pop.visible ? pop.close() : pop.open()

    contentItem: Item {
        Row {
            id: chipRow
            anchors.centerIn: parent
            spacing: Theme.spaceXs + 1
            SxIcon { name: "cpu"; size: Theme.sizeIconSm; color: root.hovered || pop.visible ? Theme.textPrimary : Theme.textMuted; anchors.verticalCenter: parent.verticalCenter }
            SxLabel {
                visible: !root.compact
                // A model the sources do not offer now (e.g. another account's): its name, not the raw id.
                text: root.current ? root.current.label : root.currentId.length > 0 ? Providers.modelName(root.currentId) : qsTr("No model")
                mono: root.current ? root.current.mono : false
                font.pixelSize: Theme.fontSizeSm
                color: root.hovered || pop.visible ? Theme.textPrimary : Theme.textSecondary
                anchors.verticalCenter: parent.verticalCenter
            }
            SxIcon { name: "chevron-down"; size: 12; color: Theme.textMuted; anchors.verticalCenter: parent.verticalCenter }
        }
    }
    SxToolTip {
        visible: root.hovered && !pop.visible && !root.current && root.currentId.length > 0
        text: qsTr("Not offered by your connected sources right now (e.g. the active account). Pick another model, or switch accounts in Settings.")
    }
    background: Rectangle {
        radius: Theme.radiusSm
        color: pop.visible ? Theme.bgActive : root.hovered ? Theme.bgHover : "transparent"
        border.width: root.visualFocus ? 2 : 0
        border.color: Theme.focusRing
    }

    Connections { target: Workspace; function onDevOpen(what) { if (what === "model") pop.open() } }

    T.Popup {
        id: pop
        // Decided when opening: mapToItem() is not a reactive binding.
        property bool openUp: false
        function placeForOpen() {
            const w = root.Window.window
            if (!w) { openUp = false; return }
            const top = root.mapToItem(null, 0, 0).y
            const below = w.height - top - root.height
            openUp = below < implicitHeight + Theme.spaceXl && top > below
        }
        y: openUp ? -height - Theme.spaceXs : root.height + Theme.spaceXs
        width: 500
        // As tall as the full list needs (up to 380), fixed while open so it never jumps
        // when filtering; a short list leaves no empty block below.
        property int fitHeight: 380
        function fit() {
            if (root.models.length === 0) { fitHeight = 260; return }
            const rows = root.providers.length * 28 + root.models.reduce((h, m) => h + (m.hint ? 42 : 32), 0) + 2 * Theme.spaceXs
            const nav = (root.providers.length + 1) * (Theme.sizeControlMd + Theme.spaceXxs) + 2 * Theme.spaceXs
            fitHeight = Math.min(380, 44 + 1 + Math.max(rows, nav))
        }
        height: fitHeight
        implicitHeight: fitHeight
        margins: Theme.spaceSm // stay inside the window
        padding: 0
        focus: true
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent
        onAboutToShow: { fit(); placeForOpen(); root.query = ""; search.text = ""; search.forceActiveFocus() }

        enter: Transition {
            ParallelAnimation {
                NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionFast }
                NumberAnimation { property: "scale"; from: 0.98; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
            }
        }
        exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast } }

        contentItem: Item {
            // No provider connected: models can only come from a provider's API.
            Column {
                visible: root.models.length === 0
                anchors.centerIn: parent
                width: parent.width - 2 * Theme.spaceXl
                spacing: Theme.spaceSm
                z: 2
                SxIcon { name: "plug"; size: 20; color: Theme.textMuted; anchors.horizontalCenter: parent.horizontalCenter }
                SxLabel { width: parent.width; horizontalAlignment: Text.AlignHCenter; text: qsTr("No provider connected"); font.weight: Theme.fontWeightMedium }
                SxLabel {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    muted: true
                    text: qsTr("Add an API key in Settings → Models. Its models, with their real context windows, appear here.")
                }
                SxButton {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Open providers")
                    variant: "primary"
                    onClicked: { pop.close(); Workspace.devOpen("settings:providers") }
                }
            }
            SxTextField {
                id: search
                visible: root.models.length > 0
                width: parent.width
                implicitHeight: 44
                variant: "plain"
                iconName: "search"
                leftPadding: Theme.spaceSm + Theme.spaceMd + Theme.sizeIconSm + Theme.spaceMd
                placeholderText: qsTr("Search all models")
                onTextChanged: root.query = text
                Keys.onReturnPressed: if (root.filtered.length > 0) { root.picked(root.filtered[0].id); pop.close() }
            }
            Rectangle { id: sep; visible: root.models.length > 0; y: search.height; width: parent.width; height: 1; color: Theme.border }

            // Provider nav
            Column {
                id: nav
                visible: root.models.length > 0
                y: sep.y + 1 + Theme.spaceXs
                x: Theme.spaceXs
                width: 140
                spacing: Theme.spaceXxs
                opacity: root.query.length > 0 ? 0.45 : 1
                Repeater {
                    model: [{ id: "all", label: qsTr("All models") }].concat(root.providers)
                    delegate: T.ItemDelegate {
                        id: pv
                        required property var modelData
                        readonly property bool selected: root.query.length === 0 && root.browse === modelData.id
                        width: nav.width
                        implicitHeight: Theme.sizeControlMd
                        hoverEnabled: true
                        leftPadding: Theme.spaceSm + 2
                        rightPadding: Theme.spaceSm
                        onClicked: { root.browse = modelData.id; search.text = "" }
                        contentItem: Item {
                            SxLabel {
                                anchors.left: parent.left
                                anchors.verticalCenter: parent.verticalCenter
                                text: pv.modelData.label
                                color: pv.selected || pv.hovered ? Theme.textPrimary : Theme.textSecondary
                                font.weight: pv.selected ? Theme.fontWeightMedium : Theme.fontWeightRegular
                            }
                            SxLabel {
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                text: root.countFor(pv.modelData.id)
                                muted: true
                                font.pixelSize: Theme.fontSizeXs
                            }
                        }
                        background: Rectangle { radius: Theme.radiusSm; color: pv.selected ? Theme.bgActive : pv.hovered ? Theme.bgHover : "transparent" }
                    }
                }
            }
            Rectangle { visible: root.models.length > 0; x: nav.x + nav.width + Theme.spaceXs; y: sep.y + 1; width: 1; height: parent.height - y; color: Theme.border }

            // Models
            ListView {
                id: list
                visible: root.models.length > 0
                x: nav.x + nav.width + Theme.spaceSm + 1
                y: sep.y + 1
                width: parent.width - x
                height: parent.height - y
                topMargin: Theme.spaceXs
                bottomMargin: Theme.spaceXs
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: root.rows
                delegate: T.ItemDelegate {
                    id: md
                    required property var modelData
                    readonly property bool isHeader: modelData.header === true
                    readonly property bool selected: !isHeader && modelData.id === root.currentId
                    width: list.width - Theme.spaceXs
                    implicitHeight: isHeader ? 28 : modelData.hint ? 42 : 32
                    enabled: !isHeader
                    hoverEnabled: true
                    leftPadding: Theme.spaceSm + 2
                    rightPadding: Theme.spaceSm + 2
                    onClicked: { root.picked(modelData.id); pop.close() }
                    contentItem: Item {
                        SxLabel {
                            visible: md.isHeader
                            anchors.left: parent.left
                            anchors.bottom: parent.bottom
                            anchors.bottomMargin: Theme.spaceXxs
                            text: md.isHeader ? root.providerLabel(md.modelData.provider) : ""
                            muted: true
                            font.pixelSize: Theme.fontSizeXs
                            font.weight: Theme.fontWeightMedium
                        }
                        Column {
                            visible: !md.isHeader
                            anchors.left: parent.left
                            anchors.right: meta.left
                            anchors.rightMargin: Theme.spaceSm
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 1
                            SxLabel { width: parent.width; text: md.modelData.label || md.modelData.id || ""; mono: md.modelData.mono !== false; font.pixelSize: Theme.fontSizeSm; font.weight: md.selected ? Theme.fontWeightMedium : Theme.fontWeightRegular }
                            SxLabel { width: parent.width; visible: text.length > 0; text: md.modelData.hint || ""; muted: true; font.pixelSize: Theme.fontSizeXs }
                        }
                        Row {
                            id: meta
                            visible: !md.isHeader
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: Theme.spaceSm
                            SxLabel { visible: text.length > 0; text: md.modelData.context ? qsTr("%1 context").arg(md.modelData.context) : ""; muted: true; font.pixelSize: Theme.fontSizeXs; anchors.verticalCenter: parent.verticalCenter }
                            SxLabel { visible: text.length > 0; text: md.modelData.note || ""; muted: true; font.pixelSize: Theme.fontSizeXs; anchors.verticalCenter: parent.verticalCenter }
                            SxIcon { name: "check"; size: Theme.sizeIconSm; color: Theme.textPrimary; opacity: md.selected ? 1 : 0; anchors.verticalCenter: parent.verticalCenter }
                        }
                    }
                    background: Rectangle { radius: Theme.radiusSm; color: md.hovered && !md.isHeader ? Theme.bgHover : "transparent" }
                }

                SxLabel {
                    anchors.centerIn: parent
                    visible: root.filtered.length === 0 && root.models.length > 0
                    text: qsTr("No model matches “%1”").arg(root.query)
                    muted: true
                }
            }
        }
        background: SxPopupBackground { radius: Theme.radiusLg }
    }
}
