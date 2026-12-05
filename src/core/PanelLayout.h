#pragma once

#include <QHash>
#include <QList>
#include <QMap>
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
    // Panels put away with minimize(): their content lives on and open() puts each back
    // where it was.
    Q_PROPERTY(QStringList minimized READ minimized NOTIFY changed)
    // Panels an agent is working in right now (e.g. its browser tools drive the browser):
    // the top bar marks their icons, open or not.
    Q_PROPERTY(QStringList busy READ busy NOTIFY busyChanged)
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
    QStringList minimized() const { return m_parked.keys(); }
    QStringList busy() const { return m_busy; }
    Q_INVOKABLE void setBusy(const QString &id, bool busy);

    Q_INVOKABLE bool isOpen(const QString &id) const;
    // Its column holds nothing else (moving it beside another needs no extra column).
    Q_INVOKABLE bool aloneInColumn(const QString &id) const;
    // Already open: nothing moves. A minimized panel returns to its place.
    Q_INVOKABLE void open(const QString &id);
    Q_INVOKABLE void close(const QString &id);
    // Like close, but remembers the place (column, row, sizes) for the next open().
    Q_INVOKABLE void minimize(const QString &id);
    // Puts an open panel beside another: edge = left | right (own column) | top | bottom.
    Q_INVOKABLE void move(const QString &id, const QString &target, const QString &edge);

    // Pixel geometry: {panels: {id: {x, y, width, height}},
    //  handles: [{x, y, width, height, vertical, index, id}]}. A vertical handle is the line
    // right of column `index`; a horizontal one the line below panel `id`.
    Q_INVOKABLE QVariantMap arrange(double width, double height) const;
    // Moves the line right of column `index` / below panel `id` to x / y in the same space.
    Q_INVOKABLE void resizeColumn(int index, double x, double width);
    Q_INVOKABLE void resizeRow(const QString &id, double y, double height);
    // The side area grows from `width` by `by` px (shrinks when negative): all of it goes to
    // (comes from) the column of panel `id`, the others keep their pixels.
    Q_INVOKABLE void widen(const QString &id, double by, double width);

    Q_INVOKABLE QString save() const;
    Q_INVOKABLE void restore(const QString &state);

signals:
    void changed();
    void busyChanged();

private:
    struct Column {
        QStringList ids;
        double weight = 1;
    };
    QList<Column> shown() const;
    void bump();

    struct Spot {
        int column = 0;
        int row = 0;
        bool alone = false; // the only panel of its column
        double weight = 1;
        double columnWeight = 1;
    };
    bool reopen(const QString &id);

    QList<Column> m_columns;
    QMap<QString, Spot> m_parked;
    QStringList m_busy;
    QHash<QString, double> m_weights; // a panel's share of its column's height
    int m_maxColumns = 3;
    int m_revision = 0;
};

} // namespace skyrix
