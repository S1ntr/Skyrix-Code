import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// One provider in Settings → Models. Collapsed it states the connection;
// "Connect" opens an inline key form; the trash icon asks before removing.
Rectangle {
    id: root
    property var p   // row from Providers.providers
    property bool editing: false
    property bool confirmingRemove: false

    readonly property bool checking: p.status === "checking"
    readonly property bool failed: p.status === "invalid" || p.status === "error"
    readonly property bool formOpen: (editing || failed || checking) && !confirmingRemove

    width: parent ? parent.width : 0
    implicitHeight: col.implicitHeight + 2 * Theme.spaceMd
    radius: Theme.radiusLg
    color: formOpen || confirmingRemove ? Theme.bgSurface : hover.hovered ? Theme.bgHover : "transparent"
    border.width: formOpen || confirmingRemove ? 1 : 0
    border.color: Theme.border
    HoverHandler { id: hover }

    onCheckingChanged: if (!checking && p.status === "connected") { editing = false; keyField.text = "" }

    Connections { target: Workspace; function onDevOpen(what) { if (what === "form:" + root.p.id) root.editing = true } }

    function submit() {
        Providers.connectProvider(p.id, keyField.text, urlField.text)
    }

    ColumnLayout {
        id: col
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: Theme.spaceMd
        spacing: Theme.spaceMd

        // Summary line
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceMd

            ProviderLogo { logo: root.p.logo; monogram: root.p.monogram; dimmed: !root.p.connected }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                SxLabel { text: root.p.name; font.weight: Theme.fontWeightMedium; Layout.fillWidth: true }
                Row {
                    // Nothing to say for a provider not set up: the group title says it.
                    visible: statusText.text.length > 0
                    spacing: Theme.spaceXs + 2
                    Rectangle {
                        width: 6; height: 6; radius: 3
                        anchors.verticalCenter: parent.verticalCenter
                        visible: root.p.connected && root.p.status === "connected"
                        color: Theme.success
                    }
                    SxSignalDot { visible: root.checking; running: root.checking; size: 6; anchors.verticalCenter: parent.verticalCenter }
                    SxLabel {
                        id: statusText
                        font.pixelSize: Theme.fontSizeSm
                        color: root.p.status === "invalid" ? Theme.danger
                             : root.p.status === "error" ? Theme.warning
                             : root.p.connected ? Theme.textSecondary : Theme.textMuted
                        text: {
                            if (root.checking) return root.p.needsKey ? qsTr("Checking the key with %1…").arg(root.p.name)
                                                                     : qsTr("Connecting to %1…").arg(root.p.name)
                            if (root.p.status === "invalid") return qsTr("Invalid API key")
                            if (root.p.status === "error" && !root.p.connected) return qsTr("Could not connect")
                            if (root.p.builtIn) return qsTr("Built in, no key needed")
                            if (root.p.connected) {
                                let t = qsTr("Connected")
                                if (root.p.kind === "model") t += ", " + qsTr("%n models", "", root.p.modelCount || 0)
                                return t
                            }
                            return ""
                        }
                    }
                    SxLabel {
                        visible: root.p.connected && root.p.fetchedAt.length > 0 && !root.checking
                        text: qsTr("updated %1").arg(root.p.fetchedAt)
                        muted: true
                        font.pixelSize: Theme.fontSizeSm
                    }
                }
            }

            SxLabel {
                visible: root.p.connected && root.p.keyHint.length > 0
                text: root.p.keyHint
                mono: true
                muted: true
                font.pixelSize: Theme.fontSizeSm
            }
            SxIconButton {
                visible: root.p.connected && root.p.kind === "model" && !root.checking
                iconName: "refresh"
                tooltip: qsTr("Fetch the model list again")
                onClicked: Providers.refresh(root.p.id)
            }
            SxIconButton {
                // The user's own providers can always be deleted, connected or not.
                visible: (root.p.connected && !root.p.builtIn || root.p.custom) && !root.checking
                iconName: "trash"
                tooltip: root.p.custom ? qsTr("Delete provider")
                       : root.p.needsKey ? qsTr("Remove key") : qsTr("Disconnect")
                onClicked: root.confirmingRemove = true
            }
            SxButton {
                visible: !root.p.connected && !root.formOpen
                text: root.p.needsKey ? qsTr("Add key") : qsTr("Set up")
                iconName: root.p.needsKey ? "key" : "plug"
                onClicked: { root.editing = true; keyField.forceActiveFocus() }
            }
        }

        // Inline key form
        ColumnLayout {
            visible: root.formOpen
            Layout.fillWidth: true
            Layout.leftMargin: 36 + Theme.spaceMd
            spacing: Theme.spaceSm

            SxTextField {
                id: urlField
                visible: root.p.urlConfigurable
                Layout.fillWidth: true
                // The user's own server: its API address, usually with /v1 (tried when missing).
                placeholderText: root.p.id === "searxng" ? "https://searx.example.org"
                               : root.p.custom ? "https://api.example.com/v1" : "http://127.0.0.1:11434"
                text: root.p.baseUrl
                font.family: Theme.fontMonoResolved
                enabled: !root.checking
            }
            RowLayout {
                visible: root.p.needsKey
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                SxTextField {
                    id: keyField
                    Layout.fillWidth: true
                    iconName: "key"
                    placeholderText: root.p.placeholder.length > 0 ? qsTr("API key (%1)").arg(root.p.placeholder) : qsTr("API key")
                    echoMode: reveal.checked ? TextInput.Normal : TextInput.Password
                    font.family: Theme.fontMonoResolved
                    enabled: !root.checking
                    inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                    Keys.onReturnPressed: root.submit()
                    Keys.onEscapePressed: root.editing = false
                }
                SxIconButton {
                    id: reveal
                    checkable: true
                    iconName: checked ? "eye-off" : "eye"
                    tooltip: checked ? qsTr("Hide key") : qsTr("Show key")
                }
            }

            SxLabel {
                visible: root.failed && root.p.message.length > 0
                Layout.fillWidth: true
                text: root.p.message
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                color: root.p.status === "invalid" ? Theme.danger : Theme.warning
                font.pixelSize: Theme.fontSizeSm
            }

            SxSignalLine { visible: root.checking; running: true; Layout.fillWidth: true }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                SxButton {
                    variant: "primary"
                    text: root.checking ? qsTr("Checking…") : root.p.needsKey ? qsTr("Check and save") : qsTr("Connect")
                    enabled: !root.checking && (!root.p.needsKey || keyField.text.trim().length > 0)
                    onClicked: root.submit()
                }
                SxButton {
                    variant: "ghost"
                    text: qsTr("Cancel")
                    enabled: !root.checking
                    onClicked: { root.editing = false; keyField.text = ""; if (root.failed) Providers.dismissError(root.p.id) }
                }
                Item { Layout.fillWidth: true }
                T.AbstractButton {
                    visible: root.p.keyUrl.length > 0
                    implicitWidth: contentItem.implicitWidth
                    implicitHeight: Theme.sizeControlMd
                    hoverEnabled: true
                    onClicked: Qt.openUrlExternally(root.p.keyUrl)
                    contentItem: Row {
                        spacing: Theme.spaceXs
                        anchors.verticalCenter: parent ? parent.verticalCenter : undefined
                        SxLabel {
                            text: root.p.needsKey ? qsTr("Get a key") : qsTr("Documentation")
                            font.pixelSize: Theme.fontSizeSm
                            color: parent.parent.hovered ? Theme.textPrimary : Theme.textSecondary
                            font.underline: parent.parent.hovered
                        }
                        SxIcon { name: "external"; size: 12; color: Theme.textMuted; anchors.verticalCenter: parent.verticalCenter }
                    }
                }
            }
        }

        // Remove confirmation
        RowLayout {
            visible: root.confirmingRemove
            Layout.fillWidth: true
            Layout.leftMargin: 36 + Theme.spaceMd
            spacing: Theme.spaceSm
            SxIcon { name: "alert"; size: Theme.sizeIconSm; color: Theme.danger }
            SxLabel {
                Layout.fillWidth: true
                text: root.p.custom ? qsTr("Delete %1? Its address and key are removed; sessions on its models stop working.").arg(root.p.name)
                    : root.p.needsKey ? qsTr("Remove the %1 key from this computer? Sessions on its models stop working until you add a key again.").arg(root.p.name)
                                      : qsTr("Disconnect %1?").arg(root.p.name)
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                font.pixelSize: Theme.fontSizeSm
            }
            SxButton {
                variant: "danger"
                text: root.p.custom ? qsTr("Delete") : qsTr("Remove")
                onClicked: { Providers.removeProvider(root.p.id); root.confirmingRemove = false; root.editing = false }
            }
            SxButton { variant: "ghost"; text: qsTr("Cancel"); onClicked: root.confirmingRemove = false }
        }
    }
}
