#pragma once

#include <QAbstractListModel>
#include <QList>
#include <QString>

namespace skyrix {

struct Command {
    QString id;       // stable identifier, e.g. "view.toggleRightPanel"
    QString title;    // human readable, shown in palette
    QString category; // e.g. "View", "Theme"
    QString shortcut; // display only, e.g. "Ctrl+B"
};

// Registry of app commands, exposed to QML as a filterable list model for the command palette.
// Execution is decoupled: trigger(id) emits triggered(id) and UI/services react.
class CommandRegistry : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Role { IdRole = Qt::UserRole + 1, TitleRole, CategoryRole, ShortcutRole };

    explicit CommandRegistry(QObject *parent = nullptr);

    // Returns false if a command with the same id already exists.
    bool add(const Command &command);
    bool contains(const QString &id) const;

    QString filter() const { return m_filter; }
    void setFilter(const QString &filter);

    Q_INVOKABLE QString idAt(int row) const;
    Q_INVOKABLE bool trigger(const QString &id);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void filterChanged();
    void countChanged();
    void triggered(const QString &id);

private:
    void refilter();

    QList<Command> m_all;
    QList<int> m_visible; // indices into m_all, sorted by score
    QString m_filter;
};

} // namespace skyrix
