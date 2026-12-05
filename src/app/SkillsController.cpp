#include "app/SkillsController.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QUrl>

namespace skyrix {

SkillsController::SkillsController(SkillCatalog *catalog, ISkillInstaller *installer,
                                   QString settingsFile, QObject *parent)
    : QObject(parent), m_catalog(catalog), m_installer(installer),
      m_settingsFile(std::move(settingsFile))
{
    loadSettings();
    refresh();
}

void SkillsController::loadSettings()
{
    QFile f(m_settingsFile);
    if (!f.open(QIODevice::ReadOnly))
        return;
    QSet<QString> off;
    for (const auto &v : QJsonDocument::fromJson(f.readAll()).object().value("disabled").toArray())
        off.insert(v.toString());
    m_catalog->setDisabled(off);
}

void SkillsController::saveSettings() const
{
    QDir().mkpath(QFileInfo(m_settingsFile).absolutePath());
    QStringList names(m_catalog->disabled().cbegin(), m_catalog->disabled().cend());
    names.sort();
    QFile f(m_settingsFile);
    if (f.open(QIODevice::WriteOnly))
        f.write(
            QJsonDocument(QJsonObject{{"disabled", QJsonArray::fromStringList(names)}}).toJson());
}

void SkillsController::setProjectRoot(const QString &root)
{
    if (root == m_projectRoot)
        return;
    m_projectRoot = root;
    refresh();
}

void SkillsController::refresh()
{
    m_skills.clear();
    for (const SkillInfo &s : m_catalog->skills(m_projectRoot)) {
        QString source;
        QFile src(s.dir + QStringLiteral("/.skyrix-source.json"));
        if (src.open(QIODevice::ReadOnly))
            source = QJsonDocument::fromJson(src.readAll()).object().value("url").toString();
        m_skills.append(QVariantMap{{"name", s.name},
                                    {"description", s.description},
                                    {"scope", s.scope},
                                    {"dir", s.dir},
                                    {"enabled", s.enabled},
                                    {"shadowed", s.shadowed},
                                    {"problem", s.problem},
                                    {"license", s.license},
                                    {"source", source}});
    }
    emit changed();
}

void SkillsController::setPreview(const SkillPackage &pkg)
{
    m_package = pkg;
    QVariantList files, choices;
    bool sizeKnown = true; // a site that lists files gives no sizes until they are downloaded
    for (const auto &f : pkg.listing) {
        files.append(QVariantMap{{"path", f.first}, {"size", f.second}});
        sizeKnown = sizeKnown && (f.second > 0 || pkg.source.site.isEmpty());
    }
    for (const auto &c : pkg.choices)
        choices.append(QVariantMap{{"name", c.first}, {"path", c.second}});
    bool update = false;
    for (const QVariant &v : std::as_const(m_skills)) {
        const QVariantMap s = v.toMap();
        if (s.value("scope") == QLatin1String("user") && s.value("name").toString() == pkg.name)
            update = true;
    }
    // Where it comes from: owner/repo[/folder] on GitHub, host[/skill] for a site.
    const QString repo =
        !pkg.source.site.isEmpty()   ? QUrl(pkg.source.site).host() + QUrl(pkg.source.site).path()
        : pkg.source.owner.isEmpty() ? QString()
                                     : pkg.source.owner + QLatin1Char('/') + pkg.source.repo;
    m_previewMap = {
        {"name", pkg.name},
        {"description", pkg.description},
        {"license", pkg.license},
        {"source", repo + (!pkg.source.site.isEmpty()
                               ? (pkg.source.skill.isEmpty() ? QString()
                                                             : QLatin1Char('/') + pkg.source.skill)
                           : pkg.source.path.isEmpty() ? QString()
                                                       : QLatin1Char('/') + pkg.source.path)},
        {"files", files},
        {"size", pkg.size},
        {"sizeKnown", sizeKnown},
        {"site", !pkg.source.site.isEmpty()},
        {"skillMd", pkg.skillMd},
        {"update", update},
        {"choices", choices},
        {"error", pkg.error}};
    m_state = !pkg.error.isEmpty()     ? QStringLiteral("error")
              : !pkg.choices.isEmpty() ? QStringLiteral("choose")
                                       : QStringLiteral("ready");
    emit previewChanged();
}

void SkillsController::previewLink(const QString &link)
{
    if (link.trimmed().isEmpty() || !m_installer)
        return;
    const int generation = ++m_generation;
    m_state = QStringLiteral("loading");
    m_previewMap = {{"link", link.trimmed()}};
    emit previewChanged();
    QPointer<SkillsController> self(this);
    m_installer->preview(link, [self, generation](const SkillPackage &pkg) {
        if (self && generation == self->m_generation) // a newer link won
            self->setPreview(pkg);
    });
}

void SkillsController::choose(const QString &path)
{
    const SkillSource &s = m_package.source;
    if (!s.site.isEmpty()) // a site's skill is picked by name
        return previewLink(s.site + QStringLiteral(" --skill ") + path);
    previewLink(
        QStringLiteral("https://github.com/%1/%2/tree/%3/%4").arg(s.owner, s.repo, s.ref, path));
}

void SkillsController::clearPreview()
{
    ++m_generation;
    m_state.clear();
    m_previewMap.clear();
    m_package = {};
    m_progress.clear();
    emit previewChanged();
    emit progressChanged();
}

void SkillsController::install()
{
    if (!m_installer || m_state == QLatin1String("installing") || !m_package.ok())
        return;
    const int generation = ++m_generation;
    m_state = QStringLiteral("installing");
    setProgress(int(m_package.files.size()), int(m_package.listing.size()), false);
    emit previewChanged();
    QPointer<SkillsController> self(this);
    m_installer->fetch(
        m_package,
        [self, generation](int done, int total) {
            if (!self || generation != self->m_generation)
                return;
            self->setProgress(done, total, false);
        },
        [self, generation](const SkillPackage &pkg) {
            if (!self || generation != self->m_generation)
                return; // cancelled
            if (!pkg.error.isEmpty()) {
                self->installFinished(pkg.error, pkg.name);
                return;
            }
            // Downloaded: the files are written off the UI thread.
            self->setProgress(int(pkg.files.size()), int(pkg.listing.size()), true);
            self->m_installer->install(
                pkg, [self, generation, name = pkg.name](const QString &, const QString &error) {
                    if (self && generation == self->m_generation)
                        self->installFinished(error, name);
                    else if (self)
                        self->refresh(); // cancelled meanwhile, but it is on disk now
                });
        });
}

void SkillsController::setProgress(int done, int total, bool writing)
{
    m_progress = total > 0 ? QVariantMap{{"done", done}, {"total", total}, {"writing", writing}}
                           : QVariantMap();
    emit progressChanged();
}

void SkillsController::installFinished(const QString &error, const QString &name)
{
    if (!error.isEmpty()) {
        m_state = QStringLiteral("ready");
        setProgress(0, 0, false);
        emit previewChanged();
        emit failed(error);
        return;
    }
    clearPreview();
    refresh();
    emit installed(name);
}

void SkillsController::setEnabled(const QString &name, bool enabled)
{
    QSet<QString> off = m_catalog->disabled();
    if (enabled)
        off.remove(name);
    else
        off.insert(name);
    m_catalog->setDisabled(off);
    saveSettings();
    refresh();
}

bool SkillsController::remove(const QString &dir)
{
    const QString clean = QDir::cleanPath(dir);
    const QString user = QDir::cleanPath(m_catalog->userDir());
    // Only installed skills: a folder directly inside the user's skills folder.
    if (QFileInfo(clean).absolutePath() != user) {
        emit failed(tr("Only installed skills can be removed."));
        return false;
    }
    if (!QFile::moveToTrash(clean) && !QDir(clean).removeRecursively()) {
        emit failed(tr("The skill could not be removed."));
        return false;
    }
    refresh();
    return true;
}

void SkillsController::reveal(const QString &dir) const
{
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

QStringList SkillsController::files(const QString &dir) const
{
    QStringList out = SkillCatalog::filesOf(dir);
    out.removeAll(QStringLiteral(".skyrix-source.json"));
    // SKILL.md first, the rest in folder order.
    if (out.removeAll(QStringLiteral("SKILL.md")) > 0)
        out.prepend(QStringLiteral("SKILL.md"));
    return out;
}

void SkillsController::showDemoPreview()
{
    SkillPackage p;
    p.name = QStringLiteral("frontend-design");
    p.description = QStringLiteral(
        "Build distinctive, production-grade interfaces. Use when the user asks for a "
        "web page, component or UI polish.");
    p.license = QStringLiteral("Apache-2.0");
    p.skillMd =
        QStringLiteral("---\nname: frontend-design\ndescription: Build distinctive, "
                       "production-grade interfaces.\nlicense: Apache-2.0\n---\n\n"
                       "# Frontend design\n\nPick one bold direction and execute it precisely.\n");
    p.files = {{QStringLiteral("SKILL.md"), p.skillMd.toUtf8()},
               {QStringLiteral("references/type.md"), "x"}};
    p.listing = {{QStringLiteral("SKILL.md"), p.skillMd.size()},
                 {QStringLiteral("references/type.md"), 1}};
    p.size = p.skillMd.size() + 1;
    p.source.owner = QStringLiteral("example");
    p.source.repo = QStringLiteral("skills");
    p.source.path = QStringLiteral("skills/frontend-design");
    setPreview(p);
}

void SkillsController::seedDemo(const QString &userDir)
{
    QDir(userDir).removeRecursively();
    const QString dir = userDir + QStringLiteral("/pdf-forms");
    QDir().mkpath(dir + QStringLiteral("/references"));
    auto put = [&dir](const QString &rel, const QByteArray &text) {
        QFile f(dir + QLatin1Char('/') + rel);
        if (f.open(QIODevice::WriteOnly))
            f.write(text);
    };
    put(QStringLiteral("SKILL.md"),
        "---\nname: pdf-forms\ndescription: Fill in and read PDF forms (AcroForm fields). Use when "
        "the "
        "user mentions PDF forms, fillable fields or form data in a PDF.\nlicense: MIT\n---\n\n"
        "# PDF forms\n\n1. List the fields with `scripts/fields.py <file.pdf>`.\n2. Map the user's "
        "data to the field names (see `references/fields.md`).\n3. Fill them and save a copy; "
        "never "
        "overwrite the original.\n");
    put(QStringLiteral("references/fields.md"),
        "# Field types\n\nText, checkbox, radio, choice.\n");
    put(QStringLiteral(".skyrix-source.json"),
        "{\"url\": \"https://skills.sh/example/skills/pdf-forms\"}\n");
}

QString SkillsController::readFile(const QString &dir, const QString &relative) const
{
    const QString canonDir = QFileInfo(dir).canonicalFilePath();
    const QString canon = QFileInfo(QDir(dir).filePath(relative)).canonicalFilePath();
    if (canon.isEmpty() || !canon.startsWith(canonDir + QLatin1Char('/')))
        return {};
    QFile f(canon);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray data = f.read(512 * 1024);
    if (data.left(8000).contains('\0'))
        return tr("(binary file)");
    return QString::fromUtf8(data);
}

} // namespace skyrix
