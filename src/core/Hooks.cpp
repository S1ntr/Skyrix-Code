#include "core/Hooks.h"

#include "core/Plugins.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

namespace skyrix {

namespace {

const QHash<QString, QString> &claudeNames()
{
    static const QHash<QString, QString> m{{"shell", "Bash"},
                                           {"shell_output", "BashOutput"},
                                           {"shell_kill", "KillShell"},
                                           {"read_file", "Read"},
                                           {"write_file", "Write"},
                                           {"edit_file", "Edit"},
                                           {"list_dir", "LS"},
                                           {"glob", "Glob"},
                                           {"grep", "Grep"},
                                           {"web_fetch", "WebFetch"},
                                           {"web_search", "WebSearch"},
                                           {"todo", "TodoWrite"},
                                           {"agent", "Task"},
                                           {"skill", "Skill"},
                                           {"ask_user", "AskUserQuestion"},
                                           {"submit_plan", "ExitPlanMode"}};
    return m;
}

QJsonObject readJson(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.read(1024 * 1024)).object();
}

} // namespace

QStringList hookEvents()
{
    return {QStringLiteral("PreToolUse"),       QStringLiteral("PostToolUse"),
            QStringLiteral("UserPromptSubmit"), QStringLiteral("Stop"),
            QStringLiteral("SessionStart"),     QStringLiteral("Notification")};
}

QList<HookCommand> parseHooks(const QJsonObject &settings, const QString &scope,
                              const QString &file)
{
    QList<HookCommand> out;
    const QJsonObject hooks = settings.value("hooks").toObject();
    for (const QString &event : hookEvents()) {
        for (const auto &groupValue : hooks.value(event).toArray()) {
            const QJsonObject group = groupValue.toObject();
            const QString matcher = group.value("matcher").toString().trimmed();
            for (const auto &hv : group.value("hooks").toArray()) {
                const QJsonObject h = hv.toObject();
                const QString type = h.value("type").toString(QStringLiteral("command"));
                const QString command = h.value("command").toString().trimmed();
                if (type != QLatin1String("command") || command.isEmpty())
                    continue;
                HookCommand c;
                c.event = event;
                c.matcher = matcher;
                c.command = command;
                c.timeoutSec = std::clamp(h.value("timeout").toInt(60), 1, 600);
                c.scope = scope;
                c.file = file;
                out.append(c);
            }
        }
    }
    return out;
}

QList<HookCommand> loadHooks(const QString &projectRoot, const QString &userSettingsFile)
{
    QList<HookCommand> out;
    if (!projectRoot.isEmpty()) {
        const QDir root(projectRoot);
        for (const char *rel :
             {".skyrix/settings.json", ".claude/settings.json", ".claude/settings.local.json"}) {
            const QString path = root.filePath(QLatin1String(rel));
            out += parseHooks(readJson(path), QStringLiteral("project"), path);
        }
    }
    if (!userSettingsFile.isEmpty())
        out += parseHooks(readJson(userSettingsFile), QStringLiteral("user"), userSettingsFile);
    // Hooks of enabled plugins (installed by the user: no approval, like the user's own).
    for (const Plugin &p : enabledPlugins()) {
        const QString file = QDir(p.dir).filePath(QStringLiteral("hooks/hooks.json"));
        for (HookCommand h :
             parseHooks(QJsonObject{{"hooks", p.hooks}}, QStringLiteral("plugin"), file)) {
            h.command = expandPluginVars(h.command, p, projectRoot);
            h.env.insert(QStringLiteral("CLAUDE_PLUGIN_ROOT"), QDir::toNativeSeparators(p.dir));
            h.env.insert(QStringLiteral("CLAUDE_PLUGIN_DATA"),
                         QDir::toNativeSeparators(p.dataDir()));
            out += h;
        }
    }
    return out;
}

QJsonObject hooksSettingsForCli(const QList<HookCommand> &hooks, const QString &projectRoot)
{
    // Claude Code reads the project's .claude settings itself: those would run twice.
    const QString claudeDir =
        projectRoot.isEmpty() ? QString() : QDir::cleanPath(QDir(projectRoot).filePath(".claude"));
    QJsonObject events;
    for (const HookCommand &h : hooks) {
        if (h.scope == QLatin1String("plugin"))
            continue; // plugins go to the CLI whole (--plugin-dir)
        if (!claudeDir.isEmpty() &&
            QDir::cleanPath(h.file).startsWith(claudeDir + QLatin1Char('/'), Qt::CaseInsensitive))
            continue;
        QJsonArray groups = events.value(h.event).toArray();
        const QJsonObject command{
            {"type", "command"}, {"command", h.command}, {"timeout", h.timeoutSec}};
        bool added = false;
        for (qsizetype i = 0; i < groups.size() && !added; ++i) {
            QJsonObject g = groups[i].toObject();
            if (g.value("matcher").toString() != h.matcher)
                continue;
            QJsonArray list = g.value("hooks").toArray();
            list.append(command);
            g.insert("hooks", list);
            groups[i] = g;
            added = true;
        }
        if (!added) {
            QJsonObject g{{"hooks", QJsonArray{command}}};
            if (!h.matcher.isEmpty())
                g.insert("matcher", h.matcher);
            groups.append(g);
        }
        events.insert(h.event, groups);
    }
    return events.isEmpty() ? QJsonObject() : QJsonObject{{"hooks", events}};
}

QString hooksFingerprint(const QList<HookCommand> &hooks)
{
    QCryptographicHash h(QCryptographicHash::Sha256);
    for (const HookCommand &c : hooks)
        if (c.scope == QLatin1String("project"))
            h.addData(QStringLiteral("%1\n%2\n%3\n%4\n")
                          .arg(c.event, c.matcher, c.command)
                          .arg(c.timeoutSec)
                          .toUtf8());
    return QString::fromLatin1(h.result().toHex().left(16));
}

bool hookMatches(const HookCommand &hook, const QString &event, const QString &toolName)
{
    if (hook.event != event)
        return false;
    const bool toolEvent =
        event == QLatin1String("PreToolUse") || event == QLatin1String("PostToolUse");
    if (!toolEvent || hook.matcher.isEmpty() || hook.matcher == QLatin1String("*"))
        return true;
    // Claude Code: the matcher is a regular expression over the tool's name ("Edit|Write").
    const QRegularExpression re(QStringLiteral("^(?:%1)$").arg(hook.matcher));
    if (!re.isValid())
        return hook.matcher == toolName;
    return re.match(toolName).hasMatch() || re.match(hookToolName(toolName)).hasMatch();
}

QString hookToolName(const QString &nativeName)
{
    return claudeNames().value(nativeName, nativeName);
}

QJsonObject hookToolInput(const QString &nativeName, const QJsonObject &input)
{
    QJsonObject out = input;
    if (input.contains("path") && !input.contains("file_path") &&
        (nativeName == QLatin1String("read_file") || nativeName == QLatin1String("write_file") ||
         nativeName == QLatin1String("edit_file")))
        out.insert("file_path", input.value("path"));
    return out;
}

HookOutcome interpretHook(const QString &event, int exitCode, const QByteArray &out,
                          const QByteArray &err, bool timedOut)
{
    HookOutcome o;
    const QString stderrText = QString::fromUtf8(err).trimmed();
    const QString stdoutText = QString::fromUtf8(out).trimmed();
    if (timedOut) {
        o.error = QStringLiteral("timed out");
        return o;
    }
    if (exitCode == 2) { // blocks; stderr goes to the model / the user
        o.block = true;
        o.decision = QStringLiteral("deny");
        o.reason = stderrText.isEmpty() ? QStringLiteral("Blocked by a hook.") : stderrText;
        return o;
    }
    if (exitCode != 0) {
        o.error = stderrText.isEmpty() ? QStringLiteral("exit %1").arg(exitCode) : stderrText;
        return o;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(out);
    if (!doc.isObject()) {
        // Plain text: context for the conversation where Claude Code adds it.
        if (event == QLatin1String("UserPromptSubmit") || event == QLatin1String("SessionStart"))
            o.context = stdoutText;
        return o;
    }
    const QJsonObject j = doc.object();
    if (j.contains("continue") && !j.value("continue").toBool(true)) {
        o.block = true;
        o.reason = j.value("stopReason").toString(QStringLiteral("Stopped by a hook."));
    }
    const QString decision = j.value("decision").toString();
    if (decision == QLatin1String("block")) {
        o.block = true;
        o.decision = QStringLiteral("deny");
        o.reason = j.value("reason").toString(QStringLiteral("Blocked by a hook."));
    } else if (decision == QLatin1String("approve")) {
        o.decision = QStringLiteral("allow");
    }
    const QJsonObject specific = j.value("hookSpecificOutput").toObject();
    if (const QString d = specific.value("permissionDecision").toString();
        d == QLatin1String("allow") || d == QLatin1String("deny") || d == QLatin1String("ask")) {
        o.decision = d;
        const QString why = specific.value("permissionDecisionReason").toString();
        if (!why.isEmpty())
            o.reason = why;
        if (d == QLatin1String("deny"))
            o.block = true;
    }
    const QString context = specific.value("additionalContext").toString();
    if (!context.isEmpty())
        o.context = context;
    return o;
}

HookOutcome combineHooks(const QList<HookOutcome> &outcomes)
{
    HookOutcome c;
    QStringList contexts, errors, reasons;
    for (const HookOutcome &o : outcomes) {
        if (!o.context.isEmpty())
            contexts << o.context;
        if (!o.error.isEmpty())
            errors << o.error;
        if (o.block) {
            c.block = true;
            reasons << o.reason;
        }
        if (o.decision == QLatin1String("deny"))
            c.decision = o.decision;
        else if (o.decision == QLatin1String("ask") && c.decision != QLatin1String("deny"))
            c.decision = o.decision;
        else if (o.decision == QLatin1String("allow") && c.decision.isEmpty())
            c.decision = o.decision;
        if (!c.block && !o.reason.isEmpty() && reasons.isEmpty())
            c.reason = o.reason;
    }
    if (c.block)
        c.reason = reasons.join(QLatin1Char('\n'));
    c.context = contexts.join(QStringLiteral("\n\n"));
    c.error = errors.join(QStringLiteral("; "));
    return c;
}

} // namespace skyrix
