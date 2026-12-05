#pragma once

#include <QColor>
#include <QFont>
#include <QQuickPaintedItem>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <memory>

#include "core/TerminalText.h"
#include "core/VtScreen.h"
#include "platform/Pty.h"

namespace skyrix::qml {

// QML: one terminal. Runs the user's shell in a pty, draws the VtScreen, handles keys,
// mouse (selection, wheel, mouse reporting for full-screen programs) and clipboard.
//   TerminalView { cwd: project; active: visible; font…; colors… }
class TerminalView : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString cwd READ cwd WRITE setCwd NOTIFY cwdChanged)
    // The shell starts when the view is first active (visible) and has a size.
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(QString fontFamily READ fontFamily WRITE setFontFamily NOTIFY fontChanged)
    Q_PROPERTY(int fontPixelSize READ fontPixelSize WRITE setFontPixelSize NOTIFY fontChanged)
    Q_PROPERTY(QColor foreground READ foreground WRITE setForeground NOTIFY colorsChanged)
    Q_PROPERTY(QColor background READ background WRITE setBackground NOTIFY colorsChanged)
    Q_PROPERTY(
        QColor selectionColor READ selectionColor WRITE setSelectionColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor cursorColor READ cursorColor WRITE setCursorColor NOTIFY colorsChanged)
    // 16 ANSI colours (0-7 normal, 8-15 bright).
    Q_PROPERTY(QVariantList palette READ palette WRITE setPalette NOTIFY colorsChanged)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(QString title READ title NOTIFY titleChanged)
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChanged)
    Q_PROPERTY(int columns READ columns NOTIFY sizeChanged)
    Q_PROPERTY(int rows READ rows NOTIFY sizeChanged)
    // Search (find / findNext): every match is marked, the current one stronger.
    Q_PROPERTY(int matchCount READ matchCount NOTIFY searchChanged)
    Q_PROPERTY(int matchIndex READ matchIndex NOTIFY searchChanged)
    Q_PROPERTY(QColor matchColor MEMBER m_matchColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor currentMatchColor MEMBER m_currentMatchColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor linkColor MEMBER m_linkColor NOTIFY colorsChanged)
    Q_PROPERTY(bool cursorBlink MEMBER m_cursorBlink NOTIFY colorsChanged)

public:
    explicit TerminalView(QQuickItem *parent = nullptr);
    ~TerminalView() override;

    QString cwd() const { return m_cwd; }
    void setCwd(const QString &cwd);
    bool active() const { return m_active; }
    void setActive(bool active);
    QString fontFamily() const { return m_family; }
    void setFontFamily(const QString &family);
    int fontPixelSize() const { return m_pixelSize; }
    void setFontPixelSize(int size);
    QColor foreground() const { return m_fg; }
    void setForeground(const QColor &c);
    QColor background() const { return m_bg; }
    void setBackground(const QColor &c);
    QColor selectionColor() const { return m_selection; }
    void setSelectionColor(const QColor &c);
    QColor cursorColor() const { return m_cursor; }
    void setCursorColor(const QColor &c);
    QVariantList palette() const { return m_paletteList; }
    void setPalette(const QVariantList &p);
    bool running() const { return m_pty && m_pty->running(); }
    QString title() const { return m_screen.title(); }
    bool hasSelection() const { return m_hasSelection; }
    int columns() const { return m_screen.columns(); }
    int rows() const { return m_screen.rows(); }
    int matchCount() const { return int(m_matches.size()); }
    int matchIndex() const { return m_matchIndex; }

    Q_INVOKABLE void start();
    Q_INVOKABLE void restart();
    Q_INVOKABLE void copy();
    Q_INVOKABLE void paste();
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE void selectAll();
    // Sends text to the program as if typed (used by the "run in terminal" actions).
    Q_INVOKABLE void sendText(const QString &text);
    Q_INVOKABLE void kill();
    // Marks every occurrence and goes to the latest one; returns how many there are.
    Q_INVOKABLE int find(const QString &query);
    Q_INVOKABLE void findNext(bool backward = false);
    Q_INVOKABLE void clearSearch();

    void paint(QPainter *painter) override;

signals:
    void cwdChanged();
    void activeChanged();
    void fontChanged();
    void colorsChanged();
    void runningChanged();
    void titleChanged();
    void selectionChanged();
    void sizeChanged();
    void finished(int exitCode);
    void contextMenuRequested(qreal x, qreal y);
    void searchChanged();
    // Ctrl+click on a path in the output (resolved against the shell's folder, exists).
    void fileActivated(const QString &path, int line, int column);
    // Ctrl+F: the panel opens its search bar.
    void findRequested();

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void componentComplete() override;

private:
    struct Pos {
        int line = 0, col = 0;
        bool operator==(const Pos &o) const { return line == o.line && col == o.col; }
        bool operator<(const Pos &o) const { return line != o.line ? line < o.line : col < o.col; }
    };

    void updateMetrics();
    void updateSize();
    void onOutput(const QByteArray &data);
    void sendKey(const QByteArray &bytes);
    void sendMouse(int button, bool press, bool motion, const QPointF &p, Qt::KeyboardModifiers m);
    Pos posAt(const QPointF &p) const;
    int topLine() const; // absolute index of the first visible line
    QColor resolve(uint32_t color, bool foreground) const;
    void scrollBy(int lines);
    bool inSelection(int line, int col) const;
    QString selectedText() const;
    void setSelection(Pos a, Pos b);
    QByteArray encodeKey(QKeyEvent *event) const;
    void showMatch();
    void updateHoverLink(const QPointF &p, Qt::KeyboardModifiers mods);
    bool activateLink(const QPointF &p);
    void restartBlink();

    // Search
    QString m_query;
    QList<terminaltext::Match> m_matches;
    int m_matchIndex = -1;
    QTimer m_research; // output arrived while searching: search again, at most every 250 ms
    QColor m_matchColor{0xE0, 0xA8, 0x3A, 0x55}, m_currentMatchColor{0xE0, 0xA8, 0x3A, 0xC0};
    // Links (Ctrl + pointer)
    struct HoverLink {
        int line = -1, from = 0, to = 0; // cells [from, to)
        bool url = false;
        QString target; // URL or absolute path
        int row = 0, column = 0;
    } m_link;
    QPointF m_pointer{-1, -1};
    QColor m_linkColor{0x3B, 0x8B, 0xFF};
    // Cursor blink: on while typing or output arrives, then blinks.
    bool m_cursorBlink = true;
    bool m_blinkOn = true;
    QTimer m_blink;
    // Text sent before the shell was ready (sendText), and whether it printed anything yet.
    QByteArray m_pendingInput;
    bool m_sawOutput = false;

    std::unique_ptr<IPty> m_pty;
    VtScreen m_screen{80, 24, 5000};
    QTimer m_repaint; // output bursts are drawn once per frame
    quint64 m_drawnRevision = 0;

    QString m_cwd;
    bool m_active = false;
    bool m_started = false;
    bool m_exited = false;
    QString m_family;
    int m_pixelSize = 13;
    QFont m_font;
    qreal m_cellW = 8, m_cellH = 16, m_ascent = 12;
    QColor m_fg{0xED, 0xED, 0xED}, m_bg{0x0D, 0x0D, 0x0D}, m_selection{0x3B, 0x8B, 0xFF, 0x59},
        m_cursor{0xED, 0xED, 0xED};
    QVariantList m_paletteList;
    QColor m_palette[16];

    int m_scroll = 0; // lines scrolled up from the bottom
    int m_lastScrollback = 0;
    bool m_hasSelection = false;
    bool m_selecting = false;
    Pos m_anchor, m_selA, m_selB;
    bool m_mouseReporting = false; // a button is held and reported to the program
    int m_clicks = 0;
};

} // namespace skyrix::qml
