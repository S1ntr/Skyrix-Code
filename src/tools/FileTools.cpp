#include "tools/FileTools.h"

#include "core/EditPatch.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>

#include <algorithm>

namespace skyrix {

// --- Shared helpers ------------------------------------------------------------

QString resolvePath(const ToolContext &ctx, const QString &path)
{
    const QString p = path.trimmed().isEmpty() ? QStringLiteral(".") : path.trimmed();
    return QDir::cleanPath(QDir(ctx.projectRoot).absoluteFilePath(p));
}

bool isInsideProject(const ToolContext &ctx, const QString &absPath)
{
    const QString root = QDir::cleanPath(ctx.projectRoot);
    if (root.isEmpty())
        return false;
#ifdef Q_OS_WIN
    const Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
    return absPath.compare(root, cs) == 0 ||
           absPath.startsWith(root.endsWith(QLatin1Char('/')) ? root : root + QLatin1Char('/'), cs);
}

namespace {

constexpr qint64 kMaxReadBytes = 10 * 1024 * 1024;
constexpr qint64 kMaxGrepFileBytes = 2 * 1024 * 1024;
constexpr int kMaxLineChars = 2000;

ToolResult error(const QString &message) { return {message, true, QObject::tr("error")}; }

QString relative(const ToolContext &ctx, const QString &abs)
{
    if (!isInsideProject(ctx, abs))
        return QDir::toNativeSeparators(abs);
    const QString rel = QDir(ctx.projectRoot).relativeFilePath(abs);
    return rel.isEmpty() ? QStringLiteral(".") : rel;
}

bool looksBinary(const QByteArray &head) { return head.contains('\0'); }

// Reads a text file. `error` is set on failure.
QString readText(const QString &abs, QString *error, qint64 maxBytes = kMaxReadBytes)
{
    QFileInfo fi(abs);
    if (!fi.exists()) {
        *error = QObject::tr("File does not exist: %1").arg(QDir::toNativeSeparators(abs));
        return {};
    }
    if (fi.isDir()) {
        *error = QObject::tr("%1 is a directory; use list_dir.").arg(QDir::toNativeSeparators(abs));
        return {};
    }
    if (fi.size() > maxBytes) {
        *error = QObject::tr("File is too large (%1 MB).").arg(fi.size() / (1024 * 1024));
        return {};
    }
    QFile f(abs);
    if (!f.open(QIODevice::ReadOnly)) {
        *error = f.errorString();
        return {};
    }
    const QByteArray bytes = f.readAll();
    if (looksBinary(bytes.left(8192))) {
        *error = QObject::tr("%1 is a binary file.").arg(QDir::toNativeSeparators(abs));
        return {};
    }
    return QString::fromUtf8(bytes);
}

bool writeText(const QString &abs, const QString &text, QString *error)
{
    QDir().mkpath(QFileInfo(abs).absolutePath());
    QSaveFile f(abs); // atomic replace: a failed write never leaves half a file
    if (!f.open(QIODevice::WriteOnly)) {
        *error = f.errorString();
        return false;
    }
    f.write(text.toUtf8());
    if (!f.commit()) {
        *error = f.errorString();
        return false;
    }
    return true;
}

QString diffMeta(const LineDiff &d)
{
    return QStringLiteral("+%1 −%2").arg(d.added).arg(d.removed);
}

QJsonObject schema(const QJsonObject &properties, const QStringList &required)
{
    return {{"type", "object"},
            {"properties", properties},
            {"required", QJsonArray::fromStringList(required)}};
}

QJsonObject prop(const char *type, const QString &description)
{
    return {{"type", QString::fromLatin1(type)}, {"description", description}};
}

bool skipDir(const QString &name)
{
    return name == QLatin1String(".git") || name == QLatin1String("node_modules");
}

} // namespace

LineDiff diffLines(const QString &before, const QString &after, int maxPreviewLines)
{
    // A trailing newline ends the last line; it is not an extra empty line.
    auto lines = [](const QString &text) {
        QStringList l = text.split(QLatin1Char('\n'));
        if (!l.isEmpty() && l.last().isEmpty())
            l.removeLast();
        return l;
    };
    const QStringList a = lines(before);
    const QStringList b = lines(after);
    qsizetype pre = 0;
    while (pre < a.size() && pre < b.size() && a[pre] == b[pre])
        ++pre;
    qsizetype suf = 0;
    while (suf < a.size() - pre && suf < b.size() - pre &&
           a[a.size() - 1 - suf] == b[b.size() - 1 - suf])
        ++suf;
    LineDiff d;
    d.removed = int(a.size() - pre - suf);
    d.added = int(b.size() - pre - suf);

    QStringList out;
    constexpr int kContext = 2;
    for (qsizetype i = std::max<qsizetype>(0, pre - kContext); i < pre; ++i)
        out << QStringLiteral("  ") + a[i];
    for (qsizetype i = pre; i < a.size() - suf; ++i)
        out << QStringLiteral("- ") + a[i];
    for (qsizetype i = pre; i < b.size() - suf; ++i)
        out << QStringLiteral("+ ") + b[i];
    for (qsizetype i = b.size() - suf; i < std::min(b.size(), b.size() - suf + kContext); ++i)
        out << QStringLiteral("  ") + b[i];
    if (out.size() > maxPreviewLines) {
        const qsizetype hidden = out.size() - maxPreviewLines;
        out = out.mid(0, maxPreviewLines);
        out << QObject::tr("  … %1 more lines").arg(hidden);
    }
    for (QString &l : out)
        l.remove(QLatin1Char('\r'));
    d.preview = out.join(QLatin1Char('\n'));
    return d;
}

// --- read_file -----------------------------------------------------------------

QString ReadFileTool::description() const
{
    return QStringLiteral(
        "Read a text file from the project. Returns lines prefixed with their 1-based line "
        "number and a tab. Reads up to 2000 lines; use offset/limit for longer files. Paths "
        "are relative to the project root.");
}

QJsonObject ReadFileTool::inputSchema() const
{
    return schema({{"path", prop("string", "File path, relative to the project root.")},
                   {"offset", prop("integer", "1-based line to start from.")},
                   {"limit", prop("integer", "Maximum number of lines to read.")}},
                  {"path"});
}

QString ReadFileTool::title(const QJsonObject &input) const
{
    return input.value("path").toString();
}

QStringList ReadFileTool::paths(const QJsonObject &input, const ToolContext &ctx) const
{
    return {resolvePath(ctx, input.value("path").toString())};
}

ToolJob *ReadFileTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    return new ImmediateJob(run(input, ctx), parent);
}

ToolResult ReadFileTool::run(const QJsonObject &input, const ToolContext &ctx)
{
    const QString abs = resolvePath(ctx, input.value("path").toString());
    QString err;
    const QString text = readText(abs, &err);
    if (!err.isEmpty())
        return error(err);
    QStringList lines = text.split(QLatin1Char('\n'));
    if (text.endsWith(QLatin1Char('\n')))
        lines.removeLast();
    const int total = int(lines.size());
    const int offset = std::max(1, input.value("offset").toInt(1));
    const int limit = std::clamp(input.value("limit").toInt(2000), 1, 2000);
    if (total == 0)
        return {QObject::tr("(empty file)"), false, QObject::tr("empty")};
    if (offset > total)
        return error(QObject::tr("offset %1 is past the end of the file (%2 lines).")
                         .arg(offset)
                         .arg(total));
    QString out;
    const int last = std::min(total, offset + limit - 1);
    for (int i = offset; i <= last; ++i) {
        QString l = lines[i - 1];
        l.remove(QLatin1Char('\r'));
        if (l.size() > kMaxLineChars)
            l = l.left(kMaxLineChars) + QStringLiteral(" …");
        out += QStringLiteral("%1\t%2\n").arg(i, 6).arg(l);
    }
    if (offset > 1 || last < total)
        out += QObject::tr("(lines %1–%2 of %3)\n").arg(offset).arg(last).arg(total);
    return {out, false, QObject::tr("%n lines", "", int(last - offset + 1))};
}

// --- write_file ----------------------------------------------------------------

QString WriteFileTool::description() const
{
    return QStringLiteral(
        "Create a file or replace its whole content. Parent folders are created. Prefer "
        "edit_file for changes to existing files.");
}

QJsonObject WriteFileTool::inputSchema() const
{
    return schema({{"path", prop("string", "File path, relative to the project root.")},
                   {"content", prop("string", "The complete new file content.")}},
                  {"path", "content"});
}

QString WriteFileTool::title(const QJsonObject &input) const
{
    return input.value("path").toString();
}

QStringList WriteFileTool::paths(const QJsonObject &input, const ToolContext &ctx) const
{
    return {resolvePath(ctx, input.value("path").toString())};
}

QString WriteFileTool::preview(const QJsonObject &input, const ToolContext &ctx) const
{
    const QString abs = resolvePath(ctx, input.value("path").toString());
    QString err;
    const QString before = QFileInfo::exists(abs) ? readText(abs, &err) : QString();
    return diffLines(before, input.value("content").toString()).preview;
}

ToolJob *WriteFileTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    return new ImmediateJob(run(input, ctx), parent);
}

ToolResult WriteFileTool::run(const QJsonObject &input, const ToolContext &ctx)
{
    const QString abs = resolvePath(ctx, input.value("path").toString());
    if (QFileInfo(abs).isDir())
        return error(QObject::tr("%1 is a directory.").arg(QDir::toNativeSeparators(abs)));
    const bool existed = QFileInfo::exists(abs);
    QString err;
    const QString before = existed ? readText(abs, &err) : QString();
    if (!err.isEmpty())
        return error(err);
    const QString content = input.value("content").toString();
    if (!writeText(abs, content, &err))
        return error(err);
    const LineDiff d = diffLines(before, content, 0);
    ToolResult r{existed ? QObject::tr("Updated %1.").arg(relative(ctx, abs))
                         : QObject::tr("Created %1.").arg(relative(ctx, abs)),
                 false, diffMeta(d)};
    r.patch = editPatch(before, content);
    return r;
}

// --- edit_file -----------------------------------------------------------------

QString EditFileTool::description() const
{
    return QStringLiteral(
        "Replace an exact string in a file. old_string must match the file exactly (including "
        "indentation) and be unique unless replace_all is true; include enough surrounding "
        "lines to make it unique. Read the file first.");
}

QJsonObject EditFileTool::inputSchema() const
{
    return schema({{"path", prop("string", "File path, relative to the project root.")},
                   {"old_string", prop("string", "Exact text to replace.")},
                   {"new_string", prop("string", "Replacement text.")},
                   {"replace_all", prop("boolean", "Replace every occurrence.")}},
                  {"path", "old_string", "new_string"});
}

QString EditFileTool::title(const QJsonObject &input) const
{
    return input.value("path").toString();
}

QStringList EditFileTool::paths(const QJsonObject &input, const ToolContext &ctx) const
{
    return {resolvePath(ctx, input.value("path").toString())};
}

QString EditFileTool::apply(QString &text, const QJsonObject &input)
{
    QString oldS = input.value("old_string").toString();
    QString newS = input.value("new_string").toString();
    if (oldS.isEmpty())
        return QObject::tr("old_string is empty; use write_file to create a file.");
    if (oldS == newS)
        return QObject::tr("old_string and new_string are identical.");
    // Files with CRLF endings: match the model's LF text against them.
    if (!text.contains(oldS) && text.contains(QStringLiteral("\r\n")) &&
        !oldS.contains(QStringLiteral("\r\n"))) {
        oldS.replace(QStringLiteral("\n"), QStringLiteral("\r\n"));
        newS.replace(QStringLiteral("\n"), QStringLiteral("\r\n"));
    }
    const qsizetype count = text.count(oldS);
    if (count == 0)
        return QObject::tr("old_string was not found in the file.");
    if (count > 1 && !input.value("replace_all").toBool())
        return QObject::tr("old_string occurs %1 times; add context to make it unique or set "
                           "replace_all.")
            .arg(count);
    if (input.value("replace_all").toBool())
        text.replace(oldS, newS);
    else
        text.replace(text.indexOf(oldS), oldS.size(), newS);
    return {};
}

QString EditFileTool::preview(const QJsonObject &input, const ToolContext &ctx) const
{
    const QString abs = resolvePath(ctx, input.value("path").toString());
    QString err;
    const QString before = readText(abs, &err);
    if (!err.isEmpty())
        return err;
    QString after = before;
    const QString e = apply(after, input);
    return e.isEmpty() ? diffLines(before, after).preview : e;
}

ToolJob *EditFileTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    return new ImmediateJob(run(input, ctx), parent);
}

ToolResult EditFileTool::run(const QJsonObject &input, const ToolContext &ctx)
{
    const QString abs = resolvePath(ctx, input.value("path").toString());
    QString err;
    const QString before = readText(abs, &err);
    if (!err.isEmpty())
        return error(err);
    QString after = before;
    const QString e = apply(after, input);
    if (!e.isEmpty())
        return error(e);
    if (!writeText(abs, after, &err))
        return error(err);
    ToolResult r{QObject::tr("Edited %1.").arg(relative(ctx, abs)), false,
                 diffMeta(diffLines(before, after, 0))};
    r.patch = editPatch(before, after);
    return r;
}

// --- multi_edit ----------------------------------------------------------------

QString MultiEditTool::description() const
{
    return QStringLiteral(
        "Make several exact replacements in one file in one step. Each edit is like edit_file "
        "(old_string unique unless replace_all) and applies to the text after the edits before "
        "it; if any edit fails, nothing is changed. Read the file first.");
}

QJsonObject MultiEditTool::inputSchema() const
{
    QJsonObject item = schema({{"old_string", prop("string", "Exact text to replace.")},
                               {"new_string", prop("string", "Replacement text.")},
                               {"replace_all", prop("boolean", "Replace every occurrence.")}},
                              {"old_string", "new_string"});
    return schema({{"path", prop("string", "File path, relative to the project root.")},
                   {"edits", QJsonObject{{"type", "array"},
                                         {"description", "The replacements, in order."},
                                         {"items", item}}}},
                  {"path", "edits"});
}

QString MultiEditTool::title(const QJsonObject &input) const
{
    return input.value("path").toString();
}

QStringList MultiEditTool::paths(const QJsonObject &input, const ToolContext &ctx) const
{
    return {resolvePath(ctx, input.value("path").toString())};
}

QString MultiEditTool::apply(QString &text, const QJsonObject &input)
{
    const QJsonArray edits = input.value("edits").toArray();
    if (edits.isEmpty())
        return QObject::tr("edits is empty.");
    QString work = text;
    for (qsizetype i = 0; i < edits.size(); ++i)
        if (const QString e = EditFileTool::apply(work, edits[i].toObject()); !e.isEmpty())
            return QObject::tr("Edit %1: %2").arg(i + 1).arg(e);
    text = work;
    return {};
}

QString MultiEditTool::preview(const QJsonObject &input, const ToolContext &ctx) const
{
    QString err;
    const QString before = readText(resolvePath(ctx, input.value("path").toString()), &err);
    if (!err.isEmpty())
        return err;
    QString after = before;
    const QString e = apply(after, input);
    return e.isEmpty() ? diffLines(before, after).preview : e;
}

ToolJob *MultiEditTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    const QString abs = resolvePath(ctx, input.value("path").toString());
    QString err;
    const QString before = readText(abs, &err);
    if (!err.isEmpty())
        return new ImmediateJob(error(err), parent);
    QString after = before;
    if (const QString e = apply(after, input); !e.isEmpty())
        return new ImmediateJob(error(e), parent);
    if (!writeText(abs, after, &err))
        return new ImmediateJob(error(err), parent);
    ToolResult r{QObject::tr("Edited %1.").arg(relative(ctx, abs)), false,
                 diffMeta(diffLines(before, after, 0))};
    r.patch = editPatch(before, after);
    return new ImmediateJob(r, parent);
}

// --- notebook_edit -------------------------------------------------------------

QString NotebookEditTool::description() const
{
    return QStringLiteral(
        "Edit one cell of a Jupyter notebook (.ipynb): replace its source, insert a new cell "
        "before cell_index (or at the end when cell_index equals the cell count), or delete "
        "it. Cells are counted from 0. Read the notebook first.");
}

QJsonObject NotebookEditTool::inputSchema() const
{
    QJsonObject mode = prop("string", "replace (default), insert or delete.");
    mode.insert("enum", QJsonArray{"replace", "insert", "delete"});
    QJsonObject type = prop("string", "code or markdown (for insert; replace keeps the type).");
    type.insert("enum", QJsonArray{"code", "markdown"});
    return schema({{"path", prop("string", "Notebook path, relative to the project root.")},
                   {"cell_index", prop("integer", "The cell, counted from 0.")},
                   {"new_source", prop("string", "The cell's new source.")},
                   {"cell_type", type},
                   {"edit_mode", mode}},
                  {"path", "cell_index"});
}

QString NotebookEditTool::title(const QJsonObject &input) const
{
    return input.value("path").toString();
}

QStringList NotebookEditTool::paths(const QJsonObject &input, const ToolContext &ctx) const
{
    return {resolvePath(ctx, input.value("path").toString())};
}

QString NotebookEditTool::apply(const QString &notebook, const QJsonObject &input, QString *err)
{
    QJsonParseError pe;
    QJsonObject nb = QJsonDocument::fromJson(notebook.toUtf8(), &pe).object();
    if (pe.error != QJsonParseError::NoError || !nb.value("cells").isArray()) {
        *err = QObject::tr("Not a notebook: %1").arg(pe.errorString());
        return {};
    }
    QJsonArray cells = nb.value("cells").toArray();
    const int index = input.value("cell_index").toInt(-1);
    const QString mode = input.value("edit_mode").toString(QStringLiteral("replace"));
    // A cell's source as notebooks keep it: lines, each but the last ending with \n.
    auto lines = [](const QString &source) {
        QJsonArray out;
        const QStringList parts = source.split(QLatin1Char('\n'));
        for (qsizetype i = 0; i < parts.size(); ++i)
            if (i + 1 < parts.size())
                out.append(parts[i] + QLatin1Char('\n'));
            else if (!parts[i].isEmpty())
                out.append(parts[i]);
        return out;
    };
    if (mode == QLatin1String("insert")) {
        if (index < 0 || index > cells.size()) {
            *err = QObject::tr("cell_index %1 is outside 0–%2.").arg(index).arg(cells.size());
            return {};
        }
        const QString type = input.value("cell_type").toString(QStringLiteral("code"));
        QJsonObject cell{{"cell_type", type},
                         {"metadata", QJsonObject()},
                         {"source", lines(input.value("new_source").toString())}};
        if (type == QLatin1String("code")) {
            cell.insert("execution_count", QJsonValue::Null);
            cell.insert("outputs", QJsonArray());
        }
        cells.insert(index, cell);
    } else {
        if (index < 0 || index >= cells.size()) {
            *err = QObject::tr("cell_index %1 is outside 0–%2.").arg(index).arg(cells.size() - 1);
            return {};
        }
        if (mode == QLatin1String("delete")) {
            cells.removeAt(index);
        } else {
            QJsonObject cell = cells[index].toObject();
            cell.insert("source", lines(input.value("new_source").toString()));
            if (cell.value("cell_type").toString() == QLatin1String("code")) {
                cell.insert("outputs", QJsonArray()); // old outputs belong to the old code
                cell.insert("execution_count", QJsonValue::Null);
            }
            cells[index] = cell;
        }
    }
    nb.insert("cells", cells);
    return QString::fromUtf8(QJsonDocument(nb).toJson(QJsonDocument::Indented));
}

ToolJob *NotebookEditTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    const QString abs = resolvePath(ctx, input.value("path").toString());
    QString err;
    const QString before = readText(abs, &err);
    if (!err.isEmpty())
        return new ImmediateJob(error(err), parent);
    const QString after = apply(before, input, &err);
    if (!err.isEmpty())
        return new ImmediateJob(error(err), parent);
    if (!writeText(abs, after, &err))
        return new ImmediateJob(error(err), parent);
    return new ImmediateJob({QObject::tr("Edited %1.").arg(relative(ctx, abs)), false, QString()},
                            parent);
}

// --- list_dir ------------------------------------------------------------------

QString ListDirTool::description() const
{
    return QStringLiteral("List a directory of the project (folders end with /). Defaults to the "
                          "project root.");
}

QJsonObject ListDirTool::inputSchema() const
{
    return schema({{"path", prop("string", "Directory, relative to the project root.")}}, {});
}

QString ListDirTool::title(const QJsonObject &input) const
{
    const QString p = input.value("path").toString();
    return p.isEmpty() ? QStringLiteral(".") : p;
}

QStringList ListDirTool::paths(const QJsonObject &input, const ToolContext &ctx) const
{
    return {resolvePath(ctx, input.value("path").toString())};
}

ToolJob *ListDirTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    return new ImmediateJob(run(input, ctx), parent);
}

ToolResult ListDirTool::run(const QJsonObject &input, const ToolContext &ctx)
{
    const QString abs = resolvePath(ctx, input.value("path").toString());
    QDir dir(abs);
    if (!dir.exists())
        return error(
            QObject::tr("Directory does not exist: %1").arg(QDir::toNativeSeparators(abs)));
    const QFileInfoList entries =
        dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden,
                          QDir::DirsFirst | QDir::Name | QDir::IgnoreCase);
    QStringList out;
    constexpr int kMax = 500;
    for (const QFileInfo &fi : entries) {
        if (fi.isDir() && fi.fileName() == QLatin1String(".git"))
            continue;
        out << (fi.isDir() ? fi.fileName() + QLatin1Char('/') : fi.fileName());
        if (out.size() >= kMax) {
            out << QObject::tr("… (truncated at %n entries)", "", int(kMax));
            break;
        }
    }
    if (out.isEmpty())
        return {QObject::tr("(empty directory)"), false, QObject::tr("empty")};
    return {out.join(QLatin1Char('\n')), false,
            QObject::tr("%n entries", "", int(std::min<qsizetype>(entries.size(), kMax)))};
}

// --- glob ----------------------------------------------------------------------

QString GlobTool::description() const
{
    return QStringLiteral(
        "Find files by glob pattern relative to the project root, e.g. \"**/*.cpp\" or "
        "\"src/**/{*.h,*.cpp}\". Returns paths, most recently modified first. Skips .git and "
        "node_modules.");
}

QJsonObject GlobTool::inputSchema() const
{
    return schema({{"pattern", prop("string", "Glob pattern.")},
                   {"path", prop("string", "Directory to search in (default: project root).")}},
                  {"pattern"});
}

QString GlobTool::title(const QJsonObject &input) const
{
    return input.value("pattern").toString();
}

QStringList GlobTool::paths(const QJsonObject &input, const ToolContext &ctx) const
{
    return {resolvePath(ctx, input.value("path").toString())};
}

QString GlobTool::globToRegex(const QString &glob)
{
    QString re = QStringLiteral("^");
    int braces = 0;
    for (qsizetype i = 0; i < glob.size(); ++i) {
        const QChar c = glob[i];
        if (c == QLatin1Char('*')) {
            if (i + 1 < glob.size() && glob[i + 1] == QLatin1Char('*')) {
                const bool slash = i + 2 < glob.size() && glob[i + 2] == QLatin1Char('/');
                re += slash ? QStringLiteral("(?:.*/)?") : QStringLiteral(".*");
                i += slash ? 2 : 1;
            } else {
                re += QStringLiteral("[^/]*");
            }
        } else if (c == QLatin1Char('?')) {
            re += QStringLiteral("[^/]");
        } else if (c == QLatin1Char('{')) {
            ++braces;
            re += QStringLiteral("(?:");
        } else if (c == QLatin1Char('}') && braces > 0) {
            --braces;
            re += QLatin1Char(')');
        } else if (c == QLatin1Char(',') && braces > 0) {
            re += QLatin1Char('|');
        } else if (c == QLatin1Char('\\')) {
            re += QLatin1Char('/');
        } else {
            re += QRegularExpression::escape(QString(c));
        }
    }
    return re + QLatin1Char('$');
}

ToolJob *GlobTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    return new ImmediateJob(run(input, ctx), parent);
}

ToolResult GlobTool::run(const QJsonObject &input, const ToolContext &ctx)
{
    const QString base = resolvePath(ctx, input.value("path").toString());
    if (!QFileInfo(base).isDir())
        return error(
            QObject::tr("Directory does not exist: %1").arg(QDir::toNativeSeparators(base)));
    QString pattern = input.value("pattern").toString().trimmed();
    if (pattern.isEmpty())
        return error(QObject::tr("pattern is empty."));
#ifdef Q_OS_WIN
    const auto opts = QRegularExpression::CaseInsensitiveOption;
#else
    const auto opts = QRegularExpression::NoPatternOption;
#endif
    const QRegularExpression re(globToRegex(pattern), opts);
    if (!re.isValid())
        return error(QObject::tr("Invalid pattern."));

    struct Hit {
        QString rel;
        QDateTime mtime;
    };
    QList<Hit> hits;
    const QDir baseDir(base);
    QList<QString> stack{base};
    constexpr int kMaxVisited = 200000;
    int visited = 0;
    while (!stack.isEmpty() && visited < kMaxVisited) {
        const QString dir = stack.takeLast();
        const QFileInfoList entries =
            QDir(dir).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
        for (const QFileInfo &fi : entries) {
            ++visited;
            if (fi.isDir()) {
                if (!skipDir(fi.fileName()) && !fi.isSymLink())
                    stack << fi.absoluteFilePath();
                continue;
            }
            const QString rel = baseDir.relativeFilePath(fi.absoluteFilePath());
            if (re.match(rel).hasMatch())
                hits.append({rel, fi.lastModified()});
        }
    }
    std::sort(hits.begin(), hits.end(),
              [](const Hit &a, const Hit &b) { return a.mtime > b.mtime; });
    constexpr int kMax = 500;
    QStringList out;
    for (const Hit &h : hits) {
        out << h.rel;
        if (out.size() >= kMax) {
            out << QObject::tr("… (%1 more)").arg(hits.size() - kMax);
            break;
        }
    }
    if (out.isEmpty())
        return {QObject::tr("No files match."), false, QObject::tr("no matches")};
    return {out.join(QLatin1Char('\n')), false, QObject::tr("%n files", "", int(int(hits.size())))};
}

// --- grep ----------------------------------------------------------------------

QString GrepTool::description() const
{
    return QStringLiteral(
        "Search file contents with a regular expression (PCRE syntax). Returns path:line: text "
        "for each match, at most 200. Optional glob filters files (e.g. \"*.cpp\"). Skips "
        "binary files, files over 2 MB, .git and node_modules.");
}

QJsonObject GrepTool::inputSchema() const
{
    return schema({{"pattern", prop("string", "Regular expression.")},
                   {"path", prop("string", "File or directory (default: project root).")},
                   {"glob", prop("string", "Only files whose path matches this glob.")},
                   {"case_insensitive", prop("boolean", "Ignore case.")}},
                  {"pattern"});
}

QString GrepTool::title(const QJsonObject &input) const
{
    QString t = input.value("pattern").toString();
    if (input.contains("glob"))
        t += QStringLiteral("  ") + input.value("glob").toString();
    return t;
}

QStringList GrepTool::paths(const QJsonObject &input, const ToolContext &ctx) const
{
    return {resolvePath(ctx, input.value("path").toString())};
}

ToolJob *GrepTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    return new ImmediateJob(run(input, ctx), parent);
}

ToolResult GrepTool::run(const QJsonObject &input, const ToolContext &ctx)
{
    const QString base = resolvePath(ctx, input.value("path").toString());
    const QFileInfo baseInfo(base);
    if (!baseInfo.exists())
        return error(QObject::tr("Path does not exist: %1").arg(QDir::toNativeSeparators(base)));
    QRegularExpression::PatternOptions opts = QRegularExpression::UseUnicodePropertiesOption;
    if (input.value("case_insensitive").toBool())
        opts |= QRegularExpression::CaseInsensitiveOption;
    const QRegularExpression re(input.value("pattern").toString(), opts);
    if (!re.isValid() || re.pattern().isEmpty())
        return error(QObject::tr("Invalid regular expression: %1").arg(re.errorString()));
    QRegularExpression fileFilter;
    if (const QString g = input.value("glob").toString(); !g.isEmpty()) {
        QString pattern = g;
        if (!pattern.contains(QLatin1Char('/')))
            pattern.prepend(QStringLiteral("**/"));
        fileFilter = QRegularExpression(GlobTool::globToRegex(pattern),
                                        QRegularExpression::CaseInsensitiveOption);
    }

    QStringList files;
    if (baseInfo.isFile()) {
        files << base;
    } else {
        QList<QString> stack{base};
        while (!stack.isEmpty() && files.size() < 100000) {
            const QString dir = stack.takeLast();
            for (const QFileInfo &fi : QDir(dir).entryInfoList(
                     QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name)) {
                if (fi.isDir()) {
                    if (!skipDir(fi.fileName()) && !fi.isSymLink())
                        stack << fi.absoluteFilePath();
                } else if (fi.size() <= kMaxGrepFileBytes) {
                    files << fi.absoluteFilePath();
                }
            }
        }
        std::sort(files.begin(), files.end());
    }

    constexpr int kMaxMatches = 200;
    QStringList out;
    int matches = 0;
    for (const QString &abs : files) {
        const QString rel = relative(ctx, abs);
        if (fileFilter.isValid() && !fileFilter.pattern().isEmpty() &&
            !fileFilter.match(rel).hasMatch())
            continue;
        QFile f(abs);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QByteArray bytes = f.readAll();
        if (looksBinary(bytes.left(8192)))
            continue;
        const QStringList lines = QString::fromUtf8(bytes).split(QLatin1Char('\n'));
        for (qsizetype i = 0; i < lines.size(); ++i) {
            if (!re.match(lines[i]).hasMatch())
                continue;
            QString l = lines[i].trimmed();
            if (l.size() > 300)
                l = l.left(300) + QStringLiteral(" …");
            out << QStringLiteral("%1:%2: %3").arg(rel).arg(i + 1).arg(l);
            if (++matches >= kMaxMatches)
                break;
        }
        if (matches >= kMaxMatches) {
            out << QObject::tr("… (stopped at %1 matches)").arg(kMaxMatches);
            break;
        }
    }
    if (out.isEmpty())
        return {QObject::tr("No matches."), false, QObject::tr("no matches")};
    return {out.join(QLatin1Char('\n')), false, QObject::tr("%n matches", "", int(matches))};
}

} // namespace skyrix
