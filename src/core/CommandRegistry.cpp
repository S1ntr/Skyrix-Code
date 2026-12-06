#include "core/CommandRegistry.h"

#include <QKeySequence>

#include "core/FuzzyMatcher.h"

#include <algorithm>

namespace skyrix {

CommandRegistry::CommandRegistry(QObject *parent) : QAbstractListModel(parent) {}

bool CommandRegistry::add(const Command &command)
{
    if (command.id.isEmpty() || contains(command.id))
        return false;
    m_all.append(command);
    m_defaults.insert(command.id, command.shortcut);
    if (m_load)
        if (const QVariant v = m_load(command.id); !v.isNull())
            m_all.last().shortcut = v.toString();
    refilter();
    emit shortcutsChanged();
    return true;
}

bool CommandRegistry::contains(const QString &id) const
{
    return std::any_of(m_all.cbegin(), m_all.cend(), [&](const Command &c) { return c.id == id; });
}

void CommandRegistry::setFilter(const QString &filter)
{
    if (filter == m_filter)
        return;
    m_filter = filter;
    refilter();
    emit filterChanged();
}

QString CommandRegistry::idAt(int row) const
{
    if (row < 0 || row >= m_visible.size())
        return {};
    return m_all.at(m_visible.at(row)).id;
}

bool CommandRegistry::trigger(const QString &id)
{
    if (!contains(id))
        return false;
    emit triggered(id);
    return true;
}

int CommandRegistry::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_visible.size());
}

QVariant CommandRegistry::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_visible.size())
        return {};
    const Command &c = m_all.at(m_visible.at(index.row()));
    switch (role) {
    case IdRole:
        return c.id;
    case Qt::DisplayRole:
    case TitleRole:
        return c.title;
    case CategoryRole:
        return c.category;
    case ShortcutRole:
        return c.shortcut;
    default:
        return {};
    }
}

QHash<int, QByteArray> CommandRegistry::roleNames() const
{
    return {{IdRole, "commandId"},
            {TitleRole, "title"},
            {CategoryRole, "category"},
            {ShortcutRole, "shortcut"}};
}

void CommandRegistry::refilter()
{
    const auto oldCount = m_visible.size();
    beginResetModel();
    QList<QPair<int, int>> scored; // (score, index)
    for (int i = 0; i < m_all.size(); ++i) {
        const Command &c = m_all.at(i);
        int s = fuzzyScore(m_filter, c.title);
        const int cs = fuzzyScore(m_filter, c.category + QLatin1Char(' ') + c.title);
        if (cs > s)
            s = cs - 2; // match via category is slightly weaker
        if (s >= 0)
            scored.append({s, i});
    }
    std::stable_sort(scored.begin(), scored.end(),
                     [](const auto &a, const auto &b) { return a.first > b.first; });
    m_visible.clear();
    for (const auto &p : scored)
        m_visible.append(p.second);
    endResetModel();
    if (oldCount != m_visible.size())
        emit countChanged();
}

QVariantMap CommandRegistry::shortcuts() const
{
    QVariantMap out;
    for (const Command &c : m_all)
        out.insert(c.id, c.shortcut);
    return out;
}

QVariantList CommandRegistry::commandList() const
{
    QVariantList out;
    for (const Command &c : m_all)
        out.append(QVariantMap{{"id", c.id},
                               {"title", c.title},
                               {"category", c.category},
                               {"shortcut", c.shortcut},
                               {"defaultShortcut", m_defaults.value(c.id)}});
    return out;
}

void CommandRegistry::assign(const QString &id, const QString &sequence, bool store)
{
    const QString seq = QKeySequence(sequence).toString(QKeySequence::PortableText);
    for (Command &c : m_all) {
        if (c.id == id) {
            c.shortcut = seq;
            if (store && m_save)
                m_save(c.id, seq == m_defaults.value(c.id) ? QVariant() : QVariant(seq));
        } else if (!seq.isEmpty() && c.shortcut == seq) {
            c.shortcut.clear(); // one sequence, one command
            if (m_save)
                m_save(c.id, QString());
        }
    }
}

void CommandRegistry::setShortcut(const QString &id, const QString &sequence)
{
    if (!contains(id))
        return;
    assign(id, sequence, true);
    refilter();
    emit shortcutsChanged();
}

void CommandRegistry::resetShortcut(const QString &id) { setShortcut(id, m_defaults.value(id)); }

void CommandRegistry::resetAllShortcuts()
{
    for (Command &c : m_all) {
        c.shortcut = m_defaults.value(c.id);
        if (m_save)
            m_save(c.id, QVariant());
    }
    refilter();
    emit shortcutsChanged();
}

QString CommandRegistry::sequenceFor(int key, int modifiers)
{
    switch (key) {
    case Qt::Key_Control:
    case Qt::Key_Shift:
    case Qt::Key_Alt:
    case Qt::Key_Meta:
    case Qt::Key_unknown:
        return {};
    default:
        break;
    }
    return QKeySequence(QKeyCombination(Qt::KeyboardModifiers(modifiers), Qt::Key(key)))
        .toString(QKeySequence::PortableText);
}

void CommandRegistry::setStorage(std::function<QVariant(const QString &)> load,
                                 std::function<void(const QString &, const QVariant &)> save)
{
    m_load = std::move(load);
    m_save = std::move(save);
}

} // namespace skyrix
