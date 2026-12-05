#include "app/ProjectDiffModel.h"

#include <QDir>
#include <QFile>
#include <QPointer>
#include <QProcess>
#include <QThreadPool>

namespace skyrix {

namespace {

constexpr int kDefaultContext = 3;
constexpr int kUntrackedFiles = 200;           // new files read line by line; the rest as names
constexpr qint64 kUntrackedBytes = 512 * 1024; // larger new files show as a note
// git's empty tree: the base of a repository without a first commit.
const char *const kEmptyTree = "4b825dc642cb6eb9a060e54bf8d69288fbee4904";

struct GitRun {
    QByteArray out;
    QByteArray err;
    int code = -1;
};

GitRun git(const QString &root, const QStringList &args)
{
    QProcess p;
    p.setWorkingDirectory(root);
    p.start(QStringLiteral("git"),
            QStringList{QStringLiteral("-c"), QStringLiteral("core.quotepath=false")} + args);
    GitRun r;
    if (!p.waitForStarted(10000))
        return r;
    p.closeWriteChannel();
    if (!p.waitForFinished(60000)) {
        p.kill();
        p.waitForFinished(2000);
        return r;
    }
    r.out = p.readAllStandardOutput();
    r.err = p.readAllStandardError();
    r.code = p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1;
    return r;
}

QStringList diffArgs(const QString &base, int context)
{
    return {QStringLiteral("diff"),
            base,
            QStringLiteral("--no-color"),
            QStringLiteral("--no-ext-diff"),
            QStringLiteral("-M"),
            QStringLiteral("--src-prefix=a/"),
            QStringLiteral("--dst-prefix=b/"),
            QStringLiteral("-U%1").arg(context)};
}

// A diff for screenshots (--demo-usage), matching the demo project's changed files.
const char *const kDemoDiff = R"DIFF(diff --git a/src/platform/Pty.cpp b/src/platform/Pty.cpp
--- a/src/platform/Pty.cpp
+++ b/src/platform/Pty.cpp
@@ -88,16 +88,23 @@ bool ConPty::start(const QString &program, const QStringList &args)
     if (!createPipes())
         return false;
-    COORD size{80, 24};
-    if (FAILED(CreatePseudoConsole(size, m_in, m_out, 0, &m_console)))
+    const COORD size{SHORT(m_cols), SHORT(m_rows)};
+    const HRESULT hr = CreatePseudoConsole(size, m_in, m_out, 0, &m_console);
+    if (FAILED(hr)) {
+        m_error = tr("Could not open a console (0x%1)").arg(quint32(hr), 8, 16, QLatin1Char('0'));
         return false;
+    }
     STARTUPINFOEXW info{};
     info.StartupInfo.cb = sizeof(info);
     if (!attachConsole(info))
         return false;
     return spawn(program, args, info);
 }

 void ConPty::resize(int cols, int rows)
 {
-    ResizePseudoConsole(m_console, {SHORT(cols), SHORT(rows)});
+    if (cols == m_cols && rows == m_rows)
+        return;
+    m_cols = cols;
+    m_rows = rows;
+    if (m_console)
+        ResizePseudoConsole(m_console, {SHORT(cols), SHORT(rows)});
 }
@@ -164,7 +171,8 @@ void ConPty::readLoop()
         DWORD read = 0;
         if (!ReadFile(m_out, buffer.data(), DWORD(buffer.size()), &read, nullptr) || read == 0)
             break;
-        emit output(QByteArray(buffer.constData(), int(read)));
+        // One signal per read; the view batches its repaint.
+        emit output(QByteArray(buffer.constData(), qsizetype(read)));
     }
     emit finished(exitCode());
 }
diff --git a/src/platform/Pty.h b/src/platform/Pty.h
--- a/src/platform/Pty.h
+++ b/src/platform/Pty.h
@@ -41,5 +41,8 @@ private:
     HPCON m_console = nullptr;
     HANDLE m_in = INVALID_HANDLE_VALUE;
     HANDLE m_out = INVALID_HANDLE_VALUE;
-    QString m_error;
+    QString m_error;
+    // The size the console was opened with, kept so a resize to the same size is a no-op.
+    int m_cols = 80;
+    int m_rows = 24;
 };
diff --git a/src/ui/TerminalView.cpp b/src/ui/TerminalView.cpp
--- a/src/ui/TerminalView.cpp
+++ b/src/ui/TerminalView.cpp
@@ -210,7 +210,13 @@ void TerminalView::geometryChange(const QRectF &now, const QRectF &before)
 {
     QQuickPaintedItem::geometryChange(now, before);
-    const int cols = int(now.width() / m_cell.width());
-    const int rows = int(now.height() / m_cell.height());
-    m_pty->resize(cols, rows);
+    // Resizing while the user drags would reflow the shell's output many times a second.
+    m_resizeTimer.start();
+}
+
+void TerminalView::applySize()
+{
+    const int cols = std::max(2, int(width() / m_cell.width()));
+    const int rows = std::max(1, int(height() / m_cell.height()));
+    m_pty->resize(cols, rows);
     m_screen.resize(cols, rows);
 }
diff --git a/tests/test_pty_resize.cpp b/tests/test_pty_resize.cpp
new file mode 100644
--- /dev/null
+++ b/tests/test_pty_resize.cpp
@@ -0,0 +1,12 @@
+#include <QtTest>
+
+#include "platform/Pty.h"
+
+class TestPtyResize : public QObject {
+    Q_OBJECT
+private slots:
+    void sameSizeIsNoOp();
+};
+
+QTEST_GUILESS_MAIN(TestPtyResize)
+#include "test_pty_resize.moc"
diff --git a/docs/old-notes.md b/docs/old-notes.md
deleted file mode 100644
--- a/docs/old-notes.md
+++ /dev/null
@@ -1,3 +0,0 @@
-# Notes
-
-The console starts at 80x24 and never resizes.
)DIFF";

} // namespace

ProjectDiffModel::ProjectDiffModel(QObject *parent) : QAbstractListModel(parent) {}

ProjectDiffModel::~ProjectDiffModel() = default;

ProjectDiffModel::Result ProjectDiffModel::read(const QString &root,
                                                const QHash<QString, int> &context)
{
    Result r;
    QString base = QStringLiteral("HEAD");
    GitRun d = git(root, diffArgs(base, kDefaultContext));
    if (d.code != 0 &&
        git(root, {QStringLiteral("rev-parse"), QStringLiteral("--verify"), QStringLiteral("HEAD")})
                .code != 0) {
        base = QString::fromLatin1(kEmptyTree); // no commit yet: everything staged is new
        d = git(root, diffArgs(base, kDefaultContext));
    }
    if (d.code != 0) {
        r.error = d.code < 0 ? QStringLiteral("git did not run")
                             : QString::fromUtf8(d.err).trimmed().section(QLatin1Char('\n'), 0, 0);
        return r;
    }
    r.files = parseGitDiff(d.out);
    // Files given more context: their own diff with it.
    for (GitDiffFile &f : r.files) {
        const int ctx = context.value(f.path, kDefaultContext);
        if (ctx <= kDefaultContext || f.binary)
            continue;
        QStringList args = diffArgs(base, ctx);
        args << QStringLiteral("--");
        if (!f.oldPath.isEmpty())
            args << f.oldPath;
        args << f.path;
        const GitRun one = git(root, args);
        if (one.code != 0)
            continue;
        const QList<GitDiffFile> again = parseGitDiff(one.out);
        for (const GitDiffFile &g : again)
            if (g.path == f.path) {
                f.hunks = g.hunks;
                break;
            }
    }
    // New files git does not track yet.
    const GitRun others = git(root, {QStringLiteral("ls-files"), QStringLiteral("--others"),
                                     QStringLiteral("--exclude-standard"), QStringLiteral("-z")});
    if (others.code == 0) {
        int read = 0;
        const QDir dir(root);
        for (const QByteArray &name : others.out.split('\0')) {
            if (name.isEmpty())
                continue;
            const QString path = QString::fromUtf8(name);
            QFile file(dir.filePath(path));
            if (read >= kUntrackedFiles || file.size() > kUntrackedBytes ||
                !file.open(QIODevice::ReadOnly)) {
                r.files.append(untrackedFileDiff(path, {}, true));
                continue;
            }
            ++read;
            const QByteArray data = file.readAll();
            const bool binary = data.contains('\0');
            r.files.append(
                untrackedFileDiff(path, binary ? QString() : QString::fromUtf8(data), binary));
        }
    }
    return r;
}

void ProjectDiffModel::load(const QString &root)
{
    const QString native = QDir::fromNativeSeparators(root);
    if (native.isEmpty())
        return;
    if (native != m_root) { // another project: its own state
        m_root = native;
        m_collapsed.clear();
        m_context.clear();
        m_unlimited.clear();
        beginResetModel();
        m_files.clear();
        m_rows.clear();
        endResetModel();
        m_loaded = false;
        m_error.clear();
        emit changed();
    }
    if (m_loading) { // one read at a time; the latest request reads once more
        m_again = true;
        return;
    }
    m_loading = true;
    emit loadingChanged();
    const int generation = ++m_generation;
    if (m_demo) {
        Result r;
        r.files = parseGitDiff(QByteArray(kDemoDiff));
        for (GitDiffFile &f : r.files)
            if (f.path.startsWith(QLatin1String("tests/")))
                f.status = QStringLiteral("?");
        QMetaObject::invokeMethod(
            this,
            [this, r, generation] {
                if (generation == m_generation)
                    apply(r);
            },
            Qt::QueuedConnection);
        return;
    }
    QPointer<ProjectDiffModel> self(this);
    const QString rootCopy = m_root;
    const QHash<QString, int> context = m_context;
    QThreadPool::globalInstance()->start([self, rootCopy, context, generation] {
        const Result r = read(rootCopy, context);
        QMetaObject::invokeMethod(
            self.data(),
            [self, r, generation, rootCopy] {
                if (!self || generation != self->m_generation || rootCopy != self->m_root)
                    return;
                self->apply(r);
            },
            Qt::QueuedConnection);
    });
}

void ProjectDiffModel::apply(const Result &r)
{
    m_files = r.files;
    m_error = r.error;
    m_loaded = true;
    int top = 1;
    for (const GitDiffFile &f : std::as_const(m_files))
        for (const GitDiffHunk &h : f.hunks)
            top = std::max({top, h.oldStart + h.oldCount, h.newStart + h.newCount});
    m_digits = int(QString::number(top).size());
    rebuild();
    m_loading = false;
    emit loadingChanged();
    if (m_again) {
        m_again = false;
        load(m_root);
    }
}

void ProjectDiffModel::rebuild()
{
    QList<Row> rows;
    for (int fi = 0; fi < m_files.size(); ++fi) {
        const GitDiffFile &f = m_files.at(fi);
        rows.append({Kind::File, fi});
        if (m_collapsed.contains(f.path))
            continue;
        if (f.binary) {
            rows.append({Kind::Binary, fi});
            continue;
        }
        if (f.hunks.isEmpty()) {
            rows.append({Kind::Empty, fi});
            continue;
        }
        const bool limited = !m_unlimited.contains(f.path);
        int shown = 0, total = 0;
        for (const GitDiffHunk &h : f.hunks)
            total += int(h.lines.size());
        int prevOldEnd = 1; // the first old line after the previous hunk
        for (int hi = 0; hi < f.hunks.size(); ++hi) {
            const GitDiffHunk &h = f.hunks.at(hi);
            const int hunkOld = h.oldCount == 0 ? h.oldStart + 1 : h.oldStart;
            const int hidden = f.status == QLatin1String("?") ? 0 : hunkOld - prevOldEnd;
            if (hi > 0 || hidden > 0)
                rows.append({Kind::Gap, fi, hi, -1, std::max(0, hidden)});
            prevOldEnd = hunkOld + h.oldCount;
            for (int li = 0; li < h.lines.size(); ++li) {
                if (limited && shown >= kLineLimit) {
                    rows.append({Kind::More, fi, hi, li, total - shown});
                    hi = int(f.hunks.size()); // ends both loops
                    break;
                }
                rows.append({Kind::Line, fi, hi, li});
                ++shown;
            }
        }
    }
    beginResetModel();
    m_rows = std::move(rows);
    endResetModel();
    emit changed();
}

int ProjectDiffModel::added() const
{
    int n = 0;
    for (const GitDiffFile &f : m_files)
        n += f.added;
    return n;
}

int ProjectDiffModel::removed() const
{
    int n = 0;
    for (const GitDiffFile &f : m_files)
        n += f.removed;
    return n;
}

bool ProjectDiffModel::allCollapsed() const
{
    for (const GitDiffFile &f : m_files)
        if (!m_collapsed.contains(f.path))
            return false;
    return !m_files.isEmpty();
}

void ProjectDiffModel::toggle(const QString &path)
{
    if (!m_collapsed.remove(path))
        m_collapsed.insert(path);
    rebuild();
}

void ProjectDiffModel::setAllCollapsed(bool collapsed)
{
    m_collapsed.clear();
    if (collapsed)
        for (const GitDiffFile &f : std::as_const(m_files))
            m_collapsed.insert(f.path);
    rebuild();
}

void ProjectDiffModel::expandContext(const QString &path)
{
    m_context.insert(path, m_context.value(path, kDefaultContext) + kContextStep);
    if (!m_demo)
        load(m_root);
}

void ProjectDiffModel::showMore(const QString &path)
{
    m_unlimited.insert(path);
    rebuild();
}

int ProjectDiffModel::headerRow(int row) const
{
    if (row < 0 || row >= m_rows.size())
        return -1;
    const int file = m_rows.at(row).file;
    while (row > 0 && !(m_rows.at(row).kind == Kind::File && m_rows.at(row).file == file))
        --row;
    return row;
}

int ProjectDiffModel::nextHeaderRow(int row) const
{
    for (int r = std::max(0, row + 1); r < m_rows.size(); ++r)
        if (m_rows.at(r).kind == Kind::File)
            return r;
    return -1;
}

QVariantMap ProjectDiffModel::fileAt(int row) const
{
    if (row < 0 || row >= m_rows.size())
        return {};
    const GitDiffFile &f = m_files.at(m_rows.at(row).file);
    return {{"path", f.path},       {"oldPath", f.oldPath},
            {"status", f.status},   {"added", f.added},
            {"removed", f.removed}, {"collapsed", m_collapsed.contains(f.path)},
            {"row", headerRow(row)}};
}

int ProjectDiffModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant ProjectDiffModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &r = m_rows.at(index.row());
    const GitDiffFile &f = m_files.at(r.file);
    switch (role) {
    case KindRole:
        switch (r.kind) {
        case Kind::File:
            return QStringLiteral("file");
        case Kind::Gap:
            return QStringLiteral("gap");
        case Kind::Line:
            return QStringLiteral("line");
        case Kind::More:
            return QStringLiteral("more");
        case Kind::Binary:
            return QStringLiteral("binary");
        case Kind::Empty:
            return QStringLiteral("empty");
        }
        return {};
    case PathRole:
        return f.path;
    case OldPathRole:
        return f.oldPath;
    case StatusRole:
        return f.status;
    case AddedRole:
        return f.added;
    case RemovedRole:
        return f.removed;
    case CollapsedRole:
        return m_collapsed.contains(f.path);
    case CountRole:
        return r.count;
    case FirstRole:
        return index.row() > 0 && m_rows.at(index.row() - 1).kind == Kind::File;
    case SectionRole:
        return r.hunk >= 0 && r.hunk < f.hunks.size() ? f.hunks.at(r.hunk).section : QString();
    default:
        break;
    }
    if (r.kind != Kind::Line)
        return role == SignRole || role == TextRole ? QVariant(QString()) : QVariant(0);
    const GitDiffLine &l = f.hunks.at(r.hunk).lines.at(r.line);
    switch (role) {
    case SignRole:
        return QString(QLatin1Char(l.sign));
    case TextRole:
        return l.text;
    case OldNoRole:
        return l.oldNo;
    case NewNoRole:
        return l.newNo;
    default:
        return {};
    }
}

QHash<int, QByteArray> ProjectDiffModel::roleNames() const
{
    return {{KindRole, "kind"},           {PathRole, "path"},   {OldPathRole, "oldPath"},
            {StatusRole, "status"},       {AddedRole, "added"}, {RemovedRole, "removed"},
            {CollapsedRole, "collapsed"}, {SignRole, "sign"},   {TextRole, "text"},
            {OldNoRole, "oldNo"},         {NewNoRole, "newNo"}, {CountRole, "count"},
            {SectionRole, "section"},     {FirstRole, "first"}};
}

} // namespace skyrix
