#include "app/EditorController.h"

#include "app/FileTreeModel.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSaveFile>

#include <algorithm>
#include <utility>

namespace skyrix {

EditorController::EditorController(QObject *parent) : QObject(parent)
{
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &EditorController::onFileChanged);
}

void EditorController::setRoot(const QString &root)
{
    const QString clean = root.isEmpty() ? QString() : QDir::cleanPath(root);
    if (clean == m_root)
        return;
    // Another project: its files close. Unsaved text is the UI's to ask about first.
    m_root = clean;
    if (!m_watcher.files().isEmpty())
        m_watcher.removePaths(m_watcher.files());
    m_docs.clear();
    m_current = -1;
    emit rootChanged();
    emit documentsChanged();
    emit currentChanged();
    emit textReloaded();
}

void EditorController::show(const QString &session, const QString &root)
{
    if (session == m_session) {
        setRoot(root); // the same session in another folder (its sandbox was made)
        return;
    }
    // Put the shown session's tabs away (none, or the session was deleted: nothing to keep).
    const bool dropped = std::exchange(m_dropShown, false);
    if (!m_docs.isEmpty() && !dropped)
        m_shelves.insert(m_session, {m_root, m_docs, m_current});
    else
        m_shelves.remove(m_session);
    m_session = session;
    const QString clean = root.isEmpty() ? QString() : QDir::cleanPath(root);
    Shelf shelf = m_shelves.take(session);
    const bool rootChange = clean != m_root;
    m_root = clean;
    if (shelf.root != clean) // opened in another folder: those paths mean other files here
        shelf = {};
    m_docs = shelf.docs;
    m_current = m_docs.isEmpty() ? -1 : std::clamp(shelf.current, 0, int(m_docs.size()) - 1);
    // What changed on disk while the session was away: unchanged tabs follow it, edited
    // ones say so (as while shown).
    for (Doc &d : m_docs) {
        const QFileInfo fi(absolute(d.path));
        if (fi.lastModified() == d.modified) // a missing file's is invalid, as when it was
            continue;
        if (d.text == d.saved)
            load(d);
        else
            d.changedOnDisk = true;
    }
    rewatch();
    if (rootChange)
        emit rootChanged();
    emit documentsChanged();
    emit currentChanged();
    emit textReloaded();
}

void EditorController::renameSession(const QString &from, const QString &to)
{
    if (from == to || to.isEmpty())
        return;
    if (m_session == from)
        m_session = to;
    else if (m_shelves.contains(from))
        m_shelves.insert(to, m_shelves.take(from));
}

void EditorController::forgetSession(const QString &session)
{
    m_shelves.remove(session);
    if (session == m_session)
        m_dropShown = true; // still on screen until another session shows: not kept then
}

void EditorController::rewatch()
{
    if (!m_watcher.files().isEmpty())
        m_watcher.removePaths(m_watcher.files());
    QStringList paths;
    for (const Doc &d : m_docs)
        if (const QString abs = absolute(d.path); QFileInfo::exists(abs))
            paths << abs;
    if (!paths.isEmpty())
        m_watcher.addPaths(paths);
}

QString EditorController::absolute(const QString &relativePath) const
{
    return QDir::cleanPath(QDir(m_root).absoluteFilePath(relativePath));
}

bool EditorController::inside(const QString &absolutePath) const
{
    if (m_root.isEmpty())
        return false;
    const QString rel = QDir(m_root).relativeFilePath(absolutePath);
    return !rel.startsWith(QLatin1String("..")) && !QDir::isAbsolutePath(rel);
}

bool EditorController::looksBinary(const QByteArray &head)
{
    return head.left(8000).contains('\0');
}

QString EditorController::languageFor(const QString &fileName)
{
    const QString ext = QFileInfo(fileName).suffix().toLower();
    static const QHash<QString, QString> map{{"cpp", "cpp"},           {"cc", "cpp"},
                                             {"cxx", "cpp"},           {"h", "cpp"},
                                             {"hpp", "cpp"},           {"c", "c"},
                                             {"py", "python"},         {"js", "javascript"},
                                             {"mjs", "javascript"},    {"ts", "typescript"},
                                             {"tsx", "typescript"},    {"jsx", "javascript"},
                                             {"json", "json"},         {"qml", "qml"},
                                             {"rs", "rust"},           {"go", "go"},
                                             {"java", "java"},         {"kt", "kotlin"},
                                             {"cs", "csharp"},         {"rb", "ruby"},
                                             {"php", "php"},           {"sh", "bash"},
                                             {"ps1", "powershell"},    {"md", "markdown"},
                                             {"markdown", "markdown"}, {"yml", "yaml"},
                                             {"yaml", "yaml"},         {"toml", "toml"},
                                             {"xml", "xml"},           {"html", "html"},
                                             {"css", "css"},           {"sql", "sql"},
                                             {"cmake", "cmake"}};
    if (QFileInfo(fileName).fileName() == QLatin1String("CMakeLists.txt"))
        return QStringLiteral("cmake");
    return map.value(ext);
}

void EditorController::load(Doc &d)
{
    const QString abs = absolute(d.path);
    d.problem.clear();
    d.changedOnDisk = false;
    QFile f(abs);
    const QFileInfo fi(abs);
    if (!fi.exists()) {
        d.problem = tr("The file no longer exists.");
    } else if (isImage(d.path)) {
        // Shown by the view straight from the file; nothing to read here.
    } else if (fi.size() > kMaxBytes) {
        d.problem =
            tr("The file is too large to open here (%1 MB).").arg(fi.size() / (1024LL * 1024));
    } else if (!f.open(QIODevice::ReadOnly)) {
        d.problem = tr("The file cannot be read: %1").arg(f.errorString());
    } else {
        const QByteArray bytes = f.readAll();
        if (looksBinary(bytes))
            d.problem = tr("This is a binary file.");
        else
            d.saved = d.text = QString::fromUtf8(bytes);
    }
    d.modified = fi.lastModified();
    if (!m_watcher.files().contains(abs) && fi.exists())
        m_watcher.addPath(abs);
}

int EditorController::open(const QString &relativePath)
{
    const QString abs = absolute(relativePath);
    if (!inside(abs))
        return -1;
    const QString rel = QDir(m_root).relativeFilePath(abs);
    for (int i = 0; i < m_docs.size(); ++i) {
        if (m_docs[i].path == rel) {
            setCurrent(i);
            return i;
        }
    }
    Doc d;
    d.path = rel;
    load(d);
    m_docs.append(d);
    emit documentsChanged();
    setCurrent(int(m_docs.size()) - 1);
    return m_current;
}

void EditorController::setCurrent(int index)
{
    if (index < -1 || index >= m_docs.size() || index == m_current)
        return;
    m_current = index;
    emit currentChanged();
    emit documentsChanged();
    emit textReloaded();
}

const EditorController::Doc *EditorController::cur() const
{
    return m_current >= 0 && m_current < m_docs.size() ? &m_docs[m_current] : nullptr;
}

QVariantList EditorController::documents() const
{
    QVariantList out;
    for (const Doc &d : m_docs)
        out.append(QVariantMap{{"path", d.path},
                               {"name", QFileInfo(d.path).fileName()},
                               {"iconName", FileTreeModel::iconFor(QFileInfo(d.path).fileName())},
                               {"dirty", d.text != d.saved},
                               {"markdown", languageFor(d.path) == QLatin1String("markdown")}});
    return out;
}

QString EditorController::path() const { return cur() ? cur()->path : QString(); }
QString EditorController::text() const { return cur() ? cur()->text : QString(); }
bool EditorController::dirty() const { return cur() && cur()->text != cur()->saved; }
bool EditorController::markdown() const
{
    return cur() && languageFor(cur()->path) == QLatin1String("markdown");
}
QString EditorController::language() const { return cur() ? languageFor(cur()->path) : QString(); }
bool EditorController::readOnly() const
{
    return !cur() || !cur()->problem.isEmpty() || isImage(cur()->path);
}
bool EditorController::isImage(const QString &fileName)
{
    static const QStringList kinds{"png", "jpg", "jpeg", "gif", "webp", "svg", "ico", "bmp"};
    return kinds.contains(QFileInfo(fileName).suffix().toLower());
}
bool EditorController::image() const
{
    return cur() && cur()->problem.isEmpty() && isImage(cur()->path);
}
QUrl EditorController::imageUrl() const
{
    if (!image())
        return {};
    // A changed file gets a new URL, so the view does not keep the old picture.
    QUrl url = QUrl::fromLocalFile(absolute(cur()->path));
    url.setQuery(QStringLiteral("v=%1").arg(cur()->modified.toMSecsSinceEpoch()));
    return url;
}

int EditorController::openAt(const QString &relativePath, int line)
{
    const int at = open(relativePath);
    if (at >= 0 && line > 0)
        emit revealLine(line);
    return at;
}
QString EditorController::problem() const { return cur() ? cur()->problem : QString(); }
bool EditorController::changedOnDisk() const { return cur() && cur()->changedOnDisk; }

bool EditorController::anyDirty() const
{
    for (const Doc &d : m_docs)
        if (d.text != d.saved)
            return true;
    return false;
}

void EditorController::edit(const QString &text)
{
    if (!cur() || readOnly())
        return;
    Doc &d = m_docs[m_current];
    const bool wasDirty = d.text != d.saved;
    d.text = text;
    if (wasDirty != (d.text != d.saved))
        emit documentsChanged();
    if (m_lsp)
        m_lspSync.start(); // the server sees the text once typing pauses
}

bool EditorController::save()
{
    if (!cur() || readOnly())
        return false;
    Doc &d = m_docs[m_current];
    const QString abs = absolute(d.path);
    if (!inside(abs))
        return false;
    QSaveFile f(abs);
    if (!f.open(QIODevice::WriteOnly) || f.write(d.text.toUtf8()) < 0 || !f.commit()) {
        emit saveFailed(tr("Could not save %1: %2").arg(d.path, f.errorString()));
        return false;
    }
    d.saved = d.text;
    d.changedOnDisk = false;
    d.modified = QFileInfo(abs).lastModified();
    // QSaveFile replaces the file: watch the new one.
    m_watcher.removePath(abs);
    m_watcher.addPath(abs);
    emit documentsChanged();
    return true;
}

void EditorController::reload()
{
    if (!cur())
        return;
    load(m_docs[m_current]);
    emit documentsChanged();
    emit currentChanged();
    emit textReloaded();
}

void EditorController::close(int index)
{
    if (index < 0 || index >= m_docs.size())
        return;
    const QString abs = absolute(m_docs[index].path);
    m_watcher.removePath(abs);
    m_docs.removeAt(index);
    const int before = m_current;
    if (m_docs.isEmpty())
        m_current = -1;
    else if (index < m_current || m_current >= m_docs.size())
        m_current = std::max(0, m_current - 1);
    emit documentsChanged();
    emit currentChanged();
    if (before != m_current || index == before)
        emit textReloaded();
}

void EditorController::onFileChanged(const QString &absolutePath)
{
    for (int i = 0; i < m_docs.size(); ++i) {
        Doc &d = m_docs[i];
        if (absolute(d.path) != absolutePath)
            continue;
        const QFileInfo fi(absolutePath);
        if (fi.exists() && fi.lastModified() == d.modified)
            continue; // our own save
        if (d.text == d.saved) {
            // Unchanged here: follow the disk (agents edit files too).
            load(d);
            if (i == m_current) {
                emit currentChanged();
                emit textReloaded();
            }
        } else {
            d.changedOnDisk = true;
        }
        if (fi.exists() && !m_watcher.files().contains(absolutePath))
            m_watcher.addPath(absolutePath);
        emit documentsChanged();
    }
}

} // namespace skyrix
