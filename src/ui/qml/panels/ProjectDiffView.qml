import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Qt.labs.qmlmodels
import Skyrix

// Info → changes: every file changed since the last commit, one under the other. Each
// file has a header (it stays at the top while its lines scroll by), then only the cut-out
// places that changed with a few lines around them: added lines green, removed red, line
// numbers of both sides. A file folds away by its header; a gap between the cut-outs
// shows more lines around them. Git and the parsing run off the UI thread (ProjectDiff).
Item {
    id: root
    property string projectPath: ""
    // Shown to the user: the diff reads again when the project's changes do.
    property var changeKey: ""
    signal back()

    function reload() { if (root.visible && root.projectPath.length > 0) ProjectDiff.load(root.projectPath) }
    onVisibleChanged: reload()
    onProjectPathChanged: reload()
    onChangeKeyChanged: reloadSoon.restart()
    Timer { id: reloadSoon; interval: 300; onTriggered: root.reload() }

    function counts(added, removed) {
        let out = []
        if (added > 0) out.push("<font color=\"" + Theme.success + "\">+" + added + "</font>")
        if (removed > 0) out.push("<font color=\"" + Theme.danger + "\">−" + removed + "</font>")
        return out.join(" ")
    }
    function statusColor(s) {
        return s === "M" || s === "R" ? Theme.warning : s === "A" || s === "?" ? Theme.success : Theme.danger
    }
    function fileName(p) { return p.substring(p.lastIndexOf("/") + 1) }
    function dirName(p) { const i = p.lastIndexOf("/"); return i > 0 ? p.substring(0, i + 1) : "" }

    // Rebuilt rows keep the place being read: the scroll position, or the header just folded.
    property real keepY: -1
    property int keepRow: -1
    function fold(path, row, sticky) {
        root.keepRow = sticky ? row : -1
        root.keepY = sticky ? -1 : list.contentY
        ProjectDiff.toggle(path)
    }
    Connections {
        target: ProjectDiff
        function onChanged() {
            const y = root.keepY >= 0 ? root.keepY : list.contentY
            const row = root.keepRow
            root.keepY = -1
            root.keepRow = -1
            Qt.callLater(() => {
                if (row >= 0) list.positionViewAtIndex(row, ListView.Beginning)
                else list.contentY = Math.max(0, Math.min(y, list.contentHeight - list.height))
            })
        }
    }

    TextMetrics { id: digit; font.family: Theme.fontMonoResolved; font.pixelSize: Theme.fontSizeXs; text: "0" }
    readonly property real numberWidth: Math.ceil(digit.advanceWidth * Math.max(2, ProjectDiff.numberDigits))

    // A file's header: fold chevron, status letter, name with its folder, +/−, open.
    component FileHead: T.AbstractButton {
        id: head
        property var file: ({})
        property bool topGap: false
        signal folded()
        readonly property bool gone: file.status === "D"
        implicitHeight: Theme.sizeControlMd + (topGap ? Theme.spaceSm : 0)
        hoverEnabled: true
        onClicked: head.folded()
        background: Item {
            Rectangle {
                anchors.fill: parent
                anchors.topMargin: head.topGap ? Theme.spaceSm : 0
                color: head.hovered ? Theme.bgHover : Theme.bgSurface
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
                Rectangle { width: parent.width; height: 1; color: Theme.border }
            }
        }
        contentItem: Item {
            RowLayout {
                anchors.fill: parent
                anchors.topMargin: head.topGap ? Theme.spaceSm : 0
                anchors.leftMargin: Theme.spaceSm
                anchors.rightMargin: Theme.spaceXs
                spacing: Theme.spaceSm
                SxIcon {
                    name: "chevron-right"
                    size: Theme.sizeIconSm
                    color: Theme.textMuted
                    rotation: head.file.collapsed ? 0 : 90
                    Behavior on rotation { enabled: !Theme.reduceMotion; NumberAnimation { duration: Theme.motionFast } }
                }
                SxLabel {
                    Layout.preferredWidth: Theme.sizeIconSm
                    horizontalAlignment: Text.AlignHCenter
                    text: head.file.status === "?" ? "U" : (head.file.status || "")
                    mono: true
                    font.pixelSize: Theme.fontSizeXs
                    font.weight: Theme.fontWeightMedium
                    color: root.statusColor(head.file.status)
                }
                Text {
                    Layout.fillWidth: true
                    textFormat: Text.StyledText
                    elide: Text.ElideLeft
                    font.family: Theme.fontMonoResolved
                    font.pixelSize: Theme.fontSizeSm
                    font.strikeout: head.gone
                    color: Theme.textPrimary
                    readonly property string p: head.file.path || ""
                    text: (root.dirName(p).length > 0 ? "<font color='" + Theme.textMuted + "'>" + root.dirName(p).replace(/&/g, "&amp;").replace(/</g, "&lt;") + "</font>" : "")
                          + root.fileName(p).replace(/&/g, "&amp;").replace(/</g, "&lt;")
                }
                SxLabel {
                    text: root.counts(head.file.added || 0, head.file.removed || 0)
                    textFormat: Text.StyledText
                    font.pixelSize: Theme.fontSizeXs
                    font.features: { "tnum": 1 }
                }
                SxIconButton {
                    enabled: !head.gone // keeps its place, so the counts line up
                    opacity: head.hovered && !head.gone ? 1 : 0
                    iconName: "external"
                    size: Theme.sizeControlSm
                    iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Open file")
                    onClicked: Workspace.openFile(root.projectPath + "/" + head.file.path)
                }
            }
        }
        SxToolTip {
            visible: head.hovered && (head.file.oldPath || "").length > 0
            text: qsTr("Renamed from %1").arg(head.file.oldPath || "")
        }
    }

    // --- Top bar: back, how much changed, fold or unfold every file ----------------------
    RowLayout {
        id: bar
        x: Theme.spaceSm
        y: Theme.spaceSm
        width: parent.width - 2 * Theme.spaceSm
        spacing: Theme.spaceXs
        SxIconButton {
            iconName: "chevron-left"
            size: Theme.sizeControlSm
            iconSize: Theme.sizeIconSm
            tooltip: qsTr("Back to Info")
            onClicked: root.back()
        }
        SxLabel {
            Layout.fillWidth: true
            text: qsTr("%n changed files", "", ProjectDiff.fileCount)
            font.weight: Theme.fontWeightMedium
            elide: Text.ElideRight
        }
        SxLabel {
            text: root.counts(ProjectDiff.added, ProjectDiff.removed)
            textFormat: Text.StyledText
            font.pixelSize: Theme.fontSizeSm
            font.features: { "tnum": 1 }
        }
        SxIconButton {
            visible: ProjectDiff.fileCount > 1
            iconName: ProjectDiff.allCollapsed ? "chevrons-out" : "chevrons-in"
            size: Theme.sizeControlSm
            iconSize: Theme.sizeIconSm
            tooltip: ProjectDiff.allCollapsed ? qsTr("Expand all") : qsTr("Collapse all")
            onClicked: { root.keepRow = 0; ProjectDiff.setAllCollapsed(!ProjectDiff.allCollapsed) }
        }
    }

    ListView {
        id: list
        anchors.fill: parent
        anchors.topMargin: bar.y + bar.height + Theme.spaceSm
        clip: true
        model: ProjectDiff
        boundsBehavior: Flickable.StopAtBounds
        cacheBuffer: 600
        bottomMargin: Theme.spaceLg
        T.ScrollBar.vertical: SxScrollBar {}

        delegate: DelegateChooser {
            role: "kind"
            DelegateChoice {
                roleValue: "file"
                FileHead {
                    required property int index
                    required property string path
                    required property string oldPath
                    required property string status
                    required property int added
                    required property int removed
                    required property bool collapsed
                    width: ListView.view.width
                    topGap: index > 0
                    file: ({ path: path, oldPath: oldPath, status: status, added: added, removed: removed, collapsed: collapsed })
                    onFolded: root.fold(path, index, false)
                }
            }
            DelegateChoice {
                roleValue: "line"
                Rectangle {
                    id: lineRow
                    required property string sign
                    required property string text
                    required property int oldNo
                    required property int newNo
                    readonly property bool plus: sign === "+"
                    readonly property bool minus: sign === "-"
                    width: ListView.view.width
                    implicitHeight: Math.max(code.implicitHeight, Theme.fontSizeSm + 6)
                    color: plus ? Qt.alpha(Theme.synAdded, 0.12) : minus ? Qt.alpha(Theme.synRemoved, 0.12) : Theme.codeBg
                    Rectangle {
                        visible: lineRow.plus || lineRow.minus
                        width: 2
                        height: parent.height
                        color: lineRow.plus ? Theme.synAdded : Theme.synRemoved
                    }
                    Text {
                        id: oldNum
                        x: Theme.spaceSm
                        width: root.numberWidth
                        y: code.y + (code.lineHeightPx - height) / 2
                        horizontalAlignment: Text.AlignRight
                        text: lineRow.oldNo > 0 ? lineRow.oldNo : ""
                        font.family: Theme.fontMonoResolved
                        font.pixelSize: Theme.fontSizeXs
                        color: Theme.textMuted
                        opacity: 0.8
                    }
                    Text {
                        id: newNum
                        anchors.left: oldNum.right
                        anchors.leftMargin: Theme.spaceSm
                        y: oldNum.y
                        width: root.numberWidth
                        horizontalAlignment: Text.AlignRight
                        text: lineRow.newNo > 0 ? lineRow.newNo : ""
                        font.family: Theme.fontMonoResolved
                        font.pixelSize: Theme.fontSizeXs
                        color: Theme.textMuted
                        opacity: 0.8
                    }
                    Text {
                        id: signText
                        anchors.left: newNum.right
                        anchors.leftMargin: Theme.spaceSm
                        y: code.y
                        text: lineRow.plus ? "+" : lineRow.minus ? "−" : ""
                        width: digit.advanceWidth * 1.4
                        font.family: Theme.fontMonoResolved
                        font.pixelSize: Theme.fontSizeSm
                        color: lineRow.plus ? Theme.synAdded : Theme.synRemoved
                    }
                    Text {
                        id: code
                        // One text line's height, so the numbers sit on the first line of a wrapped one.
                        readonly property real lineHeightPx: fontMetrics.height
                        anchors.left: signText.right
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.spaceSm
                        y: 1
                        text: lineRow.text.length > 0 ? lineRow.text.replace(/\t/g, "    ") : " "
                        textFormat: Text.PlainText
                        wrapMode: Text.WrapAnywhere
                        font.family: Theme.fontMonoResolved
                        font.pixelSize: Theme.fontSizeSm
                        color: lineRow.plus || lineRow.minus ? Theme.textPrimary : Theme.textSecondary
                        FontMetrics { id: fontMetrics; font: code.font }
                    }
                }
            }
            DelegateChoice {
                roleValue: "gap"
                T.AbstractButton {
                    id: gap
                    required property string path
                    required property int count
                    required property string section
                    width: ListView.view.width
                    implicitHeight: Theme.sizeControlSm
                    hoverEnabled: true
                    onClicked: { root.keepY = list.contentY; ProjectDiff.expandContext(path) }
                    background: Rectangle {
                        color: gap.hovered ? Theme.bgHover : Qt.alpha(Theme.info, 0.06)
                    }
                    contentItem: RowLayout {
                        spacing: Theme.spaceSm
                        SxIcon {
                            Layout.leftMargin: Theme.spaceSm + root.numberWidth * 2 + Theme.spaceSm - Theme.sizeIconSm
                            name: "unfold"
                            size: Theme.sizeIconSm
                            color: gap.hovered ? Theme.textSecondary : Theme.textMuted
                        }
                        SxLabel {
                            visible: gap.count > 0
                            text: qsTr("%n unchanged lines", "", gap.count)
                            muted: true
                            font.pixelSize: Theme.fontSizeXs
                        }
                        SxLabel {
                            Layout.fillWidth: true
                            text: gap.section
                            mono: true
                            muted: true
                            font.pixelSize: Theme.fontSizeXs
                            elide: Text.ElideRight
                        }
                    }
                    SxToolTip { visible: gap.hovered; text: qsTr("Show more lines around the changes") }
                }
            }
            DelegateChoice {
                roleValue: "more"
                T.AbstractButton {
                    id: more
                    required property string path
                    required property int count
                    width: ListView.view.width
                    implicitHeight: Theme.sizeControlMd
                    hoverEnabled: true
                    onClicked: { root.keepY = list.contentY; ProjectDiff.showMore(path) }
                    background: Rectangle { color: more.hovered ? Theme.bgHover : Theme.codeBg }
                    contentItem: SxLabel {
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        text: qsTr("Show %n more lines", "", more.count)
                        font.pixelSize: Theme.fontSizeSm
                        color: more.hovered ? Theme.textPrimary : Theme.textSecondary
                    }
                }
            }
            DelegateChoice {
                roleValue: "binary"
                SxLabel {
                    width: ListView.view.width
                    leftPadding: Theme.spaceLg
                    topPadding: Theme.spaceSm
                    bottomPadding: Theme.spaceSm
                    text: qsTr("Binary or large file, not shown")
                    muted: true
                    font.pixelSize: Theme.fontSizeSm
                }
            }
            DelegateChoice {
                roleValue: "empty"
                SxLabel {
                    required property string status
                    width: ListView.view.width
                    leftPadding: Theme.spaceLg
                    topPadding: Theme.spaceSm
                    bottomPadding: Theme.spaceSm
                    text: status === "R" ? qsTr("Renamed, contents unchanged") : qsTr("Only the file mode changed")
                    muted: true
                    font.pixelSize: Theme.fontSizeSm
                }
            }
        }
    }

    // The header of the file being read stays at the top; the next one pushes it away.
    Item {
        id: sticky
        readonly property int topRow: { list.contentY; list.count; return list.indexAt(1, list.contentY + 1) }
        readonly property var file: topRow >= 0 ? ProjectDiff.fileAt(topRow) : ({})
        readonly property int headRow: file.row !== undefined ? file.row : -1
        readonly property real push: {
            list.contentY
            const next = ProjectDiff.nextHeaderRow(topRow)
            const item = next >= 0 ? list.itemAtIndex(next) : null
            return item ? Math.min(0, item.y + Theme.spaceSm - list.contentY - stickyHead.height) : 0
        }
        // Hidden while the file's own header is in view.
        readonly property bool shown: {
            list.contentY
            if (headRow < 0) return false
            const own = list.itemAtIndex(headRow)
            return !own || own.y + (headRow > 0 ? Theme.spaceSm : 0) < list.contentY
        }
        visible: shown
        x: list.x
        y: list.y
        width: list.width
        height: stickyHead.height
        clip: true
        FileHead {
            id: stickyHead
            y: sticky.push
            width: parent.width
            file: sticky.file
            onFolded: root.fold(sticky.file.path, sticky.headRow, true)
        }
    }

    Column {
        anchors.centerIn: list
        width: Math.min(list.width - 2 * Theme.spaceXl, 280)
        spacing: Theme.spaceSm
        visible: list.count === 0
        SxLabel {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            muted: true
            text: !ProjectDiff.loaded ? qsTr("Reading changes…")
                : ProjectDiff.error.length > 0 ? ProjectDiff.error
                : qsTr("No changes since the last commit")
        }
    }
    Keys.onEscapePressed: root.back()
}
