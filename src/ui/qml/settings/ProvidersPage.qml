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
            width: flick.width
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
        function reset() { nameField.text = ""; urlField.text = ""; keyField.text = "" }
        function create() {
            if (!ready) return
            const key = keyField.text.trim()
            const id = Providers.addCustomProvider(nameField.text, key.length > 0)
            if (id.length > 0) Providers.connectProvider(id, key, url)
            page.creating = false
        }
        Keys.onEscapePressed: page.creating = false

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceSm
            SxIconButton { iconName: "chevron-left"; tooltip: qsTr("Back"); onClicked: page.creating = false }
            SxLabel { Layout.fillWidth: true; text: qsTr("New provider"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
            SxButton { text: qsTr("Create provider"); variant: "primary"; enabled: form.ready; onClicked: form.create() }
        }

        Flickable {
            id: formFlick
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: fields.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            T.ScrollBar.vertical: SxScrollBar {}
            Column {
                id: fields
                width: Math.min(formFlick.width, 560)
                spacing: Theme.spaceLg

                Column {
                    width: parent.width
                    spacing: Theme.spaceXs
                    SxLabel { text: qsTr("Name"); font.weight: Theme.fontWeightMedium }
                    SxTextField {
                        id: nameField
                        width: parent.width
                        placeholderText: qsTr("e.g. My server")
                        onAccepted: urlField.forceActiveFocus()
                    }
                }
                Column {
                    width: parent.width
                    spacing: Theme.spaceXs
                    SxLabel { text: qsTr("API"); font.weight: Theme.fontWeightMedium }
                    SxSegmented { options: [{ id: "openai", label: qsTr("OpenAI-compatible") }]; currentId: "openai" }
                    SxLabel {
                        width: parent.width
                        text: qsTr("Chat Completions and a model list, as vLLM, LiteLLM, Together, Fireworks and most local servers offer.")
                        secondary: true
                        font.pixelSize: Theme.fontSizeSm
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                }
                Column {
                    width: parent.width
                    spacing: Theme.spaceXs
                    SxLabel { text: qsTr("Base URL"); font.weight: Theme.fontWeightMedium }
                    SxTextField {
                        id: urlField
                        width: parent.width
                        placeholderText: "https://api.example.com/v1"
                        onAccepted: keyField.forceActiveFocus()
                    }
                    SxLabel {
                        width: parent.width
                        text: form.url.length > 0 && !form.urlOk ? qsTr("Starts with http:// or https://")
                              : qsTr("The address before /chat/completions and /models, usually ending in /v1.")
                        color: form.url.length > 0 && !form.urlOk ? Theme.danger : Theme.textSecondary
                        font.pixelSize: Theme.fontSizeSm
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                }
                Column {
                    width: parent.width
                    spacing: Theme.spaceXs
                    SxLabel { text: qsTr("API key"); font.weight: Theme.fontWeightMedium }
                    SxTextField {
                        id: keyField
                        width: parent.width
                        echoMode: TextInput.Password
                        placeholderText: qsTr("Optional")
                        onAccepted: form.create()
                    }
                    SxLabel {
                        width: parent.width
                        text: qsTr("Leave empty for a server without a key. Keys are kept in the system's secure storage.")
                        secondary: true
                        font.pixelSize: Theme.fontSizeSm
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                }
            }
        }
    }
}
