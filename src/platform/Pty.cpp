#include "platform/Pty.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <thread>
#else
#include <QSocketNotifier>
#include <QTimer>

#include <csignal>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#if defined(Q_OS_MACOS)
#include <util.h>
#else
#include <pty.h>
#endif
#endif

namespace skyrix {

QString IPty::defaultShell()
{
#ifdef Q_OS_WIN
    for (const char *name : {"pwsh", "powershell"}) {
        const QString p = QStandardPaths::findExecutable(QLatin1String(name));
        if (!p.isEmpty())
            return p;
    }
    return qEnvironmentVariable("COMSPEC", QStringLiteral("cmd.exe"));
#else
    const QString shell = qEnvironmentVariable("SHELL");
    return shell.isEmpty() ? QStringLiteral("/bin/sh") : shell;
#endif
}

#ifdef Q_OS_WIN

namespace {

QString quoteArg(const QString &a)
{
    if (!a.isEmpty() && !a.contains(QLatin1Char(' ')) && !a.contains(QLatin1Char('"')) &&
        !a.contains(QLatin1Char('\t')))
        return a;
    QString out = QStringLiteral("\"");
    int slashes = 0;
    for (QChar c : a) {
        if (c == QLatin1Char('\\')) {
            ++slashes;
        } else if (c == QLatin1Char('"')) {
            // Backslashes before a quote double, and the quote is escaped.
            out += QString(slashes + 1, QLatin1Char('\\'));
            slashes = 0;
        } else {
            slashes = 0;
        }
        out += c;
    }
    out += QString(slashes, QLatin1Char('\\')) + QLatin1Char('"');
    return out;
}

class ConPty : public IPty {
public:
    using IPty::IPty;
    ~ConPty() override
    {
        kill();
        cleanup();
    }

    bool start(const QString &program, const QStringList &arguments, const QString &cwd,
               const QProcessEnvironment &env, int columns, int rows) override
    {
        if (m_process)
            return false;
        HANDLE inRead = nullptr, inWrite = nullptr, outRead = nullptr, outWrite = nullptr;
        if (!CreatePipe(&inRead, &inWrite, nullptr, 0) ||
            !CreatePipe(&outRead, &outWrite, nullptr, 0))
            return false;
        const COORD size{SHORT(std::max(columns, 2)), SHORT(std::max(rows, 1))};
        if (FAILED(CreatePseudoConsole(size, inRead, outWrite, 0, &m_console))) {
            CloseHandle(inRead);
            CloseHandle(inWrite);
            CloseHandle(outRead);
            CloseHandle(outWrite);
            return false;
        }
        // The console owns its ends now.
        CloseHandle(inRead);
        CloseHandle(outWrite);
        m_input = inWrite;
        m_output = outRead;

        SIZE_T attrSize = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
        std::vector<char> attrBuf(attrSize);
        auto *attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
        InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize);
        UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, m_console,
                                  sizeof(HPCON), nullptr, nullptr);
        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof(si);
        si.lpAttributeList = attrs;
        // No std handles: otherwise the child writes to the parent's console/pipes
        // instead of the pseudo console.
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;

        QString cmd = quoteArg(QDir::toNativeSeparators(program));
        for (const QString &a : arguments)
            cmd += QLatin1Char(' ') + quoteArg(a);
        std::wstring cmdW = cmd.toStdWString();
        // Environment block: KEY=VALUE\0...\0\0 (UTF-16).
        std::wstring envBlock;
        for (const QString &kv : env.toStringList())
            envBlock += kv.toStdWString() + L'\0';
        envBlock += L'\0';
        const std::wstring cwdW = QDir::toNativeSeparators(cwd).toStdWString();

        PROCESS_INFORMATION pi{};
        const BOOL ok = CreateProcessW(
            nullptr, cmdW.data(), nullptr, nullptr, FALSE,
            EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED,
            env.isEmpty() ? nullptr : envBlock.data(), cwd.isEmpty() ? nullptr : cwdW.c_str(),
            &si.StartupInfo, &pi);
        DeleteProcThreadAttributeList(attrs);
        if (!ok) {
            cleanup();
            return false;
        }
        // Everything the shell starts ends with it.
        m_job = CreateJobObjectW(nullptr, nullptr);
        if (m_job) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
            info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &info, sizeof(info));
            AssignProcessToJobObject(m_job, pi.hProcess);
        }
        ResumeThread(pi.hThread);
        CloseHandle(pi.hThread);
        m_process = pi.hProcess;
        m_running = true;

        m_reader = std::thread([this] {
            char buf[8192];
            DWORD n = 0;
            while (ReadFile(m_output, buf, sizeof(buf), &n, nullptr) && n > 0) {
                const QByteArray chunk(buf, int(n));
                QMetaObject::invokeMethod(
                    this, [this, chunk] { emit output(chunk); }, Qt::QueuedConnection);
            }
        });
        m_waiter = std::thread([this] {
            WaitForSingleObject(m_process, INFINITE);
            DWORD code = 0;
            GetExitCodeProcess(m_process, &code);
            m_running = false;
            QMetaObject::invokeMethod(
                this,
                [this, code] {
                    closeConsole(); // lets the reader see the end of output
                    emit finished(int(code));
                },
                Qt::QueuedConnection);
        });
        return true;
    }

    void write(const QByteArray &data) override
    {
        if (!m_input || !m_running)
            return;
        DWORD written = 0;
        WriteFile(m_input, data.constData(), DWORD(data.size()), &written, nullptr);
    }

    void resize(int columns, int rows) override
    {
        if (m_console)
            ResizePseudoConsole(m_console,
                                COORD{SHORT(std::max(columns, 2)), SHORT(std::max(rows, 1))});
    }

    void kill() override
    {
        if (m_job)
            TerminateJobObject(m_job, 1);
        else if (m_process && m_running)
            TerminateProcess(m_process, 1);
    }

    bool running() const override { return m_running; }

private:
    void closeConsole()
    {
        if (m_console) {
            ClosePseudoConsole(m_console);
            m_console = nullptr;
        }
    }
    void cleanup()
    {
        closeConsole();
        if (m_waiter.joinable())
            m_waiter.join();
        if (m_input) {
            CloseHandle(m_input);
            m_input = nullptr;
        }
        if (m_reader.joinable())
            m_reader.join();
        if (m_output) {
            CloseHandle(m_output);
            m_output = nullptr;
        }
        if (m_process) {
            CloseHandle(m_process);
            m_process = nullptr;
        }
        if (m_job) {
            CloseHandle(m_job);
            m_job = nullptr;
        }
    }

    HPCON m_console = nullptr;
    HANDLE m_input = nullptr;
    HANDLE m_output = nullptr;
    HANDLE m_process = nullptr;
    HANDLE m_job = nullptr;
    std::atomic<bool> m_running{false};
    std::thread m_reader;
    std::thread m_waiter;
};

} // namespace

std::unique_ptr<IPty> IPty::create(QObject *parent) { return std::make_unique<ConPty>(parent); }

#else

namespace {

class UnixPty : public IPty {
public:
    using IPty::IPty;
    ~UnixPty() override
    {
        kill();
        if (m_fd >= 0)
            ::close(m_fd);
    }

    bool start(const QString &program, const QStringList &arguments, const QString &cwd,
               const QProcessEnvironment &env, int columns, int rows) override
    {
        if (m_pid > 0)
            return false;
        winsize ws{};
        ws.ws_col = ushort(std::max(columns, 2));
        ws.ws_row = ushort(std::max(rows, 1));
        QList<QByteArray> argv8{program.toLocal8Bit()};
        for (const QString &a : arguments)
            argv8 << a.toLocal8Bit();
        QList<QByteArray> env8;
        for (const QString &kv : env.toStringList())
            env8 << kv.toLocal8Bit();
        const QByteArray cwd8 = cwd.toLocal8Bit();
        std::vector<char *> argv, envp;
        for (QByteArray &a : argv8)
            argv.push_back(a.data());
        argv.push_back(nullptr);
        for (QByteArray &e : env8)
            envp.push_back(e.data());
        envp.push_back(nullptr);

        const pid_t pid = forkpty(&m_fd, nullptr, nullptr, &ws);
        if (pid < 0)
            return false;
        if (pid == 0) {
            if (!cwd8.isEmpty() && ::chdir(cwd8.constData()) != 0)
                _exit(127);
            if (env.isEmpty())
                ::execvp(argv[0], argv.data());
            else
                ::execve(argv[0], argv.data(), envp.data());
            _exit(127);
        }
        m_pid = pid;
        ::fcntl(m_fd, F_SETFL, ::fcntl(m_fd, F_GETFL) | O_NONBLOCK);
        m_notifier = new QSocketNotifier(m_fd, QSocketNotifier::Read, this);
        connect(m_notifier, &QSocketNotifier::activated, this, [this] { readAll(); });
        return true;
    }

    void write(const QByteArray &data) override
    {
        if (m_fd >= 0) [[maybe_unused]]
            auto n = ::write(m_fd, data.constData(), size_t(data.size()));
    }

    void resize(int columns, int rows) override
    {
        if (m_fd < 0)
            return;
        winsize ws{};
        ws.ws_col = ushort(std::max(columns, 2));
        ws.ws_row = ushort(std::max(rows, 1));
        ::ioctl(m_fd, TIOCSWINSZ, &ws);
    }

    void kill() override
    {
        if (m_pid > 0)
            ::kill(-m_pid, SIGKILL), ::kill(m_pid, SIGKILL);
    }

    bool running() const override { return m_pid > 0; }

private:
    void readAll()
    {
        char buf[8192];
        for (;;) {
            const ssize_t n = ::read(m_fd, buf, sizeof(buf));
            if (n > 0) {
                emit output(QByteArray(buf, int(n)));
                continue;
            }
            if (n < 0 && errno == EAGAIN)
                return;
            // EOF or EIO: the program ended.
            m_notifier->setEnabled(false);
            int status = 0;
            ::waitpid(m_pid, &status, 0);
            m_pid = -1;
            emit finished(WIFEXITED(status) ? WEXITSTATUS(status) : -1);
            return;
        }
    }

    int m_fd = -1;
    pid_t m_pid = -1;
    QSocketNotifier *m_notifier = nullptr;
};

} // namespace

std::unique_ptr<IPty> IPty::create(QObject *parent) { return std::make_unique<UnixPty>(parent); }

#endif

} // namespace skyrix
