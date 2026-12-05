#include "core/SkillInstaller.h"

#include "core/Tr.h"
#include <QSet>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPromise>
#include <QRegularExpression>
#include <QThreadPool>
#include <QUuid>

#include "core/Archive.h"
#include "core/Skills.h"

namespace skyrix {

namespace {

QString tr(const char *s)
{
    return trIn({"skyrix::SkillInstaller", "skyrix::SkillSource", "skyrix"}, s);
}

bool safePath(const QString &p)
{
    if (p.isEmpty() || p.startsWith(QLatin1Char('/')) || p.contains(QLatin1Char('\\')) ||
        p.contains(QLatin1Char(':')))
        return false;
    for (const QString &seg : p.split(QLatin1Char('/')))
        if (seg.isEmpty() || seg == QLatin1String("..") || seg == QLatin1String("."))
            return false;
    return true;
}

// Folders the official installer never looks into.
bool skipped(const QString &path)
{
    static const QStringList skip = {QStringLiteral("node_modules"), QStringLiteral(".git"),
                                     QStringLiteral("dist"), QStringLiteral("build"),
                                     QStringLiteral("__pycache__")};
    for (const QString &seg : path.split(QLatin1Char('/')))
        if (skip.contains(seg))
            return true;
    return false;
}

QString normalized(QString s)
{
    s = s.trimmed().toLower();
    static const QRegularExpression runs(QStringLiteral("[\\s_]+"));
    return s.replace(runs, QStringLiteral("-"));
}

} // namespace

// --- Link parsing --------------------------------------------------------------------

SkillSource SkillSource::parse(const QString &input)
{
    SkillSource s;
    QString text = input.trimmed();
    s.url = text;
    // A pasted install command: npx skills add <url> --skill <name>
    static const QRegularExpression skillFlag(QStringLiteral("--skill[= ]+(\\S+)"));
    if (const auto m = skillFlag.match(text); m.hasMatch()) {
        s.skill = m.captured(1);
        text.remove(m.capturedStart(), m.capturedLength());
    }
    static const QRegularExpression npx(QStringLiteral("^(npx\\s+)?skills\\s+add\\s+"));
    text.remove(npx);
    text = text.trimmed();
    if (text.contains(QLatin1Char(' ')))
        text = text.section(QLatin1Char(' '), 0, 0);
    if (text.isEmpty()) {
        s.error = tr("Paste a link to a skill.");
        return s;
    }
    if (!text.contains(QStringLiteral("://"))) {
        // owner/repo shorthand
        const QStringList parts = text.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (parts.size() == 2) {
            s.owner = parts[0];
            s.repo = parts[1];
            return s;
        }
        text = QStringLiteral("https://") + text;
    }
    const QUrl url(text);
    const QString host = url.host().toLower();
    QStringList p = url.path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (url.scheme() != QLatin1String("https") && url.scheme() != QLatin1String("http")) {
        s.error = tr("Use a link from skills.sh, GitHub or a site that publishes skills.");
        return s;
    }
    if (host == QLatin1String("skills.sh") || host == QLatin1String("www.skills.sh")) {
        // A site's skill: skills.sh/site/{host}/{skill} lives in that host's well-known index.
        if (!p.isEmpty() && p.first() == QLatin1String("site")) {
            if (p.size() < 2) {
                s.error = tr("Open a skill on skills.sh and paste the link of its page.");
                return s;
            }
            s.site = QStringLiteral("https://") + p[1];
            if (p.size() >= 3 && s.skill.isEmpty())
                s.skill = p[2];
            return s;
        }
        // A pack: its index sits under the pack's own path.
        if (p.size() >= 2 && p.first() == QLatin1String("p")) {
            s.site = QStringLiteral("https://skills.sh/p/") + p[1];
            return s;
        }
        if (p.size() < 3) {
            s.error = tr("Open a skill on skills.sh and paste the link of its page.");
            return s;
        }
        s.owner = p[0];
        s.repo = p[1];
        s.skill = p[2];
        return s;
    }
    if (host == QLatin1String("raw.githubusercontent.com")) {
        if (p.size() < 4) {
            s.error = tr("That raw GitHub link does not point to a file.");
            return s;
        }
        s.owner = p[0];
        s.repo = p[1];
        s.ref = p[2];
        p = p.mid(3);
        if (p.last().compare(QLatin1String("SKILL.md"), Qt::CaseInsensitive) == 0)
            p.removeLast();
        s.path = p.join(QLatin1Char('/'));
        return s;
    }
    if (host == QLatin1String("github.com") || host == QLatin1String("www.github.com")) {
        if (p.size() < 2) {
            s.error = tr("Paste the link of a repository or of a skill folder.");
            return s;
        }
        s.owner = p[0];
        s.repo = p[1];
        if (s.repo.endsWith(QLatin1String(".git")))
            s.repo.chop(4);
        if (p.size() >= 4 && (p[2] == QLatin1String("tree") || p[2] == QLatin1String("blob"))) {
            s.ref = p[3];
            QStringList rest = p.mid(4);
            if (!rest.isEmpty() &&
                rest.last().compare(QLatin1String("SKILL.md"), Qt::CaseInsensitive) == 0)
                rest.removeLast();
            s.path = rest.join(QLatin1Char('/'));
        }
        return s;
    }
    if (host == QLatin1String("gitlab.com") || host == QLatin1String("huggingface.co") ||
        host.isEmpty()) {
        s.error = tr("Use a link from skills.sh, GitHub or a site that publishes skills.");
        return s;
    }
    // Any other site: its well-known skills index (at the link's path, then at the root).
    QString base = url.scheme() + QStringLiteral("://") + url.authority() + url.path();
    while (base.endsWith(QLatin1Char('/')))
        base.chop(1);
    if (base.contains(QLatin1String("/.well-known/")))
        base = base.left(base.indexOf(QLatin1String("/.well-known/")));
    s.site = base;
    return s;
}

// --- Fetching ------------------------------------------------------------------------

struct SkillInstaller::Job {
    SkillPackage pkg;
    std::function<void(const SkillPackage &)> done;
    QStringList skillDirs;                     // folders with a SKILL.md
    QHash<QString, qint64> blobs;              // path → size
    QList<QPair<QString, qint64>> folderFiles; // files to download
    // A site: the index candidates tried in order, the skills of the first valid one.
    QList<QPair<QUrl, QString>> indexUrls; // (index.json, well-known path)
    QList<SiteSkill> siteSkills;
    bool finished = false;
};

SkillInstaller::SkillInstaller(QNetworkAccessManager *nam, QString skillsDir, QUrl api, QUrl raw,
                               QObject *parent)
    : QObject(parent), m_nam(nam), m_dir(std::move(skillsDir)), m_api(std::move(api)),
      m_raw(std::move(raw))
{
}

void SkillInstaller::get(const QUrl &url, std::function<void(int, const QByteArray &, bool)> done)
{
    QNetworkRequest req(url);
    // GitHub asks every client for a User-Agent; a generic one, nothing about the user.
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("SkyrixCode"));
    req.setRawHeader("Accept", "application/vnd.github+json, */*");
    req.setTransferTimeout(30000);
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [reply, done = std::move(done)] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool limited =
            (status == 403 || status == 429) && reply->rawHeader("x-ratelimit-remaining") == "0";
        done(status, reply->readAll(), limited);
    });
}

void SkillInstaller::finish(const std::shared_ptr<Job> &job, const QString &error)
{
    if (job->finished)
        return;
    job->finished = true;
    if (!error.isEmpty())
        job->pkg.error = error;
    job->done(job->pkg);
}

void SkillInstaller::preview(const QString &link, std::function<void(const SkillPackage &)> done)
{
    auto job = std::make_shared<Job>();
    job->done = std::move(done);
    job->pkg.source = SkillSource::parse(link);
    if (!job->pkg.source.error.isEmpty()) {
        finish(job, job->pkg.source.error);
        return;
    }
    SkillSource &src = job->pkg.source;
    if (!src.site.isEmpty()) {
        const QUrl site(src.site);
        const QString root = site.scheme() + QStringLiteral("://") + site.authority();
        for (const char *wk : {".well-known/agent-skills", ".well-known/skills"}) {
            const QString w = QString::fromLatin1(wk);
            job->indexUrls.append({QUrl(src.site + '/' + w + QStringLiteral("/index.json")), w});
            if (!site.path().isEmpty() && site.path() != QLatin1String("/"))
                job->indexUrls.append({QUrl(root + '/' + w + QStringLiteral("/index.json")), w});
        }
        fetchSiteIndex(job, 0);
        return;
    }
    if (!src.ref.isEmpty()) {
        fetchTree(job);
        return;
    }
    QUrl url = m_api;
    url.setPath(QStringLiteral("/repos/%1/%2").arg(src.owner, src.repo));
    get(url, [this, job](int status, const QByteArray &body, bool limited) {
        if (limited)
            return finish(job, tr("GitHub's limit for requests without an account was reached. Try "
                                  "again in an hour."));
        if (status == 404)
            return finish(job, tr("The repository %1/%2 does not exist or is private.")
                                   .arg(job->pkg.source.owner, job->pkg.source.repo));
        if (status != 200)
            return finish(job, tr("GitHub did not answer (HTTP %1).").arg(status));
        job->pkg.source.ref =
            QJsonDocument::fromJson(body).object().value("default_branch").toString();
        if (job->pkg.source.ref.isEmpty())
            return finish(job, tr("The repository has no default branch."));
        fetchTree(job);
    });
}

void SkillInstaller::fetchTree(const std::shared_ptr<Job> &job)
{
    const SkillSource &src = job->pkg.source;
    QUrl url = m_api;
    url.setPath(QStringLiteral("/repos/%1/%2/git/trees/%3").arg(src.owner, src.repo, src.ref));
    url.setQuery(QStringLiteral("recursive=1"));
    get(url, [this, job](int status, const QByteArray &body, bool limited) {
        if (limited)
            return finish(job, tr("GitHub's limit for requests without an account was reached. Try "
                                  "again in an hour."));
        if (status != 200)
            return finish(
                job, tr("The files of the repository could not be listed (HTTP %1).").arg(status));
        const QJsonArray tree = QJsonDocument::fromJson(body).object().value("tree").toArray();
        for (const auto &v : tree) {
            const QJsonObject e = v.toObject();
            // Only regular files: no submodules ("commit"), no symbolic links (120000).
            if (e.value("type").toString() != QLatin1String("blob") ||
                e.value("mode").toString() == QLatin1String("120000"))
                continue;
            const QString path = e.value("path").toString();
            if (!safePath(path))
                continue;
            job->blobs.insert(path, e.value("size").toInteger());
            if (QFileInfo(path).fileName() == QLatin1String("SKILL.md") && !skipped(path)) {
                const QString dir = path.contains(QLatin1Char('/'))
                                        ? path.section(QLatin1Char('/'), 0, -2)
                                        : QString();
                if (dir.count(QLatin1Char('/')) < 6)
                    job->skillDirs << dir;
            }
        }
        std::sort(job->skillDirs.begin(), job->skillDirs.end(),
                  [](const QString &a, const QString &b) {
                      const auto da = a.count(QLatin1Char('/')), db = b.count(QLatin1Char('/'));
                      return da != db ? da < db : a < b;
                  });
        pickFolder(job);
    });
}

void SkillInstaller::pickFolder(const std::shared_ptr<Job> &job)
{
    SkillSource &src = job->pkg.source;
    if (job->skillDirs.isEmpty())
        return finish(job, tr("There is no SKILL.md in this repository."));
    if (!src.path.isEmpty() || (job->skillDirs.size() == 1 && src.skill.isEmpty())) {
        if (src.path.isEmpty())
            src.path = job->skillDirs.first();
        if (!job->skillDirs.contains(src.path))
            return finish(job, tr("There is no SKILL.md in %1.")
                                   .arg(src.path.isEmpty() ? QStringLiteral("/") : src.path));
        return readSkillMd(job);
    }
    if (src.skill.isEmpty()) {
        // Several skills, none named: the user picks one (the same skill packaged twice is one).
        const auto choices = choicesFor(job->skillDirs, src.repo);
        if (choices.size() == 1) {
            src.path = choices.first().second;
            return readSkillMd(job);
        }
        job->pkg.choices = choices;
        return finish(job);
    }
    // By folder name first (the usual layout), then by the name inside SKILL.md.
    for (const QString &d : std::as_const(job->skillDirs))
        if (normalized(d.section(QLatin1Char('/'), -1)) == normalized(src.skill)) {
            src.path = d;
            return readSkillMd(job);
        }
    matchByName(job, 0);
}

void SkillInstaller::matchByName(const std::shared_ptr<Job> &job, int index)
{
    if (index >= job->skillDirs.size() || index >= 60)
        return finish(job,
                      tr("The repository has no skill named “%1”.").arg(job->pkg.source.skill));
    const SkillSource &src = job->pkg.source;
    const QString dir = job->skillDirs[index];
    QUrl url = m_raw;
    url.setPath(
        QStringLiteral("/%1/%2/%3/%4")
            .arg(src.owner, src.repo, src.ref,
                 dir.isEmpty() ? QStringLiteral("SKILL.md") : dir + QStringLiteral("/SKILL.md")));
    get(url, [this, job, index, dir](int status, const QByteArray &body, bool) {
        if (status == 200) {
            const SkillDoc doc = parseSkillMd(QString::fromUtf8(body));
            if (normalized(doc.meta.value(QStringLiteral("name"))) ==
                normalized(job->pkg.source.skill)) {
                job->pkg.source.path = dir;
                return readSkillMd(job);
            }
        }
        matchByName(job, index + 1);
    });
}

void SkillInstaller::readSkillMd(const std::shared_ptr<Job> &job)
{
    // Everything inside the skill's folder (a root skill: the files next to it).
    const SkillSource &src = job->pkg.source;
    const QString prefix = src.path.isEmpty() ? QString() : src.path + QLatin1Char('/');
    qint64 total = 0;
    QList<QPair<QString, qint64>> listing;
    for (auto it = job->blobs.cbegin(); it != job->blobs.cend(); ++it) {
        if (!it.key().startsWith(prefix))
            continue;
        const QString rel = it.key().mid(prefix.size());
        // A root skill takes only its own files, not every other folder of the repo.
        if (src.path.isEmpty() && rel.contains(QLatin1Char('/')) &&
            !rel.startsWith(QLatin1String("scripts/")) &&
            !rel.startsWith(QLatin1String("references/")) &&
            !rel.startsWith(QLatin1String("assets/")))
            continue;
        listing.append({rel, it.value()});
        total += it.value();
    }
    std::sort(listing.begin(), listing.end());
    if (listing.size() > kMaxFiles)
        return finish(job, tr("The skill has more than %1 files.").arg(kMaxFiles));
    if (total > kMaxBytes)
        return finish(job, tr("The skill is larger than %1 MB.").arg(kMaxBytes / (1024 * 1024)));
    job->pkg.listing = listing;
    job->pkg.size = total;
    // The preview needs only SKILL.md; the rest comes with Install.
    QUrl url = m_raw;
    url.setPath(QStringLiteral("/%1/%2/%3/%4")
                    .arg(src.owner, src.repo, src.ref, prefix + QStringLiteral("SKILL.md")));
    get(url, [this, job](int status, const QByteArray &body, bool) {
        if (status != 200)
            return finish(job, tr("SKILL.md could not be downloaded (HTTP %1).").arg(status));
        job->pkg.files.append({QStringLiteral("SKILL.md"), body});
        job->pkg.skillMd = QString::fromUtf8(body);
        const SkillDoc doc = parseSkillMd(job->pkg.skillMd);
        if (!doc.error.isEmpty())
            return finish(job, doc.error);
        job->pkg.name = doc.meta.value(QStringLiteral("name")).trimmed();
        job->pkg.description = doc.meta.value(QStringLiteral("description")).simplified();
        job->pkg.license = doc.meta.value(QStringLiteral("license"));
        finish(job);
    });
}

// --- Sites with a well-known skills index --------------------------------------------

namespace {
const char *const kDiscoverySchema = "https://schemas.agentskills.io/discovery/0.2.0/schema.json";
constexpr qint64 kMaxIndexBytes = 1024 * 1024;
constexpr qint64 kMaxArtifactBytes = 50 * 1024 * 1024;

bool validSiteName(const QString &n)
{
    static const QRegularExpression re(QStringLiteral("^[a-z0-9]+(?:-[a-z0-9]+)*$"));
    return n.size() <= 64 && re.match(n).hasMatch();
}
} // namespace

QList<SkillInstaller::SiteSkill> SkillInstaller::parseSiteIndex(const QByteArray &json,
                                                                const QUrl &indexUrl,
                                                                const QString &wellKnownPath)
{
    QList<SiteSkill> out;
    if (json.size() > kMaxIndexBytes)
        return out;
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    if (!root.value("skills").isArray())
        return out;
    const QJsonArray skills = root.value("skills").toArray();
    if (root.contains("$schema")) {
        // 0.2.0: one artifact per skill, checked against its digest. Other schemas may have
        // changed shape, so they are not read at all.
        if (root.value("$schema").toString() != QLatin1String(kDiscoverySchema))
            return out;
        static const QRegularExpression digest(QStringLiteral("^sha256:[a-f0-9]{64}$"));
        for (const auto &v : skills) {
            const QJsonObject e = v.toObject();
            SiteSkill s;
            s.name = e.value("name").toString();
            s.description = e.value("description").toString();
            s.type = e.value("type").toString();
            s.digest = e.value("digest").toString();
            const QString rel = e.value("url").toString();
            if (!validSiteName(s.name) || s.description.isEmpty() || s.description.size() > 1024 ||
                (s.type != QLatin1String("skill-md") && s.type != QLatin1String("archive")) ||
                rel.isEmpty() || !digest.match(s.digest).hasMatch())
                continue;
            const QUrl artifact = indexUrl.resolved(QUrl(rel));
            // https, or http only when the index itself came over http.
            if (!artifact.isValid() || !(artifact.scheme() == QLatin1String("https") ||
                                         (artifact.scheme() == QLatin1String("http") &&
                                          indexUrl.scheme() == QLatin1String("http"))))
                continue;
            s.url = artifact.toString();
            out.append(s);
        }
        return out;
    }
    // 0.1.0: every file listed; one bad entry makes the whole index unusable.
    QString base = indexUrl.toString();
    base.chop(int(qstrlen("/index.json")));
    if (!base.endsWith(QLatin1Char('/') + wellKnownPath))
        return {};
    for (const auto &v : skills) {
        const QJsonObject e = v.toObject();
        SiteSkill s;
        s.name = e.value("name").toString();
        s.description = e.value("description").toString();
        const QJsonArray files = e.value("files").toArray();
        if (!validSiteName(s.name) || s.description.isEmpty() || files.isEmpty())
            return {};
        bool hasSkillMd = false;
        for (const auto &f : files) {
            const QString path = f.toString();
            if (!safePath(path))
                return {};
            hasSkillMd =
                hasSkillMd || path.compare(QLatin1String("SKILL.md"), Qt::CaseInsensitive) == 0;
            s.files << path;
        }
        if (!hasSkillMd)
            return {};
        s.folder = base + QLatin1Char('/') + s.name;
        out.append(s);
    }
    return out;
}

void SkillInstaller::fetchSiteIndex(const std::shared_ptr<Job> &job, int candidate)
{
    if (candidate >= job->indexUrls.size())
        return finish(job,
                      tr("%1 does not publish skills (no /.well-known/agent-skills/index.json).")
                          .arg(QUrl(job->pkg.source.site).host()));
    const auto [url, wellKnown] = job->indexUrls[candidate];
    get(url, [this, job, candidate, url, wellKnown](int status, const QByteArray &body, bool) {
        if (status == 200) {
            const QList<SiteSkill> skills = parseSiteIndex(body, url, wellKnown);
            if (!skills.isEmpty()) {
                job->siteSkills = skills;
                return pickSiteSkill(job);
            }
        }
        fetchSiteIndex(job, candidate + 1);
    });
}

void SkillInstaller::pickSiteSkill(const std::shared_ptr<Job> &job)
{
    SkillSource &src = job->pkg.source;
    int pick = -1;
    if (!src.skill.isEmpty()) {
        for (int i = 0; i < job->siteSkills.size() && pick < 0; ++i)
            if (normalized(job->siteSkills[i].name) == normalized(src.skill))
                pick = i;
        if (pick < 0)
            return finish(job,
                          tr("%1 has no skill named “%2”.").arg(QUrl(src.site).host(), src.skill));
    } else if (job->siteSkills.size() == 1) {
        pick = 0;
    } else {
        // Several skills: the user picks one (the choice's "path" is the skill's name).
        for (const SiteSkill &s : std::as_const(job->siteSkills))
            job->pkg.choices.append({s.name, s.name});
        std::sort(job->pkg.choices.begin(), job->pkg.choices.end());
        return finish(job);
    }
    const SiteSkill &s = job->siteSkills[pick];
    src.skill = s.name;
    if (!s.url.isEmpty())
        return loadSiteArtifact(job, pick);

    // 0.1.0: the listing now, SKILL.md for the preview, the other files on Install.
    if (s.files.size() > kMaxFiles)
        return finish(job, tr("The skill has more than %1 files.").arg(kMaxFiles));
    src.path = s.folder;
    QString skillMdName;
    for (const QString &f : s.files) {
        const bool isSkillMd = f.compare(QLatin1String("SKILL.md"), Qt::CaseInsensitive) == 0;
        if (isSkillMd)
            skillMdName = f;
        job->pkg.listing.append({isSkillMd ? QStringLiteral("SKILL.md") : f, 0}); // sizes unknown
    }
    std::sort(job->pkg.listing.begin(), job->pkg.listing.end());
    get(QUrl(s.folder + QLatin1Char('/') + skillMdName),
        [this, job](int status, const QByteArray &body, bool) {
            if (status != 200)
                return finish(job, tr("SKILL.md could not be downloaded (HTTP %1).").arg(status));
            job->pkg.files.append({QStringLiteral("SKILL.md"), body});
            for (auto &l : job->pkg.listing)
                if (l.first == QLatin1String("SKILL.md"))
                    l.second = body.size();
            job->pkg.size = body.size();
            siteSkillReady(job);
        });
}

void SkillInstaller::loadSiteArtifact(const std::shared_ptr<Job> &job, int entry)
{
    const SiteSkill s = job->siteSkills[entry];
    get(QUrl(s.url), [this, job, s](int status, const QByteArray &body, bool) {
        if (status != 200)
            return finish(job, tr("The skill could not be downloaded (HTTP %1).").arg(status));
        if (body.size() > kMaxArtifactBytes)
            return finish(
                job, tr("The skill is larger than %1 MB.").arg(kMaxArtifactBytes / (1024 * 1024)));
        const QString actual =
            QStringLiteral("sha256:") +
            QString::fromLatin1(QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex());
        if (actual != s.digest)
            return finish(job, tr("The downloaded skill does not match the checksum the site "
                                  "publishes; it was not installed."));
        if (s.type == QLatin1String("skill-md")) {
            job->pkg.files = {{QStringLiteral("SKILL.md"), body}};
            job->pkg.listing = {{QStringLiteral("SKILL.md"), body.size()}};
            job->pkg.size = body.size();
            return siteSkillReady(job);
        }
        // Unpacking up to 50 MB stays off the UI thread.
        struct Result {
            QList<QPair<QString, QByteArray>> files;
            QString error;
        };
        auto promise = std::make_shared<QPromise<Result>>();
        auto *watcher = new QFutureWatcher<Result>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, job] {
            const Result r = watcher->future().resultCount() > 0 ? watcher->result() : Result{};
            watcher->deleteLater();
            if (!r.error.isEmpty())
                return finish(job, r.error);
            job->pkg.files = r.files;
            job->pkg.listing.clear();
            job->pkg.size = 0;
            for (const auto &f : r.files) {
                job->pkg.listing.append({f.first, f.second.size()});
                job->pkg.size += f.second.size();
            }
            std::sort(job->pkg.listing.begin(), job->pkg.listing.end());
            siteSkillReady(job);
        });
        promise->start();
        watcher->setFuture(promise->future());
        QThreadPool::globalInstance()->start([promise, body] {
            Result r;
            ArchiveLimits limits;
            limits.maxFiles = kMaxFiles;
            limits.maxBytes = kMaxArtifactBytes;
            if (!extractArchive(body, &r.files, &r.error, limits) && r.error.isEmpty())
                r.error = QStringLiteral("The archive could not be unpacked.");
            promise->addResult(r);
            promise->finish();
        });
    });
}

void SkillInstaller::siteSkillReady(const std::shared_ptr<Job> &job)
{
    QByteArray skillMd;
    bool found = false;
    for (const auto &f : std::as_const(job->pkg.files))
        if (f.first == QLatin1String("SKILL.md")) {
            skillMd = f.second;
            found = true;
        }
    if (!found)
        return finish(job, tr("The skill has no SKILL.md at its top level."));
    job->pkg.skillMd = QString::fromUtf8(skillMd);
    const SkillDoc doc = parseSkillMd(job->pkg.skillMd);
    if (!doc.error.isEmpty())
        return finish(job, doc.error);
    job->pkg.name = doc.meta.value(QStringLiteral("name")).trimmed();
    job->pkg.description = doc.meta.value(QStringLiteral("description")).simplified();
    job->pkg.license = doc.meta.value(QStringLiteral("license"));
    if (job->pkg.name.isEmpty())
        job->pkg.name = job->pkg.source.skill;
    finish(job);
}

void SkillInstaller::fetch(const SkillPackage &package, std::function<void(int, int)> progress,
                           std::function<void(const SkillPackage &)> done)
{
    struct Fetch {
        SkillPackage pkg;
        QList<QPair<QString, qint64>> queue;
        std::function<void(int, int)> progress;
        std::function<void(const SkillPackage &)> done;
        int running = 0;
        bool over = false;
    };
    auto f = std::make_shared<Fetch>();
    f->pkg = package;
    f->progress = std::move(progress);
    f->done = std::move(done);
    QSet<QString> have;
    for (const auto &file : std::as_const(package.files))
        have.insert(file.first);
    for (const auto &entry : package.listing)
        if (!have.contains(entry.first))
            f->queue.append(entry);
    const int total = int(package.listing.size());
    auto next = std::make_shared<std::function<void()>>();
    // The function holds itself only weakly; pending downloads keep it alive.
    *next = [this, f, weak = std::weak_ptr<std::function<void()>>(next), total] {
        if (f->over)
            return;
        if (f->queue.isEmpty() && f->running == 0) {
            f->over = true;
            f->done(f->pkg);
            return;
        }
        while (!f->queue.isEmpty() && f->running < kParallel) {
            const QString rel = f->queue.takeFirst().first;
            const SkillSource &src = f->pkg.source;
            QUrl url = m_raw;
            if (!src.site.isEmpty())
                url = QUrl(src.path + QLatin1Char('/') + rel); // a site's skill folder
            else
                url.setPath(QStringLiteral("/%1/%2/%3/%4")
                                .arg(src.owner, src.repo, src.ref,
                                     src.path.isEmpty() ? rel : src.path + QLatin1Char('/') + rel));
            ++f->running;
            get(url, [f, next = weak.lock(), rel, total](int status, const QByteArray &body, bool) {
                --f->running;
                if (f->over)
                    return;
                if (status != 200) {
                    f->over = true;
                    f->pkg.error =
                        QObject::tr("“%1” could not be downloaded (HTTP %2).").arg(rel).arg(status);
                    f->done(f->pkg);
                    return;
                }
                f->pkg.files.append({rel, body});
                if (f->progress)
                    f->progress(int(f->pkg.files.size()), total);
                (*next)();
            });
        }
    };
    (*next)();
}

QList<QPair<QString, QString>> SkillInstaller::choicesFor(const QStringList &skillDirs,
                                                          const QString &repo)
{
    // Where a skill's own copy lives: 0 = skills/<n> or .claude|.agents/skills/<n>, 1 = the
    // repository root or a top-level folder, 2 = anywhere else (templates, packaged copies).
    const auto rank = [](const QString &dir) {
        static const QRegularExpression home(
            QStringLiteral(R"(^(?:\.(?:claude|agents)/)?skills/[^/]+$)"));
        if (home.match(dir).hasMatch())
            return 0;
        return dir.count(QLatin1Char('/')) == 0 ? 1 : 2;
    };
    QMap<QString, QString> best; // name -> folder
    for (const QString &d : skillDirs) {
        const QString name = d.isEmpty() ? repo : d.section(QLatin1Char('/'), -1);
        const QString key = normalized(name);
        const auto it = best.find(key);
        if (it == best.end() || rank(d) < rank(it.value()) ||
            (rank(d) == rank(it.value()) && d.size() < it.value().size()))
            best.insert(key, d);
    }
    QString repoName = normalized(repo);
    static const QRegularExpression suffix(QStringLiteral("-(?:agent-)?skills?$"));
    repoName.remove(suffix);
    QList<QPair<QString, QString>> out;
    for (auto it = best.cbegin(); it != best.cend(); ++it) {
        const QString &d = it.value();
        out.append({d.isEmpty() ? repo : d.section(QLatin1Char('/'), -1), d});
    }
    std::stable_sort(out.begin(), out.end(), [&repoName](const auto &a, const auto &b) {
        const bool am = normalized(a.first) == repoName, bm = normalized(b.first) == repoName;
        if (am != bm)
            return am;
        return a.first.compare(b.first, Qt::CaseInsensitive) < 0;
    });
    return out;
}

// --- Installing ----------------------------------------------------------------------

QString SkillInstaller::folderName(const QString &name)
{
    if (validSkillName(name))
        return name;
    QString n = normalized(name);
    static const QRegularExpression bad(QStringLiteral("[^a-z0-9-]"));
    static const QRegularExpression dashes(QStringLiteral("-{2,}"));
    n.remove(bad).replace(dashes, QStringLiteral("-"));
    while (n.startsWith(QLatin1Char('-')))
        n.remove(0, 1);
    while (n.endsWith(QLatin1Char('-')))
        n.chop(1);
    return n.left(64).isEmpty() ? QStringLiteral("skill") : n.left(64);
}

void SkillInstaller::install(const SkillPackage &package,
                             std::function<void(const QString &, const QString &)> done)
{
    // Thousands of files (taste-skill: 1 631, 35 MB) must not stall the UI: written on
    // the pool, reported back here. Gone with the installer, the watcher drops the result.
    struct Result {
        QString dir, error;
    };
    auto promise = std::make_shared<QPromise<Result>>();
    auto *watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [watcher, done = std::move(done)] {
        const Result r = watcher->future().resultCount() > 0 ? watcher->result() : Result{};
        watcher->deleteLater();
        if (done)
            done(r.dir, r.dir.isEmpty() && r.error.isEmpty()
                            ? tr("The skill could not be installed.")
                            : r.error);
    });
    promise->start();
    watcher->setFuture(promise->future());
    QThreadPool::globalInstance()->start([promise, package, dir = m_dir] {
        Result r;
        r.dir = writePackage(dir, package, &r.error);
        promise->addResult(r);
        promise->finish();
    });
}

QString SkillInstaller::writePackage(const QString &skillsDir, const SkillPackage &pkg,
                                     QString *error)
{
    auto fail = [error](const QString &e) {
        if (error)
            *error = e;
        return QString();
    };
    if (!pkg.ok())
        return fail(pkg.error.isEmpty() ? tr("Nothing to install.") : pkg.error);
    const QString name = folderName(pkg.name);
    QDir root(skillsDir);
    if (!root.mkpath(QStringLiteral(".")))
        return fail(tr("The skills folder could not be created: %1").arg(skillsDir));
    // Written next to the target first, then swapped in: never a half-installed skill.
    const QString tmp =
        root.filePath(QStringLiteral(".install-") + QUuid::createUuid().toString(QUuid::Id128));
    for (const auto &f : pkg.files) {
        if (!safePath(f.first))
            continue;
        const QString path = tmp + QLatin1Char('/') + f.first;
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile out(path);
        if (!out.open(QIODevice::WriteOnly) || out.write(f.second) != f.second.size()) {
            QDir(tmp).removeRecursively();
            return fail(tr("“%1” could not be written.").arg(f.first));
        }
    }
    // Where it came from, for updates.
    QFile src(tmp + QStringLiteral("/.skyrix-source.json"));
    if (src.open(QIODevice::WriteOnly))
        src.write(
            QJsonDocument(
                QJsonObject{{"url", pkg.source.url},
                            {"site", pkg.source.site},
                            {"owner", pkg.source.owner},
                            {"repo", pkg.source.repo},
                            {"ref", pkg.source.ref},
                            {"path", pkg.source.path},
                            {"installedAt", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}})
                .toJson());
    src.close();
    const QString target = root.filePath(name);
    const QString old =
        target + QStringLiteral(".old-") + QUuid::createUuid().toString(QUuid::Id128);
    const bool replacing = QFileInfo::exists(target);
    if (replacing && !QDir().rename(target, old)) {
        QDir(tmp).removeRecursively();
        return fail(tr("The installed “%1” is in use and could not be replaced.").arg(name));
    }
    if (!QDir().rename(tmp, target)) {
        if (replacing)
            QDir().rename(old, target);
        QDir(tmp).removeRecursively();
        return fail(tr("The skill could not be moved into place."));
    }
    if (replacing)
        QDir(old).removeRecursively();
    return QDir::cleanPath(target);
}

} // namespace skyrix
