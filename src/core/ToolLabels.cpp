#include "core/ToolLabels.h"

#include "core/TextDiff.h"

#include "core/Tr.h"
#include <QCoreApplication>
#include <QDir>
#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include <initializer_list>

namespace skyrix {

namespace {
QString tr(const char *s, const char * = nullptr, int n = -1) { return trIn({"skyrix"}, s, n); }

struct Entry {
    const char *done;
    const char *live;
    bool code;
};

// Native tool names and Claude Code's, both lower-cased.
const QHash<QString, Entry> &table()
{
    static const QHash<QString, Entry> t = [] {
        QHash<QString, Entry> h;
        auto add = [&h](std::initializer_list<const char *> names, Entry e) {
            for (const char *n : names)
                h.insert(QString::fromLatin1(n), e);
        };
        add({"read_file", "read"},
            {QT_TRANSLATE_NOOP("skyrix", "Read"), QT_TRANSLATE_NOOP("skyrix", "Reading"), false});
        add({"write_file", "write"},
            {QT_TRANSLATE_NOOP("skyrix", "Wrote"), QT_TRANSLATE_NOOP("skyrix", "Writing"), false});
        add({"edit_file", "edit", "multiedit", "notebookedit", "apply_patch", "multi_edit",
             "notebook_edit", "lsp_rename"},
            {QT_TRANSLATE_NOOP("skyrix", "Edited"), QT_TRANSLATE_NOOP("skyrix", "Editing"), false});
        add({"list_dir", "ls"},
            {QT_TRANSLATE_NOOP("skyrix", "Listed"), QT_TRANSLATE_NOOP("skyrix", "Listing"), false});
        add({"glob"}, {QT_TRANSLATE_NOOP("skyrix", "Found files"),
                       QT_TRANSLATE_NOOP("skyrix", "Finding files"), true});
        add({"grep"}, {QT_TRANSLATE_NOOP("skyrix", "Searched"),
                       QT_TRANSLATE_NOOP("skyrix", "Searching"), true});
        add({"shell", "bash", "powershell"},
            {QT_TRANSLATE_NOOP("skyrix", "Ran"), QT_TRANSLATE_NOOP("skyrix", "Running"), true});
        add({"shell_output", "bashoutput"},
            {QT_TRANSLATE_NOOP("skyrix", "Checked output"),
             QT_TRANSLATE_NOOP("skyrix", "Checking output"), false});
        add({"shell_kill", "killshell", "killbash"},
            {QT_TRANSLATE_NOOP("skyrix", "Stopped"), QT_TRANSLATE_NOOP("skyrix", "Stopping"),
             false});
        add({"web_fetch", "webfetch"}, {QT_TRANSLATE_NOOP("skyrix", "Fetched"),
                                        QT_TRANSLATE_NOOP("skyrix", "Fetching"), false});
        add({"web_search", "websearch"}, {QT_TRANSLATE_NOOP("skyrix", "Searched the web"),
                                          QT_TRANSLATE_NOOP("skyrix", "Searching the web"), false});
        add({"browser_open"},
            {QT_TRANSLATE_NOOP("skyrix", "Opened"), QT_TRANSLATE_NOOP("skyrix", "Opening"), false});
        add({"browser_snapshot"}, {QT_TRANSLATE_NOOP("skyrix", "Read the page"),
                                   QT_TRANSLATE_NOOP("skyrix", "Reading the page"), false});
        add({"browser_click"}, {QT_TRANSLATE_NOOP("skyrix", "Clicked"),
                                QT_TRANSLATE_NOOP("skyrix", "Clicking"), false});
        add({"browser_type"},
            {QT_TRANSLATE_NOOP("skyrix", "Typed"), QT_TRANSLATE_NOOP("skyrix", "Typing"), false});
        add({"browser_press"}, {QT_TRANSLATE_NOOP("skyrix", "Pressed"),
                                QT_TRANSLATE_NOOP("skyrix", "Pressing"), false});
        add({"browser_navigate"}, {QT_TRANSLATE_NOOP("skyrix", "Navigated"),
                                   QT_TRANSLATE_NOOP("skyrix", "Navigating"), false});
        add({"browser_tabs"},
            {QT_TRANSLATE_NOOP("skyrix", "Tabs"), QT_TRANSLATE_NOOP("skyrix", "Tabs"), false});
        add({"browser_storage"}, {QT_TRANSLATE_NOOP("skyrix", "Read the storage"),
                                  QT_TRANSLATE_NOOP("skyrix", "Reading the storage"), false});
        add({"browser_storage_set"}, {QT_TRANSLATE_NOOP("skyrix", "Changed the storage"),
                                      QT_TRANSLATE_NOOP("skyrix", "Changing the storage"), false});
        add({"browser_viewport"}, {QT_TRANSLATE_NOOP("skyrix", "Resized the page"),
                                   QT_TRANSLATE_NOOP("skyrix", "Resizing the page"), false});
        add({"browser_console"}, {QT_TRANSLATE_NOOP("skyrix", "Read the console"),
                                  QT_TRANSLATE_NOOP("skyrix", "Reading the console"), false});
        add({"browser_network"}, {QT_TRANSLATE_NOOP("skyrix", "Read the requests"),
                                  QT_TRANSLATE_NOOP("skyrix", "Reading the requests"), false});
        add({"browser_eval"}, {QT_TRANSLATE_NOOP("skyrix", "Ran in the page"),
                               QT_TRANSLATE_NOOP("skyrix", "Running in the page"), true});
        add({"skill"}, {QT_TRANSLATE_NOOP("skyrix", "Loaded skill"),
                        QT_TRANSLATE_NOOP("skyrix", "Loading skill"), false});
        add({"todo", "todowrite"}, {QT_TRANSLATE_NOOP("skyrix", "Updated to-dos"),
                                    QT_TRANSLATE_NOOP("skyrix", "Updating to-dos"), false});
        add({"ask_user", "askuserquestion"},
            {QT_TRANSLATE_NOOP("skyrix", "Asked"), QT_TRANSLATE_NOOP("skyrix", "Asking"), false});
        add({"submit_plan", "exitplanmode"},
            {QT_TRANSLATE_NOOP("skyrix", "Proposed a plan"),
             QT_TRANSLATE_NOOP("skyrix", "Proposing a plan"), false});
        add({"session_title"}, {QT_TRANSLATE_NOOP("skyrix", "Named the session"),
                                QT_TRANSLATE_NOOP("skyrix", "Naming the session"), false});
        add({"send_to_side_chat"},
            {QT_TRANSLATE_NOOP("skyrix", "Wrote to the side chat"),
             QT_TRANSLATE_NOOP("skyrix", "Writing to the side chat"), false});
        add({"send_to_main"}, {QT_TRANSLATE_NOOP("skyrix", "Wrote to the main agent"),
                               QT_TRANSLATE_NOOP("skyrix", "Writing to the main agent"), false});
        add({"toolsearch"}, {QT_TRANSLATE_NOOP("skyrix", "Loaded tools"),
                             QT_TRANSLATE_NOOP("skyrix", "Loading tools"), false});
        add({"task", "agent"}, {QT_TRANSLATE_NOOP("skyrix", "Delegated"),
                                QT_TRANSLATE_NOOP("skyrix", "Delegating"), false});
        add({"agent_control"}, {QT_TRANSLATE_NOOP("skyrix", "Managed agents"),
                                QT_TRANSLATE_NOOP("skyrix", "Managing agents"), false});
        add({"lsp"}, {QT_TRANSLATE_NOOP("skyrix", "Asked the language server"),
                      QT_TRANSLATE_NOOP("skyrix", "Asking the language server"), false});
        add({"git_status"}, {QT_TRANSLATE_NOOP("skyrix", "Checked git status"),
                             QT_TRANSLATE_NOOP("skyrix", "Checking git status"), false});
        add({"git_diff"}, {QT_TRANSLATE_NOOP("skyrix", "Viewed the diff"),
                           QT_TRANSLATE_NOOP("skyrix", "Viewing the diff"), false});
        add({"git_log"}, {QT_TRANSLATE_NOOP("skyrix", "Read the history"),
                          QT_TRANSLATE_NOOP("skyrix", "Reading the history"), false});
        add({"git_commit"}, {QT_TRANSLATE_NOOP("skyrix", "Committed"),
                             QT_TRANSLATE_NOOP("skyrix", "Committing"), false});
        add({"git_branch"},
            {QT_TRANSLATE_NOOP("skyrix", "Git"), QT_TRANSLATE_NOOP("skyrix", "Git"), true});
        add({"github_pr"}, {QT_TRANSLATE_NOOP("skyrix", "Pull request"),
                            QT_TRANSLATE_NOOP("skyrix", "Pull request"), false});
        add({"mcp_servers", "mcp_resources"},
            {QT_TRANSLATE_NOOP("skyrix", "Listed"), QT_TRANSLATE_NOOP("skyrix", "Listing"), false});
        add({"mcp_read_resource"}, {QT_TRANSLATE_NOOP("skyrix", "Read resource"),
                                    QT_TRANSLATE_NOOP("skyrix", "Reading resource"), false});
        return h;
    }();
    return t;
}
} // namespace

namespace {
// A Skyrix tool a CLI called over Skyrix's MCP bridge ("mcp__skyrix__lsp") is Skyrix's own.
QString ownName(const QString &name)
{
    return name.startsWith(QLatin1String("mcp__skyrix__")) ? name.mid(13) : name;
}
} // namespace

bool unwrapMcpCall(QString *name, QJsonObject *input)
{
    const QString tool = input->value(QLatin1String("ToolName")).toString();
    const QJsonValue args = input->value(QLatin1String("Arguments"));
    if (tool.isEmpty() || !input->contains(QLatin1String("ServerName")) ||
        !(args.isObject() || args.isUndefined() || args.isNull()))
        return false;
    const QString server = input->value(QLatin1String("ServerName")).toString();
    *name = server.isEmpty() ? tool : QStringLiteral("mcp__%1__%2").arg(server, tool);
    *input = args.toObject();
    return true;
}

QString toolDisplayName(const QString &nameIn)
{
    const QString name = nameIn.trimmed();
    // "browser_click" → "Browser click"; "WebSearch" → "Web search".
    auto words = [](QString s) {
        s.replace(QLatin1Char('_'), QLatin1Char(' '));
        static const QRegularExpression camel(QStringLiteral("([a-z0-9])([A-Z])"));
        s.replace(camel, QStringLiteral("\\1 \\2"));
        s = s.simplified();
        if (s.isEmpty())
            return s;
        // Lower case after the first word, except acronyms ("MCP", "LSP").
        QStringList parts = s.split(QLatin1Char(' '));
        for (qsizetype i = 1; i < parts.size(); ++i)
            if (parts[i].size() > 1 && parts[i].at(1).isLower())
                parts[i] = parts[i].toLower();
        parts[0][0] = parts[0][0].toUpper();
        return parts.join(QLatin1Char(' '));
    };
    if (name.startsWith(QLatin1String("mcp__skyrix__"))) {
        const QString own = name.mid(13);
        static const QHash<QString, QString> names{
            {"session_title", QT_TRANSLATE_NOOP("skyrix", "Title")},
            {"todo", QT_TRANSLATE_NOOP("skyrix", "To-do")},
            {"agent", QT_TRANSLATE_NOOP("skyrix", "Agent")},
            {"agent_control", QT_TRANSLATE_NOOP("skyrix", "Agent control")},
            {"lsp", QT_TRANSLATE_NOOP("skyrix", "Language server")},
            {"approve", QT_TRANSLATE_NOOP("skyrix", "Approval")},
            {"send_to_main", QT_TRANSLATE_NOOP("skyrix", "Message to the main agent")},
            {"send_to_side_chat", QT_TRANSLATE_NOOP("skyrix", "Message to the side chat")},
            {"browser_eval", QT_TRANSLATE_NOOP("skyrix", "Browser script")},
            {"browser_storage_set", QT_TRANSLATE_NOOP("skyrix", "Browser storage edit")}};
        const auto it = names.constFind(own);
        return QStringLiteral("Skyrix ") +
               (it != names.constEnd()
                    ? QCoreApplication::translate("skyrix", it->toUtf8().constData())
                    : words(own));
    }
    if (name.startsWith(QLatin1String("mcp__"))) { // mcp__server__tool → "server › tool"
        const QStringList parts = name.mid(5).split(QLatin1String("__"));
        if (parts.size() >= 2)
            return parts.first() + QStringLiteral(" › ") +
                   words(parts.mid(1).join(QLatin1Char('_'))).toLower();
        return name.mid(5);
    }
    return words(name);
}

ToolLabel toolLabel(const QString &nameIn)
{
    const QString name = ownName(nameIn);
    // Native tools whose own title already reads as a sentence ("Planned 3 steps",
    // "Loaded skill x"): no label in front of it.
    static const QStringList sentences{"todo",
                                       "skill",
                                       "mcp_add_server",
                                       "mcp_remove_server",
                                       "browser_snapshot",
                                       "browser_click",
                                       "browser_type",
                                       "browser_screenshot",
                                       "browser_scroll",
                                       "browser_hover",
                                       "browser_select",
                                       "browser_wait"};
    if (sentences.contains(name))
        return {};
    if (name.startsWith(QLatin1String("mcp__")))
        return {tr("Called"), tr("Calling"), false};
    const auto it = table().constFind(name.toLower());
    if (it == table().constEnd())
        return {name, name, false};
    return {tr(it->done), tr(it->live), it->code};
}

QString cliToolTarget(const QString &nameIn, const QJsonObject &input, const QString &projectRoot)
{
    const QString name = ownName(nameIn);
    const QString n = name.toLower();
    if (n == QLatin1String("todowrite") || n == QLatin1String("exitplanmode"))
        return {}; // the list / the plan shows on its own
    if (n == QLatin1String("toolsearch")) {
        // "select:WebSearch,WebFetch" → "WebSearch, WebFetch"; a keyword search as typed.
        QString q = input.value("query").toString().simplified();
        if (q.startsWith(QLatin1String("select:"), Qt::CaseInsensitive)) {
            QStringList names = q.mid(7).split(QLatin1Char(','), Qt::SkipEmptyParts);
            for (QString &n : names)
                n = toolDisplayName(n);
            q = names.join(QLatin1String(", "));
        }
        return q.left(120);
    }
    if (name.startsWith(QLatin1String("mcp__"))) // mcp__server__tool → "server › tool"
        return toolDisplayName(name);
    if (n == QLatin1String("task") || n == QLatin1String("agent")) {
        const QString d = input.value("description").toString().simplified();
        return (d.isEmpty() ? input.value("subagent_type").toString() : d).left(120);
    }
    if (n == QLatin1String("askuserquestion")) {
        const QJsonArray qs = input.value("questions").toArray();
        if (!qs.isEmpty())
            return qs.first().toObject().value("question").toString().simplified().left(120);
    }
    if (n == QLatin1String("skill"))
        return input.value("skill").toString(input.value("command").toString()).left(120);
    for (const char *key : {"file_path", "notebook_path", "command", "pattern", "url", "query",
                            "path", "description", "shell_id", "bash_id"}) {
        const QString target = input.value(QLatin1String(key)).toString().simplified();
        if (target.isEmpty())
            continue;
        const bool isPath = qstrcmp(key, "file_path") == 0 || qstrcmp(key, "notebook_path") == 0 ||
                            qstrcmp(key, "path") == 0;
        if (isPath && !projectRoot.isEmpty() && QDir::isAbsolutePath(target)) {
            const QString rel = QDir(projectRoot).relativeFilePath(QDir::cleanPath(target));
            if (!rel.startsWith(QLatin1String("..")) && !QDir::isAbsolutePath(rel))
                return (rel.isEmpty() ? QStringLiteral(".") : rel).left(120);
        }
        return target.left(120);
    }
    return {};
}

QString oneLineTitle(const QString &title, int max)
{
    QString line = title.simplified();
    if (line.size() > max) {
        line.truncate(max - 1);
        if (!line.isEmpty() && line.back().isHighSurrogate())
            line.chop(1);
        line = line.trimmed() + QChar(0x2026);
    }
    return line;
}

QString cliEditMeta(const QString &name, const QJsonObject &input)
{
    const QString n = name.toLower();
    int added = 0, removed = 0;
    auto count = [&](const QString &before, const QString &after) {
        for (const DiffHunk &h : diffHunks(before, after, 0)) {
            added += h.added;
            removed += h.removed;
        }
    };
    if (n == QLatin1String("edit")) {
        count(input.value("old_string").toString(), input.value("new_string").toString());
    } else if (n == QLatin1String("multiedit")) {
        for (const auto &e : input.value("edits").toArray())
            count(e.toObject().value("old_string").toString(),
                  e.toObject().value("new_string").toString());
    } else if (n == QLatin1String("write")) {
        count(QString(), input.value("content").toString());
    } else if (n == QLatin1String("apply_patch")) { // Codex: unified diffs of the files
        for (const QString &line : input.value("diff").toString().split(QLatin1Char('\n'))) {
            if (line.startsWith(QLatin1String("+++")) || line.startsWith(QLatin1String("---")))
                continue;
            if (line.startsWith(QLatin1Char('+')))
                ++added;
            else if (line.startsWith(QLatin1Char('-')))
                ++removed;
        }
    } else {
        return {};
    }
    return QStringLiteral("+%1 −%2").arg(added).arg(removed);
}

bool writeReplacedFile(const QString &tool, const QString &result)
{
    const QString n = tool.toLower();
    if (n != QLatin1String("write") && n != QLatin1String("write_file"))
        return false;
    // Skyrix's write_file ("Updated src/a.cpp." / "Created …"), in the language it ran in.
    const QString updated = QObject::tr("Updated %1.").section(QStringLiteral("%1"), 0, 0);
    if (result.startsWith(QLatin1String("Updated ")) ||
        (!updated.isEmpty() && result.startsWith(updated)))
        return true;
    // Claude Code: "The file … has been updated successfully." (new: "File created …").
    return result.contains(QLatin1String("has been updated"));
}

QString doneLabel(const QString &tool, const QString &result)
{
    return toolLabel(writeReplacedFile(tool, result) ? QStringLiteral("edit") : tool).done;
}

bool parseDiffMeta(const QString &meta, int *added, int *removed)
{
    static const QRegularExpression re(QStringLiteral("^\\+(\\d+) [\\x{2212}-](\\d+)$"));
    const auto m = re.match(meta.trimmed());
    if (!m.hasMatch())
        return false;
    *added = m.captured(1).toInt();
    *removed = m.captured(2).toInt();
    return true;
}

WorkSummary summarizeWork(const QList<WorkStep> &steps)
{
    // Kinds in the order they are said; files are counted once however often touched.
    enum Kind {
        ReadK,
        SearchK,
        EditK,
        WriteK,
        RunK,
        AgentK,
        WebK,
        FetchK,
        BrowserK,
        SkillK,
        OtherK,
        KindCount
    };
    QSet<QString> files[KindCount];
    int calls[KindCount] = {};
    int thoughts = 0;
    WorkSummary out;
    for (const WorkStep &s : steps) {
        if (s.tool.isEmpty()) {
            ++thoughts;
            continue;
        }
        if (s.failed)
            ++out.failed;
        int a = 0, r = 0;
        if (parseDiffMeta(s.meta, &a, &r)) {
            out.added += a;
            out.removed += r;
        }
        const QString n = ownName(s.tool).toLower();
        Kind k = OtherK;
        if (n == "read_file" || n == "read")
            k = ReadK;
        else if (n == "grep" || n == "glob" || n == "list_dir" || n == "ls")
            k = SearchK;
        else if (n == "edit_file" || n == "edit" || n == "multiedit" || n == "notebookedit" ||
                 n == "multi_edit" || n == "notebook_edit" || n == "apply_patch" ||
                 n == "lsp_rename")
            k = EditK;
        else if (n == "write_file" || n == "write")
            k = s.replaced ? EditK : WriteK;
        else if (n == "shell" || n == "bash" || n == "powershell")
            k = RunK;
        else if (n == "web_search" || n == "websearch")
            k = WebK;
        else if (n == "web_fetch" || n == "webfetch")
            k = FetchK;
        else if (n == "agent" || n == "task")
            k = AgentK;
        else if (n.startsWith("browser_"))
            k = BrowserK;
        else if (n == "skill")
            k = SkillK;
        else if (n == "toolsearch" || n == "todo" || n == "todowrite" || n == "shell_output" ||
                 n == "bashoutput")
            continue; // plumbing: not worth a word
        ++calls[k];
        if (!s.title.isEmpty())
            files[k].insert(s.title);
    }
    // A file the run created and then changed reads once, as written.
    if (!files[WriteK].isEmpty()) {
        const qsizetype before = files[EditK].size();
        files[EditK].subtract(files[WriteK]);
        if (files[EditK].isEmpty() && before > 0)
            calls[EditK] = 0;
    }
    auto distinct = [&](Kind k) { return files[k].isEmpty() ? calls[k] : int(files[k].size()); };
    // Most telling first; the rest folds into "and more" (the run opens below). Plural
    // forms come from the catalogues (%n).
    QStringList parts;
    if (calls[EditK])
        parts << tr("edited %n files", nullptr, distinct(EditK));
    if (calls[WriteK])
        parts << tr("wrote %n files", nullptr, distinct(WriteK));
    if (calls[RunK])
        parts << tr("ran %n commands", nullptr, calls[RunK]);
    if (calls[AgentK])
        parts << tr("delegated %n tasks", nullptr, calls[AgentK]);
    if (calls[ReadK])
        parts << tr("read %n files", nullptr, distinct(ReadK));
    if (calls[SearchK])
        parts << tr("searched the code %n times", nullptr, calls[SearchK]);
    if (calls[WebK])
        parts << tr("searched the web %n times", nullptr, calls[WebK]);
    if (calls[FetchK])
        parts << tr("fetched %n pages", nullptr, distinct(FetchK));
    if (calls[BrowserK])
        parts << tr("used the browser");
    if (calls[SkillK])
        parts << tr("loaded %n skills", nullptr, distinct(SkillK));
    if (calls[OtherK])
        parts << tr("used %n tools", nullptr, calls[OtherK]);
    constexpr int kShown = 3;
    const bool more = parts.size() > kShown;
    if (more)
        parts = parts.mid(0, kShown);
    if (parts.isEmpty())
        parts << (thoughts > 0 ? tr("thought") : tr("worked"));
    QString text = parts.join(QLatin1String(", "));
    if (more)
        text += tr(" and more");
    text[0] = text.at(0).toUpper();
    out.text = text;
    return out;
}

} // namespace skyrix
