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

// Where a skill lives on GitHub. Parsed from what the user pastes:
//   https://skills.sh/{owner}/{repo}/{skill}
//   https://github.com/{owner}/{repo}[/tree|blob/{ref}/{path}]
//   https://raw.githubusercontent.com/{owner}/{repo}/{ref}/{path}/SKILL.md
//   npx skills add https://github.com/{owner}/{repo} --skill {skill}
//   {owner}/{repo} [--skill {skill}]
struct SkillSource {
    QString owner, repo;
    QString ref;   // branch/tag; empty = the repository's default branch
    QString path;  // folder of the skill in the repository (empty = search)
    QString skill; // name to look for when the folder is not known
    QString error; // the link cannot be used
    QString url;   // what was pasted
    static SkillSource parse(const QString &text);
};

// A skill fetched for the preview, ready to install.
struct SkillPackage {
    QString name, description, license;
    QString skillMd;                         // SKILL.md as published
    QList<QPair<QString, QByteArray>> files; // relative path → content (SKILL.md included)
    qint64 size = 0;
    SkillSource source;                     // with ref and path resolved
    QList<QPair<QString, QString>> choices; // several skills in the repository: (name, path)
    QString error;
    bool ok() const { return error.isEmpty() && choices.isEmpty() && !files.isEmpty(); }
};

class ISkillInstaller {
public:
    virtual ~ISkillInstaller() = default;
    // Asynchronous; `done` runs once on the caller's thread.
    virtual void preview(const QString &link, std::function<void(const SkillPackage &)> done) = 0;
    // Writes the package to the skills folder (replacing a skill of the same name).
    // Returns the installed folder, or empty with `error` set.
    virtual QString install(const SkillPackage &package, QString *error) = 0;
};

class SkillInstaller : public QObject, public ISkillInstaller {
    Q_OBJECT
public:
    SkillInstaller(QNetworkAccessManager *nam, QString skillsDir,
                   QUrl api = QUrl(QStringLiteral("https://api.github.com")),
                   QUrl raw = QUrl(QStringLiteral("https://raw.githubusercontent.com")),
                   QObject *parent = nullptr);

    void preview(const QString &link, std::function<void(const SkillPackage &)> done) override;
    QString install(const SkillPackage &package, QString *error) override;

    static constexpr int kMaxFiles = 200;
    static constexpr qint64 kMaxBytes = 8 * 1024 * 1024;
    // Folder name for a skill: its name when valid, else a cleaned-up version.
    static QString folderName(const QString &name);

private:
    struct Job;
    void get(const QUrl &url,
             std::function<void(int status, const QByteArray &body, bool limited)> done);
    void fetchTree(const std::shared_ptr<Job> &job);
    void pickFolder(const std::shared_ptr<Job> &job);
    void matchByName(const std::shared_ptr<Job> &job, int index);
    void download(const std::shared_ptr<Job> &job, int index);
    void finish(const std::shared_ptr<Job> &job, const QString &error = {});

    QNetworkAccessManager *m_nam;
    QString m_dir;
    QUrl m_api, m_raw;
};

} // namespace skyrix
