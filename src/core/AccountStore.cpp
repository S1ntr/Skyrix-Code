#include "core/AccountStore.h"

#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QVariant>

namespace skyrix {

namespace {

const QRegularExpression &emailPattern()
{
    static const QRegularExpression re(
        QStringLiteral(R"([A-Za-z0-9._%+\-]+@[A-Za-z0-9\-]+(?:\.[A-Za-z0-9\-]+)*\.[A-Za-z]{2,})"));
    return re;
}

} // namespace

QString maskEmail(const QString &email)
{
    const QString e = email.trimmed();
    const qsizetype at = e.indexOf(QLatin1Char('@'));
    const qsizetype dot = e.lastIndexOf(QLatin1Char('.'));
    if (at < 1 || dot < at + 2 || dot == e.size() - 1)
        return email;
    const QString stars(5, QLatin1Char('*'));
    return e.left(1) + stars + QLatin1Char('@') + e.mid(at + 1, 1) + stars + e.mid(dot);
}

QString maskEmailsIn(const QString &text)
{
    QString out;
    qsizetype last = 0;
    auto it = emailPattern().globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        out += text.mid(last, m.capturedStart() - last) + maskEmail(m.captured());
        last = m.capturedEnd();
    }
    return out + text.mid(last);
}

namespace {

int g_changes = 1; // counts the changes any store made (all on the UI thread)

const char *kColumns = "id, service, label, config_dir, email, plan, signed_in, active, created_at,"
                       " checked_at, five_hour, weekly, five_hour_resets, weekly_resets, models";

QDateTime fromMs(const QVariant &v)
{
    return v.isNull() || v.toLongLong() == 0 ? QDateTime()
                                             : QDateTime::fromMSecsSinceEpoch(v.toLongLong());
}

QVariant toMs(const QDateTime &t)
{
    return t.isValid() ? QVariant(t.toMSecsSinceEpoch()) : QVariant(qint64(0));
}

AgentAccount read(const QSqlQuery &q)
{
    AgentAccount a;
    a.id = q.value(0).toString();
    a.service = q.value(1).toString();
    a.label = q.value(2).toString();
    a.configDir = q.value(3).toString();
    a.email = q.value(4).toString();
    a.plan = q.value(5).toString();
    a.signedIn = q.value(6).toBool();
    a.active = q.value(7).toBool();
    a.createdAt = fromMs(q.value(8));
    a.checkedAt = fromMs(q.value(9));
    a.fiveHour = q.value(10).isNull() ? -1 : q.value(10).toDouble();
    a.weekly = q.value(11).isNull() ? -1 : q.value(11).toDouble();
    a.fiveHourResets = fromMs(q.value(12));
    a.weeklyResets = fromMs(q.value(13));
    a.models = q.value(14).toString();
    return a;
}

void bind(QSqlQuery &q, const AgentAccount &a)
{
    q.addBindValue(a.service);
    q.addBindValue(a.label);
    q.addBindValue(a.configDir);
    q.addBindValue(a.email);
    q.addBindValue(a.plan);
    q.addBindValue(a.signedIn ? 1 : 0);
    q.addBindValue(a.active ? 1 : 0);
    q.addBindValue(toMs(a.createdAt));
    q.addBindValue(toMs(a.checkedAt));
    q.addBindValue(a.fiveHour < 0 ? QVariant() : QVariant(a.fiveHour));
    q.addBindValue(a.weekly < 0 ? QVariant() : QVariant(a.weekly));
    q.addBindValue(toMs(a.fiveHourResets));
    q.addBindValue(toMs(a.weeklyResets));
    q.addBindValue(a.models);
}

} // namespace

AccountStore::AccountStore(QString connectionName) : m_conn(std::move(connectionName)) {}

const QList<AgentAccount> &AccountStore::all() const
{
    if (m_seen != g_changes) {
        QList<AgentAccount> rows;
        QSqlQuery q(QSqlDatabase::database(m_conn));
        q.exec(QStringLiteral("SELECT %1 FROM agent_accounts ORDER BY created_at, rowid")
                   .arg(QLatin1String(kColumns)));
        while (q.next())
            rows.append(read(q));
        m_all = rows;
        m_seen = g_changes;
    }
    return m_all;
}

QList<AgentAccount> AccountStore::accounts(const QString &service) const
{
    if (service.isEmpty())
        return all();
    QList<AgentAccount> out;
    for (const AgentAccount &a : all())
        if (a.service == service)
            out.append(a);
    return out;
}

std::optional<AgentAccount> AccountStore::account(const QString &id) const
{
    for (const AgentAccount &a : all())
        if (a.id == id)
            return a;
    return std::nullopt;
}

std::optional<AgentAccount> AccountStore::active(const QString &service) const
{
    for (const AgentAccount &a : all())
        if (a.active && a.service == service)
            return a;
    return std::nullopt;
}

bool AccountStore::add(const AgentAccount &a)
{
    ++g_changes;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(
        QStringLiteral(
            "INSERT INTO agent_accounts(%1) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)")
            .arg(QLatin1String(kColumns)));
    q.addBindValue(a.id);
    bind(q, a);
    return q.exec();
}

bool AccountStore::update(const AgentAccount &a)
{
    ++g_changes;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral(
        "UPDATE agent_accounts SET service = ?, label = ?, config_dir = ?, email = ?, plan = ?,"
        " signed_in = ?, active = ?, created_at = ?, checked_at = ?, five_hour = ?, weekly = ?,"
        " five_hour_resets = ?, weekly_resets = ?, models = ? WHERE id = ?"));
    bind(q, a);
    q.addBindValue(a.id);
    return q.exec();
}

bool AccountStore::remove(const QString &id)
{
    ++g_changes;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("DELETE FROM agent_accounts WHERE id = ?"));
    q.addBindValue(id);
    return q.exec();
}

bool AccountStore::setActive(const QString &id)
{
    const auto a = account(id);
    if (!a)
        return false;
    ++g_changes;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QStringLiteral("UPDATE agent_accounts SET active = (id = ?) WHERE service = ?"));
    q.addBindValue(id);
    q.addBindValue(a->service);
    return q.exec();
}

} // namespace skyrix
