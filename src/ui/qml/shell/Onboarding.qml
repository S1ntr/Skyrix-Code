import QtQuick
import QtQuick.Effects
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// First run: a short walk through what Skyrix is and the main things in it, and the name the
// agents call the user by. Runs again from Settings → Appearance.
T.Popup {
    id: root
    parent: T.Overlay.overlay
    anchors.centerIn: parent
    modal: true
    focus: true
    width: Math.min(760, parent ? parent.width - 2 * Theme.spaceXl : 760)
    height: Math.min(560, parent ? parent.height - 2 * Theme.spaceXl : 560)
    padding: 0
    // Not skippable: the user walks through it to the end (no Esc, no Skip).
    closePolicy: T.Popup.NoAutoClose

    // Asks the shell to open a settings page (above this) or to add a project.
    signal settingsRequested(string page)

    property int step: 0
    property string nickname: ""
    readonly property int count: steps.length

    function start() {
        step = 0
        nickname = Sessions.nickname
        open()
    }
    function finish() {
        Sessions.nickname = nickname
        LayoutState.setGlobalValue("onboarding.done", "true")
        close()
    }

    // The walk. points: [{ icon, title, text, keys? }]
    readonly property var steps: [
        { id: "welcome", icon: "sparkle", title: qsTr("Welcome to Skyrix Code"),
          text: qsTr("A coding agent that lives in a native app: it reads your project, changes code, runs commands and checks its work, while you watch and decide.") },
        { id: "hello", icon: "", title: "", text: "" },
        { id: "look", icon: "palette", title: qsTr("Make it yours"),
          text: qsTr("Dark or light, and a theme. Everything here can be changed later in Settings → Appearance.") },
        { id: "models", icon: "cpu", title: qsTr("Where the answers come from"),
          text: qsTr("Skyrix is the agent; a model does the thinking. Use a subscription you already have, or an API key."),
          points: [
              { icon: "key", title: qsTr("Subscriptions"), text: qsTr("Claude, ChatGPT or Gemini: sign in with their official app, Skyrix uses it as the model source. No extra cost.") },
              { icon: "plug", title: qsTr("API keys"), text: qsTr("Anthropic, OpenAI, Google, DeepSeek, OpenRouter and others: paste a key, pay per use.") }
          ] },
        { id: "project", icon: "folder", title: qsTr("Open a project"),
          text: qsTr("Agents work in a folder: your repository. Each project keeps its own sessions in the sidebar."),
          points: [
              { icon: "plus", title: qsTr("New session"), text: qsTr("One task, one conversation. Old ones stay to come back to."), keys: "Ctrl+N" },
              { icon: "search", title: qsTr("Find a session"), text: qsTr("By its name or anything said in it."), keys: "Ctrl+P" }
          ] },
        { id: "composer", icon: "message", title: qsTr("Tell it what should change"),
          text: qsTr("Write as you would to a colleague. The composer at the bottom has a few helpers:"),
          points: [
              { icon: "file-code", title: qsTr("@ a file"), text: qsTr("Type @ and a name to give the agent a file or folder.") },
              { icon: "command", title: qsTr("/ commands"), text: qsTr("Type / for commands and skills: compact, side chat and more.") },
              { icon: "paperclip", title: qsTr("Pictures and files"), text: qsTr("Drop them in, use +, or paste a screenshot with Ctrl+V.") },
              { icon: "mic", title: qsTr("Speak"), text: qsTr("Words appear as you talk, offline. Click the microphone again to finish."), keys: "Ctrl+M" },
              { icon: "send", title: qsTr("Send and steer"), text: qsTr("Enter sends; while the agent works, Enter queues the next message and Esc stops it."), keys: "Enter" }
          ] },
        { id: "control", icon: "shield", title: qsTr("You stay in control"),
          text: qsTr("The shield in the composer sets how much the agent may do on its own."),
          points: [
              { icon: "shield", title: qsTr("Ask"), text: qsTr("Every edit and command waits for your approval.") },
              { icon: "pencil", title: qsTr("Auto-edit"), text: qsTr("Edits go through; commands still ask.") },
              { icon: "plan", title: qsTr("Plan"), text: qsTr("It only reads and proposes a plan; you approve it before anything changes.") },
              { icon: "rotate-ccw", title: qsTr("Undo"), text: qsTr("Every turn can be rewound, files included.") }
          ] },
        { id: "panels", icon: "panel-right", title: qsTr("Everything beside the chat"),
          text: qsTr("The icons at the top right open panels next to the conversation:"),
          points: [
              { icon: "folder", title: qsTr("Files and editor"), text: qsTr("Browse and edit the project; see what changed.") },
              { icon: "terminal", title: qsTr("Terminal"), text: qsTr("A real shell; commands of the agent can run here too.") },
              { icon: "globe", title: qsTr("Browser"), text: qsTr("Your dev server; the agent can open, click and check pages in it.") },
              { icon: "info", title: qsTr("Session"), text: qsTr("Changes, to-dos, subagents and usage of this session.") },
              { icon: "command", title: qsTr("Command palette"), text: qsTr("Every action by its name."), keys: "Ctrl+K" }
          ] },
        { id: "done", icon: "check", title: qsTr("Ready"),
          text: qsTr("Open a project and describe the first change. This walk-through is in Settings → Appearance whenever you want it again.") }
    ]
    readonly property var current: steps[step]

    // The app behind is blurred (Main.qml) and veiled here: only the walk-through is to be read.
    T.Overlay.modal: Rectangle {
        color: Theme.bgApp
        opacity: 0.5
    }
    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
            NumberAnimation { property: "scale"; from: 0.97; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
        }
    }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast } }
    background: SxPopupBackground { radius: Theme.radiusXl }

    contentItem: Item {
        focus: true
        Keys.onRightPressed: if (root.step < root.count - 1 && !nameField.activeFocus) root.step += 1
        Keys.onLeftPressed: if (root.step > 0 && !nameField.activeFocus) root.step -= 1
        // The signal line on top, as on the composer: how far along the walk is.
        Rectangle {
            x: Theme.radiusXl
            width: (parent.width - 2 * Theme.radiusXl) * (root.step + 1) / root.count
            height: Theme.sizeSignal
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: Theme.signalStart }
                GradientStop { position: 1; color: Theme.signalEnd }
            }
            Behavior on width { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
        }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: Theme.spaceXxl
            anchors.bottomMargin: Theme.spaceXl
            spacing: Theme.spaceLg

            // Heading
            RowLayout {
                visible: root.current.id !== "hello" && root.current.id !== "welcome"
                Layout.fillWidth: true
                spacing: Theme.spaceMd
                Rectangle {
                    implicitWidth: 40
                    implicitHeight: 40
                    radius: Theme.radiusLg
                    color: root.current.id === "welcome" ? "transparent" : Theme.accentMuted
                    Image {
                        visible: root.current.id === "welcome"
                        anchors.fill: parent
                        source: "qrc:/qt/qml/Skyrix/assets/icon/icon-128.png"
                        sourceSize: Qt.size(80, 80)
                        smooth: true
                        mipmap: true
                    }
                    SxIcon {
                        visible: root.current.id !== "welcome"
                        anchors.centerIn: parent
                        name: root.current.icon
                        size: Theme.sizeIconLg
                        color: Theme.accent
                    }
                }
                Column {
                    Layout.fillWidth: true
                    spacing: 2
                    SxLabel {
                        width: parent.width
                        text: root.current.id === "done" && root.nickname.length > 0
                              ? qsTr("Ready, %1").arg(root.nickname) : root.current.title
                        font.pixelSize: Theme.fontSize2xl
                        font.weight: Theme.fontWeightSemibold
                    }
                    SxLabel {
                        text: qsTr("Step %1 of %2").arg(root.step + 1).arg(root.count)
                        muted: true
                        font.pixelSize: Theme.fontSizeSm
                    }
                }
            }
            SxLabel {
                visible: root.current.id !== "hello" && root.current.id !== "welcome"
                Layout.fillWidth: true
                text: root.current.text
                secondary: true
                font.pixelSize: Theme.fontSizeLg
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                lineHeight: 1.15
            }

            // The step's own content
            Item {
                id: stage
                Layout.fillWidth: true
                Layout.fillHeight: true
                transform: Translate { id: shift }

                // Hello: the logo, then "Welcome, <name>." and the promise, typed out.
                Item {
                    id: hello
                    visible: root.current.id === "hello"
                    anchors.fill: parent
                    anchors.topMargin: -Theme.spaceXl
                    readonly property string line1: root.nickname.trim().length > 0
                                                    ? qsTr("Welcome, %1.").arg(root.nickname.trim())
                                                    : qsTr("Welcome.")
                    readonly property string line2: qsTr("Let's turn your ideas into working software. You think it, Skyrix builds it.")
                    property int typed: 0 // characters of line1 + line2 shown
                    function play() {
                        typed = 0
                        logoIn.restart()
                        typing.restart()
                    }
                    Timer {
                        id: typing
                        interval: hello.typed < hello.line1.length ? 55 : 22
                        repeat: true
                        triggeredOnStart: false
                        onTriggered: {
                            if (hello.typed >= hello.line1.length + hello.line2.length) { stop(); return }
                            hello.typed += 1
                            // A breath between the two lines.
                            if (hello.typed === hello.line1.length) { stop(); pause.start() }
                        }
                    }
                    Timer { id: pause; interval: 420; onTriggered: typing.start() }

                    Column {
                        anchors.centerIn: parent
                        width: Math.min(parent.width, 560)
                        spacing: Theme.spaceLg
                        Item {
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: 96
                            height: 96
                            // A soft glow in the theme's signal colours behind the logo.
                            Rectangle {
                                id: glow
                                anchors.centerIn: parent
                                width: 150; height: 150; radius: 75
                                opacity: 0
                                gradient: Gradient {
                                    GradientStop { position: 0; color: Qt.rgba(Theme.signalStart.r, Theme.signalStart.g, Theme.signalStart.b, 0.35) }
                                    GradientStop { position: 1; color: Qt.rgba(Theme.signalEnd.r, Theme.signalEnd.g, Theme.signalEnd.b, 0.0) }
                                }
                                layer.enabled: true
                                layer.effect: MultiEffect { blurEnabled: true; blur: 1.0; blurMax: 48 }
                            }
                            Image {
                                id: logo
                                anchors.fill: parent
                                source: "qrc:/qt/qml/Skyrix/assets/icon/icon-256.png"
                                sourceSize: Qt.size(192, 192)
                                smooth: true
                                mipmap: true
                                scale: 0.6
                                opacity: 0
                            }
                            ParallelAnimation {
                                id: logoIn
                                NumberAnimation { target: logo; property: "scale"; from: 0.6; to: 1; duration: 700; easing.type: Easing.OutBack }
                                NumberAnimation { target: logo; property: "opacity"; from: 0; to: 1; duration: 400 }
                                NumberAnimation { target: glow; property: "opacity"; from: 0; to: 1; duration: 1200; easing.type: Easing.OutCubic }
                            }
                        }
                        // Line 1, typed, with a caret while it is being written.
                        Text {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            textFormat: Text.PlainText
                            text: hello.line1.substring(0, Math.min(hello.typed, hello.line1.length))
                                  + (hello.typed <= hello.line1.length ? "▍" : "")
                            color: Theme.textPrimary
                            font.family: Theme.fontUiResolved
                            font.pixelSize: Theme.fontSize3xl
                            font.weight: Theme.fontWeightSemibold
                            wrapMode: Text.Wrap
                        }
                        Text {
                            width: parent.width
                            height: Math.max(implicitHeight, 2 * font.pixelSize * 1.3)
                            horizontalAlignment: Text.AlignHCenter
                            textFormat: Text.PlainText
                            readonly property int shown: Math.max(0, hello.typed - hello.line1.length)
                            text: hello.line2.substring(0, shown)
                                  + (shown > 0 && shown < hello.line2.length ? "▍" : "")
                            color: Theme.textSecondary
                            font.family: Theme.fontUiResolved
                            font.pixelSize: Theme.fontSizeXl
                            lineHeight: 1.3
                            wrapMode: Text.Wrap
                        }
                    }
                }

                // Welcome: the logo, what Skyrix is, and the name the agents use.
                Column {
                    visible: root.current.id === "welcome"
                    anchors.centerIn: parent
                    width: Math.min(parent.width, 520)
                    spacing: Theme.spaceXl
                    Item {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: 72
                        height: 72
                        // The same soft glow in the signal colours as on the next page.
                        Rectangle {
                            anchors.centerIn: parent
                            width: 128; height: 128; radius: 64
                            gradient: Gradient {
                                GradientStop { position: 0; color: Qt.rgba(Theme.signalStart.r, Theme.signalStart.g, Theme.signalStart.b, 0.3) }
                                GradientStop { position: 1; color: Qt.rgba(Theme.signalEnd.r, Theme.signalEnd.g, Theme.signalEnd.b, 0.0) }
                            }
                            layer.enabled: true
                            layer.effect: MultiEffect { blurEnabled: true; blur: 1.0; blurMax: 48 }
                        }
                        Image {
                            anchors.fill: parent
                            source: "qrc:/qt/qml/Skyrix/assets/icon/icon-256.png"
                            sourceSize: Qt.size(144, 144)
                            smooth: true
                            mipmap: true
                        }
                    }
                    Column {
                        width: parent.width
                        spacing: Theme.spaceSm
                        SxLabel {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            text: qsTr("Welcome to Skyrix Code")
                            font.pixelSize: Theme.fontSize3xl
                            font.weight: Theme.fontWeightSemibold
                        }
                        SxLabel {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            text: root.steps[0].text
                            secondary: true
                            font.pixelSize: Theme.fontSizeLg
                            wrapMode: Text.Wrap
                            elide: Text.ElideNone
                            lineHeight: 1.2
                        }
                    }
                    // The name: one question, a roomy field, Enter goes on.
                    Column {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: Math.min(parent.width, 380)
                        spacing: Theme.spaceSm
                        SxLabel {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            text: qsTr("What should the agents call you?")
                            font.weight: Theme.fontWeightMedium
                        }
                        SxTextField {
                            id: nameField
                            width: parent.width
                            implicitHeight: Theme.sizeControlLg + Theme.spaceXs
                            horizontalAlignment: TextInput.AlignHCenter
                            font.pixelSize: Theme.fontSizeLg
                            text: root.nickname
                            placeholderText: qsTr("Your name or nickname")
                            onTextChanged: root.nickname = text
                            Keys.onReturnPressed: root.step += 1
                            Keys.onEnterPressed: root.step += 1
                        }
                        SxLabel {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            text: qsTr("They greet you and ask you by it. Leave it empty to stay anonymous; change it any time in Settings → Appearance.")
                            muted: true
                            font.pixelSize: Theme.fontSizeSm
                            wrapMode: Text.Wrap
                            elide: Text.ElideNone
                        }
                    }
                }

                // Look: mode and theme, applied at once.
                Column {
                    visible: root.current.id === "look"
                    width: parent.width
                    spacing: Theme.spaceMd
                    SxSegmented {
                        options: [{ id: "dark", label: qsTr("Dark") }, { id: "light", label: qsTr("Light") }]
                        currentId: Theme.isDark ? "dark" : "light"
                        onPicked: (id) => root.applyTheme(Theme.themeId(Theme.motif === "highContrast" ? "classic" : Theme.motif, id === "dark"))
                    }
                    Flow {
                        width: parent.width
                        spacing: Theme.spaceSm
                        Repeater {
                            model: Theme.themes.filter(t => t.dark === Theme.isDark && t.motif !== "highContrast")
                            delegate: T.AbstractButton {
                                id: swatch
                                required property var modelData
                                readonly property bool selected: Theme.mode === modelData.id
                                width: 150
                                height: 56
                                hoverEnabled: true
                                onClicked: root.applyTheme(modelData.id)
                                contentItem: Row {
                                    spacing: Theme.spaceSm
                                    leftPadding: Theme.spaceSm
                                    Rectangle {
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 36; height: 36; radius: Theme.radiusMd
                                        color: swatch.modelData.bg
                                        border.width: 1
                                        border.color: swatch.modelData.line
                                        Rectangle {
                                            anchors.centerIn: parent
                                            width: 18; height: 4; radius: 2
                                            gradient: Gradient {
                                                orientation: Gradient.Horizontal
                                                GradientStop { position: 0; color: swatch.modelData.accent }
                                                GradientStop { position: 1; color: swatch.modelData.accentAlt }
                                            }
                                        }
                                    }
                                    SxLabel {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: qsTranslate("Theme", swatch.modelData.label)
                                        font.weight: swatch.selected ? Theme.fontWeightMedium : Theme.fontWeightRegular
                                    }
                                }
                                background: Rectangle {
                                    radius: Theme.radiusLg
                                    color: swatch.selected ? Theme.bgActive : swatch.hovered ? Theme.bgHover : "transparent"
                                    border.width: swatch.selected ? 2 : 1
                                    border.color: swatch.selected ? Theme.focusRing : Theme.border
                                }
                            }
                        }
                    }
                }

                // Points (models, project, composer, control, panels)
                Flow {
                    id: points
                    visible: !!root.current.points
                    width: parent.width
                    spacing: Theme.spaceSm
                    readonly property int columns: (root.current.points || []).length > 3 && width > 560 ? 2 : 1
                    Repeater {
                        model: root.current.points || []
                        delegate: Rectangle {
                            id: point
                            required property var modelData
                            width: (points.width - (points.columns - 1) * points.spacing) / points.columns
                            // Two columns: one height for all, rows line up.
                            height: points.columns > 1 ? 72 : Math.max(56, pointCol.implicitHeight + 2 * Theme.spaceSm + 4)
                            radius: Theme.radiusLg
                            color: Theme.bgSurface
                            border.width: 1
                            border.color: Theme.border
                            SxIcon {
                                id: pointIcon
                                x: Theme.spaceMd
                                y: Theme.spaceSm + 3
                                name: point.modelData.icon
                                size: Theme.sizeIconMd
                                color: Theme.textSecondary
                            }
                            Column {
                                id: pointCol
                                anchors.left: pointIcon.right
                                anchors.leftMargin: Theme.spaceSm + 2
                                anchors.right: keys.left
                                anchors.rightMargin: Theme.spaceSm
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: 1
                                SxLabel { width: parent.width; text: point.modelData.title; font.weight: Theme.fontWeightMedium }
                                SxLabel {
                                    width: parent.width
                                    text: point.modelData.text
                                    secondary: true
                                    font.pixelSize: Theme.fontSizeSm
                                    wrapMode: Text.Wrap
                                    elide: Text.ElideNone
                                }
                            }
                            SxKeycap {
                                id: keys
                                visible: !!point.modelData.keys
                                sequence: point.modelData.keys || ""
                                anchors.right: parent.right
                                anchors.rightMargin: Theme.spaceMd
                                anchors.verticalCenter: parent.verticalCenter
                                width: visible ? implicitWidth : 0
                            }
                        }
                    }
                }
            }

            // Actions of the step and the way on
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                SxButton {
                    visible: root.current.id === "models"
                    text: qsTr("Connect a subscription")
                    iconName: "key"
                    onClicked: root.settingsRequested("subscriptions")
                }
                SxButton {
                    visible: root.current.id === "models"
                    text: qsTr("Add an API key")
                    variant: "ghost"
                    onClicked: root.settingsRequested("providers")
                }
                SxButton {
                    visible: root.current.id === "project"
                    text: qsTr("Add a project folder")
                    iconName: "folder-plus"
                    onClicked: Workspace.addProjectRequested()
                }
                Item { Layout.fillWidth: true }
                // Progress dots
                Row {
                    spacing: 6
                    Repeater {
                        model: root.count
                        Rectangle {
                            required property int index
                            width: index === root.step ? 16 : 6
                            height: 6
                            radius: 3
                            color: index === root.step ? Theme.accent : index < root.step ? Theme.textMuted : Theme.border
                            Behavior on width { NumberAnimation { duration: Theme.motionFast } }
                        }
                    }
                }
                Item { implicitWidth: Theme.spaceMd }
                SxButton {
                    visible: root.step > 0
                    text: qsTr("Back")
                    variant: "ghost"
                    onClicked: root.step -= 1
                }
                SxButton {
                    text: root.step === root.count - 1 ? qsTr("Start") : qsTr("Next")
                    variant: "primary"
                    onClicked: root.step === root.count - 1 ? root.finish() : root.step += 1
                }
            }
        }
    }

    function applyTheme(id) { Theme.mode = id; LayoutState.setGlobalValue("theme", id) }

    // Each step slides in from the side it comes from.
    property int lastStep: 0
    onStepChanged: {
        slide.from = step >= lastStep ? 24 : -24
        lastStep = step
        stepIn.restart()
        if (steps[step].id === "hello") hello.play() // `current` may not have caught up yet
    }
    ParallelAnimation {
        id: stepIn
        NumberAnimation { id: slide; target: shift; property: "x"; to: 0; duration: Theme.motionNormal * 1.6; easing.type: Easing.OutCubic }
        NumberAnimation { target: stage; property: "opacity"; from: 0; to: 1; duration: Theme.motionNormal * 1.6; easing.type: Easing.OutCubic }
    }

    onOpened: if (step === 0) nameField.forceActiveFocus()
}
