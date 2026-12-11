#include "core/Sandbox.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>
#include <memory>

namespace skyrix {

namespace {

constexpr int kGitTimeoutMs = 120000;

// Internal commits (the sandbox's start, what was applied) need an author even where the
// user set none; they are never on a branch the user pushes.
const QStringList kIdentity{QStringLiteral("-c"), QStringLiteral("user.name=Skyrix Code"),
                            QStringLiteral("-c"),
                            QStringLiteral("user.email=sandbox@skyrix.local")};

QStringList splitZ(const QByteArray &out)
{
    QStringList files;
    for (const QByteArray &f : out.split('\0'))
        if (!f.isEmpty())
            files << QString::fromUtf8(f);
    return files;
}

QString firstLine(const QByteArray &out)
{
    return QString::fromUtf8(out).section('\n', 0, 0).trimmed();
}

QString cleanError(QString err)
{
    err = err.trimmed();
    err.remove(QRegularExpression(QStringLiteral("^(fatal|error):\\s*")));
    return err.section('\n', 0, 2).left(400);
}

} // namespace

Sandbox::Sandbox(QString git, QObject *parent)
    : QObject(parent),
      m_git(git.isEmpty() ? QStandardPaths::findExecutable(QStringLiteral("git")) : std::move(git))
{
}

QString Sandbox::slug(const QString &title)
{
    QString s = title.normalized(QString::NormalizationForm_KD).toLower();
    s.remove(QRegularExpression(QStringLiteral("[\\x{0300}-\\x{036f}]"))); // accents
    s.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    s = s.left(40);
    while (s.startsWith('-'))
        s.remove(0, 1);
    while (s.endsWith('-'))
        s.chop(1);
    return s.isEmpty() ? QStringLiteral("session") : s;
}

void Sandbox::run(const QString &cwd, const QStringList &args, Result done, const QByteArray &input)
{
    if (m_git.isEmpty()) {
        QTimer::singleShot(0, this, [done] { done(-1, {}, tr("Git is not installed.")); });
        return;
    }
    auto *proc = new QProcess(this);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    proc->setProcessEnvironment(env);
    proc->setWorkingDirectory(cwd);
    auto *timer = new QTimer(proc);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, proc, [proc] { proc->kill(); });
    timer->start(kGitTimeoutMs);
    auto ended = std::make_shared<bool>(false);
    connect(proc, &QProcess::errorOccurred, this, [proc, done, ended](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart || *ended)
            return;
        *ended = true;
        proc->deleteLater();
        done(-1, {}, tr("Git could not be started."));
    });
    connect(proc, &QProcess::finished, this,
            [proc, done, ended](int code, QProcess::ExitStatus st) {
                if (*ended)
                    return;
                *ended = true;
                proc->deleteLater();
                done(st == QProcess::NormalExit ? code : -1, proc->readAllStandardOutput(),
                     QString::fromUtf8(proc->readAllStandardError()));
            });
    proc->start(m_git, args);
    if (!input.isEmpty())
        proc->write(input);
    proc->closeWriteChannel();
}

void Sandbox::create(const QString &projectRoot, const QString &parentDir, const QString &name,
                     Created done)
{
    const QString id = QUuid::createUuid().toString(QUuid::Id128).left(6);
    const QString branch = QStringLiteral("skyrix/") + slug(name) + QLatin1Char('-') + id;
    const QString dir =
        QDir::cleanPath(parentDir + QLatin1Char('/') + QFileInfo(projectRoot).fileName() +
                        QLatin1Char('-') + slug(name).left(24) + QLatin1Char('-') + id);
    auto fail = [done](const QString &e) { done({}, e); };

    run(projectRoot,
        {QStringLiteral("rev-parse"), QStringLiteral("--verify"), QStringLiteral("HEAD")},
        [=, this](int code, const QByteArray &head, const QString &) {
            if (code != 0)
                return fail(tr("The sandbox needs a git repository with at least one commit."));
            // Uncommitted changes of tracked files, as a commit (the folder is not touched).
            run(projectRoot,
                kIdentity + QStringList{QStringLiteral("stash"), QStringLiteral("create")},
                [=, this](int, const QByteArray &stash, const QString &) {
                    const QString start =
                        firstLine(stash).isEmpty() ? firstLine(head) : firstLine(stash);
                    QDir().mkpath(parentDir);
                    run(projectRoot,
                        {QStringLiteral("-c"), QStringLiteral("core.longpaths=true"),
                         QStringLiteral("worktree"), QStringLiteral("add"), QStringLiteral("-b"),
                         branch, dir, start},
                        [=, this](int code, const QByteArray &, const QString &err) {
                            if (code != 0)
                                return fail(tr("The sandbox could not be created: %1")
                                                .arg(cleanError(err)));
                            // Untracked files (not ignored) come along too.
                            run(projectRoot,
                                {QStringLiteral("ls-files"), QStringLiteral("--others"),
                                 QStringLiteral("--exclude-standard"), QStringLiteral("-z")},
                                [=, this](int, const QByteArray &out, const QString &) {
                                    for (const QString &f : splitZ(out)) {
                                        const QString to = dir + QLatin1Char('/') + f;
                                        QDir().mkpath(QFileInfo(to).path());
                                        QFile::copy(projectRoot + QLatin1Char('/') + f, to);
                                    }
                                    // The start as one commit: what "apply" diffs against.
                                    stagedChanges(
                                        dir, start,
                                        [=, this](const QStringList &, const QString &e) {
                                            if (!e.isEmpty())
                                                return fail(e);
                                            run(dir, {QStringLiteral("write-tree")},
                                                [=, this](int code, const QByteArray &tree,
                                                          const QString &err) {
                                                    if (code != 0)
                                                        return fail(cleanError(err));
                                                    run(dir,
                                                        kIdentity +
                                                            QStringList{
                                                                QStringLiteral("commit-tree"),
                                                                firstLine(tree),
                                                                QStringLiteral("-p"), start,
                                                                QStringLiteral("-m"),
                                                                QStringLiteral("Sandbox start")},
                                                        [=](int code, const QByteArray &sha,
                                                            const QString &err) {
                                                            if (code != 0)
                                                                return fail(cleanError(err));
                                                            done({dir, firstLine(sha), branch}, {});
                                                        });
                                                });
                                        });
                                });
                        });
                });
        });
}

void Sandbox::stagedChanges(const QString &worktree, const QString &base,
                            std::function<void(const QStringList &, const QString &)> done)
{
    run(worktree, {QStringLiteral("add"), QStringLiteral("-A")},
        [=, this](int code, const QByteArray &, const QString &err) {
            if (code != 0)
                return done({}, cleanError(err));
            run(worktree,
                {QStringLiteral("diff"), QStringLiteral("--cached"), QStringLiteral("--name-only"),
                 QStringLiteral("-z"), base},
                [done](int code, const QByteArray &out, const QString &err) {
                    if (code != 0)
                        return done({}, cleanError(err));
                    done(splitZ(out), {});
                });
        });
}

void Sandbox::changes(const QString &worktree, const QString &base, Changes done)
{
    stagedChanges(worktree, base,
                  [done](const QStringList &files, const QString &) { done(files); });
}

void Sandbox::apply(const QString &projectRoot, const SandboxInfo &info, Applied done)
{
    stagedChanges(
        info.worktree, info.base, [=, this](const QStringList &files, const QString &err) {
            if (!err.isEmpty())
                return done({}, info.base, err);
            if (files.isEmpty())
                return done({}, info.base, {});
            run(info.worktree,
                {QStringLiteral("diff"), QStringLiteral("--cached"), QStringLiteral("--binary"),
                 info.base},
                [=, this](int code, const QByteArray &patch, const QString &err) {
                    if (code != 0)
                        return done({}, info.base, cleanError(err));
                    // The applied state becomes the next base: later work applies only what is new.
                    auto advance = [=, this](const QString &problem) {
                        run(info.worktree, {QStringLiteral("write-tree")},
                            [=, this](int code, const QByteArray &tree, const QString &) {
                                if (code != 0)
                                    return done(files, info.base, problem);
                                run(info.worktree,
                                    kIdentity + QStringList{QStringLiteral("commit-tree"),
                                                            firstLine(tree), QStringLiteral("-p"),
                                                            info.base, QStringLiteral("-m"),
                                                            QStringLiteral("Applied")},
                                    [=](int code, const QByteArray &sha, const QString &) {
                                        done(files, code == 0 ? firstLine(sha) : info.base,
                                             problem);
                                    });
                            });
                    };
                    run(
                        projectRoot,
                        {QStringLiteral("apply"), QStringLiteral("--whitespace=nowarn"),
                         QStringLiteral("-")},
                        [=, this](int code, const QByteArray &, const QString &) {
                            if (code == 0)
                                return advance({});
                            // The project changed meanwhile: merge what can be merged.
                            run(
                                projectRoot,
                                {QStringLiteral("apply"), QStringLiteral("--3way"),
                                 QStringLiteral("--whitespace=nowarn"), QStringLiteral("-")},
                                [=](int code, const QByteArray &, const QString &err) {
                                    if (code == 0)
                                        return advance({});
                                    if (err.contains(QLatin1String("conflict"),
                                                     Qt::CaseInsensitive))
                                        return advance(
                                            tr("Applied with conflicts: resolve the marked "
                                               "places in the project's files."));
                                    done({}, info.base,
                                         tr("The changes could not be applied: %1")
                                             .arg(cleanError(err)));
                                },
                                patch);
                        },
                        patch);
                });
        });
}

void Sandbox::discard(const QString &projectRoot, const SandboxInfo &info, Done done)
{
    run(projectRoot,
        {QStringLiteral("worktree"), QStringLiteral("remove"), QStringLiteral("--force"),
         info.worktree},
        [=, this](int, const QByteArray &, const QString &) {
            // Whatever git left (or a folder it no longer knew) goes too.
            if (QFileInfo::exists(info.worktree))
                QDir(info.worktree).removeRecursively();
            run(projectRoot, {QStringLiteral("worktree"), QStringLiteral("prune")},
                [=, this](int, const QByteArray &, const QString &) {
                    if (info.branch.isEmpty())
                        return done({});
                    run(projectRoot, {QStringLiteral("branch"), QStringLiteral("-D"), info.branch},
                        [done](int, const QByteArray &, const QString &) { done({}); });
                });
        });
}

} // namespace skyrix
