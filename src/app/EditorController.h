#pragma once

#include <QDateTime>
#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

#include "lsp/LspHost.h"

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
    // What the project's language server says about the current file's text (unsaved too):
    // [{line, character, endLine, endCharacter (0-based, UTF-16 = QString units), severity
    // 1 error … 4 hint, message, source}]
    Q_PROPERTY(QVariantList diagnostics READ diagnostics NOTIFY diagnosticsChanged)
    // The current file's server: "" none, "starting", "ready", "failed"; its name and error.
    Q_PROPERTY(QString lspState READ lspState NOTIFY lspChanged)
    Q_PROPERTY(QString lspName READ lspName NOTIFY lspChanged)
    Q_PROPERTY(QString lspError READ lspError NOTIFY lspChanged)

public:
    explicit EditorController(QObject *parent = nullptr);

    static constexpr qint64 kMaxBytes = 4LL * 1024 * 1024;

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

    // Each session keeps its own tabs (unsaved text too): showing another session puts the
    // shown one's away and brings back that one's, as it was. `root` is the session's folder;
    // a session shown in another folder than its tabs were opened in starts empty.
    QString session() const { return m_session; }
    Q_INVOKABLE void show(const QString &session, const QString &root);
    // A draft became a session: its tabs are that session's now.
    Q_INVOKABLE void renameSession(const QString &from, const QString &to);
    // A deleted session's tabs go.
    Q_INVOKABLE void forgetSession(const QString &session);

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

    // Language features (src/app/EditorLanguage.cpp). Positions are 0-based, UTF-16 units.
    void setLspHost(LspHost *host);
    QVariantList diagnostics() const { return m_diagnostics; }
    QString lspState() const;
    QString lspName() const;
    QString lspError() const;
    // Type and docs of the symbol at a position: hoverReady(line, character, markdown) (empty
    // markdown when there is none).
    Q_INVOKABLE void hover(int line, int character);
    // Opens the file where the symbol is defined at its line (notice() when it is outside the
    // project or has no definition).
    Q_INVOKABLE void gotoDefinition(int line, int character);

    static bool looksBinary(const QByteArray &head);
    static QString languageFor(const QString &fileName);

signals:
    void rootChanged();
    void documentsChanged();
    void currentChanged();
    void textReloaded(); // the editor must take `text` (open, switch, reload)
    void saveFailed(const QString &message);
    void revealLine(int line);
    void diagnosticsChanged();
    void lspChanged();
    void hoverReady(int line, int character, const QString &markdown);
    void notice(const QString &message);
    // The cursor goes to this place in the current file (after a definition opened it).
    void revealPosition(int line, int character);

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
    void rewatch();

    // The tabs of a session that is not shown.
    struct Shelf {
        QString root;
        QList<Doc> docs;
        int current = -1;
    };

    QString m_root;
    QList<Doc> m_docs;
    int m_current = -1;
    QString m_session;
    QHash<QString, Shelf> m_shelves;
    bool m_dropShown = false;
    QFileSystemWatcher m_watcher;

    // Language server of the current file.
    LspClient *lspClient(bool start);
    void syncLsp();
    void updateDiagnostics();
    QPointer<LspHost> m_lsp;
    QPointer<LspClient> m_client; // the current file's, once asked
    QSet<LspClient *> m_watched;
    QVariantList m_diagnostics;
    QTimer m_lspSync;
    int m_hoverTicket = 0;
    bool m_lspWired = false;
};

} // namespace skyrix
