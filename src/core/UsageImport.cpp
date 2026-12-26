#include "core/UsageImport.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUrl>
#include <QUuid>
#include <QVariant>

#include <algorithm>

#include "core/UsageStore.h"

namespace skyrix::usageimport {

namespace {

// A turn is recorded right after its last call; clocks and rounding get this much.
constexpr qint64 kTurnSlackMs = 3000;
// A turn this old whose calls are in no history any more keeps its own figures.
constexpr qint64 kSettledMs = 10 * 60 * 1000;

bool any(const Usage &u)
{
    return u.inputTokens > 0 || u.outputTokens > 0 || u.cacheReadTokens > 0 ||
           u.cacheWriteTokens > 0;
}

void add(Usage &to, const Usage &u)
{
    to.inputTokens += u.inputTokens;
    to.outputTokens += u.outputTokens;
    to.cacheReadTokens += u.cacheReadTokens;
    to.cacheWriteTokens += u.cacheWriteTokens;
}

// `a` - `b`, never below zero.
Usage beyond(const Usage &a, const Usage &b)
{
    return {std::max<qint64>(0, a.inputTokens - b.inputTokens),
            std::max<qint64>(0, a.outputTokens - b.outputTokens),
            std::max<qint64>(0, a.cacheReadTokens - b.cacheReadTokens),
            std::max<qint64>(0, a.cacheWriteTokens - b.cacheWriteTokens)};
}

bool below(const Usage &a, const Usage &b)
{
    return a.inputTokens < b.inputTokens || a.outputTokens < b.outputTokens ||
           a.cacheReadTokens < b.cacheReadTokens || a.cacheWriteTokens < b.cacheWriteTokens;
}

void grow(Usage &to, const Usage &u)
{
    to.inputTokens = std::max(to.inputTokens, u.inputTokens);
    to.outputTokens = std::max(to.outputTokens, u.outputTokens);
    to.cacheReadTokens = std::max(to.cacheReadTokens, u.cacheReadTokens);
    to.cacheWriteTokens = std::max(to.cacheWriteTokens, u.cacheWriteTokens);
}

// "claude-opus-5-5[1m]": the same model with a longer context.
QString withoutVariant(QString model)
{
    if (const qsizetype i = model.indexOf(QLatin1Char('[')); i > 0)
        model.truncate(i);
    return model;
}

// Takes the write lock at once: a transaction that reads first could not write any more after
// the app wrote something in between.
bool begin(const QSqlDatabase &db) { return QSqlQuery(db).exec(QStringLiteral("BEGIN IMMEDIATE")); }

// A database connection of this thread, gone with the scope.
class Connection {
public:
    Connection(const QString &file, bool readOnly)
        : m_name(QStringLiteral("usage-import-") + QUuid::createUuid().toString(QUuid::Id128))
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_name);
        db.setConnectOptions(readOnly
                                 ? QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=2000")
                                 : QStringLiteral("QSQLITE_BUSY_TIMEOUT=10000"));
        db.setDatabaseName(file);
        m_ok = db.open();
    }
    ~Connection()
    {
        QSqlDatabase::database(m_name, false).close();
        QSqlDatabase::removeDatabase(m_name);
    }
    Connection(const Connection &) = delete;
    Connection &operator=(const Connection &) = delete;
    bool ok() const { return m_ok; }
    QString name() const { return m_name; }
    QSqlDatabase db() const { return QSqlDatabase::database(m_name); }

private:
    QString m_name;
    bool m_ok = false;
};

// The value of a top-level "timestamp" of a JSON line, without parsing the line (a quote
// inside a string is escaped there, so this never finds one in the conversation's text).
QDateTime lineTime(const QByteArray &line)
{
    static const QByteArray key("\"timestamp\":\"");
    const qsizetype i = line.lastIndexOf(key);
    if (i < 0)
        return {};
    const qsizetype from = i + key.size();
    const qsizetype to = line.indexOf('"', from);
    return to < 0 ? QDateTime()
                  : QDateTime::fromString(QString::fromLatin1(line.mid(from, to - from)),
                                          Qt::ISODateWithMs);
}

// --- Protocol buffers without their schema (Antigravity's history) -----------------------

struct Field {
    quint64 number = 0;
    quint64 value = 0; // varint
    QByteArray bytes;  // length-delimited
};

QList<Field> fieldsOf(const QByteArray &data)
{
    QList<Field> out;
    qsizetype i = 0;
    const auto varint = [&](quint64 *v) {
        *v = 0;
        for (int shift = 0; shift < 64 && i < data.size(); shift += 7) {
            const quint8 b = quint8(data[i++]);
            *v |= quint64(b & 0x7f) << shift;
            if (!(b & 0x80))
                return true;
        }
        return false;
    };
    while (i < data.size()) {
        quint64 tag = 0;
        if (!varint(&tag) || (tag >> 3) == 0)
            return {};
        Field f;
        f.number = tag >> 3;
        switch (tag & 7) {
        case 0:
            if (!varint(&f.value))
                return {};
            break;
        case 1:
            i += 8;
            break;
        case 5:
            i += 4;
            break;
        case 2: {
            quint64 n = 0;
            if (!varint(&n) || n > quint64(data.size() - i))
                return {};
            f.bytes = data.mid(i, qsizetype(n));
            i += qsizetype(n);
            break;
        }
        default:
            return {};
        }
        if (i > data.size())
            return {};
        out << f;
    }
    return out;
}

Field field(const QList<Field> &fields, quint64 number)
{
    for (const Field &f : fields)
        if (f.number == number)
            return f;
    return {};
}

QDateTime protoTime(const QByteArray &timestamp)
{
    const auto t = fieldsOf(timestamp);
    const qint64 secs = qint64(field(t, 1).value);
    return secs > 0
               ? QDateTime::fromMSecsSinceEpoch(secs * 1000 + qint64(field(t, 2).value / 1000000))
               : QDateTime();
}

} // namespace

// --- Claude Code -------------------------------------------------------------------------

ClaudeTranscript readClaude(const QString &file, const QString &cliSession)
{
    ClaudeTranscript out;
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        return out;
    QHash<QString, qsizetype> at; // message id -> index in calls
    QDateTime last;
    while (!f.atEnd()) {
        const QByteArray line = f.readLine();
        const bool assistant = line.contains("\"type\":\"assistant\"");
        const bool totals = !assistant && line.startsWith("{\"type\":\"cost-state\"");
        if (!assistant && !totals) {
            if (const QDateTime t = lineTime(line); t.isValid())
                last = t;
            continue;
        }
        const QJsonObject o = QJsonDocument::fromJson(line).object();
        if (totals) {
            ClaudeTranscript::Checkpoint c;
            c.at = last;
            c.callsUntil = out.calls.size();
            const QJsonObject models = o.value("modelUsage").toObject();
            for (auto it = models.begin(); it != models.end(); ++it) {
                const QJsonObject u = it.value().toObject();
                add(c.totals[withoutVariant(it.key())],
                    {u.value("inputTokens").toInteger(), u.value("outputTokens").toInteger(),
                     u.value("cacheReadInputTokens").toInteger(),
                     u.value("cacheCreationInputTokens").toInteger()});
            }
            out.checkpoints << c;
            continue;
        }
        if (o.value("type").toString() != QLatin1String("assistant"))
            continue;
        const QJsonObject m = o.value("message").toObject();
        const QDateTime time =
            QDateTime::fromString(o.value("timestamp").toString(), Qt::ISODateWithMs);
        if (time.isValid())
            last = time;
        for (const auto &b : m.value("content").toArray())
            if (b.toObject().value("type").toString() == QLatin1String("tool_use"))
                out.toolIds.insert(b.toObject().value("id").toString());
        const QJsonObject u = m.value("usage").toObject();
        const QString id = m.value("id").toString();
        const QString model = withoutVariant(m.value("model").toString());
        if (u.isEmpty() || id.isEmpty() || model == QLatin1String("<synthetic>"))
            continue;
        const Usage usage{u.value("input_tokens").toInteger(), u.value("output_tokens").toInteger(),
                          u.value("cache_read_input_tokens").toInteger(),
                          u.value("cache_creation_input_tokens").toInteger()};
        // One answer is several lines (a line per block) with the same id and figures.
        if (const auto known = at.constFind(id); known != at.cend()) {
            grow(out.calls[*known].usage, usage);
            continue;
        }
        at.insert(id, out.calls.size());
        Call c;
        c.id = id;
        c.cliSession = cliSession;
        c.model = model;
        c.cwd = o.value("cwd").toString();
        c.at = time.isValid() ? time : last;
        c.usage = usage;
        out.calls << c;
    }
    return out;
}

QList<Call> claudeExtras(const ClaudeTranscript &t, const QString &cliSession,
                         const QList<Call> &others)
{
    QList<Call> out;
    QMap<QString, Usage> before;
    qsizetype from = 0;
    QDateTime since;
    for (const ClaudeTranscript::Checkpoint &c : t.checkpoints) {
        // Totals that went down belong to a new count (a conversation started over).
        for (auto it = before.cbegin(); it != before.cend(); ++it)
            if (below(c.totals.value(it.key()), it.value())) {
                before.clear();
                break;
            }
        QMap<QString, Usage> listed;
        for (qsizetype i = from; i < c.callsUntil; ++i)
            add(listed[t.calls[i].model], t.calls[i].usage);
        for (const Call &o : others)
            if ((!since.isValid() || o.at > since) && o.at <= c.at)
                add(listed[o.model], o.usage);
        for (auto it = c.totals.cbegin(); it != c.totals.cend(); ++it) {
            const Usage spent = beyond(it.value(), before.value(it.key()));
            Call x;
            // Named by the totals: the same in every copy of the transcript.
            x.id = QStringLiteral("claude:extra:%1:%2:%3:%4:%5:%6")
                       .arg(cliSession, it.key())
                       .arg(it->inputTokens)
                       .arg(it->outputTokens)
                       .arg(it->cacheReadTokens)
                       .arg(it->cacheWriteTokens);
            x.cliSession = cliSession;
            x.model = it.key();
            x.cwd = t.calls.isEmpty() ? QString() : t.calls.first().cwd;
            x.at = c.at;
            x.usage = beyond(spent, listed.value(it.key()));
            x.derived = true;
            if (any(spent))
                out << x; // also with nothing beyond: it corrects an earlier figure
        }
        before = c.totals;
        from = c.callsUntil;
        since = c.at;
    }
    return out;
}

// --- Codex -------------------------------------------------------------------------------

QList<Call> readCodex(const QString &rolloutFile)
{
    QList<Call> out;
    QFile f(rolloutFile);
    if (!f.open(QIODevice::ReadOnly))
        return out;
    QString thread, root, cwd, model;
    Usage counted; // raw: input includes the cached part
    int n = 0;
    while (!f.atEnd()) {
        const QByteArray line = f.readLine();
        const bool tokens = line.contains("\"token_count\"");
        const bool meta = !tokens && thread.isEmpty() && line.contains("\"session_meta\"");
        const bool context = !tokens && !meta && line.contains("\"turn_context\"");
        if (!tokens && !meta && !context)
            continue;
        const QJsonObject o = QJsonDocument::fromJson(line).object();
        const QString type = o.value("type").toString();
        const QJsonObject p = o.value("payload").toObject();
        if (type == QLatin1String("session_meta") && thread.isEmpty()) {
            thread = p.value("id").toString();
            root = p.value("session_id").toString(); // a subagent's: the thread it works for
            if (root.isEmpty())
                root = thread;
            cwd = p.value("cwd").toString();
        } else if (type == QLatin1String("turn_context")) {
            model = p.value("model").toString(model);
        } else if (type == QLatin1String("event_msg") &&
                   p.value("type").toString() == QLatin1String("token_count")) {
            const QJsonObject info = p.value("info").toObject();
            const auto read = [](const QJsonObject &u) {
                return Usage{u.value("input_tokens").toInteger(),
                             u.value("output_tokens").toInteger(),
                             u.value("cached_input_tokens").toInteger(),
                             u.value("cache_write_input_tokens").toInteger()};
            };
            const Usage total = read(info.value("total_token_usage").toObject());
            if (!any(total) || total == counted)
                continue; // told again: nothing new was used
            const Usage step = below(total, counted)
                                   ? read(info.value("last_token_usage").toObject())
                                   : beyond(total, counted);
            counted = total;
            Call c;
            c.id = QStringLiteral("codex:%1:%2").arg(thread).arg(++n);
            c.cliSession = root;
            c.model = QStringLiteral("sub:codex:") + model;
            c.cwd = cwd;
            c.at = QDateTime::fromString(o.value("timestamp").toString(), Qt::ISODateWithMs);
            c.usage = step;
            c.usage.inputTokens = std::max<qint64>(0, step.inputTokens - step.cacheReadTokens -
                                                          step.cacheWriteTokens);
            if (any(c.usage) && !thread.isEmpty() && c.at.isValid())
                out << c;
        }
    }
    return out;
}

// --- OpenCode ----------------------------------------------------------------------------

std::optional<QList<Call>> readOpenCode(const QString &dbFile)
{
    Connection conn(dbFile, true);
    if (!conn.ok())
        return std::nullopt;
    struct Session {
        QString parent;
        QString cwd;
        qint64 created = 0;
        Usage total;
        Usage listed;
        QString model;
        QDateTime last;
    };
    QHash<QString, Session> sessions;
    QSqlQuery q(conn.db());
    q.setForwardOnly(true);
    if (!q.exec(QStringLiteral(
            "SELECT id, parent_id, directory, time_created, tokens_input, "
            "tokens_output + tokens_reasoning, tokens_cache_read, tokens_cache_write "
            "FROM session_v2")))
        return std::nullopt;
    while (q.next()) {
        Session s;
        s.parent = q.value(1).toString();
        s.cwd = q.value(2).toString();
        s.created = q.value(3).toLongLong();
        s.total = {q.value(4).toLongLong(), q.value(5).toLongLong(), q.value(6).toLongLong(),
                   q.value(7).toLongLong()};
        sessions.insert(q.value(0).toString(), s);
    }
    const auto rootOf = [&sessions](QString id) {
        for (int depth = 0; depth < 32; ++depth) {
            const QString parent = sessions.value(id).parent;
            if (parent.isEmpty() || !sessions.contains(parent))
                break;
            id = parent;
        }
        return id;
    };
    if (!q.exec(QStringLiteral("SELECT id, session_id, time_created, data FROM session_message "
                               "WHERE type = 'assistant' ORDER BY time_created")))
        return std::nullopt;
    QList<Call> out;
    while (q.next()) {
        const auto s = sessions.find(q.value(1).toString());
        if (s == sessions.end())
            continue;
        const qint64 at = q.value(2).toLongLong();
        if (at < s->created)
            continue; // copied from the conversation this one was forked from
        const QJsonObject o = QJsonDocument::fromJson(q.value(3).toString().toUtf8()).object();
        const QJsonObject t = o.value("tokens").toObject();
        const QJsonObject cache = t.value("cache").toObject();
        const QJsonObject model = o.value("model").toObject();
        Call c;
        c.usage = {t.value("input").toInteger(),
                   t.value("output").toInteger() + t.value("reasoning").toInteger(),
                   cache.value("read").toInteger(), cache.value("write").toInteger()};
        if (!any(c.usage))
            continue;
        c.id = QStringLiteral("opencode:") + q.value(0).toString();
        c.cliSession = rootOf(s.key());
        c.model = QStringLiteral("sub:opencode:%1/%2")
                      .arg(model.value("providerID").toString(), model.value("id").toString());
        c.cwd = s->cwd;
        c.at = QDateTime::fromMSecsSinceEpoch(at);
        add(s->listed, c.usage);
        s->model = c.model;
        s->last = c.at;
        out << c;
    }
    // Titles and compaction: in the session's totals only.
    for (auto s = sessions.cbegin(); s != sessions.cend(); ++s) {
        if (s->model.isEmpty())
            continue;
        Call c;
        c.id = QStringLiteral("opencode:extra:") + s.key();
        c.cliSession = rootOf(s.key());
        c.model = s->model;
        c.cwd = s->cwd;
        c.at = s->last;
        c.usage = beyond(s->total, s->listed);
        c.derived = true;
        out << c;
    }
    return out;
}

// --- Antigravity -------------------------------------------------------------------------

std::optional<QList<Call>> readAntigravity(const QString &dbFile)
{
    Connection conn(dbFile, true);
    if (!conn.ok())
        return std::nullopt;
    QSqlQuery q(conn.db());
    q.setForwardOnly(true);
    const QString conversation = QFileInfo(dbFile).completeBaseName();
    QString cwd;
    QDateTime created;
    if (q.exec(QStringLiteral("SELECT data FROM trajectory_metadata_blob")) && q.next()) {
        const auto meta = fieldsOf(q.value(0).toByteArray());
        const QUrl url(QString::fromUtf8(field(fieldsOf(field(meta, 1).bytes), 1).bytes));
        cwd = url.isLocalFile() ? url.toLocalFile() : QString();
        created = protoTime(field(meta, 2).bytes);
    }
    // When an answer came: on the step it belongs to, by the response's id.
    QHash<QByteArray, QDateTime> times;
    if (q.exec(QStringLiteral("SELECT metadata FROM steps WHERE metadata IS NOT NULL")))
        while (q.next()) {
            const auto step = fieldsOf(q.value(0).toByteArray());
            const QByteArray response = field(fieldsOf(field(step, 9).bytes), 11).bytes;
            if (!response.isEmpty())
                times.insert(response, protoTime(field(step, 1).bytes));
        }
    if (!q.exec(QStringLiteral("SELECT idx, data FROM gen_metadata ORDER BY idx")))
        return std::nullopt;
    QList<Call> out;
    while (q.next()) {
        const auto chat = fieldsOf(field(fieldsOf(q.value(1).toByteArray()), 1).bytes);
        const auto usage = fieldsOf(field(chat, 4).bytes);
        Call c;
        // Input without the cached part, output with the thinking in it.
        c.usage = {qint64(field(usage, 2).value), qint64(field(usage, 3).value),
                   qint64(field(usage, 5).value), qint64(field(usage, 4).value)};
        // The parts of the output add up to it, or these fields mean something else now.
        if (!any(c.usage) ||
            field(usage, 3).value != field(usage, 9).value + field(usage, 10).value)
            continue;
        const QByteArray response = field(usage, 11).bytes;
        c.id = response.isEmpty()
                   ? QStringLiteral("antigravity:%1:%2").arg(conversation).arg(q.value(0).toInt())
                   : QStringLiteral("antigravity:") + QString::fromUtf8(response);
        c.cliSession = conversation;
        for (const Field &f : chat) {
            if (f.number != 20)
                continue;
            const auto pair = fieldsOf(f.bytes);
            if (field(pair, 1).bytes == "root_cascade_id" && !field(pair, 2).bytes.isEmpty())
                c.cliSession = QString::fromUtf8(field(pair, 2).bytes);
        }
        // "Gemini Helium (Medium)": the model, without the thinking level.
        static const QRegularExpression level(QStringLiteral("\\s*\\([^)]*\\)\\s*$"));
        QString name = QString::fromUtf8(field(chat, 21).bytes).remove(level).trimmed();
        if (name.isEmpty())
            name = QString::fromUtf8(field(chat, 19).bytes);
        c.model = QStringLiteral("sub:antigravity:") +
                  name.toLower().replace(QLatin1Char(' '), QLatin1Char('-'));
        c.cwd = cwd;
        c.at = protoTime(field(fieldsOf(field(chat, 9).bytes), 4).bytes);
        if (!c.at.isValid())
            c.at = times.value(response);
        if (!c.at.isValid())
            c.at = created.isValid() ? created : QFileInfo(dbFile).lastModified();
        out << c;
    }
    return out;
}

// --- Bringing the table in line ----------------------------------------------------------

namespace {

struct Service {
    QString id;       // account service
    QString provider; // as recorded
};

const QList<Service> &services()
{
    static const QList<Service> s = {
        {QStringLiteral("claude"), QStringLiteral("claude-subscription")},
        {QStringLiteral("codex"), QStringLiteral("codex-subscription")},
        {QStringLiteral("opencode"), QStringLiteral("opencode-subscription")},
        {QStringLiteral("antigravity"), QStringLiteral("antigravity-subscription")}};
    return s;
}

// What a set of files looked like when it was read.
QString stampOf(QStringList files)
{
    files.sort();
    QStringList out;
    for (const QString &f : files) {
        const QFileInfo i(f);
        out << QStringLiteral("%1-%2").arg(i.size()).arg(i.lastModified().toMSecsSinceEpoch());
    }
    return out.join(QLatin1Char('|'));
}

class Importer {
public:
    Importer(const QString &conn, const QString &dataDir, const std::atomic_bool *cancel)
        : m_conn(conn), m_dataDir(dataDir), m_cancel(cancel), m_store(conn)
    {
    }

    Result run()
    {
        Result r;
        const auto before = sums();
        // A run that was cut off read files without telling whose they are: those again.
        const QString key = QStringLiteral("run");
        if (unchanged(key, QStringLiteral("open")))
            QSqlQuery(db()).exec(QStringLiteral(
                "DELETE FROM usage_files WHERE key NOT LIKE 'claude:%' OR key IN (SELECT "
                "'claude:' || cli_session FROM usage WHERE COALESCE(session, '') = '')"));
        mark(key, QStringLiteral("open"));
        for (const Service &s : services()) {
            const QStringList dirs = accountDirs(s.id);
            if (s.id == QLatin1String("claude"))
                claude(s, dirs);
            else
                others(s, dirs);
            if (cancelled())
                return r;
        }
        assignSessions();
        for (const Service &s : services())
            settleTurns(s.provider);
        mark(key, QStringLiteral("done"));
        r.filesRead = m_read;
        r.changed = before != sums();
        r.ok = true;
        return r;
    }

private:
    bool cancelled() const { return m_cancel && m_cancel->load(); }
    QSqlDatabase db() const { return QSqlDatabase::database(m_conn); }

    QList<qint64> sums() const
    {
        QSqlQuery q(db());
        if (!q.exec(QStringLiteral("SELECT COUNT(*), SUM(input_tokens), SUM(output_tokens), "
                                   "SUM(cache_read_tokens), SUM(cache_write_tokens), "
                                   "COUNT(NULLIF(session, '')) FROM usage")) ||
            !q.next())
            return {};
        QList<qint64> out;
        for (int i = 0; i < 6; ++i)
            out << q.value(i).toLongLong();
        return out;
    }

    QStringList accountDirs(const QString &service) const
    {
        QStringList out;
        const auto take = [&out](const QString &dir) {
            const QString path = QFileInfo(dir).canonicalFilePath();
            if (!path.isEmpty() && !out.contains(path))
                out << path;
        };
        QSqlQuery q(db());
        q.prepare(QStringLiteral("SELECT config_dir FROM agent_accounts WHERE service = ?"));
        q.addBindValue(service);
        q.exec();
        while (q.next())
            take(q.value(0).toString());
        const QDir folder(m_dataDir + QStringLiteral("/accounts/") + service);
        for (const QFileInfo &i : folder.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            take(i.filePath());
        return out;
    }

    bool unchanged(const QString &key, const QString &stamp) const
    {
        QSqlQuery q(db());
        q.prepare(QStringLiteral("SELECT stamp FROM usage_files WHERE key = ?"));
        q.addBindValue(key);
        return q.exec() && q.next() && q.value(0).toString() == stamp;
    }

    bool mark(const QString &key, const QString &stamp) const
    {
        QSqlQuery q(db());
        q.prepare(QStringLiteral("INSERT OR REPLACE INTO usage_files (key, stamp) VALUES (?, ?)"));
        q.addBindValue(key);
        q.addBindValue(stamp);
        return q.exec();
    }

    void write(const Service &s, const QString &key, const QString &stamp, const QList<Call> &calls)
    {
        QSqlDatabase d = db();
        bool ok = begin(d);
        for (const Call &c : calls) {
            UsageRecord r;
            r.at = c.at;
            r.provider = s.provider;
            r.model = c.model;
            r.usage = c.usage;
            r.callId = c.id;
            r.cliSession = c.cliSession;
            ok = ok && (c.derived ? m_store.setDerived(r) : m_store.recordCall(r));
            if (!c.cwd.isEmpty())
                m_cwd.insert(c.cliSession, c.cwd);
        }
        ok = ok && mark(key, stamp);
        if (!ok || !d.commit())
            d.rollback();
        else
            ++m_read;
    }

    void claude(const Service &s, const QStringList &dirs)
    {
        // A conversation taken over by another account is copied into its folder: all copies
        // are one conversation. Subagents write their own files in a folder beside it.
        struct Files {
            QStringList main;
            QStringList sub;
        };
        QHash<QString, Files> sessions;
        for (const QString &dir : dirs) {
            const QDir projects(dir + QStringLiteral("/projects"));
            QDirIterator it(projects.path(), {QStringLiteral("*.jsonl")}, QDir::Files,
                            QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString file = it.next();
                const QStringList parts = projects.relativeFilePath(file).split(QLatin1Char('/'));
                if (parts.size() == 2)
                    sessions[QFileInfo(file).completeBaseName()].main << file;
                else if (parts.size() > 2)
                    sessions[parts[1]].sub << file;
            }
        }
        for (auto it = sessions.cbegin(); it != sessions.cend() && !cancelled(); ++it) {
            const QString key = QStringLiteral("claude:") + it.key();
            const QString stamp = stampOf(it->main + it->sub);
            if (unchanged(key, stamp))
                continue;
            QList<Call> calls, others;
            QSet<QString> known;
            for (const QString &f : it->sub)
                for (const Call &c : readClaude(f, it.key()).calls) {
                    if (known.contains(c.id))
                        continue;
                    known.insert(c.id);
                    others << c;
                }
            calls = others;
            QList<ClaudeTranscript> transcripts;
            for (const QString &f : it->main) {
                const ClaudeTranscript t = readClaude(f, it.key());
                for (const Call &c : t.calls)
                    known.insert(c.id);
                m_tools[it.key()].unite(t.toolIds);
                calls << t.calls;
                transcripts << t;
            }
            // Calls seen live that the transcript leaves out are in the totals as well.
            others << seenLive(it.key(), known);
            for (const ClaudeTranscript &t : transcripts)
                calls << claudeExtras(t, it.key(), others);
            write(s, key, stamp, calls);
        }
    }

    QList<Call> seenLive(const QString &cliSession, const QSet<QString> &known) const
    {
        QList<Call> out;
        QSqlQuery q(db());
        q.prepare(QStringLiteral(
            "SELECT call_id, model, at, input_tokens, output_tokens, cache_read_tokens, "
            "cache_write_tokens FROM usage WHERE cli_session = ? AND call_id NOT LIKE "
            "'claude:extra:%' AND call_id NOT LIKE 'turn:%'"));
        q.addBindValue(cliSession);
        q.exec();
        while (q.next()) {
            if (known.contains(q.value(0).toString()))
                continue;
            Call c;
            c.id = q.value(0).toString();
            c.model = q.value(1).toString();
            c.at = QDateTime::fromMSecsSinceEpoch(q.value(2).toLongLong());
            c.usage = usageAt(q, 3);
            out << c;
        }
        return out;
    }

    void others(const Service &s, const QStringList &dirs)
    {
        const bool codex = s.id == QLatin1String("codex");
        const bool opencode = s.id == QLatin1String("opencode");
        for (const QString &dir : dirs) {
            QStringList files;
            if (opencode) {
                if (const QString f = dir + QStringLiteral("/data/opencode/opencode.db");
                    QFileInfo::exists(f))
                    files << f;
            } else {
                QDirIterator it(dir + (codex ? QStringLiteral("/sessions")
                                             : QStringLiteral("/.gemini/antigravity-cli/"
                                                              "conversations")),
                                {codex ? QStringLiteral("*.jsonl") : QStringLiteral("*.db")},
                                QDir::Files, QDirIterator::Subdirectories);
                while (it.hasNext())
                    files << it.next();
            }
            for (const QString &f : std::as_const(files)) {
                if (cancelled())
                    return;
                const QString key = s.id + QLatin1Char(':') + f;
                const QString wal = f + QStringLiteral("-wal"); // written, not merged in yet
                const QString stamp = stampOf(!codex && QFileInfo::exists(wal) ? QStringList{f, wal}
                                                                               : QStringList{f});
                if (unchanged(key, stamp))
                    continue;
                const std::optional<QList<Call>> calls = codex      ? readCodex(f)
                                                         : opencode ? readOpenCode(f)
                                                                    : readAntigravity(f);
                if (calls)
                    write(s, key, stamp, *calls);
            }
        }
    }

    // Which Skyrix session (and project) the calls of a CLI conversation belong to.
    void assignSessions()
    {
        QSet<QString> open;
        QSqlQuery q(db());
        q.exec(QStringLiteral("SELECT DISTINCT cli_session FROM usage WHERE cli_session <> '' "
                              "AND COALESCE(session, '') = ''"));
        while (q.next())
            open.insert(q.value(0).toString());
        if (open.isEmpty())
            return;

        QHash<QString, QString> found; // CLI conversation -> session
        // Seen live.
        q.exec(QStringLiteral("SELECT DISTINCT cli_session, session FROM usage "
                              "WHERE cli_session <> '' AND COALESCE(session, '') <> ''"));
        while (q.next())
            found.insert(q.value(0).toString(), q.value(1).toString());
        // The conversations Skyrix resumes: "cli.session.<service>:<account>:<session>".
        q.exec(QStringLiteral(
            "SELECT key, value FROM app_settings WHERE key LIKE 'cli.session.%' AND value <> ''"));
        while (q.next()) {
            const QString key = q.value(0).toString();
            const QString value = q.value(1).toString();
            const QString cli =
                value.startsWith(QLatin1Char('{'))
                    ? QJsonDocument::fromJson(value.toUtf8()).object().value("session").toString()
                    : value.section(QLatin1Char(' '), 0, 0);
            if (!cli.isEmpty() && !found.contains(cli))
                found.insert(cli, key.section(QLatin1Char(':'), 2));
        }
        // An older conversation of a session: by the tool calls the session shows.
        QHash<QString, QString> toolOf;
        for (const QString &cli : std::as_const(open))
            if (!found.contains(cli))
                for (const QString &t : m_tools.value(cli))
                    toolOf.insert(t, cli);
        if (!toolOf.isEmpty()) {
            QHash<QString, QMap<QString, int>> votes;
            QStringList order; // oldest session first
            q.exec(QStringLiteral("SELECT m.session_id, m.content_json FROM messages m JOIN "
                                  "sessions s ON s.id = m.session_id WHERE m.role = 'assistant' "
                                  "AND m.content_json LIKE '%toolu_%' ORDER BY s.created_at"));
            while (q.next()) {
                const QString session = q.value(0).toString();
                if (!order.contains(session))
                    order << session;
                for (const auto &b :
                     QJsonDocument::fromJson(q.value(1).toString().toUtf8()).array()) {
                    const QJsonObject o = b.toObject();
                    if (o.value("type").toString() != QLatin1String("skyrix_tool"))
                        continue;
                    if (const QString cli = toolOf.value(o.value("id").toString()); !cli.isEmpty())
                        ++votes[cli][session];
                }
            }
            for (auto it = votes.cbegin(); it != votes.cend(); ++it) {
                QString best;
                for (const QString &session : std::as_const(order))
                    if (it->value(session) > (best.isEmpty() ? 0 : it->value(best)))
                        best = session;
                found.insert(it.key(), best);
            }
        }
        // A session that is gone: the turn recorded for it adds up to the last calls.
        for (const QString &cli : std::as_const(open))
            if (!found.contains(cli))
                if (const QString session = sessionByTurns(cli); !session.isEmpty())
                    found.insert(cli, session);

        QHash<QString, QString> projectOf;
        q.exec(QStringLiteral("SELECT s.id, p.path FROM sessions s JOIN projects p "
                              "ON p.id = s.project_id"));
        while (q.next())
            projectOf.insert(q.value(0).toString(), q.value(1).toString());
        QStringList projects;
        q.exec(QStringLiteral("SELECT path FROM projects"));
        while (q.next())
            projects << q.value(0).toString();

        QSqlDatabase d = db();
        if (!begin(d))
            return;
        for (const QString &cli : std::as_const(open)) {
            const QString session = found.value(cli);
            QString project = projectOf.value(session);
            if (project.isEmpty()) {
                // The innermost project folder it worked in.
                const QString cwd = QDir::fromNativeSeparators(m_cwd.value(cli));
                for (const QString &p : std::as_const(projects))
                    if (p.size() > project.size() &&
                        (cwd.compare(p, Qt::CaseInsensitive) == 0 ||
                         cwd.startsWith(p + QLatin1Char('/'), Qt::CaseInsensitive)))
                        project = p;
            }
            if (session.isEmpty() && project.isEmpty())
                continue;
            QSqlQuery u(d);
            u.prepare(QStringLiteral("UPDATE usage SET session = COALESCE(NULLIF(session, ''), ?), "
                                     "project = COALESCE(NULLIF(project, ''), ?) "
                                     "WHERE cli_session = ?"));
            u.addBindValue(session.isEmpty() ? QVariant() : QVariant(session));
            u.addBindValue(project.isEmpty() ? QVariant() : QVariant(project));
            u.addBindValue(cli);
            u.exec();
        }
        d.commit();
    }

    struct Row {
        qint64 id = 0;
        qint64 at = 0;
        Usage usage;
    };
    static Usage usageAt(const QSqlQuery &q, int from)
    {
        return {q.value(from).toLongLong(), q.value(from + 1).toLongLong(),
                q.value(from + 2).toLongLong(), q.value(from + 3).toLongLong()};
    }

    QString sessionByTurns(const QString &cli) const
    {
        QList<Row> calls;
        QSqlQuery q(db());
        q.prepare(QStringLiteral(
            "SELECT id, at, input_tokens, output_tokens, cache_read_tokens, cache_write_tokens "
            "FROM usage WHERE cli_session = ? ORDER BY at DESC"));
        q.addBindValue(cli);
        q.exec();
        while (q.next())
            calls.append({q.value(0).toLongLong(), q.value(1).toLongLong(), usageAt(q, 2)});
        if (calls.isEmpty())
            return {};
        q.prepare(QStringLiteral(
            "SELECT session, at, input_tokens, output_tokens, cache_read_tokens, "
            "cache_write_tokens FROM usage WHERE call_id IS NULL AND COALESCE(session, '') <> '' "
            "AND at >= ?"));
        q.addBindValue(calls.last().at);
        q.exec();
        while (q.next()) {
            const Usage turn = usageAt(q, 2);
            Usage sum;
            for (const Row &c : std::as_const(calls)) {
                if (c.at > q.value(1).toLongLong() + kTurnSlackMs)
                    continue;
                add(sum, c.usage);
                if (sum == turn)
                    return q.value(0).toString();
                if (below(turn, sum))
                    break;
            }
        }
        return {};
    }

    // Turns recorded as one figure (older versions of Skyrix, sources that report a turn as a
    // whole) give way to the calls they were made of.
    void settleTurns(const QString &provider)
    {
        QSqlDatabase d = db();
        QHash<QString, QList<Row>> turns;
        QSqlQuery q(d);
        q.prepare(QStringLiteral(
            "SELECT session, id, at, input_tokens, output_tokens, cache_read_tokens, "
            "cache_write_tokens FROM usage WHERE call_id IS NULL AND provider = ? ORDER BY at"));
        q.addBindValue(provider);
        q.exec();
        while (q.next())
            turns[q.value(0).toString()].append(
                {q.value(1).toLongLong(), q.value(2).toLongLong(), usageAt(q, 3)});
        if (turns.isEmpty())
            return;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (!begin(d))
            return;
        for (auto t = turns.cbegin(); t != turns.cend(); ++t) {
            QList<Row> calls;
            q.prepare(QStringLiteral(
                "SELECT id, at, input_tokens, output_tokens, cache_read_tokens, "
                "cache_write_tokens FROM usage WHERE provider = ? AND session = ? AND "
                "call_id IS NOT NULL AND call_id NOT LIKE 'turn:%' ORDER BY at"));
            q.addBindValue(provider);
            q.addBindValue(t.key());
            q.exec();
            while (q.next())
                calls.append({q.value(0).toLongLong(), q.value(1).toLongLong(), usageAt(q, 2)});
            qint64 since = 0;
            for (const Row &turn : *t) {
                Usage covered;
                bool found = false;
                for (const Row &c : std::as_const(calls))
                    if (c.at > since && c.at <= turn.at + kTurnSlackMs) {
                        add(covered, c.usage);
                        found = true;
                    }
                since = turn.at + kTurnSlackMs;
                if (!found && now - turn.at < kSettledMs)
                    continue; // its calls may still be on their way
                // Part of the turn may be in a history that is gone: that part stays. (Codex
                // turns were counted too high, theirs never does.)
                const Usage rest = beyond(turn.usage, covered);
                QSqlQuery u(d);
                if (found && (!any(rest) || provider != QLatin1String("claude-subscription"))) {
                    u.prepare(QStringLiteral("DELETE FROM usage WHERE id = ?"));
                } else {
                    u.prepare(QStringLiteral(
                        "UPDATE usage SET call_id = 'turn:' || id, input_tokens = ?, "
                        "output_tokens = ?, cache_read_tokens = ?, cache_write_tokens = ? "
                        "WHERE id = ?"));
                    u.addBindValue(rest.inputTokens);
                    u.addBindValue(rest.outputTokens);
                    u.addBindValue(rest.cacheReadTokens);
                    u.addBindValue(rest.cacheWriteTokens);
                }
                u.addBindValue(turn.id);
                u.exec();
            }
        }
        d.commit();
    }

    QString m_conn;
    QString m_dataDir;
    const std::atomic_bool *m_cancel;
    UsageStore m_store;
    int m_read = 0;
    QHash<QString, QSet<QString>> m_tools; // Claude conversation -> its tool calls
    QHash<QString, QString> m_cwd;         // CLI conversation -> folder
};

} // namespace

Result run(const QString &dbPath, const QString &dataDir, const std::atomic_bool *cancel)
{
    Connection conn(dbPath, false);
    if (!conn.ok())
        return {};
    return Importer(conn.name(), dataDir, cancel).run();
}

} // namespace skyrix::usageimport
