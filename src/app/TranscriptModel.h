#pragma once

#include <QAbstractListModel>
#include <QJsonArray>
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
        JoinNextRole, // tool/thinking: the row below is agent work too
        // A run of work rows followed by anything (a message): folded into one line.
        GroupFirstRole,  // the first row of a folded run: it carries the summary line
        GroupHiddenRole, // a row of a folded run that is closed: not shown
        GroupOpenRole,   // the run is folded and the user opened it
        SummaryRole,     // first row: "Read 3 files, ran 2 commands"
        AddedRole,       // first row: lines added by the run's edits
        RemovedRole,     // first row: lines removed
        GroupFailedRole, // first row: calls of the run that failed
        LinkRole,        // tool: the session of the subagent it started (to watch it)
        PatchRole        // tool: a file edit's patch (core/EditPatch), shown as code when opened
    };
    struct Item {
        QString kind; // user | assistant | thinking | tool | error | notice
        QString text;
        bool streaming = false;
        QString title;
        QString meta;
        QString icon;
        QString command;  // a shell command the call ran: "Run in terminal" offers it again
        QString tool;     // tool rows: the tool's name (label from core/ToolLabels)
        QString link;     // agent rows: the session of the subagent the call started
        QJsonArray patch; // file edits: what changed (core/EditPatch)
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
    // Replaces the text of a running tool call's row (its live output); batched like
    // appendText. Rows that are not a running call are left alone.
    void setLiveText(int row, const QString &text);
    void setLink(int row, const QString &link);
    void setPatch(int row, const QJsonArray &patch);
    void flush();
    const Item &at(int row) const { return m_items.at(row); }
    // Opens / closes the folded run that `row` belongs to.
    Q_INVOKABLE void toggleGroup(int row);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void countChanged();

private:
    bool isWork(int row) const; // a tool or thinking row
    struct Run {
        int first = -1;
        int last = -1;
        bool folded = false; // 2+ rows, a tool among them, and something after them
    };
    Run runOf(int row) const;
    void touchRun(int row); // the run's rows report their group roles again
    QSet<int> m_openRuns;   // first rows of runs the user opened
    QList<Item> m_items;
    QSet<int> m_dirty;
    QTimer m_flush;
};

} // namespace skyrix
