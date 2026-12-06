#include "core/Skills.h"

#include "core/Plugins.h"

#include "core/Tr.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>

namespace skyrix {

namespace {

QString tr(const char *s) { return trIn({"skyrix::SkillCatalog", "skyrix"}, s); }

QString unquote(QString v)
{
    v = v.trimmed();
    if (v.size() >= 2 && ((v.startsWith(QLatin1Char('"')) && v.endsWith(QLatin1Char('"'))) ||
                          (v.startsWith(QLatin1Char('\'')) && v.endsWith(QLatin1Char('\''))))) {
        const QChar q = v.front();
        v = v.mid(1, v.size() - 2);
        if (q == QLatin1Char('"'))
            v.replace(QStringLiteral("\\\""), QStringLiteral("\""))
                .replace(QStringLiteral("\\n"), QStringLiteral("\n"));
        else
            v.replace(QStringLiteral("''"), QStringLiteral("'"));
    } else {
        // An unquoted value ends at a comment.
        const qsizetype hash = v.indexOf(QStringLiteral(" #"));
        if (hash >= 0)
            v = v.left(hash).trimmed();
    }
    return v;
}

int indentOf(const QString &line)
{
    int n = 0;
    while (n < line.size() && (line.at(n) == QLatin1Char(' ') || line.at(n) == QLatin1Char('\t')))
        ++n;
    return n;
}

constexpr qint64 kMaxFile = 256 * 1024;
constexpr int kMaxPromptChars = 12000;

} // namespace

SkillDoc parseSkillMd(const QString &raw)
{
    SkillDoc doc;
    QString text = raw;
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    if (text.startsWith(QChar(0xFEFF)))
        text.remove(0, 1);
    QStringList lines = text.split(QLatin1Char('\n'));
    if (lines.isEmpty() || lines.first().trimmed() != QLatin1String("---")) {
        doc.error = tr("SKILL.md has no frontmatter (--- at the top).");
        doc.body = text;
        return doc;
    }
    qsizetype end = -1;
    for (qsizetype i = 1; i < lines.size(); ++i)
        if (lines[i].trimmed() == QLatin1String("---")) {
            end = i;
            break;
        }
    if (end < 0) {
        doc.error = tr("The frontmatter of SKILL.md is not closed (---).");
        return doc;
    }
    QString parent;
    for (qsizetype i = 1; i < end; ++i) {
        const QString line = lines[i];
        if (line.trimmed().isEmpty() || line.trimmed().startsWith(QLatin1Char('#')))
            continue;
        const int indent = indentOf(line);
        const QString t = line.trimmed();
        const qsizetype colon = t.indexOf(QLatin1Char(':'));
        if (colon <= 0)
            continue; // list items and other shapes are not needed
        const QString key = t.left(colon).trimmed();
        QString value = t.mid(colon + 1).trimmed();
        const QString fullKey =
            indent > 0 && !parent.isEmpty() ? parent + QLatin1Char('.') + key : key;
        if (indent == 0)
            parent.clear();
        if (value.isEmpty()) {
            // A nested map follows (metadata:), or an empty value.
            if (indent == 0)
                parent = key;
            doc.meta.insert(fullKey, QString());
            continue;
        }
        if (value.startsWith(QLatin1Char('>')) || value.startsWith(QLatin1Char('|'))) {
            const bool folded = value.startsWith(QLatin1Char('>'));
            QStringList block;
            qsizetype j = i + 1;
            for (; j < end; ++j) {
                if (!lines[j].trimmed().isEmpty() && indentOf(lines[j]) <= indent)
                    break;
                block << lines[j].trimmed();
            }
            while (!block.isEmpty() && block.last().isEmpty())
                block.removeLast();
            value =
                folded ? block.join(QLatin1Char(' ')).simplified() : block.join(QLatin1Char('\n'));
            i = j - 1;
        } else {
            value = unquote(value);
        }
        doc.meta.insert(fullKey, value);
    }
    doc.body = lines.mid(end + 1).join(QLatin1Char('\n')).trimmed();
    if (doc.meta.value(QStringLiteral("name")).isEmpty())
        doc.error = tr("SKILL.md has no name.");
    else if (doc.meta.value(QStringLiteral("description")).isEmpty())
        doc.error = tr("SKILL.md has no description.");
    return doc;
}

bool validSkillName(const QString &name)
{
    static const QRegularExpression re(QStringLiteral("^[a-z0-9]+(-[a-z0-9]+)*$"));
    return name.size() >= 1 && name.size() <= 64 && re.match(name).hasMatch();
}

SkillCatalog::SkillCatalog(QString userDir, QString builtinDir)
    : m_userDir(std::move(userDir)), m_builtinDir(std::move(builtinDir))
{
}

QString SkillCatalog::defaultUserDir()
{
    return QDir::homePath() + QStringLiteral("/.skyrix-code/skills");
}

void SkillCatalog::scan(const QString &root, const QString &scope, QList<SkillInfo> &out,
                        const QString &only) const
{
    if (root.isEmpty())
        return;
    const QDir dir(root);
    for (const QFileInfo &fi : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (!only.isEmpty() && fi.fileName() != only)
            continue;
        const QString md = fi.absoluteFilePath() + QStringLiteral("/SKILL.md");
        QFile f(md);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const SkillDoc doc = parseSkillMd(QString::fromUtf8(f.read(kMaxFile)));
        SkillInfo s;
        s.dir = QDir::cleanPath(fi.absoluteFilePath());
        s.scope = scope;
        s.name = doc.meta.value(QStringLiteral("name"), fi.fileName()).trimmed();
        s.description = doc.meta.value(QStringLiteral("description")).simplified();
        s.license = doc.meta.value(QStringLiteral("license"));
        s.problem = doc.error;
        // Folder and name disagree: still offered (many published skills do this),
        // the name in the frontmatter is what the agent uses.
        if (s.problem.isEmpty() && s.description.size() > 1024)
            s.description = s.description.left(1024);
        s.enabled = !m_disabled.contains(s.name);
        out << s;
    }
}

QList<SkillInfo> SkillCatalog::skills(const QString &projectRoot) const
{
    QList<SkillInfo> out;
    if (!projectRoot.isEmpty()) {
        // Only Skyrix's own skills (the user's rule): never other tools' folders.
        scan(projectRoot + QStringLiteral("/.skyrix/skills"), QStringLiteral("project"), out);
    }
    scan(m_userDir, QStringLiteral("user"), out);
    // Skills of enabled plugins (a skill root may also be one skill itself).
    for (const Plugin &p : enabledPlugins())
        for (const QString &root : p.skillRoots) {
            if (QFileInfo::exists(root + QStringLiteral("/SKILL.md")))
                scan(QFileInfo(root).absolutePath(), QStringLiteral("plugin"), out,
                     QFileInfo(root).fileName());
            else
                scan(root, QStringLiteral("plugin"), out);
        }
    scan(m_builtinDir, QStringLiteral("builtin"), out);
    QSet<QString> seen;
    for (SkillInfo &s : out) {
        if (seen.contains(s.name))
            s.shadowed = true;
        seen.insert(s.name);
    }
    return out;
}

std::optional<SkillInfo> SkillCatalog::find(const QString &name, const QString &projectRoot) const
{
    for (const SkillInfo &s : skills(projectRoot))
        if (!s.shadowed && s.name.compare(name.trimmed(), Qt::CaseInsensitive) == 0)
            return s;
    return std::nullopt;
}

bool SkillCatalog::writePlugin(const QString &projectRoot, const QString &pluginDir) const
{
    QDir root(pluginDir);
    const QString claudeOwn =
        projectRoot.isEmpty() ? QString()
                              : QDir::cleanPath(projectRoot + QStringLiteral("/.claude/skills"));
    // The skills that go in, with every file's size and time: nothing changed, nothing to do.
    QList<std::pair<SkillInfo, QStringList>> chosen;
    QString signature;
    for (const SkillInfo &s : skills(projectRoot)) {
        // The project's .claude skills and plugins' skills reach Claude Code on their own
        // (it reads the project; plugins go to it with --plugin-dir).
        if (!s.usable() || s.scope == QLatin1String("plugin") ||
            (!claudeOwn.isEmpty() && QFileInfo(s.dir).absolutePath() == claudeOwn))
            continue;
        QStringList files = filesOf(s.dir);
        files.removeAll(QStringLiteral(".skyrix-source.json"));
        signature += s.dir + QLatin1Char('|');
        for (const QString &rel : std::as_const(files)) {
            const QFileInfo fi(s.dir + QLatin1Char('/') + rel);
            signature += rel + QLatin1Char(':') + QString::number(fi.size()) + QLatin1Char(':') +
                         QString::number(fi.lastModified().toMSecsSinceEpoch()) + QLatin1Char(';');
        }
        signature += QLatin1Char('\n');
        chosen.append({s, files});
    }
    if (m_written.value(pluginDir) == signature &&
        QFileInfo::exists(root.filePath(QStringLiteral(".claude-plugin/plugin.json"))))
        return true;
    if (!root.mkpath(QStringLiteral(".claude-plugin")))
        return false;
    QFile manifest(root.filePath(QStringLiteral(".claude-plugin/plugin.json")));
    if (!manifest.open(QIODevice::WriteOnly))
        return false;
    manifest.write(
        "{\n  \"name\": \"skyrix\",\n  \"description\": \"Skills from Skyrix Code\"\n}\n");
    manifest.close();
    QDir(root.filePath(QStringLiteral("skills"))).removeRecursively();
    root.mkpath(QStringLiteral("skills"));
    for (const auto &[s, files] : std::as_const(chosen)) {
        const QString target =
            root.filePath(QStringLiteral("skills/") + QFileInfo(s.dir).fileName());
        for (const QString &rel : files) {
            const QString to = target + QLatin1Char('/') + rel;
            QDir().mkpath(QFileInfo(to).absolutePath());
            QFile::copy(s.dir + QLatin1Char('/') + rel, to);
        }
    }
    m_written.insert(pluginDir, signature);
    return true;
}

bool SkillCatalog::syncInto(const QString &projectRoot, const QString &skillsDir) const
{
    QDir root(skillsDir);
    if (!root.mkpath(QStringLiteral(".")))
        return false;
    static const QString marker = QStringLiteral(".skyrix-managed");
    for (const QString &d : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (QFileInfo::exists(root.filePath(d + QLatin1Char('/') + marker)))
            QDir(root.filePath(d)).removeRecursively();
    for (const SkillInfo &s : skills(projectRoot)) {
        if (!s.usable() || s.scope == QLatin1String("plugin"))
            continue;
        const QString name = QFileInfo(s.dir).fileName();
        if (root.exists(name)) // the CLI's own skill of that name wins
            continue;
        const QString target = root.filePath(name);
        for (const QString &rel : filesOf(s.dir)) {
            if (rel == QLatin1String(".skyrix-source.json"))
                continue;
            const QString to = target + QLatin1Char('/') + rel;
            QDir().mkpath(QFileInfo(to).absolutePath());
            QFile::copy(s.dir + QLatin1Char('/') + rel, to);
        }
        QFile m(target + QLatin1Char('/') + marker);
        if (m.open(QIODevice::WriteOnly))
            m.write("Copied by Skyrix Code; replaced on the next turn.\n");
    }
    return true;
}

QStringList SkillCatalog::namesIn(const QStringList &roots)
{
    QStringList out;
    for (const QString &root : roots) {
        const QDir dir(root);
        for (const QString &d : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            QFile f(dir.filePath(d + QStringLiteral("/SKILL.md")));
            if (!f.open(QIODevice::ReadOnly))
                continue;
            QString name = d;
            // "name:" in the frontmatter, when there is one.
            const QString text = QString::fromUtf8(f.read(8192));
            if (text.startsWith(QLatin1String("---")))
                for (const QString &line : text.split(QLatin1Char('\n')).mid(1)) {
                    if (line.trimmed() == QLatin1String("---"))
                        break;
                    if (line.startsWith(QLatin1String("name:"))) {
                        const QString n = line.mid(5)
                                              .trimmed()
                                              .remove(QLatin1Char('"'))
                                              .remove(QLatin1Char('\''));
                        if (!n.isEmpty())
                            name = n;
                        break;
                    }
                }
            if (!out.contains(name))
                out << name;
        }
    }
    return out;
}

QStringList SkillCatalog::ownNames(const QString &projectRoot) const
{
    QStringList out;
    for (const SkillInfo &s : skills(projectRoot))
        if (s.usable() && !out.contains(s.name))
            out << s.name;
    return out;
}

QStringList SkillCatalog::filesOf(const QString &dir)
{
    QStringList out;
    QDirIterator it(dir, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    const QDir base(dir);
    while (it.hasNext() && out.size() < 500)
        out << base.relativeFilePath(it.next());
    std::sort(out.begin(), out.end());
    return out;
}

QString SkillCatalog::promptSection(const QString &projectRoot) const
{
    QList<SkillInfo> usable;
    for (const SkillInfo &s : skills(projectRoot))
        if (s.usable())
            usable << s;
    if (usable.isEmpty())
        return {};
    std::sort(usable.begin(), usable.end(),
              [](const SkillInfo &a, const SkillInfo &b) { return a.name < b.name; });
    QString list;
    for (const SkillInfo &s : usable) {
        const QString line = QStringLiteral("- %1: %2\n").arg(s.name, s.description);
        if (list.size() + line.size() > kMaxPromptChars)
            break;
        list += line;
    }
    return QStringLiteral(
               "# Skills\n"
               "Skills are folders of instructions and resources for specific kinds of work. "
               "Before starting a task, check whether one of these fits it; if one does, load it "
               "with the `skill` tool first and follow its instructions (load further files of "
               "the skill with the tool's `file` argument when the instructions refer to them). "
               "Do not load skills that do not fit the task.\n\n") +
           list;
}

QString SkillCatalog::load(const QString &name, const QString &file, const QString &projectRoot,
                           QString *error) const
{
    const auto skill = find(name, projectRoot);
    if (!skill) {
        if (error)
            *error = tr("There is no skill named “%1”.").arg(name);
        return {};
    }
    if (!skill->enabled) {
        if (error)
            *error = tr("The skill “%1” is switched off.").arg(name);
        return {};
    }
    const QDir dir(skill->dir);
    if (!file.trimmed().isEmpty()) {
        const QString abs = QDir::cleanPath(dir.absoluteFilePath(file.trimmed()));
        const QString canonDir = QFileInfo(skill->dir).canonicalFilePath();
        const QString canon = QFileInfo(abs).canonicalFilePath();
        if (canon.isEmpty() || !canon.startsWith(canonDir + QLatin1Char('/'))) {
            if (error)
                *error = tr("“%1” is not a file of the skill “%2”.").arg(file, name);
            return {};
        }
        QFile f(canon);
        if (!f.open(QIODevice::ReadOnly)) {
            if (error)
                *error = f.errorString();
            return {};
        }
        const QByteArray data = f.read(kMaxFile + 1);
        if (data.left(8000).contains('\0')) {
            if (error)
                *error = tr("“%1” is a binary file. Its path: %2").arg(file, canon);
            return {};
        }
        QString text = QString::fromUtf8(data.left(kMaxFile));
        if (data.size() > kMaxFile)
            text += tr("\n[cut at %1 KB]").arg(kMaxFile / 1024);
        return text;
    }
    QFile f(skill->dir + QStringLiteral("/SKILL.md"));
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.errorString();
        return {};
    }
    const QString md = QString::fromUtf8(f.read(kMaxFile));
    QStringList files = filesOf(skill->dir);
    files.removeAll(QStringLiteral("SKILL.md"));
    QString out = QStringLiteral("<skill name=\"%1\" folder=\"%2\">\n%3\n</skill>")
                      .arg(skill->name, QDir::toNativeSeparators(skill->dir), md.trimmed());
    if (!files.isEmpty())
        out +=
            QStringLiteral("\n\nFiles of this skill (paths relative to its folder; read one with "
                           "the `file` argument; scripts run from the folder):\n- ") +
            files.join(QStringLiteral("\n- "));
    return out;
}

} // namespace skyrix
