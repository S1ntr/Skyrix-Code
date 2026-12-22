#include "app/TranscriptModel.h"

#include "core/ToolLabels.h"

#include <algorithm>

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
    m_runsDirty = true;
    m_openRuns.clear();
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
    m_runsDirty = true;
    endInsertRows();
    emit countChanged();
    if (row > 0 && isWork(row - 1)) { // the row above now joins (or ends) the thread
        const QModelIndex prev = index(row - 1);
        emit dataChanged(prev, prev, {JoinNextRole});
        if (!isWork(row)) // a message after the run: it folds
            touchRun(row - 1);
    }
    return row;
}

void TranscriptModel::appendText(int row, const QString &text)
{
    if (row < 0 || row >= m_items.size() || text.isEmpty())
        return;
    m_items[row].text += text;
    m_dirty.insert(row);
    // The view parses and lays the message out again every time: a long one less often.
    if (!m_flush.isActive())
        m_flush.start(std::clamp(int(m_items[row].text.size() / 100), 40, 120));
}

void TranscriptModel::setStreaming(int row, bool streaming)
{
    if (row < 0 || row >= m_items.size() || m_items[row].streaming == streaming)
        return;
    flush();
    m_items[row].streaming = streaming;
    const QModelIndex i = index(row);
    emit dataChanged(i, i, {StreamingRole, LabelRole});
    touchRun(row);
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
    touchRun(row);
}

void TranscriptModel::setLink(int row, const QString &link)
{
    if (row < 0 || row >= m_items.size() || m_items[row].link == link)
        return;
    m_items[row].link = link;
    const QModelIndex i = index(row);
    emit dataChanged(i, i, {LinkRole});
}

void TranscriptModel::setPatch(int row, const QJsonArray &patch)
{
    if (row < 0 || row >= m_items.size() || m_items[row].patch == patch)
        return;
    m_items[row].patch = patch;
    const QModelIndex i = index(row);
    emit dataChanged(i, i, {PatchRole});
}

void TranscriptModel::updateCall(int row, const Item &call)
{
    if (row < 0 || row >= m_items.size() || m_items[row].kind != QLatin1String("tool"))
        return;
    Item &it = m_items[row];
    if (it.tool == call.tool && it.title == call.title && it.meta == call.meta &&
        it.icon == call.icon && it.command == call.command)
        return;
    it.tool = call.tool;
    it.title = call.title;
    if (!it.failed) // a failed call keeps saying so
        it.meta = call.meta;
    it.icon = call.icon;
    it.command = call.command;
    const QModelIndex i = index(row);
    emit dataChanged(i, i, {TitleRole, MetaRole, IconRole, CommandRole, LabelRole, CodeRole});
    touchRun(row); // the folded run's summary counts the lines too
}

TranscriptModel::Run TranscriptModel::runOf(int row) const
{
    if (m_runsDirty) {
        m_runsDirty = false;
        const int n = int(m_items.size());
        m_runs.fill({}, n);
        for (int first = 0; first < n;) {
            if (!isWork(first)) {
                ++first;
                continue;
            }
            Run r;
            r.first = r.last = first;
            bool tool = false;
            while (isWork(r.last + 1))
                ++r.last;
            for (int i = first; i <= r.last && !tool; ++i)
                tool = m_items.at(i).kind == QLatin1String("tool");
            r.folded = tool && r.last > r.first && r.last + 1 < n;
            for (int i = first; i <= r.last; ++i)
                m_runs[i] = r;
            first = r.last + 1;
        }
    }
    return row >= 0 && row < m_runs.size() ? m_runs.at(row) : Run();
}

void TranscriptModel::touchRun(int row)
{
    const Run r = runOf(row);
    if (r.first < 0)
        return;
    emit dataChanged(index(r.first), index(r.last),
                     {GroupFirstRole, GroupHiddenRole, GroupOpenRole, SummaryRole, AddedRole,
                      RemovedRole, GroupFailedRole, JoinPrevRole, JoinNextRole});
}

void TranscriptModel::toggleGroup(int row)
{
    const Run r = runOf(row);
    if (!r.folded)
        return;
    if (!m_openRuns.remove(r.first))
        m_openRuns.insert(r.first);
    touchRun(row);
}

bool TranscriptModel::isWork(int row) const
{
    if (row < 0 || row >= m_items.size())
        return false;
    // A background task that ended is a step of the work too: it folds with the run instead
    // of splitting it.
    const Item &it = m_items.at(row);
    return it.kind == QLatin1String("tool") || it.kind == QLatin1String("thinking") ||
           (it.kind == QLatin1String("notice") && it.icon == QLatin1String("background"));
}

void TranscriptModel::setText(int row, const QString &text)
{
    if (row < 0 || row >= m_items.size() || m_items[row].text == text)
        return;
    m_items[row].text = text;
    m_dirty.remove(row);
    const QModelIndex i = index(row);
    // A tool's result can change its label: a write over an existing file reads "Edited".
    emit dataChanged(i, i, {TextRole, LabelRole});
}

void TranscriptModel::setLiveText(int row, const QString &text)
{
    if (row < 0 || row >= m_items.size())
        return;
    Item &it = m_items[row];
    if (it.kind != QLatin1String("tool") || !it.streaming || it.text == text)
        return;
    it.text = text;
    m_dirty.insert(row);
    if (!m_flush.isActive())
        m_flush.start(100); // a command's output: ten times a second reads as live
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
        // A call's title is one line in its row: a multi-line command (a heredoc, `cmd; \n cmd`)
        // would spill over the rows below it. The whole command stays in the row's details.
        return it.kind == QLatin1String("tool") ? oneLineTitle(it.title) : it.title;
    case MetaRole:
        return it.meta;
    case IconRole:
        return it.icon;
    case CommandRole:
        return it.command;
    case LinkRole:
        return it.link;
    case PatchRole:
        return it.patch.toVariantList();
    case SourceRowRole:
        return index.row();
    case LabelRole: {
        if (it.tool.isEmpty())
            return QString();
        return it.streaming ? toolLabel(it.tool).live : doneLabel(it.tool, it.text);
    }
    case CodeRole:
        return !it.tool.isEmpty() && toolLabel(it.tool).code;
    case FailedRole:
        return it.failed;
    case JoinPrevRole:
        return isWork(index.row()) && isWork(index.row() - 1);
    case JoinNextRole:
        return isWork(index.row()) && isWork(index.row() + 1);
    case GroupFirstRole:
    case GroupHiddenRole:
    case GroupOpenRole: {
        const Run r = runOf(index.row());
        if (!r.folded)
            return false;
        const bool open = m_openRuns.contains(r.first);
        if (role == GroupOpenRole)
            return open;
        if (role == GroupFirstRole)
            return index.row() == r.first;
        return !open && index.row() != r.first;
    }
    case SummaryRole:
    case AddedRole:
    case RemovedRole:
    case GroupFailedRole: {
        const Run r = runOf(index.row());
        if (!r.folded || index.row() != r.first)
            return role == SummaryRole ? QVariant(QString()) : QVariant(0);
        QList<WorkStep> steps;
        int failedTasks = 0;
        for (int i = r.first; i <= r.last; ++i) {
            const Item &w = m_items.at(i);
            if (w.kind == QLatin1String("notice")) {
                // A task's end, not a call: the summary counts the calls; a failed task still
                // shows in the run's "failed" while it is folded.
                failedTasks += w.failed;
                continue;
            }
            const bool tool = w.kind == QLatin1String("tool");
            steps.append({tool ? w.tool : QString(), oneLineTitle(w.title), w.meta, w.failed,
                          tool && writeReplacedFile(w.tool, w.text)});
        }
        const WorkSummary sum = summarizeWork(steps);
        switch (role) {
        case SummaryRole:
            return sum.text;
        case AddedRole:
            return sum.added;
        case RemovedRole:
            return sum.removed;
        default:
            return sum.failed + failedTasks;
        }
    }
    default:
        return {};
    }
}

QHash<int, QByteArray> TranscriptModel::roleNames() const
{
    return {{KindRole, "kind"},
            {TextRole, "text"},
            {StreamingRole, "streaming"},
            {TitleRole, "title"},
            {MetaRole, "meta"},
            {IconRole, "icon"},
            {CommandRole, "command"},
            {LabelRole, "label"},
            {CodeRole, "code"},
            {FailedRole, "failed"},
            {JoinPrevRole, "joinPrev"},
            {JoinNextRole, "joinNext"},
            {GroupFirstRole, "groupFirst"},
            {GroupHiddenRole, "groupHidden"},
            {GroupOpenRole, "groupOpen"},
            {SummaryRole, "summary"},
            {AddedRole, "added"},
            {RemovedRole, "removed"},
            {GroupFailedRole, "groupFailed"},
            {LinkRole, "link"},
            {PatchRole, "patch"},
            {SourceRowRole, "sourceRow"}};
}

TranscriptView *TranscriptModel::visible()
{
    if (!m_visible)
        m_visible = new TranscriptView(this);
    return m_visible;
}

TranscriptView::TranscriptView(TranscriptModel *model)
    : QSortFilterProxyModel(model), m_model(model)
{
    setFilterRole(TranscriptModel::GroupHiddenRole); // what makes a row come or go
    setSourceModel(model);
}

void TranscriptView::toggleGroup(int sourceRow) { m_model->toggleGroup(sourceRow); }

bool TranscriptView::filterAcceptsRow(int row, const QModelIndex &parent) const
{
    return !m_model->data(m_model->index(row, 0, parent), TranscriptModel::GroupHiddenRole)
                .toBool();
}

} // namespace skyrix
