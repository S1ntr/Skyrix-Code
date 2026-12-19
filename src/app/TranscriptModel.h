#pragma once

#include <QAbstractListModel>
#include <QJsonArray>
#include <QSet>
#include <QSortFilterProxyModel>
#include <QTimer>

namespace skyrix {

class TranscriptView;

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
        PatchRole,       // tool: a file edit's patch (core/EditPatch), shown as code when opened
        SourceRowRole    // the row itself: the same number in visible()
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
    // A tool call's row told again with more of the call (an agent that announces it before
    // its input is known): its tool, title, status, icon and command from `call`.
    void updateCall(int row, const Item &call);
    void flush();
    const Item &at(int row) const { return m_items.at(row); }
    // Opens / closes the folded run that `row` belongs to.
    Q_INVOKABLE void toggleGroup(int row);

    // The rows that show: without the ones a folded run hides. What the view takes, so a long
    // conversation costs it only what is on screen.
    TranscriptView *visible();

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
    // Runs of all rows, worked out once after rows came or went: every row asks several times.
    mutable QList<Run> m_runs;
    mutable bool m_runsDirty = true;
    TranscriptView *m_visible = nullptr;
    void touchRun(int row); // the run's rows report their group roles again
    QSet<int> m_openRuns;   // first rows of runs the user opened
    QList<Item> m_items;
    QSet<int> m_dirty;
    QTimer m_flush;
};

// The rows of a TranscriptModel that show (see TranscriptModel::visible).
class TranscriptView : public QSortFilterProxyModel {
    Q_OBJECT
public:
    explicit TranscriptView(TranscriptModel *model);
    // `sourceRow`: the row's SourceRowRole.
    Q_INVOKABLE void toggleGroup(int sourceRow);

protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override;

private:
    TranscriptModel *m_model;
};

} // namespace skyrix
