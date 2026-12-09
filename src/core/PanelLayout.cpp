#include "core/PanelLayout.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace skyrix {

namespace {

constexpr int kRows = 2; // panels per column before a new column opens

// Splits `total` pixels (lines between parts excluded) by weight, whole pixels, no gaps.
// Parts below `minimum` grow to it while the others have room to give.
QList<int> share(const QList<double> &weights, int total, int minimum)
{
    const int n = int(weights.size());
    const int space = std::max(0, total - PanelLayout::kLine * (n - 1));
    minimum = std::min(minimum, n > 0 ? space / n : 0);
    QList<bool> fixed(n, false);
    QList<int> out(n, minimum);
    for (bool again = true; again;) {
        again = false;
        double sum = 0;
        int left = space;
        for (int i = 0; i < n; ++i) {
            if (fixed[i])
                left -= minimum;
            else
                sum += weights[i];
        }
        double at = 0;
        for (int i = 0; i < n; ++i) {
            if (fixed[i])
                continue;
            const int from = int(std::lround(at));
            at += sum > 0 ? left * weights[i] / sum : 0;
            out[i] = int(std::lround(at)) - from;
            if (out[i] < minimum) {
                fixed[i] = true;
                out[i] = minimum;
                again = true;
            }
        }
    }
    return out;
}

} // namespace

PanelLayout::PanelLayout(QObject *parent) : QObject(parent) {}

void PanelLayout::bump()
{
    ++m_revision;
    emit changed();
}

QStringList PanelLayout::panels() const
{
    QStringList out;
    for (const Column &c : m_columns)
        out += c.ids;
    return out;
}

bool PanelLayout::isOpen(const QString &id) const { return panels().contains(id); }

bool PanelLayout::aloneInColumn(const QString &id) const
{
    const QList<Column> cols = shown();
    return std::any_of(cols.cbegin(), cols.cend(),
                       [&id](const Column &c) { return c.ids == QStringList{id}; });
}

void PanelLayout::setMaxColumns(int n)
{
    n = std::max(1, n);
    if (n == m_maxColumns)
        return;
    m_maxColumns = n;
    bump();
}

QList<PanelLayout::Column> PanelLayout::shown() const
{
    QList<Column> out = m_columns;
    while (out.size() > m_maxColumns) {
        const Column last = out.takeLast();
        out.last().ids += last.ids;
    }
    return out;
}

void PanelLayout::open(const QString &id)
{
    if (id.isEmpty() || isOpen(id))
        return;
    if (reopen(id)) {
        bump();
        return;
    }
    // Below in the newest column with room, else in any, else a new column.
    Column *into = nullptr;
    if (!m_columns.isEmpty() && m_columns.last().ids.size() < kRows)
        into = &m_columns.last();
    for (Column &c : m_columns)
        if (!into && c.ids.size() < kRows)
            into = &c;
    if (!into) {
        double sum = 0;
        for (const Column &c : std::as_const(m_columns))
            sum += c.weight;
        m_columns.append({{}, m_columns.isEmpty() ? 1.0 : sum / double(m_columns.size())});
        into = &m_columns.last();
    }
    into->ids.append(id);
    // A fair start: the column shares its height evenly again.
    for (const QString &p : std::as_const(into->ids))
        m_weights[p] = 1;
    bump();
}

bool PanelLayout::reopen(const QString &id)
{
    const auto it = m_parked.constFind(id);
    if (it == m_parked.cend())
        return false;
    const Spot spot = *it;
    m_parked.erase(it);
    const int columns = int(m_columns.size());
    if (spot.alone) {
        m_columns.insert(std::min(spot.column, columns), Column{{id}, spot.columnWeight});
    } else if (spot.column < columns && m_columns[spot.column].ids.size() < kRows) {
        QStringList &ids = m_columns[spot.column].ids;
        ids.insert(std::min<qsizetype>(spot.row, ids.size()), id);
    } else {
        return false; // its column is gone or full: placed like a new panel
    }
    m_weights[id] = spot.weight;
    return true;
}

void PanelLayout::setBusy(const QString &id, bool busy)
{
    if (id.isEmpty() || m_busy.contains(id) == busy)
        return;
    if (busy)
        m_busy.append(id);
    else
        m_busy.removeOne(id);
    emit busyChanged();
}

void PanelLayout::minimize(const QString &id)
{
    for (qsizetype i = 0; i < m_columns.size(); ++i) {
        const qsizetype row = m_columns[i].ids.indexOf(id);
        if (row < 0)
            continue;
        const Spot spot{int(i), int(row), m_columns[i].ids.size() == 1, m_weights.value(id, 1),
                        m_columns[i].weight};
        close(id);
        m_parked.insert(id, spot);
        emit changed(); // `minimized` (close() already bumped the revision)
        return;
    }
}

void PanelLayout::close(const QString &id)
{
    if (m_parked.remove(id) > 0 && !isOpen(id)) {
        bump();
        return;
    }
    for (qsizetype i = 0; i < m_columns.size(); ++i) {
        if (!m_columns[i].ids.removeOne(id))
            continue;
        if (m_columns[i].ids.isEmpty())
            m_columns.removeAt(i);
        m_weights.remove(id);
        bump();
        return;
    }
}

void PanelLayout::move(const QString &id, const QString &target, const QString &edge)
{
    if (id == target || !isOpen(id) || !isOpen(target))
        return;
    // Arranging changes what the user sees, so it starts from that.
    m_columns = shown();
    for (qsizetype i = 0; i < m_columns.size(); ++i)
        if (m_columns[i].ids.removeOne(id) && m_columns[i].ids.isEmpty()) {
            m_columns.removeAt(i);
            break;
        }
    for (qsizetype i = 0; i < m_columns.size(); ++i) {
        const qsizetype row = m_columns[i].ids.indexOf(target);
        if (row < 0)
            continue;
        const bool side = edge == QLatin1String("left") || edge == QLatin1String("right");
        if (side && m_columns.size() < m_maxColumns) {
            const Column c{{id}, m_columns[i].weight};
            m_columns.insert(edge == QLatin1String("left") ? i : i + 1, c);
            m_weights[id] = 1;
        } else {
            const bool before = edge == QLatin1String("top") || edge == QLatin1String("left");
            // The two share the target's height.
            const double half = m_weights.value(target, 1) / 2;
            m_weights[target] = half;
            m_weights[id] = half;
            m_columns[i].ids.insert(before ? row : row + 1, id);
        }
        break;
    }
    bump();
}

QVariantMap PanelLayout::arrange(double width, double height) const
{
    const QList<Column> cols = shown();
    QVariantMap panels;
    QVariantList handles;
    QList<double> weights;
    for (const Column &c : cols)
        weights.append(c.weight);
    const QList<int> widths = share(weights, int(width), kMinWidth);
    int x = 0;
    for (qsizetype i = 0; i < cols.size(); ++i) {
        QList<double> rows;
        for (const QString &id : cols[i].ids)
            rows.append(m_weights.value(id, 1));
        const QList<int> heights = share(rows, int(height), kMinHeight);
        int y = 0;
        for (qsizetype r = 0; r < cols[i].ids.size(); ++r) {
            const QString &id = cols[i].ids[r];
            panels.insert(
                id, QVariantMap{{"x", x}, {"y", y}, {"width", widths[i]}, {"height", heights[r]}});
            y += heights[r];
            if (r + 1 < cols[i].ids.size())
                handles.append(QVariantMap{{"x", x},
                                           {"y", y},
                                           {"width", widths[i]},
                                           {"height", kLine},
                                           {"vertical", false},
                                           {"index", int(i)},
                                           {"id", id}});
            y += kLine;
        }
        x += widths[i];
        if (i + 1 < cols.size())
            handles.append(QVariantMap{{"x", x},
                                       {"y", 0},
                                       {"width", kLine},
                                       {"height", int(height)},
                                       {"vertical", true},
                                       {"index", int(i)},
                                       {"id", QString()}});
        x += kLine;
    }
    return {{"panels", panels}, {"handles", handles}};
}

void PanelLayout::resizeColumn(int index, double x, double width)
{
    const QList<Column> cols = shown();
    if (index < 0 || index + 1 >= cols.size())
        return;
    QList<double> weights;
    for (const Column &c : cols)
        weights.append(c.weight);
    QList<int> px = share(weights, int(width), kMinWidth);
    int start = 0;
    for (int i = 0; i < index; ++i)
        start += px[i] + kLine;
    const int both = px[index] + px[index + 1];
    const int minimum = std::min(kMinWidth, both / 2);
    px[index] = std::clamp(int(std::lround(x)) - start, minimum, both - minimum);
    px[index + 1] = both - px[index];
    for (qsizetype i = 0; i < px.size(); ++i)
        m_columns[i].weight = px[i];
    // Columns not shown keep a share of the same scale.
    for (qsizetype i = px.size(); i < m_columns.size(); ++i)
        m_columns[i].weight = double(width) / double(px.size());
    bump();
}

void PanelLayout::widen(const QString &id, double by, double width)
{
    const QList<Column> cols = shown();
    double sum = 0;
    for (const Column &c : cols)
        sum += c.weight;
    if (cols.isEmpty() || sum <= 0 || width <= 0)
        return;
    QList<double> px;
    int at = -1;
    for (qsizetype i = 0; i < cols.size(); ++i) {
        px.append(cols[i].weight / sum * width);
        if (cols[i].ids.contains(id))
            at = int(i);
    }
    if (at < 0)
        return;
    px[at] = std::max(double(kMinWidth), px[at] + by);
    const double total = std::accumulate(px.cbegin(), px.cend(), 0.0);
    for (qsizetype i = 0; i < px.size(); ++i)
        m_columns[i].weight = px[i] / total * double(px.size()); // weights near 1
    bump();
}

void PanelLayout::resizeRow(const QString &id, double y, double height)
{
    const QList<Column> cols = shown();
    for (const Column &c : cols) {
        const qsizetype row = c.ids.indexOf(id);
        if (row < 0 || row + 1 >= c.ids.size())
            continue;
        QList<double> weights;
        for (const QString &p : c.ids)
            weights.append(m_weights.value(p, 1));
        QList<int> px = share(weights, int(height), kMinHeight);
        int start = 0;
        for (qsizetype i = 0; i < row; ++i)
            start += px[i] + kLine;
        const int both = px[row] + px[row + 1];
        const int minimum = std::min(kMinHeight, both / 2);
        px[row] = std::clamp(int(std::lround(y)) - start, minimum, both - minimum);
        px[row + 1] = both - px[row];
        double sum = 0;
        for (const int p : std::as_const(px))
            sum += p;
        // Average 1 per panel, the scale a new panel starts with.
        for (qsizetype i = 0; i < px.size(); ++i)
            m_weights[c.ids[i]] = sum > 0 ? px[i] * double(px.size()) / sum : 1;
        bump();
        return;
    }
}

QString PanelLayout::save() const
{
    QJsonArray cols;
    for (const Column &c : m_columns) {
        QJsonArray rows;
        for (const QString &id : c.ids)
            rows.append(QJsonObject{{"id", id}, {"weight", m_weights.value(id, 1)}});
        cols.append(QJsonObject{{"weight", c.weight}, {"panels", rows}});
    }
    if (m_parked.isEmpty()) // the plain list of columns, as layouts were always saved
        return QString::fromUtf8(QJsonDocument(cols).toJson(QJsonDocument::Compact));
    // Minimized panels too, each with its place, so they come back where they were.
    QJsonObject parked;
    for (auto it = m_parked.cbegin(); it != m_parked.cend(); ++it)
        parked.insert(it.key(), QJsonObject{{"column", it->column},
                                            {"row", it->row},
                                            {"alone", it->alone},
                                            {"weight", it->weight},
                                            {"columnWeight", it->columnWeight}});
    return QString::fromUtf8(QJsonDocument(QJsonObject{{"columns", cols}, {"minimized", parked}})
                                 .toJson(QJsonDocument::Compact));
}

void PanelLayout::restore(const QString &state)
{
    m_columns.clear();
    m_weights.clear();
    m_parked.clear();
    // A list of columns, or {columns, minimized} when panels were minimized.
    const QJsonDocument doc = QJsonDocument::fromJson(state.toUtf8());
    const QJsonArray cols = doc.isObject() ? doc.object().value("columns").toArray() : doc.array();
    QStringList seen;
    const auto weightOf = [](const QJsonObject &o) {
        const double w = o.value("weight").toDouble(1);
        return w > 0 && std::isfinite(w) ? w : 1.0;
    };
    for (const auto &v : cols) {
        Column c;
        c.weight = weightOf(v.toObject());
        const QJsonArray rows = v.toObject().value("panels").toArray();
        for (const auto &r : rows) {
            const QString id = r.toObject().value("id").toString();
            if (id.isEmpty() || seen.contains(id))
                continue;
            seen.append(id);
            c.ids.append(id);
            m_weights[id] = weightOf(r.toObject());
        }
        if (!c.ids.isEmpty())
            m_columns.append(c);
    }
    const QJsonObject parked = doc.object().value("minimized").toObject();
    for (auto it = parked.constBegin(); it != parked.constEnd(); ++it) {
        if (it.key().isEmpty() || seen.contains(it.key()))
            continue;
        const QJsonObject o = it.value().toObject();
        Spot spot;
        spot.column = std::max(0, o.value("column").toInt());
        spot.row = std::max(0, o.value("row").toInt());
        spot.alone = o.value("alone").toBool();
        spot.weight = weightOf(o);
        const double cw = o.value("columnWeight").toDouble(1);
        spot.columnWeight = cw > 0 && std::isfinite(cw) ? cw : 1.0;
        m_parked.insert(it.key(), spot);
    }
    bump();
}

} // namespace skyrix
