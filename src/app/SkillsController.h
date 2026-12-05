#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>

#include "core/SkillInstaller.h"
#include "core/Skills.h"

namespace skyrix {

// QML `Skills`: Settings → Skills. Lists the skills the agent can use for the open
// project, installs from links (preview first), switches skills on and off, removes
// installed ones and shows their files. QML never reads files or the network itself.
class SkillsController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString projectRoot READ projectRoot WRITE setProjectRoot NOTIFY changed)
    // [{name, description, scope, dir, enabled, shadowed, problem, license, source}]
    Q_PROPERTY(QVariantList skills READ skills NOTIFY changed)
    Q_PROPERTY(QString userDir READ userDir CONSTANT)
    // Install flow: "" | "loading" | "ready" | "choose" | "error" | "installing"
    Q_PROPERTY(QString previewState READ previewState NOTIFY previewChanged)
    // {name, description, license, source, files: [{path, size}], size, skillMd, update,
    // choices: [{name, path}], error}
    Q_PROPERTY(QVariantMap preview READ preview NOTIFY previewChanged)
    // While installing: {done, total, writing}. Apart from `preview` so a progress tick does
    // not hand QML the whole file list again.
    Q_PROPERTY(QVariantMap progress READ progress NOTIFY progressChanged)

public:
    SkillsController(SkillCatalog *catalog, ISkillInstaller *installer, QString settingsFile,
                     QObject *parent = nullptr);

    QString projectRoot() const { return m_projectRoot; }
    void setProjectRoot(const QString &root);
    QVariantList skills() const { return m_skills; }
    QString userDir() const { return m_catalog->userDir(); }
    QString previewState() const { return m_state; }
    QVariantMap preview() const { return m_previewMap; }
    QVariantMap progress() const { return m_progress; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void previewLink(const QString &link);
    // One of several skills of a repository (preview.choices).
    Q_INVOKABLE void choose(const QString &path);
    Q_INVOKABLE void clearPreview();
    // Installs the previewed skill: downloads its files (previewState "installing", progress
    // in preview.done/total), then writes it. Ends with installed() or failed().
    Q_INVOKABLE void install();
    Q_INVOKABLE void setEnabled(const QString &name, bool enabled);
    // Installed (user) skills only; built-ins can only be switched off.
    Q_INVOKABLE bool remove(const QString &dir);
    Q_INVOKABLE void reveal(const QString &dir) const;
    Q_INVOKABLE QStringList files(const QString &dir) const;
    // Text of a file of a skill (for the viewer); binary files say so.
    Q_INVOKABLE QString readFile(const QString &dir, const QString &relative) const;

    // Dev only (--demo-usage): a fresh folder with one installed skill.
    static void seedDemo(const QString &userDir);
    // Dev hook (--open skills:preview): a preview without the network.
    Q_INVOKABLE void showDemoPreview();

signals:
    void changed();
    void previewChanged();
    void progressChanged();
    void failed(const QString &message);
    void installed(const QString &name);

private:
    void installFinished(const QString &error, const QString &name);
    void loadSettings();
    void saveSettings() const;
    void setPreview(const SkillPackage &pkg);

    SkillCatalog *m_catalog;
    ISkillInstaller *m_installer;
    QString m_settingsFile;
    QString m_projectRoot;
    QVariantList m_skills;
    QString m_state;
    SkillPackage m_package;
    QVariantMap m_previewMap;
    QVariantMap m_progress;
    void setProgress(int done, int total, bool writing);
    int m_generation = 0;
};

} // namespace skyrix
