#include "tools/LspTool.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTextStream>

#include "lsp/LspHost.h"

#include <algorithm>

namespace skyrix {

namespace {

QString relative(const QString &path, const QString &root)
{
    const QString rel = QDir(root).relativeFilePath(path);
    return rel.startsWith(QLatin1String("..")) ? QDir::toNativeSeparators(path) : rel;
}

// The text of line `line` (0-based) of a file, trimmed; cached per call.
QString lineOf(const QString &path, int line, QHash<QString, QStringList> &cache)
{
    if (!cache.contains(path)) {
        QFile f(path);
        QStringList lines;
        if (QFileInfo(path).size() < 4 * 1024 * 1024 && f.open(QIODevice::ReadOnly))
            lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
        cache.insert(path, lines);
    }
    return cache.value(path).value(line).trimmed().left(160);
}

const char *severityName(int s)
{
    switch (s) {
    case 1:
        return "error";
    case 2:
        return "warning";
    case 3:
        return "info";
    default:
        return "hint";
    }
}

const char *symbolKind(int k)
{
    static const char *names[] = {
        "",         "file",     "module",        "namespace",   "package",     "class",
        "method",   "property", "field",         "constructor", "enum",        "interface",
        "function", "variable", "constant",      "string",      "number",      "boolean",
        "array",    "object",   "key",           "null",        "enum member", "struct",
        "event",    "operator", "type parameter"};
    return k > 0 && k < int(std::size(names)) ? names[k] : "symbol";
}

void symbolLines(const QJsonArray &list, int depth, QStringList &out)
{
    for (const auto &v : list) {
        const QJsonObject s = v.toObject();
        // DocumentSymbol (range) or SymbolInformation (location.range).
        const QJsonObject range =
            s.contains("selectionRange") ? s.value("selectionRange").toObject()
            : s.contains("range")        ? s.value("range").toObject()
                                         : s.value("location").toObject().value("range").toObject();
        const int line = range.value("start").toObject().value("line").toInt() + 1;
        QString text = QString(depth * 2, QLatin1Char(' ')) +
                       QString::fromLatin1(symbolKind(s.value("kind").toInt())) + QLatin1Char(' ') +
                       s.value("name").toString();
        if (!s.value("detail").toString().isEmpty())
            text += QStringLiteral("  ") + s.value("detail").toString().left(80);
        out << text + QStringLiteral("  (line %1)").arg(line);
        if (out.size() > 400)
            return;
        symbolLines(s.value("children").toArray(), depth + 1, out);
    }
}

class LspJob : public ToolJob {
public:
    using ToolJob::ToolJob;
    void cancel() override { cancelled = true; }
    void finish(const ToolResult &r)
    {
        if (cancelled || over)
            return;
        over = true;
        emit finished(r);
    }
    bool cancelled = false, over = false;
};

ToolResult error(const QString &text) { return {text, true, QStringLiteral("failed")}; }

} // namespace

QString LspTool::description() const
{
    return QStringLiteral(
        "Asks the project's language server (TypeScript/JavaScript, Python, C/C++, Rust, Go, or "
        "one the "
        "user configured) about code. Operations: `diagnostics` (errors and warnings of a file), "
        "`definition` (where the symbol at a position is defined), `references` (every use of it), "
        "`hover` (its type and documentation), `symbols` (the outline of a file). Positions are "
        "1-based "
        "line and character, as read_file numbers lines. Prefer it over grep to follow a symbol, "
        "and run "
        "`diagnostics` after changing a file to see whether it still compiles.");
}

QJsonObject LspTool::inputSchema() const
{
    return QJsonObject{
        {"type", "object"},
        {"properties",
         QJsonObject{
             {"operation", QJsonObject{{"type", "string"},
                                       {"enum", QJsonArray{"diagnostics", "definition",
                                                           "references", "hover", "symbols"}}}},
             {"path",
              QJsonObject{{"type", "string"}, {"description", "File, relative to the project"}}},
             {"line", QJsonObject{{"type", "integer"},
                                  {"description", "1-based line (definition, references, hover)"}}},
             {"character",
              QJsonObject{{"type", "integer"}, {"description", "1-based column of the symbol"}}}}},
        {"required", QJsonArray{"operation", "path"}}};
}

QString LspTool::title(const QJsonObject &input) const
{
    QString t =
        input.value("operation").toString() + QLatin1Char(' ') + input.value("path").toString();
    if (input.contains("line"))
        t += QLatin1Char(':') + QString::number(input.value("line").toInt());
    return t;
}

QStringList LspTool::paths(const QJsonObject &input, const ToolContext &ctx) const
{
    return {resolvePath(ctx, input.value("path").toString())};
}

QString LspTool::formatDiagnostics(const QList<LspDiagnostic> &list, int max)
{
    QList<LspDiagnostic> sorted = list;
    std::stable_sort(
        sorted.begin(), sorted.end(), [](const LspDiagnostic &a, const LspDiagnostic &b) {
            return a.severity != b.severity ? a.severity < b.severity : a.line < b.line;
        });
    QStringList out;
    for (const LspDiagnostic &d : sorted) {
        if (out.size() >= max) {
            out << QStringLiteral("… and %1 more").arg(sorted.size() - max);
            break;
        }
        QString text =
            QStringLiteral("%1:%2 %3: %4")
                .arg(d.line + 1)
                .arg(d.character + 1)
                .arg(QString::fromLatin1(severityName(d.severity)), d.message.simplified());
        if (!d.source.isEmpty() || !d.code.isEmpty())
            text += QStringLiteral(" [%1]").arg(QStringList({d.source, d.code})
                                                    .filter(QRegularExpression("."))
                                                    .join(QLatin1Char(' ')));
        out << text;
    }
    return out.join(QLatin1Char('\n'));
}

QString LspTool::formatLocations(const QJsonValue &result, const QString &root, int max)
{
    QJsonArray list = result.isArray() ? result.toArray() : QJsonArray();
    if (result.isObject())
        list.append(result);
    QHash<QString, QStringList> cache;
    QStringList out;
    for (const auto &v : list) {
        if (out.size() >= max) {
            out << QStringLiteral("… and %1 more").arg(list.size() - max);
            break;
        }
        const QJsonObject o = v.toObject();
        // Location {uri, range} or LocationLink {targetUri, targetSelectionRange}.
        const QString uri =
            o.contains("targetUri") ? o.value("targetUri").toString() : o.value("uri").toString();
        const QJsonObject range = o.contains("targetSelectionRange")
                                      ? o.value("targetSelectionRange").toObject()
                                      : o.value("range").toObject();
        const QJsonObject start = range.value("start").toObject();
        const QString path = LspClient::pathFor(uri);
        const int line = start.value("line").toInt();
        out << QStringLiteral("%1:%2:%3  %4")
                   .arg(relative(path, root))
                   .arg(line + 1)
                   .arg(start.value("character").toInt() + 1)
                   .arg(lineOf(path, line, cache));
    }
    return out.join(QLatin1Char('\n'));
}

QString LspTool::formatHover(const QJsonValue &result)
{
    const QJsonValue contents = result.toObject().value("contents");
    QStringList parts;
    auto add = [&parts](const QJsonValue &v) {
        if (v.isString())
            parts << v.toString();
        else if (v.isObject()) // MarkupContent {kind, value} or MarkedString {language, value}
            parts << v.toObject().value("value").toString();
    };
    if (contents.isArray())
        for (const auto &v : contents.toArray())
            add(v);
    else
        add(contents);
    return parts.join(QStringLiteral("\n\n")).trimmed();
}

QString LspTool::formatSymbols(const QJsonValue &result)
{
    QStringList out;
    symbolLines(result.toArray(), 0, out);
    return out.join(QLatin1Char('\n'));
}

ToolJob *LspTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    const QString op = input.value("operation").toString();
    const QString path = resolvePath(ctx, input.value("path").toString());
    if (!m_host)
        return new ImmediateJob(error(QStringLiteral("Language servers are not available.")),
                                parent);
    if (!isInsideProject(ctx, path))
        return new ImmediateJob(error(QStringLiteral("The file is outside the project.")), parent);
    if (!QFileInfo(path).isFile())
        return new ImmediateJob(
            error(QStringLiteral("%1 does not exist.").arg(input.value("path").toString())),
            parent);
    const bool positioned = op == QLatin1String("definition") ||
                            op == QLatin1String("references") || op == QLatin1String("hover");
    if (!positioned && op != QLatin1String("diagnostics") && op != QLatin1String("symbols"))
        return new ImmediateJob(error(QStringLiteral("Unknown operation \"%1\".").arg(op)), parent);
    if (positioned && (input.value("line").toInt() < 1 || input.value("character").toInt() < 1))
        return new ImmediateJob(
            error(QStringLiteral("%1 needs line and character (1-based).").arg(op)), parent);
    QString why;
    LspClient *client = m_host->client(ctx.projectRoot, path, &why);
    if (!client)
        return new ImmediateJob(error(why), parent);

    auto *job = new LspJob(parent);
    QPointer<LspJob> j(job);
    const QString root = ctx.projectRoot;
    const QString rel = relative(path, root);
    if (op == QLatin1String("diagnostics")) {
        // A first analysis (a server just started) can take a while.
        m_host->diagnostics(
            client, path, 15000,
            [j, client = QPointer<LspClient>(client), rel](const QList<LspDiagnostic> &list,
                                                           bool fresh) {
                if (!j)
                    return;
                if (client && client->state() == LspClient::State::Failed)
                    return j->finish(error(client->error()));
                int errors = 0;
                for (const auto &d : list)
                    errors += d.severity == 1;
                ToolResult r;
                r.content =
                    list.isEmpty()
                        ? (fresh
                               ? QStringLiteral("No problems in %1.").arg(rel)
                               : QStringLiteral("The language server reported nothing for %1 yet.")
                                     .arg(rel))
                        : QStringLiteral("%1:\n").arg(rel) + formatDiagnostics(list);
                r.meta = list.isEmpty() ? QStringLiteral("no problems")
                                        : QStringLiteral("%1 errors, %2 others")
                                              .arg(errors)
                                              .arg(list.size() - errors);
                j->finish(r);
            });
        return job;
    }
    client->sync(path);
    QJsonObject params{{"textDocument", QJsonObject{{"uri", LspClient::uriFor(path)}}}};
    QString method = QStringLiteral("textDocument/documentSymbol");
    if (positioned) {
        params.insert("position", QJsonObject{{"line", input.value("line").toInt() - 1},
                                              {"character", input.value("character").toInt() - 1}});
        method = op == QLatin1String("definition")   ? QStringLiteral("textDocument/definition")
                 : op == QLatin1String("references") ? QStringLiteral("textDocument/references")
                                                     : QStringLiteral("textDocument/hover");
        if (op == QLatin1String("references"))
            params.insert("context", QJsonObject{{"includeDeclaration", true}});
    }
    client->request(method, params, [j, op, root](const QJsonValue &result, const QString &err) {
        if (!j)
            return;
        if (!err.isEmpty())
            return j->finish(error(err));
        ToolResult r;
        if (op == QLatin1String("hover")) {
            r.content = formatHover(result);
            if (r.content.isEmpty())
                r.content = QStringLiteral("Nothing known about that position.");
        } else if (op == QLatin1String("symbols")) {
            r.content = formatSymbols(result);
            if (r.content.isEmpty())
                r.content = QStringLiteral("No symbols.");
            r.meta = QStringLiteral("%1 symbols").arg(r.content.count(QLatin1Char('\n')) + 1);
        } else {
            r.content = formatLocations(result, root);
            const int n = r.content.isEmpty() ? 0 : int(r.content.count(QLatin1Char('\n')) + 1);
            if (r.content.isEmpty())
                r.content = op == QLatin1String("definition")
                                ? QStringLiteral("No definition found at that position.")
                                : QStringLiteral("No references found.");
            r.meta = QStringLiteral("%1 found").arg(n);
        }
        j->finish(r);
    });
    return job;
}

// --- lsp_rename ------------------------------------------------------------------

QString LspRenameTool::description() const
{
    return QStringLiteral(
        "Rename a symbol (variable, function, class, …) everywhere it is used, as the project's "
        "language server knows it: give the file and the 1-based line and character of the "
        "symbol, and the new name. Safer than search and replace.");
}

QJsonObject LspRenameTool::inputSchema() const
{
    return QJsonObject{
        {"type", "object"},
        {"properties",
         QJsonObject{
             {"path", QJsonObject{{"type", "string"},
                                  {"description", "File, relative to the project root"}}},
             {"line", QJsonObject{{"type", "integer"}, {"description", "1-based line"}}},
             {"character", QJsonObject{{"type", "integer"}, {"description", "1-based character"}}},
             {"new_name", QJsonObject{{"type", "string"}, {"description", "The new name"}}}}},
        {"required", QJsonArray{"path", "line", "character", "new_name"}}};
}

QString LspRenameTool::title(const QJsonObject &input) const
{
    return QStringLiteral("%1 → %2").arg(input.value("path").toString(),
                                         input.value("new_name").toString());
}

QStringList LspRenameTool::paths(const QJsonObject &input, const ToolContext &ctx) const
{
    return {resolvePath(ctx, input.value("path").toString())};
}

QStringList LspRenameTool::applyWorkspaceEdit(const QJsonObject &edit, const QString &root,
                                              QString *err, int *count,
                                              const std::function<void(const QString &)> &before)
{
    // Edits per file, from either form of the WorkspaceEdit.
    QHash<QString, QJsonArray> perFile;
    const QJsonObject changes = edit.value("changes").toObject();
    for (auto it = changes.begin(); it != changes.end(); ++it)
        perFile[LspClient::pathFor(it.key())] = it.value().toArray();
    for (const auto &v : edit.value("documentChanges").toArray()) {
        const QJsonObject d = v.toObject();
        if (!d.contains("edits")) {
            *err = QStringLiteral("The rename would create, move or delete files: not applied.");
            return {};
        }
        const QString path =
            LspClient::pathFor(d.value("textDocument").toObject().value("uri").toString());
        for (const auto &e : d.value("edits").toArray())
            perFile[path].append(e);
    }
    const QDir dir(root);
    QHash<QString, QString> results;
    int edits = 0;
    for (auto it = perFile.cbegin(); it != perFile.cend(); ++it) {
        const QString path = QDir::cleanPath(it.key());
        const QString rel = dir.relativeFilePath(path);
        if (rel.startsWith(QLatin1String("..")) || QDir::isAbsolutePath(rel)) {
            *err = QStringLiteral("The rename reaches outside the project (%1): not applied.")
                       .arg(QDir::toNativeSeparators(path));
            return {};
        }
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            *err = QStringLiteral("Cannot read %1.").arg(rel);
            return {};
        }
        QString text = QString::fromUtf8(f.readAll());
        // Line starts, to turn (line, character) into offsets.
        QList<qsizetype> starts{0};
        for (qsizetype i = 0; i < text.size(); ++i)
            if (text.at(i) == QLatin1Char('\n'))
                starts << i + 1;
        auto offset = [&](const QJsonObject &pos) {
            const int line = pos.value("line").toInt();
            const qsizetype base = line < starts.size() ? starts[line] : text.size();
            return std::min<qsizetype>(base + pos.value("character").toInt(), text.size());
        };
        QList<std::tuple<qsizetype, qsizetype, QString>> list;
        for (const auto &e : it.value()) {
            const QJsonObject o = e.toObject();
            const QJsonObject range = o.value("range").toObject();
            list.append({offset(range.value("start").toObject()),
                         offset(range.value("end").toObject()), o.value("newText").toString()});
        }
        // From the end, so earlier offsets stay right.
        std::sort(list.begin(), list.end(),
                  [](const auto &a, const auto &b) { return std::get<0>(a) > std::get<0>(b); });
        for (const auto &[a, b, t] : list)
            text.replace(a, b - a, t);
        edits += int(list.size());
        results.insert(path, text);
    }
    QStringList changed;
    for (auto it = results.cbegin(); it != results.cend(); ++it) {
        if (before)
            before(it.key()); // kept for rewind before it changes
        QSaveFile f(it.key());
        if (!f.open(QIODevice::WriteOnly) || f.write(it.value().toUtf8()) < 0 || !f.commit()) {
            *err = QStringLiteral("Cannot write %1.").arg(dir.relativeFilePath(it.key()));
            return changed;
        }
        changed << dir.relativeFilePath(it.key());
    }
    if (count)
        *count = edits;
    changed.sort();
    return changed;
}

ToolJob *LspRenameTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    const QString path = resolvePath(ctx, input.value("path").toString());
    const QString newName = input.value("new_name").toString().trimmed();
    if (!m_host)
        return new ImmediateJob(error(QStringLiteral("Language servers are not available.")),
                                parent);
    if (!isInsideProject(ctx, path) || !QFileInfo(path).isFile())
        return new ImmediateJob(error(QStringLiteral("No such file in the project.")), parent);
    if (newName.isEmpty() || input.value("line").toInt() < 1 ||
        input.value("character").toInt() < 1)
        return new ImmediateJob(
            error(QStringLiteral("Give line and character (1-based) and new_name.")), parent);
    QString why;
    LspClient *client = m_host->client(ctx.projectRoot, path, &why);
    if (!client)
        return new ImmediateJob(error(why), parent);
    client->sync(path);
    auto *job = new LspJob(parent);
    QPointer<LspJob> j(job);
    const QString root = ctx.projectRoot;
    const auto before = ctx.beforeWrite;
    client->request(
        QStringLiteral("textDocument/rename"),
        {{"textDocument", QJsonObject{{"uri", LspClient::uriFor(path)}}},
         {"position", QJsonObject{{"line", input.value("line").toInt() - 1},
                                  {"character", input.value("character").toInt() - 1}}},
         {"newName", newName}},
        [j, root, newName, before](const QJsonValue &result, const QString &err) {
            if (!j)
                return;
            if (!err.isEmpty())
                return j->finish(error(err));
            if (!result.isObject())
                return j->finish(error(QStringLiteral("Nothing to rename at that position.")));
            QString applyError;
            int count = 0;
            const QStringList changed =
                applyWorkspaceEdit(result.toObject(), root, &applyError, &count, before);
            if (!applyError.isEmpty())
                return j->finish(error(applyError));
            ToolResult r;
            r.content = QStringLiteral("Renamed to %1: %2 places in %3")
                            .arg(newName)
                            .arg(count)
                            .arg(changed.join(QStringLiteral(", ")));
            r.meta = QStringLiteral("%1 files").arg(changed.size());
            j->finish(r);
        },
        30000);
    return job;
}

} // namespace skyrix
