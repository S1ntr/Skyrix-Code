#pragma once

#include <QDateTime>
#include <QFileSystemWatcher>
#include <QObject>
#include <QUrl>
#include <QVariantList>

namespace skyrix {

// Side panel → Editor: files of the current project opened as tabs. Reads and
// writes only inside the project folder (QSaveFile), notices changes on disk, keeps
// unsaved text per tab. QML holds no file access of its own.
class EditorController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString root READ root WRITE setRoot NOTIFY rootChanged)
    // [{path, name, dirty, markdown}] in tab order
    Q_PROPERTY(QVariantList documents READ documents NOTIFY documentsChanged)
    Q_PROPERTY(int current READ current WRITE setCurrent NOTIFY currentChanged)
    // Of the current tab:
    Q_PROPERTY(QString path READ path NOTIFY currentChanged)
    Q_PROPERTY(QString text READ text NOTIFY textReloaded)
    Q_PROPERTY(bool dirty READ dirty NOTIFY documentsChanged)
    Q_PROPERTY(bool markdown READ markdown NOTIFY currentChanged)
    Q_PROPERTY(QString language READ language NOTIFY currentChanged)
    Q_PROPERTY(bool readOnly READ readOnly NOTIFY currentChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY currentChanged) // binary, too large, unreadable
    Q_PROPERTY(bool changedOnDisk READ changedOnDisk NOTIFY documentsChanged)
    // The current file is a picture: shown, not edited (imageUrl changes when it does).
    Q_PROPERTY(bool image READ image NOTIFY currentChanged)
    Q_PROPERTY(QUrl imageUrl READ imageUrl NOTIFY documentsChanged)

public:
    explicit EditorController(QObject *parent = nullptr);

    static constexpr qint64 kMaxBytes = 4 * 1024 * 1024;

    QString root() const { return m_root; }
    void setRoot(const QString &root);
    QVariantList documents() const;
    int current() const { return m_current; }
    void setCurrent(int index);
    QString path() const;
    QString text() const;
    bool dirty() const;
    bool markdown() const;
    QString language() const;
    bool readOnly() const;
    QString problem() const;
    bool changedOnDisk() const;
    bool image() const;
    QUrl imageUrl() const;
    static bool isImage(const QString &fileName);

    // Opens (or focuses) a file by path relative to the project. Returns its tab.
    Q_INVOKABLE int open(const QString &relativePath);
    // Opens it and puts the cursor on `line` (1-based): revealLine().
    Q_INVOKABLE int openAt(const QString &relativePath, int line);
    // The editor's text for the current tab (marks it dirty when it differs).
    Q_INVOKABLE void edit(const QString &text);
    Q_INVOKABLE bool save();
    // Drops unsaved text and reads the file again.
    Q_INVOKABLE void reload();
    Q_INVOKABLE void close(int index);
    Q_INVOKABLE bool anyDirty() const;

    static bool looksBinary(const QByteArray &head);
    static QString languageFor(const QString &fileName);

signals:
    void rootChanged();
    void documentsChanged();
    void currentChanged();
    void textReloaded(); // the editor must take `text` (open, switch, reload)
    void saveFailed(const QString &message);
    void revealLine(int line);

private:
    struct Doc {
        QString path; // relative
        QString saved;
        QString text;
        QString problem;
        QDateTime modified;
        bool changedOnDisk = false;
    };
    QString absolute(const QString &relativePath) const;
    bool inside(const QString &absolutePath) const;
    void load(Doc &d);
    void onFileChanged(const QString &absolutePath);
    const Doc *cur() const;

    QString m_root;
    QList<Doc> m_docs;
    int m_current = -1;
    QFileSystemWatcher m_watcher;
};

} // namespace skyrix
