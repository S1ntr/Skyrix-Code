#include "core/SlashCommands.h"

#include "core/Plugins.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>

namespace skyrix {

namespace {

constexpr qint64 kMaxBytes = qint64(64) * 1024;

std::optional<SlashCommand> readCommand(const QString &path, const QString &scope)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return std::nullopt;
    QString text = QString::fromUtf8(f.read(kMaxBytes));
    text.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    SlashCommand c;
    c.name = QFileInfo(path).completeBaseName().toLower();
    c.path = path;
    c.scope = scope;
    if (text.startsWith(QLatin1String("---\n"))) {
        const qsizetype end = text.indexOf(QLatin1String("\n---"), 4);
        if (end > 0) {
            const QStringList lines = text.mid(4, end - 4).split(QLatin1Char('\n'));
            for (const QString &line : lines) {
                const qsizetype colon = line.indexOf(QLatin1Char(':'));
                if (colon <= 0)
                    continue;
                const QString key = line.left(colon).trimmed().toLower();
                QString value = line.mid(colon + 1).trimmed();
                if (value.size() >= 2 &&
                    (value.startsWith(QLatin1Char('"')) || value.startsWith(QLatin1Char('\''))) &&
                    value.back() == value.front())
                    value = value.mid(1, value.size() - 2);
                if (key == QLatin1String("description"))
                    c.description = value;
                else if (key == QLatin1String("argument-hint"))
                    c.argumentHint = value;
            }
            const qsizetype bodyStart = text.indexOf(QLatin1Char('\n'), end + 1);
            text = bodyStart < 0 ? QString() : text.mid(bodyStart + 1);
        }
    }
    c.body = text.trimmed();
    if (c.body.isEmpty())
        return std::nullopt;
    if (c.description.isEmpty())
        c.description = c.body.section(QLatin1Char('\n'), 0, 0).left(80);
    return c;
}

void scan(const QString &dir, const QString &scope, QList<SlashCommand> &out)
{
    if (dir.isEmpty())
        return;
    static const QRegularExpression valid(QStringLiteral("^[a-z0-9][a-z0-9_-]*$"));
    const QFileInfoList files =
        QDir(dir).entryInfoList({QStringLiteral("*.md")}, QDir::Files, QDir::Name);
    for (const QFileInfo &fi : files) {
        const QString name = fi.completeBaseName().toLower();
        if (!valid.match(name).hasMatch() ||
            std::any_of(out.cbegin(), out.cend(),
                        [&name](const SlashCommand &c) { return c.name == name; }))
            continue;
        if (auto c = readCommand(fi.filePath(), scope))
            out.append(*c);
    }
}

} // namespace

QList<SlashCommand> slashCommands(const QString &projectRoot, const QString &userDir)
{
    QList<SlashCommand> out;
    if (!projectRoot.isEmpty()) {
        const QDir root(projectRoot);
        scan(root.filePath(QStringLiteral(".skyrix/commands")), QStringLiteral("project"), out);
        scan(root.filePath(QStringLiteral(".claude/commands")), QStringLiteral("project"), out);
    }
    scan(userDir, QStringLiteral("user"), out);
    // Commands of enabled plugins, named "<plugin>:<command>" like in Claude Code.
    for (const Plugin &p : enabledPlugins())
        for (const PluginCommand &pc : p.commands) {
            SlashCommand c;
            if (!pc.path.isEmpty()) {
                const auto read = readCommand(pc.path, QStringLiteral("plugin"));
                if (!read)
                    continue;
                c = *read;
            } else {
                c.body = pc.content;
                c.scope = QStringLiteral("plugin");
            }
            c.name = pc.name;
            if (!pc.description.isEmpty())
                c.description = pc.description;
            if (!pc.argumentHint.isEmpty())
                c.argumentHint = pc.argumentHint;
            c.body = expandPluginVars(c.body, p, projectRoot);
            out.append(c);
        }
    std::sort(out.begin(), out.end(),
              [](const SlashCommand &a, const SlashCommand &b) { return a.name < b.name; });
    return out;
}

std::optional<SlashCommand> findSlashCommand(const QString &name, const QString &projectRoot,
                                             const QString &userDir)
{
    const QString n = name.toLower();
    for (const SlashCommand &c : slashCommands(projectRoot, userDir))
        if (c.name == n)
            return c;
    return std::nullopt;
}

QString expandSlashCommand(const SlashCommand &command, const QString &args)
{
    const QString a = args.trimmed();
    QString out = command.body;
    bool placed = out.contains(QLatin1String("$ARGUMENTS"));
    out.replace(QLatin1String("$ARGUMENTS"), a);
    const QStringList words =
        a.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    for (int i = 9; i >= 1; --i) {
        const QString key = QLatin1Char('$') + QString::number(i);
        if (!out.contains(key))
            continue;
        placed = true;
        out.replace(key, words.value(i - 1));
    }
    if (!placed && !a.isEmpty())
        out += QStringLiteral("\n\n") + a;
    return out;
}

} // namespace skyrix
