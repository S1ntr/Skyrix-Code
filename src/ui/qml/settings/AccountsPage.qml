import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Settings → Subscriptions: subscription plans per service, several accounts
// each, one active. Sign-in runs the service's official app in its own window.
ColumnLayout {
    id: page
    // Which services show all their accounts, by id: kept here because Accounts.services is
    // sent again whenever usage refreshes (every few minutes), which rebuilds the rows.
    property var openServices: ({})
    function setOpen(id, open) {
        const next = Object.assign({}, openServices)
        next[id] = open
        openServices = next
    }
    spacing: Theme.spaceLg
    Component.onCompleted: Accounts.refreshInfo()
    onVisibleChanged: if (visible) Accounts.refreshInfo()

    Column {
        Layout.fillWidth: true
        spacing: Theme.spaceXs
        SxLabel { text: qsTr("Subscriptions"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
        // Quiet, but always there: whose terms apply to a subscription used here.
        SxLabel {
            objectName: "settings:subscriptions-terms"
            width: parent.width
            text: qsTr("Runs through the provider's official CLI. Your use is subject to the provider's terms.")
            muted: true
            font.pixelSize: Theme.fontSizeSm
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }
    }

    Flickable {
        id: flick
        Layout.fillWidth: true
        Layout.fillHeight: true
        contentHeight: list.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        Column {
            id: list
            width: flick.width - Theme.sizeScrollGutter // the scroll bar keeps its own lane
            spacing: Theme.spaceMd

            Repeater {
                model: Accounts.services
                delegate: Rectangle {
                    id: svc
                    required property var modelData
                    objectName: "settings:service:" + modelData.id
                    readonly property bool available: modelData.supported && modelData.installed
                    // Installing the official CLI from here: "" | installing | failed.
                    readonly property string setupState: (modelData.setup && modelData.setup.state) || ""
                    readonly property string setupMessage: (modelData.setup && modelData.setup.message) || ""
                    // Folded: only the account in use, with its usage; open: every account to pick.
                    readonly property bool open: page.openServices[modelData.id] === true
                    readonly property var accounts: modelData.accounts || []
                    readonly property bool foldable: accounts.length > 1
                    readonly property var shown: {
                        if (open || !foldable) return accounts
                        const a = accounts.filter(x => x.active)
                        return a.length > 0 ? a : accounts.slice(0, 1)
                    }
                    width: list.width
                    implicitHeight: svcCol.implicitHeight + 2 * Theme.spaceMd
                    radius: Theme.radiusLg
                    color: "transparent"
                    border.width: 1
                    border.color: Theme.border

                    ColumnLayout {
                        id: svcCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: Theme.spaceMd
                        spacing: Theme.spaceSm

                        RowLayout {
                            id: svcHead
                            Layout.fillWidth: true
                            spacing: Theme.spaceMd
                            // The header opens and folds the list of accounts.
                            TapHandler { enabled: svc.foldable; onTapped: page.setOpen(svc.modelData.id, !svc.open) }
                            HoverHandler { id: headHover; enabled: svc.foldable; cursorShape: Qt.PointingHandCursor }
                            ProviderLogo {
                                id: logo
                                logo: svc.modelData.logo
                                monogram: svc.modelData.name.substring(0, 2).toUpperCase()
                                dimmed: !svc.available
                            }
                            ColumnLayout {
                                spacing: 2
                                // Not installed: the line about installing gets the room (and wraps).
                                Layout.fillWidth: !svc.modelData.installed
                                SxLabel { text: svc.modelData.name; font.weight: Theme.fontWeightMedium }
                                SxLabel {
                                    Layout.fillWidth: !svc.modelData.installed
                                    font.pixelSize: Theme.fontSizeSm
                                    muted: true
                                    wrapMode: Text.Wrap
                                    elide: Text.ElideNone
                                    text: !svc.modelData.supported ? qsTr("Coming soon")
                                        : svc.setupState === "installing" ? (svc.setupMessage || qsTr("Installing…"))
                                        : !svc.modelData.installed ? qsTr("Not installed. Install sets it up and opens sign-in.")
                                        : svc.modelData.accounts.length === 0 ? qsTr("No account yet")
                                        : qsTr("%n accounts", "", svc.modelData.accounts.length || 0)
                                }
                            }
                            SxIcon {
                                visible: svc.foldable && svc.modelData.installed
                                name: "chevron-down"
                                size: Theme.sizeIconSm
                                color: headHover.hovered ? Theme.textSecondary : Theme.textMuted
                                rotation: svc.open ? 180 : 0
                                Behavior on rotation { enabled: !Theme.reduceMotion; NumberAnimation { duration: Theme.motionFast } }
                            }
                            Item { visible: svc.modelData.installed; Layout.fillWidth: true }
                            SxProgressRing {
                                visible: svc.setupState === "installing"
                                size: Theme.sizeIconMd
                                value: 0.3
                                fillColor: Theme.textSecondary
                                RotationAnimator on rotation {
                                    running: (svc.setupState === "installing") && Theme.ambient
                                    from: 0; to: 360; duration: 900; loops: Animation.Infinite
                                }
                            }
                            // Not installed: one click installs the official CLI and opens sign-in.
                            SxButton {
                                objectName: "settings:install:" + svc.modelData.id
                                visible: svc.modelData.supported && !svc.modelData.installed && svc.setupState !== "installing"
                                text: svc.setupState === "failed" ? qsTr("Try again") : qsTr("Install")
                                iconName: "download"
                                variant: "primary"
                                onClicked: Accounts.install(svc.modelData.id)
                            }
                            SxButton {
                                // Antigravity keeps one sign-in for the whole system: one account.
                                visible: svc.available && !(svc.modelData.single && svc.modelData.accounts.length > 0)
                                // OpenCode runs without an account: adding one does not sign in.
                                text: svc.modelData.accounts.length === 0 && !svc.modelData.loginOptional
                                      ? qsTr("Sign in") : qsTr("Add account")
                                iconName: "plus"
                                onClicked: Accounts.addAccount(svc.modelData.id)
                            }
                        }

                        // Why installing failed: what the installer said last.
                        SxLabel {
                            visible: svc.setupState === "failed" && !svc.modelData.installed
                            Layout.fillWidth: true
                            Layout.leftMargin: logo.width + svcHead.spacing // under the name
                            text: qsTr("Couldn't install it: %1").arg(svc.setupMessage)
                            color: Theme.danger
                            font.pixelSize: Theme.fontSizeSm
                            wrapMode: Text.Wrap
                            elide: Text.ElideNone
                        }

                        Repeater {
                            model: svc.shown
                            delegate: AccountRow {
                                required property var modelData
                                Layout.fillWidth: true
                                account: modelData
                                service: svc.modelData.id
                                loginOptional: svc.modelData.loginOptional
                                limits: svc.modelData.limits
                                single: svc.accounts.length === 1
                                onPicked: page.setOpen(svc.modelData.id, false) // picked: folds back to it
                            }
                        }
                        // Folded: how many more there are, one click away.
                        T.AbstractButton {
                            id: more
                            visible: svc.foldable && !svc.open
                            Layout.fillWidth: true
                            implicitHeight: Theme.sizeControlSm
                            hoverEnabled: true
                            onClicked: page.setOpen(svc.modelData.id, true)
                            background: Rectangle { radius: Theme.radiusSm; color: more.hovered ? Theme.bgHover : "transparent" }
                            contentItem: SxLabel {
                                leftPadding: Theme.spaceMd
                                verticalAlignment: Text.AlignVCenter
                                text: qsTr("%n other accounts", "", svc.accounts.length - 1)
                                font.pixelSize: Theme.fontSizeSm
                                color: more.hovered ? Theme.textPrimary : Theme.textMuted
                            }
                        }
                    }
                }
            }
        }
    }

    component Meter: ColumnLayout {
        id: meter
        property string label
        property real value: -1
        property string resets
        spacing: 3
        // Same width in every row so the meters line up across accounts; narrower when the
        // window is, so the name and the actions keep their room.
        Layout.fillWidth: true
        Layout.preferredWidth: 120
        Layout.minimumWidth: 64
        Layout.maximumWidth: 120
        RowLayout {
            spacing: Theme.spaceXs
            SxLabel { text: meter.label; muted: true; font.pixelSize: Theme.fontSizeXs }
            Item { Layout.fillWidth: true }
            SxLabel {
                text: meter.value >= 0 ? Math.round(meter.value * 100) + "%" : "–"
                font.pixelSize: Theme.fontSizeXs
                font.features: { "tnum": 1 }
                secondary: true
            }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 4
            radius: 2
            color: Theme.borderStrong // visible on the active row (bgActive) too
            Rectangle {
                width: parent.width * Math.max(0, Math.min(1, meter.value))
                height: parent.height
                radius: 2
                color: meter.value > 0.9 ? Theme.danger : meter.value > 0.75 ? Theme.warning : Theme.textSecondary
            }
        }
        HoverHandler { id: meterHover }
        SxToolTip {
            visible: meterHover.hovered
            text: meter.value < 0 ? qsTr("Not reported yet")
                : meter.resets.length > 0 ? qsTr("Resets %1").arg(new Date(meter.resets).toLocaleString(Qt.locale(), Locale.ShortFormat))
                : ""
        }
    }

    component AccountRow: Rectangle {
        id: row
        property var account
        property string service
        property bool loginOptional: false // usable without signing in (OpenCode's free models)
        property bool limits: true // every account of the service has plan limits
        // A window shows once it is known; before anything is, the two usual ones.
        readonly property bool limitsKnown: account.fiveHour >= 0 || account.weekly >= 0 || account.monthly >= 0
        // OpenCode tells a Go plan's limits only to its API key.
        readonly property bool takesKey: service === "opencode" && (account.limitsKey || account.plan.split(", ").includes("go"))
        property bool keying: false
        property string keyError: ""
        // OpenCode with no account: its free models; signing in (Zen, Go) stays on offer.
        readonly property bool anonymous: loginOptional && account.plan === "free"
        property bool single: false
        property bool editing: false
        property bool confirming: false
        readonly property string busy: account.busy
        signal picked()

        implicitHeight: rowCol.implicitHeight + 2 * Theme.spaceSm
        radius: Theme.radiusMd
        color: account.active ? Theme.bgActive : hover.hovered ? Theme.bgHover : "transparent"
        border.width: account.active ? 1 : 0
        border.color: Theme.borderStrong
        HoverHandler { id: hover }

        ColumnLayout {
            id: rowCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: Theme.spaceSm
            anchors.leftMargin: Theme.spaceMd
            spacing: Theme.spaceXs

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceMd

                // Active marker / switch: one click makes this the account in use.
                T.AbstractButton {
                    id: pick
                    implicitWidth: 18
                    implicitHeight: 18
                    enabled: !row.account.active && row.account.signedIn
                    hoverEnabled: true
                    onClicked: { Accounts.setActive(row.account.id); row.picked() }
                    Accessible.name: qsTr("Use this account")
                    contentItem: Item {}
                    background: Rectangle {
                        radius: 9
                        color: "transparent"
                        border.width: row.account.active ? 5 : 1.5
                        border.color: row.account.active ? Theme.textPrimary
                                    : pick.hovered ? Theme.textSecondary : Theme.borderStrong
                    }
                    SxToolTip { visible: pick.hovered && pick.enabled; text: qsTr("Use this account") }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    // The name with its badges keeps its room; the meters get narrower first.
                    Layout.minimumWidth: Math.min(nameRow.implicitWidth, Theme.sizeControlMd * 5)
                    spacing: 1
                    RowLayout {
                        id: nameRow
                        Layout.fillWidth: true
                        spacing: Theme.spaceSm
                        visible: !row.editing
                        SxLabel {
                            // A long name gives way (elided) before the badges and the actions do.
                            // Whole pixels: a layout rounds a fractional width down, which elides.
                            Layout.fillWidth: true
                            Layout.preferredWidth: Math.ceil(implicitWidth)
                            Layout.maximumWidth: Math.ceil(implicitWidth)
                            elide: Text.ElideRight
                            text: row.account.label.length > 0 ? row.account.label
                                : row.account.email.length > 0 ? row.account.email
                                : row.anonymous ? qsTr("No account") : qsTr("New account")
                            font.weight: Theme.fontWeightMedium
                        }
                        // Plan badge: a filled tone with whole-pixel geometry (a hairline
                        // border on a half pixel looked blurred).
                        Rectangle {
                            id: planBadge
                            // Free cannot run Claude Code: said in the warning colour.
                            readonly property bool free: row.account.plan === "free" && row.service === "claude"
                            visible: row.account.plan.length > 0
                            radius: Theme.radiusXs
                            color: free ? Qt.rgba(Theme.warning.r, Theme.warning.g, Theme.warning.b, 0.14) : Theme.bgHover
                            border.width: 0
                            implicitWidth: Math.round(planLabel.implicitWidth) + 2 * Theme.spaceSm
                            implicitHeight: 18
                            SxLabel {
                                id: planLabel
                                x: Theme.spaceSm
                                y: Math.round((parent.height - height) / 2)
                                text: row.account.plan.charAt(0).toUpperCase() + row.account.plan.slice(1)
                                font.pixelSize: Theme.fontSizeXs
                                font.weight: Theme.fontWeightMedium
                                color: planBadge.free ? Theme.warning : Theme.textSecondary
                            }
                            HoverHandler { id: planHover }
                            SxToolTip {
                                visible: (planBadge.free || row.anonymous) && planHover.hovered
                                text: row.anonymous
                                      ? qsTr("OpenCode's free models, no account needed. Sign in to use Zen or Go.")
                                      : qsTr("Claude Code needs a Pro or Max plan. This account is not used for sessions until it has one.")
                            }
                        }
                        SxLabel {
                            visible: row.account.active
                            text: qsTr("In use")
                            font.pixelSize: Theme.fontSizeXs
                            muted: true
                        }
                        Item { Layout.fillWidth: true }
                    }
                    SxTextField {
                        id: labelField
                        visible: row.editing
                        Layout.fillWidth: true
                        placeholderText: qsTr("Description, e.g. Work Max")
                        onAccepted: { Accounts.rename(row.account.id, text); row.editing = false }
                        Keys.onEscapePressed: row.editing = false
                    }
                    SxLabel {
                        // fillWidth lets this column (and with it the row) take the free
                        // width, so meters and actions line up across accounts.
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        font.pixelSize: Theme.fontSizeSm
                        muted: !row.busy.length
                        color: row.busy.length > 0 ? Theme.textSecondary
                             : !row.account.signedIn ? Theme.warning : Theme.textMuted
                        text: row.busy === "signing-in" ? qsTr("Finish signing in in the window that opened…")
                            : row.busy === "checking" ? qsTr("Checking…")
                            : row.busy === "removing" ? qsTr("Signing out…")
                            : !row.account.signedIn ? qsTr("Not signed in")
                            : row.anonymous ? qsTr("Free models · sign in for Zen or Go")
                            : row.account.label.length > 0 ? row.account.email : qsTr("Signed in")
                    }
                }

                Meter {
                    visible: row.account.signedIn && (row.limitsKnown ? row.account.fiveHour >= 0 : row.limits)
                    label: qsTr("5-hour")
                    value: row.account.fiveHour
                    resets: row.account.fiveHourResets
                }
                Meter {
                    visible: row.account.signedIn && (row.limitsKnown ? row.account.weekly >= 0 : row.limits)
                    label: qsTr("Weekly")
                    value: row.account.weekly
                    resets: row.account.weeklyResets
                }
                Meter {
                    visible: row.account.signedIn && row.account.monthly >= 0
                    label: qsTr("Monthly")
                    value: row.account.monthly
                    resets: row.account.monthlyResets
                }
                SxIconButton {
                    visible: row.takesKey
                    iconName: "key"
                    size: Theme.sizeControlSm
                    iconSize: Theme.sizeIconSm
                    active: row.keying
                    tooltip: row.account.limitsError.length > 0 ? row.account.limitsError : qsTr("Go API key for the limits")
                    onClicked: { row.keyError = ""; keyField.text = ""; row.keying = !row.keying; if (row.keying) keyField.forceActiveFocus() }
                }

                SxButton {
                    visible: (!row.account.signedIn || row.anonymous) && row.busy.length === 0
                    text: qsTr("Sign in")
                    onClicked: Accounts.signIn(row.account.id)
                }
                SxIconButton {
                    iconName: "pencil"
                    size: Theme.sizeControlSm
                    iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Edit description")
                    onClicked: { labelField.text = row.account.editLabel; row.editing = true; labelField.forceActiveFocus() }
                }
                SxIconButton {
                    iconName: "refresh"
                    size: Theme.sizeControlSm
                    iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Check status")
                    enabled: row.busy.length === 0
                    onClicked: Accounts.refresh(row.account.id)
                }
                SxIconButton {
                    iconName: "trash"
                    size: Theme.sizeControlSm
                    iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Remove account")
                    enabled: row.busy.length === 0
                    onClicked: row.confirming = true
                }
            }

            // The Go plan's key: only used to ask OpenCode how much of the plan is used.
            ColumnLayout {
                visible: row.keying
                Layout.fillWidth: true
                spacing: Theme.spaceXs
                function save(key) {
                    row.keyError = Accounts.setLimitsKey(row.account.id, key)
                    if (row.keyError.length === 0) { keyField.text = ""; row.keying = false }
                }
                id: keyBox
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spaceSm
                    SxTextField {
                        id: keyField
                        Layout.fillWidth: true
                        echoMode: TextInput.Password
                        placeholderText: row.account.limitsKey ? qsTr("Saved. Paste a new key to replace it") : qsTr("OpenCode Go API key")
                        onAccepted: if (text.trim().length > 0) keyBox.save(text)
                        Keys.onEscapePressed: row.keying = false
                    }
                    SxButton { visible: row.account.limitsKey; text: qsTr("Remove"); variant: "ghost"; onClicked: keyBox.save("") }
                    SxButton { text: qsTr("Save"); enabled: keyField.text.trim().length > 0; onClicked: keyBox.save(keyField.text) }
                }
                SxLabel {
                    Layout.fillWidth: true
                    text: row.keyError.length > 0 ? row.keyError
                        : qsTr("Shows how much of the Go plan is used. The key is kept in the system's key store.")
                    color: row.keyError.length > 0 ? Theme.danger : Theme.textMuted
                    font.pixelSize: Theme.fontSizeSm
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }

            // Inline confirmation: removing signs the account out of the app on this computer.
            RowLayout {
                visible: row.confirming
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                SxLabel {
                    Layout.fillWidth: true
                    text: qsTr("Sign out and remove this account from Skyrix? Your subscription is not affected.")
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    secondary: true
                    font.pixelSize: Theme.fontSizeSm
                }
                SxButton { text: qsTr("Cancel"); variant: "ghost"; onClicked: row.confirming = false }
                SxButton { text: qsTr("Remove"); variant: "danger"; onClicked: { row.confirming = false; Accounts.removeAccount(row.account.id) } }
            }
        }
    }
}
