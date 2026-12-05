#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QPair>
#include <QString>
#include <QUrl>

#include <functional>
#include <memory>

class QNetworkAccessManager;

namespace skyrix {

// Where a skill lives: a GitHub repository or a site that publishes skills at a well-known
// address (/.well-known/agent-skills/index.json, the older /.well-known/skills/index.json).
// Parsed from what the user pastes:
//   https://skills.sh/{owner}/{repo}/{skill}
//   https://skills.sh/site/{host}/{skill}       (a site's skill listed on skills.sh)
//   https://skills.sh/p/{pack}                  (a skills.sh pack)
//   https://{any other site}[/{path}] [--skill {skill}]
//   https://github.com/{owner}/{repo}[/tree|blob/{ref}/{path}]
//   https://raw.githubusercontent.com/{owner}/{repo}/{ref}/{path}/SKILL.md
//   npx skills add https://github.com/{owner}/{repo} --skill {skill}
//   {owner}/{repo} [--skill {skill}]
struct SkillSource {
    QString owner, repo;
    QString site;  // a well-known source instead of GitHub: "https://host[/path]"
    QString ref;   // branch/tag; empty = the repository's default branch
    QString path;  // folder of the skill in the repository (empty = search); for a site: the URL
                   // of the skill's folder when its files are listed one by one
    QString skill; // name to look for when the folder is not known
    QString error; // the link cannot be used
    QString url;   // what was pasted
    static SkillSource parse(const QString &text);
};

// A skill found for the preview: SKILL.md read, every file of its folder listed. The other
// files are downloaded when it is installed (fetch()).
struct SkillPackage {
    QString name, description, license;
    QString skillMd;                         // SKILL.md as published
    QList<QPair<QString, qint64>> listing;   // every file of the skill: relative path, size
    QList<QPair<QString, QByteArray>> files; // downloaded so far (SKILL.md after the preview)
    qint64 size = 0;                         // of all files
    SkillSource source;                      // with ref and path resolved
    QList<QPair<QString, QString>> choices;  // several skills in the repository: (name, path)
    QString error;
    bool ok() const { return error.isEmpty() && choices.isEmpty() && !skillMd.isEmpty(); }
    bool complete() const { return files.size() == listing.size(); }
};

class ISkillInstaller {
public:
    virtual ~ISkillInstaller() = default;
    // Asynchronous; `done` runs once on the caller's thread.
    virtual void preview(const QString &link, std::function<void(const SkillPackage &)> done) = 0;
    // Downloads the files of a previewed package that are not there yet, several at a time.
    // `progress(done, total)` after each file; `done` once with the package (error set on
    // failure).
    virtual void fetch(const SkillPackage &package, std::function<void(int, int)> progress,
                       std::function<void(const SkillPackage &)> done) = 0;
    // Writes the package to the skills folder (replacing a skill of the same name) on a
    // worker thread. `done(folder, error)` runs once on the caller's thread: the installed
    // folder, or empty with `error` set.
    virtual void install(const SkillPackage &package,
                         std::function<void(const QString &, const QString &)> done) = 0;
};

class SkillInstaller : public QObject, public ISkillInstaller {
    Q_OBJECT
public:
    SkillInstaller(QNetworkAccessManager *nam, QString skillsDir,
                   QUrl api = QUrl(QStringLiteral("https://api.github.com")),
                   QUrl raw = QUrl(QStringLiteral("https://raw.githubusercontent.com")),
                   QObject *parent = nullptr);

    void preview(const QString &link, std::function<void(const SkillPackage &)> done) override;
    void fetch(const SkillPackage &package, std::function<void(int, int)> progress,
               std::function<void(const SkillPackage &)> done) override;
    void install(const SkillPackage &package,
                 std::function<void(const QString &, const QString &)> done) override;
    // The file work of install(), blocking; safe on any thread.
    static QString writePackage(const QString &skillsDir, const SkillPackage &package,
                                QString *error);

    // A site's index.json: the skills it lists, in the old (files) or 0.2.0 (artifact) format.
    struct SiteSkill {
        QString name, description;
        QStringList files; // 0.1.0: every file of the skill, fetched from `folder`
        QString folder;
        QString type, url, digest; // 0.2.0: "skill-md" | "archive", its URL, "sha256:…"
    };
    // Parses index.json fetched from `indexUrl`; empty when it is not a valid index (sites
    // answer unknown paths with an HTML page).
    static QList<SiteSkill> parseSiteIndex(const QByteArray &json, const QUrl &indexUrl,
                                           const QString &wellKnownPath);

    // Generous: real skills ship component libraries and assets (thousands of files).
    static constexpr int kMaxFiles = 5000;
    static constexpr qint64 kMaxBytes = 100 * 1024 * 1024;
    static constexpr int kParallel = 8;
    // Folder name for a skill: its name when valid, else a cleaned-up version.
    static QString folderName(const QString &name);
    // The skills of a repository to offer (name, folder), from the folders that hold a SKILL.md:
    // one per name (the copy in skills/, .claude/skills/ or .agents/skills/ wins over packaged
    // copies elsewhere), the one named like the repository first, then by name.
    static QList<QPair<QString, QString>> choicesFor(const QStringList &skillDirs,
                                                     const QString &repo);

private:
    struct Job;
    void get(const QUrl &url,
             std::function<void(int status, const QByteArray &body, bool limited)> done);
    void fetchTree(const std::shared_ptr<Job> &job);
    void pickFolder(const std::shared_ptr<Job> &job);
    void matchByName(const std::shared_ptr<Job> &job, int index);
    void readSkillMd(const std::shared_ptr<Job> &job);
    void fetchSiteIndex(const std::shared_ptr<Job> &job, int candidate);
    void pickSiteSkill(const std::shared_ptr<Job> &job);
    void loadSiteArtifact(const std::shared_ptr<Job> &job, int entry);
    void siteSkillReady(const std::shared_ptr<Job> &job);
    void finish(const std::shared_ptr<Job> &job, const QString &error = {});

    QNetworkAccessManager *m_nam;
    QString m_dir;
    QUrl m_api, m_raw;
};

} // namespace skyrix
