#include "core/CommandRegistry.h"

#include "core/FuzzyMatcher.h"

#include <algorithm>

namespace skyrix {

CommandRegistry::CommandRegistry(QObject *parent) : QAbstractListModel(parent) {}

bool CommandRegistry::add(const Command &command)
{
    if (command.id.isEmpty() || contains(command.id))
        return false;
    m_all.append(command);
    refilter();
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

} // namespace skyrix
