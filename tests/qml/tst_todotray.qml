import QtQuick
import Skyrix

// The to-do list folds by itself once every step is done, and opens again for new work.
// Run by tools/check-todo-tray.ps1 (offscreen); prints PASS or FAIL lines and quits.
Item {
    id: test
    width: 600
    height: 400
    TodoTray { id: tray; width: 500; foldDelay: 300 }

    function step(id, status) { return { id: id, text: "Step " + id, status: status, activeText: "" } }
    property int failures: 0
    function check(what, ok) {
        console.log((ok ? "PASS " : "FAIL ") + what)
        if (!ok) failures++
    }
    // Each step: [ms to wait before it, what it does].
    property var script: [
        [0, () => tray.items = [step(1, "completed"), step(2, "in_progress")]],
        [100, () => check("open while steps are left", tray.expanded)],
        [0, () => tray.items = [step(1, "completed"), step(2, "completed")]],
        [100, () => check("still open right after the last step", tray.expanded)],
        [400, () => check("folded after the delay", !tray.expanded)],
        [0, () => tray.items = [step(1, "in_progress")]],
        [100, () => check("opens again for a new plan", tray.expanded)],
        [0, () => tray.items = [step(1, "completed")]],
        [400, () => check("folds again when that plan is done", !tray.expanded)],
        [0, () => tray.items = [step(1, "completed"), step(2, "pending")]],
        [100, () => check("a reopened step opens it", tray.expanded)],
    ]
    property int at: 0
    Timer {
        id: runner
        interval: 1
        running: true
        onTriggered: {
            if (test.at >= test.script.length) {
                console.log(test.failures === 0 ? "ALL PASSED" : test.failures + " FAILED")
                Qt.exit(test.failures === 0 ? 0 : 1)
                return
            }
            test.script[test.at++][1]()
            // The next step runs after its wait.
            interval = test.at < test.script.length ? Math.max(1, test.script[test.at][0]) : 1
            restart()
        }
    }
}
