#pragma once

#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>

#include <optional>

namespace skyrix {

// Agent Skills (agentskills.io): a folder with SKILL.md (YAML frontmatter `name` +
// `description`, Markdown instructions) and optional files (scripts/, references/,
// assets/). The model sees names and descriptions; it loads a skill when a task fits.

struct SkillDoc {
    QHash<QString, QString> meta; // frontmatter keys (nested maps as "parent.key")
    QString body;                 // Markdown after the frontmatter
    QString error;                // empty = ok
};
// Tolerant subset of YAML: `key: value`, quoted values, `>` / `|` blocks, nested maps,
// CRLF; unknown keys are kept.
SkillDoc parseSkillMd(const QString &text);
// 1–64 of a-z 0-9 '-', no leading/trailing/double hyphen.
bool validSkillName(const QString &name);

struct SkillInfo {
    QString name;
    QString description;
    QString dir;   // absolute folder of the skill
    QString scope; // "project" | "user" | "builtin"
    QString license;
    bool enabled = true;
    bool shadowed = false; // a skill of the same name with higher priority wins
    QString problem;       // why it is not offered to the agent (invalid frontmatter…)
    bool usable() const { return enabled && !shadowed && problem.isEmpty(); }
};

class ISkillCatalog {
public:
    virtual ~ISkillCatalog() = default;
    // Project skills (<project>/.skyrix/skills, <project>/.claude/skills), then the user's,
    // then built-ins; for one name the first wins and the others are marked shadowed.
    virtual QList<SkillInfo> skills(const QString &projectRoot) const = 0;
};

class SkillCatalog : public ISkillCatalog {
public:
    SkillCatalog(QString userDir, QString builtinDir);

    QList<SkillInfo> skills(const QString &projectRoot) const override;
    std::optional<SkillInfo> find(const QString &name, const QString &projectRoot) const;

    // Names switched off by the user (kept by the owner, e.g. in settings).
    void setDisabled(const QSet<QString> &names) { m_disabled = names; }
    QSet<QString> disabled() const { return m_disabled; }
    QString userDir() const { return m_userDir; }
    QString builtinDir() const { return m_builtinDir; }

    // System prompt section listing the usable skills (sorted; empty when none).
    QString promptSection(const QString &projectRoot) const;
    // What the `skill` tool returns: SKILL.md with its folder and files, or one file of
    // the skill (`file` relative to its folder). Empty + `error` when not possible.
    QString load(const QString &name, const QString &file, const QString &projectRoot,
                 QString *error) const;
    // Claude Code plugin with the usable skills (for `claude --plugin-dir`): writes
    // `<pluginDir>/.claude-plugin/plugin.json` and copies the skills to `<pluginDir>/skills`.
    // Skills of the project's own .claude/skills are left out (Claude Code reads them).
    // Returns false when nothing could be written. Rewrites the folder only when the skills
    // changed.
    bool writePlugin(const QString &projectRoot, const QString &pluginDir) const;
    // Copies Skyrix's skills into `skillsDir` (one folder per skill, each marked as Skyrix's):
    // folders Skyrix put there before are replaced, others are left alone. For CLIs that read
    // a skills folder (Gemini's ~/.gemini/skills, a Codex extra root).
    bool syncInto(const QString &projectRoot, const QString &skillsDir) const;
    // Files of a skill relative to its folder (for the UI and the tool), sorted.
    static QStringList filesOf(const QString &dir);
    // Names of the skills in these folders (each a folder with SKILL.md; the frontmatter
    // name, else the folder's): what another tool would find there.
    static QStringList namesIn(const QStringList &roots);
    // The names of Skyrix's own skills that are offered (usable, enabled) for a project.
    QStringList ownNames(const QString &projectRoot) const;
    // ~/.skyrix-code/skills
    static QString defaultUserDir();

private:
    void scan(const QString &root, const QString &scope, QList<SkillInfo> &out,
              const QString &only = {}) const;

    QString m_userDir;
    QString m_builtinDir;
    QSet<QString> m_disabled;
    // What each plugin folder last got (its skills' files, sizes and times): unchanged
    // skills are not copied again on every turn.
    mutable QHash<QString, QString> m_written;
};

} // namespace skyrix
