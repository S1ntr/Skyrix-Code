#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QSet>

#include "core/GitDiff.h"

namespace skyrix {

// Everything changed in a project since the last commit, as one scrolling list: per file a
// header row, then its hunks (a "gap" row for the unchanged lines between them, then the
// lines). Git runs and the diff is parsed on a pool thread; the view only gets rows.
// A file can be collapsed, given more context around its hunks, or shown past the line
// limit a long diff starts with.
class ProjectDiffModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(int fileCount READ fileCount NOTIFY changed)
    Q_PROPERTY(int added READ added NOTIFY changed)
    Q_PROPERTY(int removed READ removed NOTIFY changed)
    Q_PROPERTY(bool allCollapsed READ allCollapsed NOTIFY changed)
    Q_PROPERTY(int numberDigits READ numberDigits NOTIFY changed)

public:
    enum Role {
        KindRole = Qt::UserRole + 1, // "file", "gap", "line", "more", "binary", "empty"
        PathRole,
        OldPathRole,
        StatusRole,
        AddedRole,
        RemovedRole,
        CollapsedRole,
        SignRole, // "+", "-", " "
        TextRole,
        OldNoRole,
        NewNoRole,
        CountRole, // hidden lines of a gap, lines left of a "more" row
        SectionRole,
        FirstRole, // the first row of its file after the header
    };

    explicit ProjectDiffModel(QObject *parent = nullptr);
    ~ProjectDiffModel() override;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    bool loading() const { return m_loading; }
    bool loaded() const { return m_loaded; }
    QString error() const { return m_error; }
    int fileCount() const { return int(m_files.size()); }
    int added() const;
    int removed() const;
    bool allCollapsed() const;
    int numberDigits() const { return m_digits; }

    // Reads the project's diff again (collapsed files and extra context stay for the same
    // folder). Several calls while git runs end in one more read.
    Q_INVOKABLE void load(const QString &root);
    Q_INVOKABLE void toggle(const QString &path);
    Q_INVOKABLE void setAllCollapsed(bool collapsed);
    // More unchanged lines around this file's hunks (reads its diff again).
    Q_INVOKABLE void expandContext(const QString &path);
    // Lifts the line limit of a long file.
    Q_INVOKABLE void showMore(const QString &path);
    // The header row of the file a row belongs to (-1 for none), and that file's fields.
    Q_INVOKABLE int headerRow(int row) const;
    Q_INVOKABLE QVariantMap fileAt(int row) const;
    // The next file's header row after `row`, -1 when there is none.
    Q_INVOKABLE int nextHeaderRow(int row) const;

    // Dev (--demo-usage): a fixed diff instead of git, for screenshots.
    void setDemo(bool on) { m_demo = on; }
    // Lines a file starts with before "Show N more lines".
    static constexpr int kLineLimit = 1200;
    static constexpr int kContextStep = 20;

    // The load itself, synchronous: for tests and the pool thread.
    struct Result {
        QList<GitDiffFile> files;
        QString error;
    };
    static Result read(const QString &root, const QHash<QString, int> &context);

signals:
    void loadingChanged();
    void changed();

private:
    enum class Kind { File, Gap, Line, More, Binary, Empty };
    struct Row {
        Kind kind;
        int file;
        int hunk = -1;
        int line = -1;
        int count = 0;
    };
    void apply(const Result &r);
    void rebuild();

    QList<GitDiffFile> m_files;
    QList<Row> m_rows;
    QSet<QString> m_collapsed;
    QHash<QString, int> m_context; // context lines per file, when more than the default
    QSet<QString> m_unlimited;
    QString m_root;
    QString m_error;
    int m_digits = 1;
    int m_generation = 0;
    bool m_loading = false;
    bool m_loaded = false;
    bool m_again = false;
    bool m_demo = false;
};

} // namespace skyrix
