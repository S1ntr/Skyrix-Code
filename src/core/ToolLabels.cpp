#include "core/ToolLabels.h"

#include <QCoreApplication>
#include <QHash>
#include <QJsonArray>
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

} // namespace skyrix
