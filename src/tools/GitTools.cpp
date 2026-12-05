#include "tools/GitTools.h"

#include <QJsonArray>
#include <QPointer>
#include <QProcess>
#include <QTimer>

#include "core/GitInfo.h"
#include "tools/ShellTool.h"

namespace skyrix {

namespace {

constexpr int kStepTimeoutMs = 60000;
constexpr int kMaxOutput = 60000;

ToolResult failure(const QString &text) { return {text, true, QObject::tr("error")}; }

QString text(const QByteArray &b) { return QString::fromUtf8(b).trimmed(); }

// The error of the step that failed (git prints it on stderr).
ToolResult stepFailure(const GitOutput &o)
{
    if (o.failedToStart)
        return failure(QObject::tr("Could not start the program (is it installed and on PATH?)."));
    const qsizetype i = o.codes.size() - 1;
    QString msg = i >= 0 ? text(o.err.value(i)) : QString();
    if (msg.isEmpty() && i >= 0)
        msg = text(o.out.value(i));
    return {msg.isEmpty() ? QObject::tr("The command failed.") : msg, true,
            i >= 0 ? QStringLiteral("exit %1").arg(o.codes[i]) : QObject::tr("error")};
}

bool ok(const GitOutput &o)
{
    return !o.failedToStart && !o.codes.isEmpty() && o.codes.last() == 0;
}

class GitJob : public ToolJob {
public:
    GitJob(QList<GitStep> steps, QString dir, GitFinish finish, QObject *parent)
        : ToolJob(parent), m_steps(std::move(steps)), m_dir(std::move(dir)),
          m_finish(std::move(finish))
    {
        m_timer.setSingleShot(true);
        connect(&m_timer, &QTimer::timeout, this, [this] {
            if (m_proc)
                m_proc->kill();
        });
        QTimer::singleShot(0, this, [this] { next(); });
    }
    ~GitJob() override
    {
        if (m_proc) {
            m_proc->disconnect(this);
            m_proc->kill();
            m_proc->waitForFinished(1000);
        }
    }
    void cancel() override
    {
        m_cancelled = true;
        if (m_proc)
            m_proc->kill();
    }

private:
    void next()
    {
        if (m_cancelled)
            return;
        if (m_index >= m_steps.size() ||
            (!m_output.codes.isEmpty() && m_output.codes.last() != 0)) {
            emit finished(m_finish(m_output));
            return;
        }
        const GitStep &s = m_steps[m_index++];
        m_proc = new QProcess(this);
        m_proc->setWorkingDirectory(m_dir);
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0")); // never wait
        env.insert(QStringLiteral("GIT_PAGER"), QStringLiteral("cat"));
        env.insert(QStringLiteral("GH_PROMPT_DISABLED"), QStringLiteral("1"));
        env.insert(QStringLiteral("NO_COLOR"), QStringLiteral("1"));
        m_proc->setProcessEnvironment(env);
        connect(m_proc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus st) {
            m_timer.stop();
            m_output.out.append(m_proc->readAllStandardOutput());
            m_output.err.append(m_proc->readAllStandardError());
            m_output.codes.append(st == QProcess::NormalExit ? code : -1);
            m_proc->deleteLater();
            m_proc = nullptr;
            next();
        });
        connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
            if (e != QProcess::FailedToStart || m_cancelled)
                return;
            m_timer.stop();
            m_output.failedToStart = true;
            m_proc->deleteLater();
            m_proc = nullptr;
            emit finished(m_finish(m_output));
        });
        m_timer.start(kStepTimeoutMs);
        m_proc->start(s.program, s.args);
    }

    QList<GitStep> m_steps;
    QString m_dir;
    GitFinish m_finish;
    GitOutput m_output;
    QPointer<QProcess> m_proc;
    QTimer m_timer;
    qsizetype m_index = 0;
    bool m_cancelled = false;
};

GitStep git(QStringList args)
{
    // Plain output whatever the user's config: no colours, paths as they are.
    return {QStringLiteral("git"),
            QStringList{QStringLiteral("-c"), QStringLiteral("color.ui=false"),
                        QStringLiteral("-c"), QStringLiteral("core.quotepath=false")} +
                args};
}

QJsonObject prop(const char *type, const char *description)
{
    return {{"type", QLatin1String(type)}, {"description", QLatin1String(description)}};
}

} // namespace

ToolJob *startGitJob(const QList<GitStep> &steps, const ToolContext &ctx, GitFinish finish,
                     QObject *parent)
{
    return new GitJob(steps, ctx.projectRoot, std::move(finish), parent);
}

QString diffStat(const QString &diff)
{
    int added = 0, removed = 0;
    for (const QStringView line : QStringTokenizer(diff, QLatin1Char('\n'))) {
        if (line.startsWith(QLatin1String("+++")) || line.startsWith(QLatin1String("---")))
            continue;
        if (line.startsWith(QLatin1Char('+')))
            ++added;
        else if (line.startsWith(QLatin1Char('-')))
            ++removed;
    }
    return QStringLiteral("+%1 −%2").arg(added).arg(removed);
}

// --- git_status ----------------------------------------------------------------------

QString GitStatusTool::description() const
{
    return QStringLiteral("Shows the git state of the project: branch, upstream (ahead/behind) "
                          "and the changed files with lines added/removed.");
}
QJsonObject GitStatusTool::inputSchema() const
{
    return {{"type", "object"}, {"properties", QJsonObject()}};
}
ToolJob *GitStatusTool::start(const QJsonObject &, const ToolContext &ctx, QObject *parent)
{
    return startGitJob(
        {git({"status", "--porcelain=v1", "-b", "-z"}), git({"diff", "--numstat", "-z", "HEAD"})},
        ctx,
        [](const GitOutput &o) -> ToolResult {
            if (o.failedToStart || o.codes.value(0, 1) != 0)
                return stepFailure(o);
            GitSummary s = parseGitStatus(o.out.value(0));
            if (o.codes.value(1, 1) == 0) // fails before the first commit
                applyNumstat(s, o.out.value(1));
            return {describeGitSummary(s), false,
                    s.files.isEmpty() ? QObject::tr("clean")
                                      : countText(s.files.size(), QObject::tr("1 change"),
                                                  QObject::tr("%1 changes"))};
        },
        parent);
}

// --- git_diff ------------------------------------------------------------------------

QString GitDiffTool::description() const
{
    return QStringLiteral("Shows a unified diff: unstaged changes by default, staged ones with "
                          "staged: true, or against a commit/branch with ref (e.g. \"main\", "
                          "\"HEAD~3\"). Optional path limits it to a file or folder.");
}
QJsonObject GitDiffTool::inputSchema() const
{
    return {
        {"type", "object"},
        {"properties", QJsonObject{{"path", prop("string", "File or folder (optional).")},
                                   {"staged", prop("boolean", "Staged changes.")},
                                   {"ref", prop("string", "Compare with this commit/branch.")}}}};
}
QString GitDiffTool::title(const QJsonObject &input) const
{
    QString t = input.value("path").toString();
    if (const QString ref = input.value("ref").toString(); !ref.isEmpty())
        t = ref + (t.isEmpty() ? QString() : QStringLiteral(" · ") + t);
    if (input.value("staged").toBool())
        t = QObject::tr("staged") + (t.isEmpty() ? QString() : QStringLiteral(" · ") + t);
    return t.isEmpty() ? QObject::tr("working tree") : t;
}
QStringList GitDiffTool::arguments(const QJsonObject &input)
{
    QStringList a{QStringLiteral("diff"), QStringLiteral("--no-ext-diff")};
    if (input.value("staged").toBool())
        a << QStringLiteral("--staged");
    // A ref that looks like an option would change the command: not taken.
    if (const QString ref = input.value("ref").toString().trimmed();
        !ref.isEmpty() && !ref.startsWith(QLatin1Char('-')))
        a << ref;
    a << QStringLiteral("--");
    if (const QString path = input.value("path").toString().trimmed(); !path.isEmpty())
        a << path;
    return a;
}
ToolJob *GitDiffTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    return startGitJob(
        {git(arguments(input))}, ctx,
        [](const GitOutput &o) -> ToolResult {
            if (!ok(o))
                return stepFailure(o);
            const QString d = QString::fromUtf8(o.out.value(0));
            if (d.trimmed().isEmpty())
                return {QObject::tr("No differences."), false, QObject::tr("no changes")};
            return {ShellTool::truncateOutput(d, kMaxOutput), false, diffStat(d)};
        },
        parent);
}

// --- git_log ---------------------------------------------------------------------------

QString GitLogTool::description() const
{
    return QStringLiteral("Lists recent commits (hash, date, author, subject); count defaults "
                          "to 15, path limits it to a file or folder.");
}
QJsonObject GitLogTool::inputSchema() const
{
    return {{"type", "object"},
            {"properties", QJsonObject{{"count", prop("integer", "How many (1-100).")},
                                       {"path", prop("string", "File or folder (optional).")}}}};
}
QString GitLogTool::title(const QJsonObject &input) const
{
    const QString path = input.value("path").toString();
    return path.isEmpty() ? QObject::tr("recent commits") : path;
}
ToolJob *GitLogTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    const int n = std::clamp(input.value("count").toInt(15), 1, 100);
    QStringList a{QStringLiteral("log"),
                  QStringLiteral("-n"),
                  QString::number(n),
                  QStringLiteral("--date=short"),
                  QStringLiteral("--pretty=format:%h %ad %an  %s"),
                  QStringLiteral("--")};
    if (const QString path = input.value("path").toString().trimmed(); !path.isEmpty())
        a << path;
    return startGitJob(
        {git(a)}, ctx,
        [](const GitOutput &o) -> ToolResult {
            if (!ok(o))
                return stepFailure(o);
            const QString t = text(o.out.value(0));
            const qsizetype lines = t.isEmpty() ? 0 : t.count(QLatin1Char('\n')) + 1;
            return {t.isEmpty() ? QObject::tr("No commits.") : t, false,
                    countText(lines, QObject::tr("1 commit"), QObject::tr("%1 commits"))};
        },
        parent);
}

// --- git_commit ------------------------------------------------------------------------

QString GitCommitTool::description() const
{
    return QStringLiteral(
        "Commits changes: stages the given paths (or every change with all: true) and commits "
        "with the message. Write a concise message in the project's style. Asks the user.");
}
QJsonObject GitCommitTool::inputSchema() const
{
    return {
        {"type", "object"},
        {"properties", QJsonObject{{"message", prop("string", "The commit message.")},
                                   {"paths", QJsonObject{{"type", "array"},
                                                         {"items", QJsonObject{{"type", "string"}}},
                                                         {"description", "Files to stage first."}}},
                                   {"all", prop("boolean", "Stage every change (git add -A).")}}},
        {"required", QJsonArray{"message"}}};
}
QString GitCommitTool::title(const QJsonObject &input) const
{
    return input.value("message").toString().section(QLatin1Char('\n'), 0, 0).left(80);
}
QList<GitStep> GitCommitTool::steps(const QJsonObject &input, QString *error)
{
    const QString message = input.value("message").toString().trimmed();
    if (message.isEmpty()) {
        *error = QObject::tr("The commit message is empty.");
        return {};
    }
    QList<GitStep> out;
    if (input.value("all").toBool()) {
        out << git({"add", "-A"});
    } else {
        QStringList paths;
        for (const auto &v : input.value("paths").toArray())
            if (const QString p = v.toString().trimmed(); !p.isEmpty())
                paths << p;
        if (!paths.isEmpty())
            out << git(QStringList{QStringLiteral("add"), QStringLiteral("--")} + paths);
    }
    out << git({"commit", "-m", message});
    return out;
}
QString GitCommitTool::preview(const QJsonObject &input, const ToolContext &) const
{
    QStringList files;
    for (const auto &v : input.value("paths").toArray())
        files << v.toString();
    const QString what = input.value("all").toBool() ? QObject::tr("all changes")
                         : files.isEmpty()           ? QObject::tr("what is staged")
                                                     : files.join(QStringLiteral(", "));
    return QObject::tr("Commit %1:\n\n%2").arg(what, input.value("message").toString());
}
ToolJob *GitCommitTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    QString error;
    const QList<GitStep> s = steps(input, &error);
    if (s.isEmpty())
        return new ImmediateJob(failure(error), parent);
    return startGitJob(
        s, ctx,
        [](const GitOutput &o) -> ToolResult {
            if (!ok(o))
                return stepFailure(o);
            const QString t = text(o.out.last());
            // "[main 1a2b3c4] message": the short hash.
            const QString hash = t.section(QLatin1Char(']'), 0, 0).section(QLatin1Char(' '), -1);
            return {t, false, hash};
        },
        parent);
}

// --- git_branch ------------------------------------------------------------------------

QString GitBranchTool::description() const
{
    return QStringLiteral("Lists branches (action list), creates one (create, optionally from "
                          "a start point) or switches to one (switch). Uncommitted changes "
                          "stay in the working tree.");
}
QJsonObject GitBranchTool::inputSchema() const
{
    return {{"type", "object"},
            {"properties",
             QJsonObject{{"action", QJsonObject{{"type", "string"},
                                                {"enum", QJsonArray{"list", "create", "switch"}}}},
                         {"name", prop("string", "Branch name.")},
                         {"from", prop("string", "Start point for create (optional).")}}},
            {"required", QJsonArray{"action"}}};
}
QString GitBranchTool::title(const QJsonObject &input) const
{
    const QString name = input.value("name").toString();
    return input.value("action").toString() +
           (name.isEmpty() ? QString() : QStringLiteral(" ") + name);
}
QList<GitStep> GitBranchTool::steps(const QJsonObject &input, QString *error)
{
    const QString action = input.value("action").toString();
    const QString name = input.value("name").toString().trimmed();
    if (action == QLatin1String("list"))
        return {git({"branch", "--list", "-vv"})};
    if (name.isEmpty() || name.startsWith(QLatin1Char('-'))) {
        *error = QObject::tr("Give a branch name.");
        return {};
    }
    if (action == QLatin1String("create")) {
        QStringList a{QStringLiteral("switch"), QStringLiteral("-c"), name};
        if (const QString from = input.value("from").toString().trimmed();
            !from.isEmpty() && !from.startsWith(QLatin1Char('-')))
            a << from;
        return {git(a)};
    }
    if (action == QLatin1String("switch"))
        return {git({"switch", name})};
    *error = QObject::tr("Unknown action \"%1\" (list, create, switch).").arg(action);
    return {};
}
ToolJob *GitBranchTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    QString error;
    const QList<GitStep> s = steps(input, &error);
    if (s.isEmpty())
        return new ImmediateJob(failure(error), parent);
    return startGitJob(
        s, ctx,
        [](const GitOutput &o) -> ToolResult {
            if (!ok(o))
                return stepFailure(o);
            QString t = text(o.out.last());
            if (t.isEmpty())
                t = text(o.err.last()); // `git switch` reports on stderr
            return {t.isEmpty() ? QObject::tr("Done.") : t, false, QString()};
        },
        parent);
}

// --- github_pr -------------------------------------------------------------------------

QString GitHubPrTool::description() const
{
    return QStringLiteral(
        "Pull requests on GitHub through the GitHub CLI (gh, signed in by the user): create "
        "(from the current branch; push it first with the shell tool if needed), view (the "
        "current branch's PR, or number) or list (open PRs). Asks the user.");
}
QJsonObject GitHubPrTool::inputSchema() const
{
    return {{"type", "object"},
            {"properties",
             QJsonObject{{"action", QJsonObject{{"type", "string"},
                                                {"enum", QJsonArray{"create", "view", "list"}}}},
                         {"title", prop("string", "PR title (create).")},
                         {"body", prop("string", "PR description in Markdown (create).")},
                         {"base", prop("string", "Base branch (create; default: the repo's).")},
                         {"draft", prop("boolean", "Open as a draft (create).")},
                         {"number", prop("integer", "PR number (view).")}}},
            {"required", QJsonArray{"action"}}};
}
QString GitHubPrTool::title(const QJsonObject &input) const
{
    const QString action = input.value("action").toString();
    if (action == QLatin1String("create"))
        return input.value("title").toString().left(80);
    if (const int n = input.value("number").toInt(); n > 0)
        return QStringLiteral("%1 #%2").arg(action).arg(n);
    return action;
}
QList<GitStep> GitHubPrTool::steps(const QJsonObject &input, QString *error)
{
    const QString action = input.value("action").toString();
    const GitStep gh{QStringLiteral("gh"), {QStringLiteral("pr")}};
    if (action == QLatin1String("list"))
        return {{gh.program, gh.args + QStringList{"list", "--limit", "20"}}};
    if (action == QLatin1String("view")) {
        QStringList a = gh.args + QStringList{"view"};
        if (const int n = input.value("number").toInt(); n > 0)
            a << QString::number(n);
        return {{gh.program, a}};
    }
    if (action == QLatin1String("create")) {
        const QString title = input.value("title").toString().trimmed();
        if (title.isEmpty()) {
            *error = QObject::tr("Give the pull request a title.");
            return {};
        }
        QStringList a = gh.args + QStringList{"create", "--title", title, "--body",
                                              input.value("body").toString()};
        if (const QString base = input.value("base").toString().trimmed();
            !base.isEmpty() && !base.startsWith(QLatin1Char('-')))
            a << QStringLiteral("--base") << base;
        if (input.value("draft").toBool())
            a << QStringLiteral("--draft");
        return {{gh.program, a}};
    }
    *error = QObject::tr("Unknown action \"%1\" (create, view, list).").arg(action);
    return {};
}
QString GitHubPrTool::preview(const QJsonObject &input, const ToolContext &) const
{
    if (input.value("action").toString() != QLatin1String("create"))
        return QStringLiteral("gh pr ") + title(input);
    return QObject::tr("Open a pull request%1:\n\n%2\n\n%3")
        .arg(input.value("draft").toBool() ? QObject::tr(" (draft)") : QString(),
             input.value("title").toString(), input.value("body").toString());
}
ToolJob *GitHubPrTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    QString error;
    const QList<GitStep> s = steps(input, &error);
    if (s.isEmpty())
        return new ImmediateJob(failure(error), parent);
    return startGitJob(
        s, ctx,
        [](const GitOutput &o) -> ToolResult {
            if (o.failedToStart)
                return failure(
                    QObject::tr("The GitHub CLI (gh) is not installed. The user can install "
                                "it from cli.github.com and sign in with `gh auth login`."));
            if (!ok(o))
                return stepFailure(o);
            return {ShellTool::truncateOutput(text(o.out.last()), kMaxOutput), false, QString()};
        },
        parent);
}

std::vector<std::unique_ptr<ITool>> gitTools()
{
    std::vector<std::unique_ptr<ITool>> out;
    out.push_back(std::make_unique<GitStatusTool>());
    out.push_back(std::make_unique<GitDiffTool>());
    out.push_back(std::make_unique<GitLogTool>());
    out.push_back(std::make_unique<GitCommitTool>());
    out.push_back(std::make_unique<GitBranchTool>());
    out.push_back(std::make_unique<GitHubPrTool>());
    return out;
}

} // namespace skyrix
