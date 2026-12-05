#include "core/AgentDefs.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include "core/Skills.h"

namespace skyrix {

namespace {

constexpr qint64 kMaxFile = 256 * 1024;

QString tr(const char *s) { return QCoreApplication::translate("AgentDefs", s); }

QList<AgentDef> builtIns()
{
    AgentDef general;
    general.name = QStringLiteral("general-purpose");
    general.description = QStringLiteral(
        "For a self-contained task with several steps: researching a question across the "
        "code, or making a change and checking it. Has all tools.");
    general.prompt = QStringLiteral(
        "You take one task from the main agent and carry it out on your own. Search broadly "
        "when you do not know where something is, read before you change anything, and verify "
        "what you claim.");
    general.scope = QStringLiteral("builtin");

    AgentDef explore;
    explore.name = QStringLiteral("explore");
    explore.description = QStringLiteral(
        "Read-only and quick: finds files, definitions and usages and answers questions about "
        "the code. Changes nothing.");
    explore.tools = {QStringLiteral("read_file"), QStringLiteral("list_dir"),
                     QStringLiteral("glob"), QStringLiteral("grep")};
    explore.prompt = QStringLiteral(
        "You explore the codebase for the main agent and change nothing. Locate what was "
        "asked with glob and grep, read the relevant parts, and answer with file paths and "
        "line numbers.");
    explore.scope = QStringLiteral("builtin");
    return {general, explore};
}

QList<AgentDef> fromDir(const QString &dir, const QString &scope)
{
    QList<AgentDef> out;
    if (dir.isEmpty())
        return out;
    const QFileInfoList files =
        QDir(dir).entryInfoList({QStringLiteral("*.md")}, QDir::Files, QDir::Name);
    for (const QFileInfo &fi : files) {
        QFile f(fi.absoluteFilePath());
        if (!f.open(QIODevice::ReadOnly))
            continue;
        if (auto def = parseAgentFile(QString::fromUtf8(f.read(kMaxFile)), fi.completeBaseName())) {
            def->path = fi.absoluteFilePath();
            def->scope = scope;
            out.append(*def);
        }
    }
    return out;
}

} // namespace

std::optional<AgentDef> parseAgentFile(const QString &text, const QString &fileName)
{
    const SkillDoc doc = parseSkillMd(text);
    if (!doc.error.isEmpty())
        return std::nullopt;
    AgentDef d;
    d.name = doc.meta.value(QStringLiteral("name"), fileName).trimmed().toLower();
    d.description = doc.meta.value(QStringLiteral("description")).simplified();
    static const QRegularExpression valid(QStringLiteral("^[a-z0-9][a-z0-9_-]{0,63}$"));
    if (!valid.match(d.name).hasMatch() || d.description.isEmpty())
        return std::nullopt;
    // "Read, Grep" or "[Read, Grep]"; "*" means all.
    QString tools = doc.meta.value(QStringLiteral("tools")).trimmed();
    if (tools.startsWith(QLatin1Char('[')) && tools.endsWith(QLatin1Char(']')))
        tools = tools.mid(1, tools.size() - 2);
    for (QString t : tools.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        t = t.trimmed().remove(QLatin1Char('"')).remove(QLatin1Char('\''));
        if (t == QLatin1String("*")) {
            d.tools.clear();
            break;
        }
        if (!t.isEmpty())
            d.tools.append(t);
    }
    d.model = doc.meta.value(QStringLiteral("model")).trimmed();
    if (d.model.compare(QLatin1String("inherit"), Qt::CaseInsensitive) == 0)
        d.model.clear();
    d.prompt = doc.body.trimmed();
    return d;
}

QList<AgentDef> agentDefinitions(const QString &projectRoot, const QString &userDir)
{
    QList<AgentDef> all;
    if (!projectRoot.isEmpty()) {
        all += fromDir(QDir(projectRoot).filePath(QStringLiteral(".skyrix/agents")),
                       QStringLiteral("project"));
        all += fromDir(QDir(projectRoot).filePath(QStringLiteral(".claude/agents")),
                       QStringLiteral("project"));
    }
    all += fromDir(userDir, QStringLiteral("user"));
    all += builtIns();
    QList<AgentDef> out;
    QSet<QString> seen;
    for (const AgentDef &d : all)
        if (!seen.contains(d.name)) {
            seen.insert(d.name);
            out.append(d);
        }
    return out;
}

std::optional<AgentDef> findAgent(const QString &name, const QString &projectRoot,
                                  const QString &userDir)
{
    const QString n = name.trimmed().toLower();
    for (const AgentDef &d : agentDefinitions(projectRoot, userDir))
        if (d.name == n)
            return d;
    return std::nullopt;
}

QStringList nativeToolNames(const QStringList &tools)
{
    static const QHash<QString, QStringList> map{
        {"read", {"read_file"}},
        {"write", {"write_file"}},
        {"edit", {"edit_file"}},
        {"multiedit", {"edit_file"}},
        {"notebookedit", {"edit_file"}},
        {"glob", {"glob"}},
        {"grep", {"grep"}},
        {"ls", {"list_dir"}},
        {"bash", {"shell", "shell_output", "shell_kill"}},
        {"shell", {"shell", "shell_output", "shell_kill"}},
        {"webfetch", {"web_fetch"}},
        {"websearch", {"web_search"}},
        {"skill", {"skill"}},
    };
    QStringList out;
    for (const QString &t : tools) {
        const QStringList mapped = map.value(t.toLower(), {t});
        for (const QString &m : mapped)
            if (!out.contains(m))
                out.append(m);
    }
    return out;
}

QByteArray claudeAgentsJson(const QList<AgentDef> &agents)
{
    static const QStringList aliases{"sonnet", "opus", "haiku", "fable", "inherit"};
    QJsonObject out;
    for (const AgentDef &d : agents) {
        if (d.scope == QLatin1String("builtin") ||
            QDir::fromNativeSeparators(d.path).contains(QLatin1String("/.claude/agents/")))
            continue; // Claude Code has its own (and reads .claude/agents itself)
        QJsonObject a{{"description", d.description}, {"prompt", d.prompt}};
        // Its tool names only when they are Claude Code's (capitalised: Read, Bash, …).
        bool claudeNames = !d.tools.isEmpty();
        for (const QString &t : d.tools)
            claudeNames = claudeNames && !t.isEmpty() && t.at(0).isUpper();
        if (claudeNames)
            a.insert("tools", QJsonArray::fromStringList(d.tools));
        if (aliases.contains(d.model.toLower()))
            a.insert("model", d.model.toLower());
        out.insert(d.name, a);
    }
    return out.isEmpty() ? QByteArray() : QJsonDocument(out).toJson(QJsonDocument::Compact);
}

QString agentsPromptSection(const QList<AgentDef> &agents)
{
    if (agents.isEmpty())
        return {};
    QString s = tr("# Subagents\n"
                   "Delegate a self-contained task with the `agent` tool when it would fill "
                   "your context with searching, or when several independent tasks can run at "
                   "once (call `agent` several times in one response: they run in parallel). "
                   "A subagent starts without this conversation: give it everything it needs in "
                   "`prompt`. Only its final report comes back to you; the user does not see it "
                   "unless you pass it on. Available agents:\n");
    for (const AgentDef &d : agents)
        s += QStringLiteral("- %1: %2\n").arg(d.name, d.description);
    return s;
}

} // namespace skyrix
