#include "core/ToolLabels.h"

#include "core/TextDiff.h"

#include <QCoreApplication>
#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include <initializer_list>

namespace skyrix {

namespace {
QString tr(const char *s) { return QCoreApplication::translate("ToolLabels", s); }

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
        add({"read_file", "read"}, {"Read", "Reading", false});
        add({"write_file", "write"}, {"Wrote", "Writing", false});
        add({"edit_file", "edit", "multiedit", "notebookedit"}, {"Edited", "Editing", false});
        add({"list_dir", "ls"}, {"Listed", "Listing", false});
        add({"glob"}, {"Found files", "Finding files", true});
        add({"grep"}, {"Searched", "Searching", true});
        add({"shell", "bash", "powershell"}, {"Ran", "Running", true});
        add({"shell_output", "bashoutput"}, {"Checked output", "Checking output", false});
        add({"shell_kill", "killshell", "killbash"}, {"Stopped", "Stopping", false});
        add({"web_fetch", "webfetch"}, {"Fetched", "Fetching", false});
        add({"web_search", "websearch"}, {"Searched the web", "Searching the web", false});
        add({"browser_open"}, {"Opened", "Opening", false});
        add({"browser_snapshot"}, {"Read the page", "Reading the page", false});
        add({"browser_click"}, {"Clicked", "Clicking", false});
        add({"browser_type"}, {"Typed", "Typing", false});
        add({"browser_eval"}, {"Ran in the page", "Running in the page", true});
        add({"skill"}, {"Loaded skill", "Loading skill", false});
        add({"todo", "todowrite"}, {"Updated to-dos", "Updating to-dos", false});
        add({"ask_user", "askuserquestion"}, {"Asked", "Asking", false});
        add({"submit_plan", "exitplanmode"}, {"Proposed a plan", "Proposing a plan", false});
        add({"send_to_side_chat"}, {"Wrote to the side chat", "Writing to the side chat", false});
        add({"send_to_main"}, {"Wrote to the main agent", "Writing to the main agent", false});
        add({"toolsearch"}, {"Loaded tools", "Loading tools", false});
        add({"task", "agent"}, {"Delegated", "Delegating", false});
        add({"agent_control"}, {"Managed agents", "Managing agents", false});
        add({"git_status"}, {"Checked git status", "Checking git status", false});
        add({"git_diff"}, {"Viewed the diff", "Viewing the diff", false});
        add({"git_log"}, {"Read the history", "Reading the history", false});
        add({"git_commit"}, {"Committed", "Committing", false});
        add({"git_branch"}, {"Git", "Git", true});
        add({"github_pr"}, {"Pull request", "Pull request", false});
        add({"mcp_servers", "mcp_resources"}, {"Listed", "Listing", false});
        add({"mcp_read_resource"}, {"Read resource", "Reading resource", false});
        return h;
    }();
    return t;
}
} // namespace

ToolLabel toolLabel(const QString &name)
{
    // Native tools whose own title already reads as a sentence ("Planned 3 steps",
    // "Loaded skill x"): no label in front of it.
    static const QStringList sentences{
        "todo",          "skill",       "mcp_add_server", "mcp_remove_server", "browser_snapshot",
        "browser_click", "browser_type"};
    if (sentences.contains(name))
        return {};
    if (name.startsWith(QLatin1String("mcp__")))
        return {tr("Called"), tr("Calling"), false};
    const auto it = table().constFind(name.toLower());
    if (it == table().constEnd())
        return {name, name, false};
    return {tr(it->done), tr(it->live), it->code};
}

QString cliToolTarget(const QString &name, const QJsonObject &input)
{
    const QString n = name.toLower();
    if (n == QLatin1String("todowrite") || n == QLatin1String("exitplanmode"))
        return {}; // the list / the plan shows on its own
    if (n == QLatin1String("toolsearch")) {
        // "select:WebSearch,WebFetch" → "WebSearch, WebFetch"; a keyword search as typed.
        QString q = input.value("query").toString().simplified();
        if (q.startsWith(QLatin1String("select:"), Qt::CaseInsensitive))
            q = q.mid(7).split(QLatin1Char(','), Qt::SkipEmptyParts).join(QLatin1String(", "));
        return q.left(120);
    }
    if (name.startsWith(QLatin1String("mcp__"))) { // mcp__server__tool → "server › tool"
        const QStringList parts = name.mid(5).split(QLatin1String("__"));
        return parts.size() >= 2
                   ? parts.first() + QStringLiteral(" › ") + parts.mid(1).join(QLatin1String("__"))
                   : name.mid(5);
    }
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
        if (!target.isEmpty())
            return target.left(120);
    }
    return {};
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
    } else {
        return {};
    }
    return QStringLiteral("+%1 −%2").arg(added).arg(removed);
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
        const QString n = s.tool.toLower();
        Kind k = OtherK;
        if (n == "read_file" || n == "read")
            k = ReadK;
        else if (n == "grep" || n == "glob" || n == "list_dir" || n == "ls")
            k = SearchK;
        else if (n == "edit_file" || n == "edit" || n == "multiedit" || n == "notebookedit")
            k = EditK;
        else if (n == "write_file" || n == "write")
            k = WriteK;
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
    auto distinct = [&](Kind k) { return files[k].isEmpty() ? calls[k] : int(files[k].size()); };
    auto counted = [](int n, const char *one, const char *many) {
        return n == 1 ? tr(one) : tr(many).arg(n);
    };
    // Most telling first; the rest folds into "and more" (the run opens below).
    QStringList parts;
    if (calls[EditK])
        parts << counted(distinct(EditK), "edited 1 file", "edited %1 files");
    if (calls[WriteK])
        parts << counted(distinct(WriteK), "wrote 1 file", "wrote %1 files");
    if (calls[RunK])
        parts << counted(calls[RunK], "ran 1 command", "ran %1 commands");
    if (calls[AgentK])
        parts << counted(calls[AgentK], "delegated 1 task", "delegated %1 tasks");
    if (calls[ReadK])
        parts << counted(distinct(ReadK), "read 1 file", "read %1 files");
    if (calls[SearchK])
        parts << counted(calls[SearchK], "searched the code", "searched the code %1 times");
    if (calls[WebK])
        parts << counted(calls[WebK], "searched the web", "searched the web %1 times");
    if (calls[FetchK])
        parts << counted(distinct(FetchK), "fetched 1 page", "fetched %1 pages");
    if (calls[BrowserK])
        parts << tr("used the browser");
    if (calls[SkillK])
        parts << counted(distinct(SkillK), "loaded 1 skill", "loaded %1 skills");
    if (calls[OtherK])
        parts << counted(calls[OtherK], "used 1 tool", "used %1 tools");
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
