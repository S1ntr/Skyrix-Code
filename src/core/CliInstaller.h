#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

class QProcess;

namespace skyrix {

// What the system offers to install a CLI with: found tools and the folders installers use.
struct InstallHost {
    enum class Os { Windows, MacOs, Linux } os = Os::Linux;
    QString home;         // the user's home folder
    QString appData;      // Windows: %APPDATA% (npm's global folder is %APPDATA%\npm)
    QString localAppData; // Windows: %LOCALAPPDATA%
    QString programFiles; // Windows: %ProgramFiles%
    QString node;         // node executable, empty = not installed
    QString npm;          // npm executable, empty = not installed
    QString winget;       // Windows package manager, empty = missing
    QString brew;         // Homebrew, empty = missing
    static InstallHost current();
};

// One command of an install, run without a console window.
struct InstallStep {
    QString label; // what the user sees while it runs ("Installing Node.js…")
    QString program;
    QStringList args;
    QStringList env; // "NAME=value" added to the environment
};

// How a service's official CLI is installed on this system: the official installer script,
// or its official npm package (with Node.js installed first when it is missing and the
// system has a package manager for it).
struct InstallPlan {
    QList<InstallStep> steps;
    QStringList binDirs; // where the CLI ends up (also searched when PATH is not updated yet)
    QString error;       // cannot be installed automatically: what to do instead
    bool ok() const { return error.isEmpty() && !steps.isEmpty(); }
};

class ICliInstaller {
public:
    virtual ~ICliInstaller() = default;
    // Runs the plan's steps one after another. `progress` gets each step's label, `done` runs
    // once: ok, and on failure the last lines the installer printed.
    virtual void install(const InstallPlan &plan, std::function<void(const QString &)> progress,
                         std::function<void(bool, const QString &)> done) = 0;
};

class CliInstaller : public QObject, public ICliInstaller {
    Q_OBJECT
public:
    using QObject::QObject;
    ~CliInstaller() override;

    // Services Skyrix knows how to install: claude, codex, gemini, opencode, antigravity.
    static InstallPlan plan(const QString &service, const InstallHost &host);
    // Folders the service's CLI is installed to (for finding it before PATH is updated).
    static QStringList binDirs(const QString &service, const InstallHost &host);
    // Puts existing `dirs` on this process's PATH (children inherit it), so a CLI installed
    // just now runs without restarting Skyrix.
    static void addToPath(const QStringList &dirs);
    // npm's Windows shim (`name.cmd`) of a package whose command is a native program: that
    // program's path, whether it exists or not. Empty for anything else (a script run with
    // node, not a shim). OpenCode's program is put there by its install script: when that did
    // not finish, the shim is left pointing at nothing.
    static QString shimTarget(const QString &path);
    // Whether `path` is a program that can run: a Windows .exe must be one (OpenCode's package
    // ships a few-line placeholder there until its install script replaces it).
    static bool isProgram(const QString &path);
    // Finishes an npm install whose program is missing (`shim` points at nothing or at the
    // placeholder): runs the package's own install script again with `host`'s node. No steps
    // when there is nothing to finish; an error when there is no way to.
    static InstallPlan repairPlan(const QString &shim, const InstallHost &host);
    // The last few readable lines of an installer's output (colors and progress bars removed).
    static QString tail(const QByteArray &output, int lines = 3);

    void install(const InstallPlan &plan, std::function<void(const QString &)> progress,
                 std::function<void(bool, const QString &)> done) override;

    static constexpr int kStepTimeoutMs = 15 * 60 * 1000;

private:
    QList<QProcess *> m_running;
};

} // namespace skyrix
