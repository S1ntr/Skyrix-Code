#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QStringList>
#include <QVariantMap>

namespace skyrix {

// How the open side panels share the side area: columns of stacked panels.
// The first panel fills it, the second goes below (half and half), further ones open in a
// column beside. Sizes are weights, so they survive window resizes. A panel stays where it
// is until it is closed or moved; when fewer columns fit, the last ones are shown stacked
// in the last column that fits, without changing the stored arrangement.
class PanelLayout : public QObject {
    Q_OBJECT
    // Open panels in reading order (column by column).
    Q_PROPERTY(QStringList panels READ panels NOTIFY changed)
    // Columns that fit the window; set by the shell.
    Q_PROPERTY(int maxColumns READ maxColumns WRITE setMaxColumns NOTIFY changed)
    // Columns shown: min(stored, maxColumns).
    Q_PROPERTY(int columns READ columns NOTIFY changed)
    // Bumped on every change, for bindings on arrange().
    Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
    static constexpr int kLine = 1;       // line between panels
    static constexpr int kMinHeight = 96; // a panel's header and a little of its body
    static constexpr int kMinWidth = 240;

    explicit PanelLayout(QObject *parent = nullptr);

    QStringList panels() const;
    int maxColumns() const { return m_maxColumns; }
    void setMaxColumns(int n);
    int columns() const { return int(shown().size()); }
    int revision() const { return m_revision; }

    Q_INVOKABLE bool isOpen(const QString &id) const;
    // Its column holds nothing else (moving it beside another needs no extra column).
    Q_INVOKABLE bool aloneInColumn(const QString &id) const;
    // Already open: nothing moves.
    Q_INVOKABLE void open(const QString &id);
    Q_INVOKABLE void close(const QString &id);
    // Puts an open panel beside another: edge = left | right (own column) | top | bottom.
    Q_INVOKABLE void move(const QString &id, const QString &target, const QString &edge);

    // Pixel geometry: {panels: {id: {x, y, width, height}},
    //  handles: [{x, y, width, height, vertical, index, id}]}. A vertical handle is the line
    // right of column `index`; a horizontal one the line below panel `id`.
    Q_INVOKABLE QVariantMap arrange(double width, double height) const;
    // Moves the line right of column `index` / below panel `id` to x / y in the same space.
    Q_INVOKABLE void resizeColumn(int index, double x, double width);
    Q_INVOKABLE void resizeRow(const QString &id, double y, double height);

    Q_INVOKABLE QString save() const;
    Q_INVOKABLE void restore(const QString &state);

signals:
    void changed();

private:
    struct Column {
        QStringList ids;
        double weight = 1;
    };
    QList<Column> shown() const;
    void bump();

    QList<Column> m_columns;
    QHash<QString, double> m_weights; // a panel's share of its column's height
    int m_maxColumns = 3;
    int m_revision = 0;
};

} // namespace skyrix
