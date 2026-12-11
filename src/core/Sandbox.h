#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

namespace skyrix {

// A session's sandbox: a git worktree (its own folder and branch) the agent works in, so the
// project folder stays untouched until the user applies the changes (or discards them).
struct SandboxInfo {
    QString worktree; // folder of the worktree
    QString base;     // commit it started from: the project's state then, uncommitted work too
    QString branch;   // skyrix/<name>
};

class ISandbox {
public:
    virtual ~ISandbox() = default;
    using Created = std::function<void(const SandboxInfo &info, const QString &error)>;
    // files: what changed (relative paths); newBase: the next apply diffs from here.
    using Applied =
        std::function<void(const QStringList &files, const QString &newBase, const QString &error)>;
    using Changes = std::function<void(const QStringList &files)>;
    using Done = std::function<void(const QString &error)>;

    // A worktree of `projectRoot` under `parentDir`, starting from the project's current
    // state (committed and uncommitted changes of tracked files; untracked files are copied).
    virtual void create(const QString &projectRoot, const QString &parentDir, const QString &name,
                        Created done) = 0;
    // What the sandbox changed since `base` (new, edited and deleted files).
    virtual void changes(const QString &worktree, const QString &base, Changes done) = 0;
    // Writes the sandbox's changes since `base` into the project folder.
    virtual void apply(const QString &projectRoot, const SandboxInfo &info, Applied done) = 0;
    // Removes the worktree and its branch.
    virtual void discard(const QString &projectRoot, const SandboxInfo &info, Done done) = 0;
};

class Sandbox : public QObject, public ISandbox {
    Q_OBJECT
public:
    explicit Sandbox(QString git = {}, QObject *parent = nullptr);

    void create(const QString &projectRoot, const QString &parentDir, const QString &name,
                Created done) override;
    void changes(const QString &worktree, const QString &base, Changes done) override;
    void apply(const QString &projectRoot, const SandboxInfo &info, Applied done) override;
    void discard(const QString &projectRoot, const SandboxInfo &info, Done done) override;

    // A branch-safe name from a title ("Fix the login bug" -> "fix-the-login-bug").
    static QString slug(const QString &title);

private:
    using Result = std::function<void(int code, const QByteArray &out, const QString &err)>;
    void run(const QString &cwd, const QStringList &args, Result done,
             const QByteArray &input = {});
    // Stages everything in the worktree (its own index) and lists what differs from base.
    void stagedChanges(const QString &worktree, const QString &base,
                       std::function<void(const QStringList &files, const QString &error)> done);

    QString m_git;
};

} // namespace skyrix
