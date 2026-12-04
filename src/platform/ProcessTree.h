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

} // namespace skyrix
