#include "app/TranscriptModel.h"

#include "core/ToolLabels.h"

namespace skyrix {

TranscriptModel::TranscriptModel(QObject *parent) : QAbstractListModel(parent)
{
    m_flush.setInterval(40);
    m_flush.setSingleShot(true);
    connect(&m_flush, &QTimer::timeout, this, &TranscriptModel::flush);
}

void TranscriptModel::reset(const QList<Item> &items)
{
    m_flush.stop();
    m_dirty.clear();
    const int before = int(m_items.size());
    beginResetModel();
    m_items = items;
    endResetModel();
    if (before != m_items.size())
        emit countChanged();
}

int TranscriptModel::append(const Item &item)
{
    flush();
    const int row = int(m_items.size());
    beginInsertRows({}, row, row);
    m_items.append(item);
    endInsertRows();
    emit countChanged();
    if (row > 0 && isWork(row - 1)) { // the row above now joins (or ends) the thread
        const QModelIndex prev = index(row - 1);
        emit dataChanged(prev, prev, {JoinNextRole});
    }
    return row;
}

void TranscriptModel::appendText(int row, const QString &text)
{
    if (row < 0 || row >= m_items.size() || text.isEmpty())
        return;
    m_items[row].text += text;
    m_dirty.insert(row);
    if (!m_flush.isActive())
        m_flush.start();
}

void TranscriptModel::setStreaming(int row, bool streaming)
{
    if (row < 0 || row >= m_items.size() || m_items[row].streaming == streaming)
        return;
    flush();
    m_items[row].streaming = streaming;
    const QModelIndex i = index(row);
    emit dataChanged(i, i, {StreamingRole, LabelRole});
}

void TranscriptModel::setMeta(int row, const QString &meta, bool failed)
{
    if (row < 0 || row >= m_items.size() ||
        (m_items[row].meta == meta && m_items[row].failed == failed))
        return;
    m_items[row].meta = meta;
    m_items[row].failed = failed;
    const QModelIndex i = index(row);
    emit dataChanged(i, i, {MetaRole, FailedRole});
}

bool TranscriptModel::isWork(int row) const
{
    if (row < 0 || row >= m_items.size())
        return false;
    const QString &k = m_items.at(row).kind;
    return k == QLatin1String("tool") || k == QLatin1String("thinking");
}

void TranscriptModel::setText(int row, const QString &text)
{
    if (row < 0 || row >= m_items.size() || m_items[row].text == text)
        return;
    m_items[row].text = text;
    m_dirty.remove(row);
    const QModelIndex i = index(row);
    emit dataChanged(i, i, {TextRole});
}

void TranscriptModel::flush()
{
    m_flush.stop();
    if (m_dirty.isEmpty())
        return;
    const QSet<int> dirty = std::exchange(m_dirty, {});
    for (int row : dirty) {
        if (row >= m_items.size())
            continue;
        const QModelIndex i = index(row);
        emit dataChanged(i, i, {TextRole});
    }
}

int TranscriptModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_items.size());
}

QVariant TranscriptModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_items.size())
        return {};
    const Item &it = m_items.at(index.row());
    switch (role) {
    case KindRole:
        return it.kind;
    case TextRole:
        return it.text;
    case StreamingRole:
        return it.streaming;
    case TitleRole:
        return it.title;
    case MetaRole:
        return it.meta;
    case IconRole:
        return it.icon;
    case CommandRole:
        return it.command;
    case LabelRole: {
        if (it.tool.isEmpty())
            return QString();
        const ToolLabel l = toolLabel(it.tool);
        return it.streaming ? l.live : l.done;
    }
    case CodeRole:
        return !it.tool.isEmpty() && toolLabel(it.tool).code;
    case FailedRole:
        return it.failed;
    case JoinPrevRole:
        return isWork(index.row()) && isWork(index.row() - 1);
    case JoinNextRole:
        return isWork(index.row()) && isWork(index.row() + 1);
    default:
        return {};
    }
}

QHash<int, QByteArray> TranscriptModel::roleNames() const
{
    return {{KindRole, "kind"},       {TextRole, "text"},         {StreamingRole, "streaming"},
            {TitleRole, "title"},     {MetaRole, "meta"},         {IconRole, "icon"},
            {CommandRole, "command"}, {LabelRole, "label"},       {CodeRole, "code"},
            {FailedRole, "failed"},   {JoinPrevRole, "joinPrev"}, {JoinNextRole, "joinNext"}};
}

} // namespace skyrix
