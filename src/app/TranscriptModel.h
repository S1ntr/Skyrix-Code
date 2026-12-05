#pragma once

#include <QAbstractListModel>
#include <QSet>
#include <QTimer>

namespace skyrix {

// Display items of the open session, derived from stored provider-native turns
// and from live agent events. Text deltas are coalesced (~25 Hz) so the
// Markdown view is not re-laid out on every token.
class TranscriptModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
public:
    enum Role {
        KindRole = Qt::UserRole + 1,
        TextRole,
        StreamingRole,
        TitleRole,
        MetaRole,
        IconRole,
        CommandRole,
        LabelRole,    // tool: the action in words ("Ran" / "Running" while live)
        CodeRole,     // tool: the target is code (mono)
        FailedRole,   // tool: the call failed
        JoinPrevRole, // tool/thinking: the row above is agent work too (one thread)
        JoinNextRole  // tool/thinking: the row below is agent work too
    };
    struct Item {
        QString kind; // user | assistant | thinking | tool | error | notice
        QString text;
        bool streaming = false;
        QString title;
        QString meta;
        QString icon;
        QString command; // a shell command the call ran: "Run in terminal" offers it again
        QString tool;    // tool rows: the tool's name (label from core/ToolLabels)
        bool failed = false;
    };

    explicit TranscriptModel(QObject *parent = nullptr);

    void reset(const QList<Item> &items);
    int append(const Item &item);
    // Appends text to item `row`; UI update is batched.
    void appendText(int row, const QString &text);
    void setStreaming(int row, bool streaming);
    void setMeta(int row, const QString &meta, bool failed = false);
    void setText(int row, const QString &text);
    void flush();
    const Item &at(int row) const { return m_items.at(row); }

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void countChanged();

private:
    bool isWork(int row) const; // a tool or thinking row
    QList<Item> m_items;
    QSet<int> m_dirty;
    QTimer m_flush;
};

} // namespace skyrix
