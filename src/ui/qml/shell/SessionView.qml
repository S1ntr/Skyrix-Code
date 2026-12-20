import QtQuick
import QtQuick.Layouts
import Skyrix

// An open session: live transcript from the agent loop, queued messages and the
// docked composer. While the agent works, Enter queues and Ctrl+Enter sends now.
Item {
    id: root

    // How long the model has been silent (see Transcript.quietFor), asked once a second
    // only while it owes an answer.
    Timer {
        id: quietClock
        property real quiet: 0
        interval: 1000
        repeat: true
        running: Sessions.running && Sessions.waitingForModel
        onTriggered: quiet = Sessions.quietMs()
        onRunningChanged: quiet = 0
    }
    // How far the model call has got (Sessions.progress), while it can be told.
    Timer {
        id: progressClock
        property real value: -1
        interval: 500
        repeat: true
        triggeredOnStart: true
        running: Sessions.running
        onTriggered: value = Sessions.progress()
        onRunningChanged: value = -1
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Transcript {
            id: transcript
            objectName: "sessionTranscript"
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: Sessions.transcriptView
            running: Sessions.running
            status: Sessions.status
            quietFor: quietClock.quiet
            progress: progressClock.value
            canRetry: Sessions.canRetry
            onRetryRequested: Sessions.retry()
            onRewound: (message) => { composer.editMessage(message, true); composer.focusInput() }
        }

        QuestionCard {
            Layout.fillWidth: true
            Layout.maximumWidth: Theme.sizeChatMaxWidth
            Layout.alignment: Qt.AlignHCenter
            Layout.leftMargin: Theme.spaceXl
            Layout.rightMargin: Theme.spaceXl
            Layout.bottomMargin: visible ? Theme.spaceSm : 0
            question: Sessions.question
            onChoose: (index) => Sessions.answerQuestion(index, "")
            onAnswer: (text) => Sessions.answerQuestion(-1, text)
        }

        PlanCard {
            Layout.fillWidth: true
            Layout.maximumWidth: Theme.sizeChatMaxWidth
            Layout.alignment: Qt.AlignHCenter
            Layout.leftMargin: Theme.spaceXl
            Layout.rightMargin: Theme.spaceXl
            Layout.bottomMargin: visible ? Theme.spaceSm : 0
            plan: Sessions.planRequest
            onApprove: (mode) => Sessions.approvePlan(mode)
            onRevise: (feedback) => Sessions.revisePlan(feedback)
        }

        PermissionCard {
            Layout.fillWidth: true
            Layout.maximumWidth: Theme.sizeChatMaxWidth
            Layout.alignment: Qt.AlignHCenter
            Layout.leftMargin: Theme.spaceXl
            Layout.rightMargin: Theme.spaceXl
            Layout.bottomMargin: visible ? Theme.spaceSm : 0
            request: Sessions.permissionRequest
            onAllow: Sessions.approve("once")
            onAllowSession: Sessions.approve("session")
            onDeny: Sessions.deny()
        }

        TodoTray {
            Layout.fillWidth: true
            Layout.maximumWidth: Theme.sizeChatMaxWidth
            Layout.alignment: Qt.AlignHCenter
            Layout.leftMargin: Theme.spaceXl
            Layout.rightMargin: Theme.spaceXl
            Layout.bottomMargin: visible ? Theme.spaceSm : 0
            items: Sessions.todos
            running: Sessions.running
        }

        QueueTray {
            Layout.fillWidth: true
            Layout.maximumWidth: Theme.sizeChatMaxWidth
            Layout.alignment: Qt.AlignHCenter
            Layout.leftMargin: Theme.spaceXl
            Layout.rightMargin: Theme.spaceXl
            Layout.bottomMargin: visible ? Theme.spaceSm : 0
            items: Sessions.queue
            running: Sessions.running
            onSendNow: (id) => Sessions.sendQueuedNow(id)
            onEdit: (id) => composer.editMessage(Sessions.takeQueued(id), false)
            onRemove: (id) => Sessions.removeQueued(id)
        }

        Composer {
            id: composer
            draftKey: Sessions.currentSessionId // its text and voice stay with it
            Layout.fillWidth: true
            Layout.maximumWidth: Theme.sizeChatMaxWidth
            Layout.alignment: Qt.AlignHCenter
            Layout.leftMargin: Theme.spaceXl
            Layout.rightMargin: Theme.spaceXl
            Layout.bottomMargin: Theme.spaceLg
            busy: Sessions.running
            placeholder: Sessions.running ? qsTr("Queue a message. Ctrl+Enter sends it now")
                                          : qsTr("Reply or give the next instruction")
            onSubmitted: (text, attachments) => Sessions.send(text, attachments)
            onSubmitNowRequested: (text, attachments) => Sessions.sendNow(text, attachments)
            onStopRequested: Sessions.stop()
        }
    }

    Component.onCompleted: composer.focusInput()
}
