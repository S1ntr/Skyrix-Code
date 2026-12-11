#pragma once

#include <QProcess>

namespace skyrix {

// Ties a QProcess and everything it starts together, so killing it ends the whole
// tree: a job object on Windows (kill on close), a process group on Unix.
// Call attach() before start().
class ProcessTree {
public:
    ProcessTree() = default;
    ~ProcessTree();
    ProcessTree(const ProcessTree &) = delete;
    ProcessTree &operator=(const ProcessTree &) = delete;

    void attach(QProcess &process);
    void kill();

private:
    QProcess *m_process = nullptr;
#ifdef Q_OS_WIN
    void *m_job = nullptr; // HANDLE
#endif
};

// The agent's work (its CLI, the commands it runs and all they start) yields to the app when
// the machine is busy: a build on every core must not make the window stutter. Call before
// start(); ProcessTree::attach does it on Unix.
void runBehindApp(QProcess &process);

// Lets go of a process without waiting for it: a process still running is killed after
// `graceMs` and freed once it has ended, so no caller (the UI thread) ever blocks on it.
// Takes ownership; `process` must have no parent.
void releaseProcess(QProcess *process, int graceMs = 0);

} // namespace skyrix
