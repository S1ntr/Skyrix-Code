#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QList>
#include <QString>
#include <QVariantMap>

#include <functional>

namespace skyrix {

struct Command {
    QString id;       // stable identifier, e.g. "view.toggleRightPanel"
    QString title;    // human readable, shown in palette
    QString category; // e.g. "View", "Theme"
    QString shortcut; // current key sequence, e.g. "Ctrl+B" ("" = none)
};

// Registry of app commands, exposed to QML as a filterable list model for the command palette.
// Execution is decoupled: trigger(id) emits triggered(id) and UI/services react.
class CommandRegistry : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    // id → key sequence, for Shortcut items (the user's own where they changed one).
    Q_PROPERTY(QVariantMap shortcuts READ shortcuts NOTIFY shortcutsChanged)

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

    // Settings → Keyboard shortcuts. A sequence given to one command is taken from any other.
    QVariantMap shortcuts() const;
    // [{id, title, category, shortcut, defaultShortcut}] in registration order.
    Q_INVOKABLE QVariantList commandList() const;
    Q_INVOKABLE void setShortcut(const QString &id, const QString &sequence);
    Q_INVOKABLE void resetShortcut(const QString &id);
    Q_INVOKABLE void resetAllShortcuts();
    // A pressed key as a sequence ("Ctrl+Shift+K"); "" for a modifier alone.
    Q_INVOKABLE static QString sequenceFor(int key, int modifiers);
    // Persistence: `load` gives the stored sequence of an id (a null QVariant: none stored),
    // `save` stores one (a null QVariant: back to the default).
    void setStorage(std::function<QVariant(const QString &)> load,
                    std::function<void(const QString &, const QVariant &)> save);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void filterChanged();
    void countChanged();
    void triggered(const QString &id);
    void shortcutsChanged();

private:
    void refilter();

    void assign(const QString &id, const QString &sequence, bool store);

    QList<Command> m_all;
    QHash<QString, QString> m_defaults;
    std::function<QVariant(const QString &)> m_load;
    std::function<void(const QString &, const QVariant &)> m_save;
    QList<int> m_visible; // indices into m_all, sorted by score
    QString m_filter;
};

} // namespace skyrix
