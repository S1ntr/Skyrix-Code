#include "platform/ProcessTree.h"

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <unistd.h>
#endif

namespace skyrix {

void ProcessTree::attach(QProcess &process)
{
    m_process = &process;
#ifdef Q_OS_WIN
    m_job = CreateJobObjectW(nullptr, nullptr);
    if (!m_job)
        return;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &info, sizeof(info));
    QObject::connect(&process, &QProcess::started, &process, [this, &process] {
        if (HANDLE h = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE,
                                   DWORD(process.processId()))) {
            AssignProcessToJobObject(m_job, h);
            CloseHandle(h);
        }
    });
#else
    process.setChildProcessModifier([] { ::setpgid(0, 0); });
#endif
}

void ProcessTree::kill()
{
#ifdef Q_OS_WIN
    if (m_job)
        TerminateJobObject(m_job, 1);
#else
    if (m_process && m_process->processId() > 0)
        ::kill(-pid_t(m_process->processId()), SIGKILL);
#endif
    if (m_process)
        m_process->kill();
}

ProcessTree::~ProcessTree()
{
#ifdef Q_OS_WIN
    if (m_job)
        CloseHandle(m_job);
#endif
}

} // namespace skyrix
