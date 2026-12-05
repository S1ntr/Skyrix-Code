#include "app/PluginsController.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QUrl>

namespace skyrix {

PluginsController::PluginsController(PluginInstaller *installer, QObject *parent)
    : QObject(parent), m_installer(installer)
{
    refresh();
}

void PluginsController::refresh()
{
    reloadPlugins();
    m_plugins.clear();
    for (const Plugin &p : installedPlugins())
        m_plugins.append(pluginSummary(p));
    emit changed();
}

void PluginsController::setPreview(const PluginInstaller::Preview &pv, const QString &link)
{
    QVariantMap map = pluginSummary(pv.plugin);
    QVariantList choices;
    for (const MarketplaceEntry &e : pv.choices)
        choices.append(QVariantMap{
            {"name", e.name}, {"description", e.description}, {"unsupported", e.unsupported}});
    bool update = false;
    for (const QVariant &v : std::as_const(m_plugins))
        update = update || v.toMap().value("name") == pv.plugin.name;
    map.insert("choices", choices);
    map.insert("update", update);
    map.insert("link", link);
    map.insert("source", pv.plugin.source.isEmpty() ? pv.url : pv.plugin.source);
    const QString error = !pv.error.isEmpty() ? pv.error : pv.plugin.error;
    map.insert("error", error);
    m_preview = map;
    m_state = !error.isEmpty()        ? QStringLiteral("error")
              : !pv.choices.isEmpty() ? QStringLiteral("choose")
                                      : QStringLiteral("ready");
    emit previewChanged();
}

void PluginsController::previewLink(const QString &link)
{
    if (link.trimmed().isEmpty() || m_installer->busy())
        return;
    const int generation = ++m_generation;
    m_state = QStringLiteral("loading");
    m_preview = {{"link", link.trimmed()}};
    emit previewChanged();
    QPointer<PluginsController> self(this);
    m_installer->preview(link, [self, generation, link](const PluginInstaller::Preview &pv) {
        if (self && generation == self->m_generation)
            self->setPreview(pv, link.trimmed());
    });
}

void PluginsController::choose(const QString &name)
{
    if (m_installer->busy())
        return;
    const int generation = ++m_generation;
    const QString link = m_preview.value("link").toString();
    m_state = QStringLiteral("loading");
    m_preview.insert("choices", QVariantList());
    emit previewChanged();
    QPointer<PluginsController> self(this);
    m_installer->choose(name, [self, generation, link](const PluginInstaller::Preview &pv) {
        if (self && generation == self->m_generation)
            self->setPreview(pv, link);
    });
}

void PluginsController::clearPreview()
{
    ++m_generation;
    m_installer->discard();
    m_state.clear();
    m_preview.clear();
    emit previewChanged();
}

void PluginsController::install()
{
    if (m_state != QLatin1String("ready"))
        return;
    QString error;
    const QString name = m_installer->install(&error);
    if (name.isEmpty()) {
        m_preview.insert("error", error);
        m_state = QStringLiteral("error");
        emit previewChanged();
        emit failed(error);
        return;
    }
    m_state.clear();
    m_preview.clear();
    emit previewChanged();
    refresh();
    emit pluginsChanged();
    emit installed(name);
}

void PluginsController::setEnabled(const QString &name, bool enabled)
{
    setPluginEnabled(name, enabled);
    refresh();
    emit pluginsChanged();
}

void PluginsController::update(const QString &name)
{
    if (m_installer->busy() || !m_updating.isEmpty())
        return;
    clearPreview();
    m_updating = name;
    emit changed();
    QPointer<PluginsController> self(this);
    m_installer->update(name, [self, name](const QString &error) {
        if (!self)
            return;
        self->m_updating.clear();
        self->refresh();
        emit self->pluginsChanged();
        if (!error.isEmpty())
            emit self->failed(error);
        else
            emit self->installed(name);
    });
}

void PluginsController::remove(const QString &name)
{
    QString error;
    if (!PluginInstaller::remove(name, &error))
        emit failed(error);
    refresh();
    emit pluginsChanged();
}

void PluginsController::reveal(const QString &name) const
{
    const QString dir = name.isEmpty() ? pluginsDir() : pluginsDir() + QLatin1Char('/') + name;
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void PluginsController::seedDemo(const QString &folder)
{
    const QString root = folder + QStringLiteral("/review-kit");
    QDir(root).removeRecursively();
    auto write = [&root](const QString &rel, const QByteArray &data) {
        const QString path = root + QLatin1Char('/') + rel;
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        if (f.open(QIODevice::WriteOnly))
            f.write(data);
    };
    write(
        ".claude-plugin/plugin.json",
        R"({"name": "review-kit", "version": "1.4.0", "description": "Review a change before it ships: a reviewer agent, a /review-kit:review command and a skill with the checklist.", "author": {"name": "Example"}})");
    write("skills/review-checklist/SKILL.md",
          "---\nname: review-checklist\ndescription: The team's checklist for reviewing a change. "
          "Use when reviewing.\n---\nCheck tests, names and errors.\n");
    write("commands/review.md", "---\ndescription: Review the current change\nargument-hint: "
                                "[focus]\n---\nReview the current diff. Focus: $ARGUMENTS\n");
    write("agents/reviewer.md",
          "---\nname: reviewer\ndescription: Reviews a diff for bugs.\n---\nYou review diffs.\n");
    write(
        "hooks/hooks.json",
        R"({"hooks": {"PostToolUse": [{"matcher": "Edit|Write", "hooks": [{"type": "command", "command": "echo formatted"}]}]}})");
    write(".skyrix-plugin.json", R"({"source": "https://github.com/example/review-kit.git"})");
}

} // namespace skyrix
