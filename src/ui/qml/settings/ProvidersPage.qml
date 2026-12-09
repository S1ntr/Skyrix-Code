import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Settings → Models (kind "model": providers that run models) or Web search (kind "search").
ColumnLayout {
    id: page
    spacing: Theme.spaceLg
    property string kind: "model"
    // The "New provider" form takes the page's place while it is open.
    property bool creating: false

    property string query: ""
    onKindChanged: { query = ""; search.text = "" }
    function matches(p) {
        const q = query.trim().toLowerCase()
        return q.length === 0 || p.name.toLowerCase().indexOf(q) >= 0 || p.id.toLowerCase().indexOf(q) >= 0
    }
    function connectedCount(k) { return Providers.providers.filter(p => p.kind === k && p.connected).length }
    readonly property var rows: Providers.providers.filter(p => p.kind === page.kind && page.matches(p))
    readonly property var connectedRows: rows.filter(p => p.connected)
    readonly property var otherRows: rows.filter(p => !p.connected)

    Column {
        visible: !page.creating
        Layout.fillWidth: true
        spacing: Theme.spaceXs
        SxLabel { text: page.kind === "model" ? qsTr("Models") : qsTr("Web search"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
    }

    RowLayout {
        visible: !page.creating
        Layout.fillWidth: true
        spacing: Theme.spaceMd
        SxTextField {
            id: search
            Layout.fillWidth: true
            iconName: "search"
            placeholderText: page.kind === "model" ? qsTr("Search providers") : qsTr("Search providers")
            onTextChanged: page.query = text
            Keys.onEscapePressed: text = ""
        }
        // Any OpenAI-compatible server of the user's, as many as they like.
        SxButton {
            visible: page.kind === "model"
            text: qsTr("Add provider")
            iconName: "plus"
            onClicked: { form.reset(); page.creating = true }
        }
        // Only the exception is worth a line: without a secure store keys are not saved.
        Row {
            visible: !Providers.secureStorageAvailable
            spacing: Theme.spaceXs + 2
            SxIcon { name: "shield"; size: Theme.sizeIconSm; color: Theme.warning; anchors.verticalCenter: parent.verticalCenter }
            SxLabel {
                text: qsTr("Secure key storage unavailable: keys can't be saved")
                color: Theme.warning
                font.pixelSize: Theme.fontSizeSm
            }
        }
    }

    Flickable {
        id: flick
        visible: !page.creating
        Layout.fillWidth: true
        Layout.fillHeight: true
        contentHeight: list.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        Column {
            id: list
            width: flick.width - Theme.sizeScrollGutter // the scroll bar keeps its own lane
            spacing: Theme.spaceXxs

            SxLabel {
                visible: page.connectedRows.length > 0
                text: qsTr("Connected")
                muted: true
                font.pixelSize: Theme.fontSizeSm
                font.weight: Theme.fontWeightMedium
                height: 24
                leftPadding: Theme.spaceMd
            }
            Repeater {
                model: page.connectedRows
                delegate: ProviderRow { required property var modelData; p: modelData; objectName: "settings:provider:" + modelData.id }
            }
            Item { width: 1; height: Theme.spaceMd; visible: page.connectedRows.length > 0 }
            SxLabel {
                visible: page.otherRows.length > 0
                text: page.connectedRows.length > 0 ? qsTr("Available") : qsTr("Not connected yet")
                muted: true
                font.pixelSize: Theme.fontSizeSm
                font.weight: Theme.fontWeightMedium
                height: 24
                leftPadding: Theme.spaceMd
            }
            Repeater {
                model: page.otherRows
                delegate: ProviderRow { required property var modelData; p: modelData; objectName: "settings:provider:" + modelData.id }
            }
            SxLabel {
                visible: page.rows.length === 0
                width: parent.width
                topPadding: Theme.spaceXl
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("No provider matches “%1”.").arg(page.query.trim())
                muted: true
            }
        }
    }

    // --- New provider ---------------------------------------------------------
    // Header stays put (back on the left, create on the right); the fields scroll.
    ColumnLayout {
        id: form
        visible: page.creating
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: Theme.spaceLg
        readonly property string url: urlField.text.trim()
        readonly property bool urlOk: /^https?:\/\/[^\s]+$/.test(url)
        readonly property bool ready: nameField.text.trim().length > 0 && urlOk
        property string api: "openai" // or "anthropic"
        readonly property string endpoint: api === "anthropic" ? "/v1/messages" : "/chat/completions"
        function reset() { nameField.text = ""; urlField.text = ""; keyField.text = ""; api = "openai" }
        function create() {
            if (!ready) return
            const key = keyField.text.trim()
            const id = Providers.addCustomProvider(nameField.text, key.length > 0, api)
            if (id.length > 0) Providers.connectProvider(id, key, url)
            page.creating = false
        }
        Keys.onEscapePressed: page.creating = false

        // Fixed header: back, title with what this is, the action; a line below it.
        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceMd
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                SxIconButton { iconName: "chevron-left"; tooltip: qsTr("Back"); onClicked: page.creating = false }
                Column {
                    Layout.fillWidth: true
                    spacing: 2
                    SxLabel { text: qsTr("New provider"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
                    SxLabel { width: parent.width; text: qsTr("Connect any server that speaks the OpenAI or Anthropic API. Its models load from the server automatically."); secondary: true; font.pixelSize: Theme.fontSizeSm; wrapMode: Text.Wrap; elide: Text.ElideNone }
                }
                SxButton { text: qsTr("Create provider"); iconName: "check"; variant: "primary"; enabled: form.ready; onClicked: form.create() }
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }
        }

        Flickable {
            id: formFlick
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: fields.implicitHeight + Theme.spaceXl
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            T.ScrollBar.vertical: SxScrollBar {}
            Column {
                id: fields
                width: Math.min(formFlick.width - Theme.sizeScrollGutter, 620)
                spacing: Theme.spaceXl

                // A titled card of fields.
                component Section: Column {
                    property string title
                    default property alias content: cardBody.data
                    width: parent.width
                    spacing: Theme.spaceSm
                    SxLabel { text: parent.title; muted: true; font.pixelSize: Theme.fontSizeSm; font.weight: Theme.fontWeightMedium }
                    Rectangle {
                        width: parent.width
                        height: cardBody.implicitHeight + 2 * Theme.spaceLg
                        radius: Theme.radiusLg
                        color: Theme.bgSurface
                        border.width: 1
                        border.color: Theme.border
                        Column {
                            id: cardBody
                            x: Theme.spaceLg
                            y: Theme.spaceLg
                            width: parent.width - 2 * Theme.spaceLg
                            spacing: Theme.spaceLg
                        }
                    }
                }
                component Field: Column {
                    property string label
                    property string hint
                    property bool error: false
                    default property alias control: slot.data
                    width: parent.width
                    spacing: Theme.spaceXs + 2
                    SxLabel { text: parent.label; font.weight: Theme.fontWeightMedium }
                    Item { id: slot; width: parent.width; height: childrenRect.height }
                    SxLabel {
                        visible: parent.hint.length > 0
                        width: parent.width
                        text: parent.hint
                        color: parent.error ? Theme.danger : Theme.textMuted
                        font.pixelSize: Theme.fontSizeSm
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                }

                Section {
                    title: qsTr("Provider")
                    Field {
                        label: qsTr("Name")
                        hint: qsTr("Shown in the model picker and in usage.")
                        SxTextField {
                            id: nameField
                            width: parent.width
                            placeholderText: qsTr("e.g. My server")
                            onAccepted: urlField.forceActiveFocus()
                        }
                    }
                    Field {
                        label: qsTr("API")
                        // Which interface the server speaks: two options, the chosen one highlighted.
                        Column {
                            width: parent.width
                            spacing: Theme.spaceSm
                            Repeater {
                                model: [
                                    { id: "openai", icon: "plug", title: qsTr("OpenAI-compatible"),
                                      text: qsTr("Chat Completions with a model list: vLLM, LiteLLM, Together, Fireworks and most local servers.") },
                                    { id: "anthropic", icon: "sparkle", title: qsTr("Anthropic-compatible"),
                                      text: qsTr("Messages API with a model list: gateways and proxies in front of Claude, and servers that copy its API.") }
                                ]
                                delegate: Rectangle {
                                    id: opt
                                    required property var modelData
                                    readonly property bool chosen: form.api === modelData.id
                                    width: parent.width
                                    height: optRow.implicitHeight + 2 * Theme.spaceMd
                                    radius: Theme.radiusMd
                                    color: chosen ? Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.07)
                                                  : optHover.hovered ? Theme.bgHover : "transparent"
                                    border.width: 1
                                    border.color: chosen ? Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.55) : Theme.border
                                    Behavior on color { ColorAnimation { duration: Theme.motionFast } }
                                    HoverHandler { id: optHover; cursorShape: Qt.PointingHandCursor }
                                    TapHandler { onTapped: form.api = opt.modelData.id }
                                    RowLayout {
                                        id: optRow
                                        x: Theme.spaceMd
                                        width: parent.width - 2 * Theme.spaceMd
                                        anchors.verticalCenter: parent.verticalCenter
                                        spacing: Theme.spaceMd
                                        Rectangle {
                                            width: 32; height: 32; radius: Theme.radiusMd
                                            color: Theme.bgActive
                                            SxIcon { anchors.centerIn: parent; name: opt.modelData.icon; size: Theme.sizeIconMd; color: Theme.textPrimary }
                                        }
                                        Column {
                                            Layout.fillWidth: true
                                            spacing: 2
                                            SxLabel { text: opt.modelData.title; font.weight: Theme.fontWeightMedium }
                                            SxLabel {
                                                width: parent.width
                                                text: opt.modelData.text
                                                secondary: true
                                                font.pixelSize: Theme.fontSizeSm
                                                wrapMode: Text.Wrap
                                                elide: Text.ElideNone
                                            }
                                        }
                                        SxIcon { name: "check"; size: Theme.sizeIconMd; color: Theme.accent; opacity: opt.chosen ? 1 : 0 }
                                    }
                                }
                            }
                        }
                    }
                }

                Section {
                    title: qsTr("Connection")
                    Field {
                        label: qsTr("Base URL")
                        error: form.url.length > 0 && !form.urlOk
                        hint: error ? qsTr("Starts with http:// or https://")
                                    : form.urlOk ? qsTr("Requests go to %1%2").arg(form.url.replace(/\/+$/, "")).arg(form.endpoint)
                                    : form.api === "anthropic" ? qsTr("The address before /v1/messages, without /v1.")
                                                               : qsTr("The address before /chat/completions, usually ending in /v1.")
                        SxTextField {
                            id: urlField
                            width: parent.width
                            iconName: "globe"
                            placeholderText: form.api === "anthropic" ? "https://api.example.com" : "https://api.example.com/v1"
                            onAccepted: keyField.forceActiveFocus()
                        }
                    }
                    Field {
                        label: qsTr("API key")
                        hint: qsTr("Optional. Leave empty for a server without a key; keys stay in the system's secure storage.")
                        RowLayout {
                            width: parent.width
                            spacing: Theme.spaceXs
                            SxTextField {
                                id: keyField
                                Layout.fillWidth: true
                                iconName: "key"
                                echoMode: showKey.checked ? TextInput.Normal : TextInput.Password
                                placeholderText: qsTr("Optional")
                                onAccepted: form.create()
                            }
                            SxIconButton {
                                id: showKey
                                checkable: true
                                iconName: checked ? "eye-off" : "eye"
                                tooltip: checked ? qsTr("Hide key") : qsTr("Show key")
                            }
                        }
                    }
                }
            }
        }
    }
}
