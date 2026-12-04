import QtQuick
import QtQuick.Layouts
import Skyrix

// An open session: live transcript from the agent loop + docked composer.
Item {
    id: root

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Transcript {
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: Sessions.transcript
            running: Sessions.running
            status: Sessions.status
            onRetryRequested: Sessions.retry()
        }

        Composer {
            id: composer
            Layout.fillWidth: true
            Layout.maximumWidth: Theme.sizeChatMaxWidth
            Layout.alignment: Qt.AlignHCenter
            Layout.leftMargin: Theme.spaceXl
            Layout.rightMargin: Theme.spaceXl
            Layout.bottomMargin: Theme.spaceLg
            busy: Sessions.running
            placeholder: qsTr("Reply or give the next instruction")
            onSubmitted: (text) => Sessions.send(text)
            onStopRequested: Sessions.stop()
        }
    }

    Component.onCompleted: composer.focusInput()
}
