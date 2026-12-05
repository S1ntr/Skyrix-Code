#include "ui/TerminalView.h"

#include <QClipboard>
#include <QCursor>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QStyleHints>
#include <QUrl>
#include <QWheelEvent>
#include <cmath>

#include <algorithm>

namespace skyrix::qml {

namespace {
constexpr int kScrollStep = 3;
QColor blend(const QColor &a, const QColor &b, qreal t)
{
    return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t,
                            a.greenF() * (1 - t) + b.greenF() * t,
                            a.blueF() * (1 - t) + b.blueF() * t);
}
bool isWordChar(char32_t c)
{
    return c > 0x7F || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           c == '_' || c == '-' || c == '.' || c == '/' || c == '~' || c == ':' || c == '\\';
}
} // namespace

TerminalView::TerminalView(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    setFlag(ItemHasContents, true);
    setFlag(ItemAcceptsInputMethod, true);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton | Qt::MiddleButton);
    setActiveFocusOnTab(true);
    setRenderTarget(QQuickPaintedItem::FramebufferObject);
    setAntialiasing(false);
    setCursor(QCursor(Qt::IBeamCursor));

    m_repaint.setSingleShot(true);
    m_repaint.setInterval(12);
    connect(&m_repaint, &QTimer::timeout, this, [this] {
        update();
        emit titleChanged();
    });
    m_screen.onReply = [this](const QByteArray &bytes) {
        if (m_pty)
            m_pty->write(bytes);
    };
    m_screen.onTitle = [this](const QString &) { m_repaint.start(); };
    for (int i = 0; i < 16; ++i)
        m_palette[i] = QColor::fromHsv(0, 0, 40 + i * 12);
    updateMetrics();
    setAcceptHoverEvents(true);

    m_research.setSingleShot(true);
    m_research.setInterval(250);
    connect(&m_research, &QTimer::timeout, this, [this] {
        if (m_query.isEmpty())
            return;
        // Keep the current match where it was (by its place in the text).
        const terminaltext::Match keep = m_matchIndex >= 0 && m_matchIndex < m_matches.size()
                                             ? m_matches[m_matchIndex]
                                             : terminaltext::Match{};
        m_matches = terminaltext::find(m_screen, m_query);
        const int at = int(m_matches.indexOf(keep));
        m_matchIndex = at >= 0 ? at : int(m_matches.size()) - 1;
        emit searchChanged();
        update();
    });
    m_blink.setInterval(530);
    connect(&m_blink, &QTimer::timeout, this, [this] {
        m_blinkOn = !m_blinkOn;
        update();
    });
}

TerminalView::~TerminalView()
{
    if (m_pty)
        m_pty->kill();
}

void TerminalView::componentComplete()
{
    QQuickPaintedItem::componentComplete();
    updateSize();
}

// --- Properties ------------------------------------------------------------------------

void TerminalView::setCwd(const QString &cwd)
{
    if (cwd == m_cwd)
        return;
    m_cwd = cwd; // applies to the next start (a running shell keeps its folder)
    emit cwdChanged();
}

void TerminalView::setActive(bool active)
{
    if (active == m_active)
        return;
    m_active = active;
    emit activeChanged();
    if (active)
        start();
}

void TerminalView::setFontFamily(const QString &family)
{
    if (family == m_family)
        return;
    m_family = family;
    updateMetrics();
}

void TerminalView::setFontPixelSize(int size)
{
    if (size == m_pixelSize || size < 6)
        return;
    m_pixelSize = size;
    updateMetrics();
}

void TerminalView::setForeground(const QColor &c)
{
    m_fg = c;
    emit colorsChanged();
    update();
}
void TerminalView::setBackground(const QColor &c)
{
    m_bg = c;
    emit colorsChanged();
    update();
}
void TerminalView::setSelectionColor(const QColor &c)
{
    m_selection = c;
    emit colorsChanged();
    update();
}
void TerminalView::setCursorColor(const QColor &c)
{
    m_cursor = c;
    emit colorsChanged();
    update();
}
void TerminalView::setPalette(const QVariantList &p)
{
    m_paletteList = p;
    for (int i = 0; i < 16 && i < p.size(); ++i)
        m_palette[i] = p[i].value<QColor>();
    emit colorsChanged();
    update();
}

void TerminalView::updateMetrics()
{
    m_font = QFont(m_family.isEmpty() ? QStringLiteral("monospace") : m_family);
    m_font.setPixelSize(m_pixelSize);
    m_font.setWeight(QFont::Normal);
    m_font.setStyleHint(QFont::TypeWriter);
    m_font.setFixedPitch(true);
    m_font.setKerning(false);
    const QFontMetricsF fm(m_font);
    m_cellW = std::max<qreal>(1, fm.horizontalAdvance(QLatin1Char('M')));
    m_cellH = std::max<qreal>(1, std::ceil(fm.height()));
    m_ascent = fm.ascent();
    emit fontChanged();
    updateSize();
    update();
}

void TerminalView::geometryChange(const QRectF &n, const QRectF &o)
{
    QQuickPaintedItem::geometryChange(n, o);
    if (n.size() != o.size())
        updateSize();
}

void TerminalView::updateSize()
{
    if (!isComponentComplete() || width() < m_cellW || height() < m_cellH)
        return;
    const int cols = std::max(2, int(width() / m_cellW));
    const int rows = std::max(1, int(height() / m_cellH));
    if (cols != m_screen.columns() || rows != m_screen.rows()) {
        m_screen.resize(cols, rows);
        if (m_pty && m_pty->running())
            m_pty->resize(cols, rows);
        m_scroll = std::min(m_scroll, m_screen.scrollbackSize());
        m_lastScrollback = m_screen.scrollbackSize();
        clearSelection();
        emit sizeChanged();
    }
    if (m_active)
        start();
    update();
}

// --- Process ---------------------------------------------------------------------------

void TerminalView::start()
{
    if (m_started || !isComponentComplete() || width() < m_cellW || height() < m_cellH)
        return;
    m_started = true;
    m_exited = false;
    m_pty = IPty::create(this);
    connect(m_pty.get(), &IPty::output, this, &TerminalView::onOutput);
    connect(m_pty.get(), &IPty::finished, this, [this](int code) {
        m_exited = true;
        m_screen.feed(
            QStringLiteral(
                "\r\n\x1b[2m[Process exited with code %1 — press any key to restart]\x1b[0m")
                .arg(code)
                .toUtf8());
        m_repaint.start();
        emit runningChanged();
        emit finished(code);
    });
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("TERM"), QStringLiteral("xterm-256color"));
    env.insert(QStringLiteral("COLORTERM"), QStringLiteral("truecolor"));
    env.insert(QStringLiteral("TERM_PROGRAM"), QStringLiteral("SkyrixCode"));
    const QString dir = !m_cwd.isEmpty() && QDir(m_cwd).exists() ? m_cwd : QDir::homePath();
    if (!m_pty->start(IPty::defaultShell(), {}, dir, env, m_screen.columns(), m_screen.rows())) {
        m_exited = true;
        m_screen.feed("\x1b[31mThe shell could not be started.\x1b[0m");
    }
    m_repaint.start();
    emit runningChanged();
}

void TerminalView::restart()
{
    if (m_pty) {
        m_pty->disconnect(this);
        m_pty->kill();
        m_pty.reset();
    }
    m_started = false;
    m_sawOutput = false;
    m_screen.reset();
    m_screen.resize(std::max(2, int(width() / m_cellW)), std::max(1, int(height() / m_cellH)));
    m_scroll = 0;
    m_lastScrollback = 0;
    clearSelection();
    start();
}

void TerminalView::kill()
{
    if (m_pty)
        m_pty->kill();
}

void TerminalView::onOutput(const QByteArray &data)
{
    m_screen.feed(data);
    if (!m_sawOutput) {
        m_sawOutput = true;
        if (!m_pendingInput.isEmpty()) {
            // A moment later: the prompt usually follows the banner.
            QTimer::singleShot(150, this, [this] {
                if (m_pty && m_pty->running() && !m_pendingInput.isEmpty())
                    m_pty->write(std::exchange(m_pendingInput, {}));
            });
        }
    }
    if (m_scroll > 0) { // reading history: keep what is on screen where it is
        const int grown = m_screen.scrollbackSize() - m_lastScrollback;
        m_scroll = std::min(m_scroll + std::max(0, grown), m_screen.scrollbackSize());
    }
    m_lastScrollback = m_screen.scrollbackSize();
    if (!m_repaint.isActive())
        m_repaint.start();
    if (!m_query.isEmpty() && !m_research.isActive())
        m_research.start();
    restartBlink();
}

void TerminalView::restartBlink()
{
    // Solid while something happens; blinks only when the terminal waits for input.
    m_blinkOn = true;
    if (m_cursorBlink && hasActiveFocus() && !m_exited)
        m_blink.start();
    else
        m_blink.stop();
}

// --- Search ----------------------------------------------------------------------------

int TerminalView::find(const QString &query)
{
    m_query = query;
    m_research.stop();
    m_matches = terminaltext::find(m_screen, query);
    // Start from the latest output: that is what one usually looks for.
    m_matchIndex = int(m_matches.size()) - 1;
    showMatch();
    emit searchChanged();
    update();
    return int(m_matches.size());
}

void TerminalView::findNext(bool backward)
{
    if (m_matches.isEmpty())
        return;
    const int n = int(m_matches.size());
    m_matchIndex = ((m_matchIndex + (backward ? -1 : 1)) % n + n) % n;
    showMatch();
    emit searchChanged();
    update();
}

void TerminalView::clearSearch()
{
    m_query.clear();
    m_matches.clear();
    m_matchIndex = -1;
    m_research.stop();
    emit searchChanged();
    update();
}

void TerminalView::showMatch()
{
    if (m_matchIndex < 0 || m_matchIndex >= m_matches.size())
        return;
    const int line = m_matches[m_matchIndex].line;
    const int top = topLine(), rows = m_screen.rows();
    if (line >= top && line < top + rows)
        return; // already on screen
    // Bring it to the middle of the view, within the scrollback.
    const int wantTop = std::clamp(line - rows / 2, 0, m_screen.scrollbackSize());
    m_scroll = m_screen.scrollbackSize() - wantTop;
}

void TerminalView::sendText(const QString &text)
{
    // Before the shell has printed anything (not started, or still loading its profile),
    // keep the text: it goes out with the first output, when the shell reads input.
    if (m_pty && m_pty->running() && m_sawOutput && m_pendingInput.isEmpty())
        m_pty->write(text.toUtf8());
    else
        m_pendingInput += text.toUtf8();
}

void TerminalView::sendKey(const QByteArray &bytes)
{
    if (m_exited) {
        restart();
        return;
    }
    if (!m_pty || !m_pty->running())
        return;
    if (m_scroll != 0) {
        m_scroll = 0;
        update();
    }
    m_pty->write(bytes);
}

// --- Drawing ---------------------------------------------------------------------------

int TerminalView::topLine() const { return m_screen.scrollbackSize() - m_scroll; }

QColor TerminalView::resolve(uint32_t color, bool foreground) const
{
    if (color == 0)
        return foreground ? m_fg : m_bg;
    if (color & 0x2000000u)
        return QColor((color >> 16) & 0xFF, (color >> 8) & 0xFF, color & 0xFF);
    const int n = int(color & 0xFF);
    if (n < 16)
        return m_palette[n];
    if (n >= 232) {
        const int v = 8 + (n - 232) * 10;
        return QColor(v, v, v);
    }
    const int i = n - 16;
    auto level = [](int x) { return x == 0 ? 0 : 55 + x * 40; };
    return QColor(level(i / 36), level((i / 6) % 6), level(i % 6));
}

bool TerminalView::inSelection(int line, int col) const
{
    if (!m_hasSelection)
        return false;
    const Pos p{line, col};
    return !(p < m_selA) && !(m_selB < p);
}

void TerminalView::paint(QPainter *p)
{
    p->setRenderHint(QPainter::TextAntialiasing, true);
    p->fillRect(QRectF(0, 0, width(), height()), m_bg);
    p->setFont(m_font);
    const int rows = m_screen.rows(), cols = m_screen.columns();
    const int top = topLine();
    const bool focused = hasActiveFocus();

    for (int r = 0; r < rows; ++r) {
        const VtLine &line = m_screen.line(top + r);
        const qreal y = r * m_cellH;
        const int n = std::min(cols, int(line.cells.size()));

        // Backgrounds, merged into runs.
        int c = 0;
        while (c < n) {
            const VtCell &cell = line.cells[size_t(c)];
            const bool inv = cell.attrs & VtScreen::Inverse;
            const uint32_t key = inv ? (cell.fg == 0 ? 0xFFFFFFFFu : cell.fg) : cell.bg;
            int e = c + 1;
            while (e < n) {
                const VtCell &o = line.cells[size_t(e)];
                const bool oi = o.attrs & VtScreen::Inverse;
                if ((oi ? (o.fg == 0 ? 0xFFFFFFFFu : o.fg) : o.bg) != key || oi != inv)
                    break;
                ++e;
            }
            if (key != 0) {
                const QColor color = key == 0xFFFFFFFFu ? m_fg : resolve(key, !inv);
                p->fillRect(QRectF(c * m_cellW, y, (e - c) * m_cellW + 0.5, m_cellH), color);
            }
            c = e;
        }
        // Selection on top of the backgrounds.
        if (m_hasSelection) {
            int s = -1;
            for (int x = 0; x <= n; ++x) {
                const bool on = x < n && inSelection(top + r, x);
                if (on && s < 0)
                    s = x;
                if (!on && s >= 0) {
                    p->fillRect(QRectF(s * m_cellW, y, (x - s) * m_cellW, m_cellH), m_selection);
                    s = -1;
                }
            }
        }
        // Search matches on this line (the list is ordered by line).
        if (!m_matches.isEmpty()) {
            const int abs = top + r;
            auto it =
                std::lower_bound(m_matches.cbegin(), m_matches.cend(), abs,
                                 [](const terminaltext::Match &m, int l) { return m.line < l; });
            for (; it != m_matches.cend() && it->line == abs; ++it) {
                const bool current = int(it - m_matches.cbegin()) == m_matchIndex;
                p->fillRect(QRectF(it->column * m_cellW, y, it->length * m_cellW, m_cellH),
                            current ? m_currentMatchColor : m_matchColor);
            }
        }
        // Text, merged into runs of the same style.
        c = 0;
        while (c < n) {
            const VtCell &cell = line.cells[size_t(c)];
            if (cell.width == 0 ||
                (cell.ch == U' ' && !(cell.attrs & (VtScreen::Underline | VtScreen::Strike)))) {
                ++c;
                continue;
            }
            const bool inv = cell.attrs & VtScreen::Inverse;
            QColor fg =
                inv ? (cell.bg == 0 ? m_bg : resolve(cell.bg, false)) : resolve(cell.fg, true);
            if (cell.attrs & VtScreen::Dim)
                fg = blend(fg, m_bg, 0.45);
            QString run;
            int e = c;
            while (e < n) {
                const VtCell &o = line.cells[size_t(e)];
                if (o.width != 1 || o.fg != cell.fg || o.bg != cell.bg || o.attrs != cell.attrs)
                    break;
                run += QString::fromUcs4(&o.ch, 1);
                ++e;
            }
            if (e == c) { // a wide character on its own
                run = QString::fromUcs4(&cell.ch, 1);
                e = c + 2;
            }
            QFont f = m_font;
            f.setWeight((cell.attrs & VtScreen::Bold) ? QFont::DemiBold : QFont::Normal);
            f.setItalic(cell.attrs & VtScreen::Italic);
            p->setFont(f);
            p->setPen(fg);
            p->drawText(QPointF(c * m_cellW, y + m_ascent), run);
            const qreal w = (std::min(e, n) - c) * m_cellW;
            if (cell.attrs & VtScreen::Underline)
                p->fillRect(QRectF(c * m_cellW, y + m_ascent + 1.5, w, 1), fg);
            if (cell.attrs & VtScreen::Strike)
                p->fillRect(QRectF(c * m_cellW, y + m_cellH / 2, w, 1), fg);
            c = e;
        }
        // The link under the pointer (Ctrl held): underlined in the link colour.
        if (m_link.line == top + r)
            p->fillRect(QRectF(m_link.from * m_cellW, y + m_ascent + 2,
                               (m_link.to - m_link.from) * m_cellW, 1),
                        m_linkColor);
    }

    // Cursor.
    const int cr = m_screen.cursorRow() + (m_screen.scrollbackSize() - top);
    if (m_screen.cursorVisible() && cr >= 0 && cr < rows && !m_exited &&
        (!focused || m_blinkOn || !m_cursorBlink)) {
        const QRectF box(m_screen.cursorColumn() * m_cellW, cr * m_cellH, m_cellW, m_cellH);
        if (focused) {
            p->fillRect(box, m_cursor);
            const VtLine &line = m_screen.line(top + cr);
            if (m_screen.cursorColumn() < int(line.cells.size())) {
                const VtCell &cell = line.cells[size_t(m_screen.cursorColumn())];
                if (cell.ch != U' ') {
                    p->setFont(m_font);
                    p->setPen(m_bg);
                    p->drawText(QPointF(box.x(), box.y() + m_ascent),
                                QString::fromUcs4(&cell.ch, 1));
                }
            }
        } else {
            p->setPen(QPen(m_cursor, 1));
            p->setBrush(Qt::NoBrush);
            p->drawRect(box.adjusted(0.5, 0.5, -0.5, -0.5));
        }
    }

    // A thin scroll position mark while reading history.
    if (m_scroll > 0 && m_screen.scrollbackSize() > 0) {
        const qreal total = m_screen.totalLines();
        const qreal h = std::max<qreal>(24, height() * rows / total);
        const qreal y = (height() - h) * (1.0 - qreal(m_scroll) / m_screen.scrollbackSize());
        p->fillRect(QRectF(width() - 4, y, 3, h), blend(m_fg, m_bg, 0.7));
    }
}

// --- Keyboard --------------------------------------------------------------------------

QByteArray TerminalView::encodeKey(QKeyEvent *e) const
{
    const Qt::KeyboardModifiers mods = e->modifiers();
    const bool ctrl = mods & Qt::ControlModifier, alt = mods & Qt::AltModifier,
               shift = mods & Qt::ShiftModifier;
    const int key = e->key();
    const int m = 1 + (shift ? 1 : 0) + (alt ? 2 : 0) + (ctrl ? 4 : 0);
    const bool app = m_screen.applicationCursorKeys();

    auto csiKey = [&](char letter) {
        if (m > 1)
            return QByteArray("\x1b[1;") + QByteArray::number(m) + letter;
        return QByteArray(app ? "\x1bO" : "\x1b[") + letter;
    };
    auto tilde = [&](int n) {
        return QByteArray("\x1b[") + QByteArray::number(n) +
               (m > 1 ? ";" + QByteArray::number(m) : QByteArray()) + "~";
    };
    auto fn = [&](char ss3, int n) {
        if (ss3 && m == 1)
            return QByteArray("\x1bO") + ss3;
        if (ss3)
            return QByteArray("\x1b[1;") + QByteArray::number(m) + ss3;
        return tilde(n);
    };

    switch (key) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        return alt ? QByteArray("\x1b\r") : QByteArray("\r");
    case Qt::Key_Backspace:
        return ctrl ? QByteArray("\x08") : alt ? QByteArray("\x1b\x7f") : QByteArray("\x7f");
    case Qt::Key_Tab:
        return "\t";
    case Qt::Key_Backtab:
        return "\x1b[Z";
    case Qt::Key_Escape:
        return "\x1b";
    case Qt::Key_Up:
        return csiKey('A');
    case Qt::Key_Down:
        return csiKey('B');
    case Qt::Key_Right:
        return csiKey('C');
    case Qt::Key_Left:
        return csiKey('D');
    case Qt::Key_Home:
        return csiKey('H');
    case Qt::Key_End:
        return csiKey('F');
    case Qt::Key_Insert:
        return tilde(2);
    case Qt::Key_Delete:
        return tilde(3);
    case Qt::Key_PageUp:
        return tilde(5);
    case Qt::Key_PageDown:
        return tilde(6);
    case Qt::Key_F1:
        return fn('P', 0);
    case Qt::Key_F2:
        return fn('Q', 0);
    case Qt::Key_F3:
        return fn('R', 0);
    case Qt::Key_F4:
        return fn('S', 0);
    case Qt::Key_F5:
        return fn(0, 15);
    case Qt::Key_F6:
        return fn(0, 17);
    case Qt::Key_F7:
        return fn(0, 18);
    case Qt::Key_F8:
        return fn(0, 19);
    case Qt::Key_F9:
        return fn(0, 20);
    case Qt::Key_F10:
        return fn(0, 21);
    case Qt::Key_F11:
        return fn(0, 23);
    case Qt::Key_F12:
        return fn(0, 24);
    default:
        break;
    }
    const QString text = e->text();
    // AltGr (Ctrl+Alt on Windows) produces plain characters.
    if (ctrl && alt && !text.isEmpty() && text[0].unicode() >= 0x20)
        return text.toUtf8();
    if (ctrl && !alt) {
        if (key >= Qt::Key_A && key <= Qt::Key_Z)
            return QByteArray(1, char(key - Qt::Key_A + 1));
        switch (key) {
        case Qt::Key_Space:
        case Qt::Key_At:
        case Qt::Key_2:
            return QByteArray(1, '\0');
        case Qt::Key_BracketLeft:
            return "\x1b";
        case Qt::Key_Backslash:
            return "\x1c";
        case Qt::Key_BracketRight:
            return "\x1d";
        case Qt::Key_AsciiCircum:
        case Qt::Key_6:
            return "\x1e";
        case Qt::Key_Underscore:
        case Qt::Key_Slash:
            return "\x1f";
        default:
            break;
        }
    }
    if (text.isEmpty() || text[0].unicode() < 0x20)
        return {};
    return alt ? QByteArray("\x1b") + text.toUtf8() : text.toUtf8();
}

void TerminalView::keyPressEvent(QKeyEvent *e)
{
    const Qt::KeyboardModifiers mods = e->modifiers();
    const bool ctrl = mods & Qt::ControlModifier, shift = mods & Qt::ShiftModifier;
    const int key = e->key();
    e->accept();
    restartBlink();
    if (key == Qt::Key_Control) { // links light up under the pointer while Ctrl is held
        updateHoverLink(m_pointer, mods);
        return;
    }
    // Ctrl+Shift+F finds (Ctrl+F stays the shell's: forward a character).
    if (ctrl && shift && key == Qt::Key_F) {
        emit findRequested();
        return;
    }

    if (ctrl && shift && key == Qt::Key_C) {
        copy();
        return;
    }
    if ((ctrl && shift && key == Qt::Key_V) || (shift && !ctrl && key == Qt::Key_Insert)) {
        paste();
        return;
    }
    if (ctrl && !shift && key == Qt::Key_C && m_hasSelection) { // copy instead of interrupt
        copy();
        clearSelection();
        return;
    }
    if (ctrl && !shift && key == Qt::Key_V) {
        paste();
        return;
    }
    if (ctrl && shift && key == Qt::Key_A) {
        selectAll();
        return;
    }
    if (shift && !m_screen.alternateScreen() &&
        (key == Qt::Key_PageUp || key == Qt::Key_PageDown)) {
        scrollBy(key == Qt::Key_PageUp ? m_screen.rows() - 1 : -(m_screen.rows() - 1));
        return;
    }
    if (shift && ctrl && (key == Qt::Key_Home || key == Qt::Key_End)) {
        m_scroll = key == Qt::Key_Home ? m_screen.scrollbackSize() : 0;
        update();
        return;
    }
    const QByteArray bytes = encodeKey(e);
    if (bytes.isEmpty()) {
        if (m_exited && !e->text().isEmpty())
            restart();
        return;
    }
    if (m_hasSelection)
        clearSelection();
    sendKey(bytes);
}

void TerminalView::inputMethodEvent(QInputMethodEvent *e)
{
    if (!e->commitString().isEmpty())
        sendKey(e->commitString().toUtf8());
    e->accept();
}

QVariant TerminalView::inputMethodQuery(Qt::InputMethodQuery q) const
{
    if (q == Qt::ImCursorRectangle)
        return QRectF(m_screen.cursorColumn() * m_cellW, m_screen.cursorRow() * m_cellH, m_cellW,
                      m_cellH);
    return QQuickPaintedItem::inputMethodQuery(q);
}

void TerminalView::focusInEvent(QFocusEvent *e)
{
    QQuickPaintedItem::focusInEvent(e);
    restartBlink();
    update();
}
void TerminalView::focusOutEvent(QFocusEvent *e)
{
    QQuickPaintedItem::focusOutEvent(e);
    m_blink.stop();
    m_blinkOn = true;
    update();
}

void TerminalView::keyReleaseEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Control)
        updateHoverLink(m_pointer, e->modifiers() & ~Qt::ControlModifier);
    QQuickPaintedItem::keyReleaseEvent(e);
}

// --- Links -----------------------------------------------------------------------------

void TerminalView::hoverMoveEvent(QHoverEvent *e)
{
    m_pointer = e->position();
    updateHoverLink(m_pointer, e->modifiers());
}

void TerminalView::hoverLeaveEvent(QHoverEvent *e)
{
    Q_UNUSED(e);
    m_pointer = {-1, -1};
    updateHoverLink(m_pointer, Qt::NoModifier);
}

void TerminalView::updateHoverLink(const QPointF &pt, Qt::KeyboardModifiers mods)
{
    HoverLink found;
    if ((mods & Qt::ControlModifier) && pt.x() >= 0 && pt.y() >= 0 && pt.y() < height()) {
        const Pos at = posAt(pt);
        const terminaltext::LineText lt = terminaltext::lineText(m_screen.line(at.line));
        for (const terminaltext::Link &l : terminaltext::links(lt.text)) {
            const int from = lt.columns.value(l.start, -1);
            const int to = lt.columns.value(l.start + l.length - 1, -2) + 1;
            if (at.col < from || at.col >= to)
                continue;
            QString target = l.target;
            if (!l.url) {
                // Relative to the shell's folder; the file must be there.
                QString p = target;
                if (p.startsWith(QLatin1String("~/")) || p.startsWith(QLatin1String("~\\")))
                    p = QDir::homePath() + p.mid(1);
                const QFileInfo fi(QDir::isAbsolutePath(p) ? p : QDir(m_cwd).filePath(p));
                if (!fi.exists() || fi.isDir())
                    break;
                target = fi.absoluteFilePath();
            }
            found = {at.line, from, to, l.url, target, l.line, l.column};
            break;
        }
    }
    if (found.line != m_link.line || found.from != m_link.from || found.target != m_link.target) {
        m_link = found;
        setCursor(QCursor(m_link.line >= 0 ? Qt::PointingHandCursor : Qt::IBeamCursor));
        update();
    }
}

bool TerminalView::activateLink(const QPointF &pt)
{
    updateHoverLink(pt, Qt::ControlModifier);
    if (m_link.line < 0)
        return false;
    if (m_link.url)
        QDesktopServices::openUrl(QUrl(m_link.target));
    else
        emit fileActivated(m_link.target, m_link.row, m_link.column);
    return true;
}

// --- Clipboard / selection -------------------------------------------------------------

void TerminalView::setSelection(Pos a, Pos b)
{
    if (b < a)
        std::swap(a, b);
    m_selA = a;
    m_selB = b;
    const bool had = m_hasSelection;
    m_hasSelection = true;
    if (!had)
        emit selectionChanged();
    update();
}

void TerminalView::clearSelection()
{
    if (!m_hasSelection)
        return;
    m_hasSelection = false;
    emit selectionChanged();
    update();
}

void TerminalView::selectAll()
{
    setSelection({0, 0}, {m_screen.totalLines() - 1, m_screen.columns() - 1});
}

QString TerminalView::selectedText() const
{
    return m_hasSelection ? m_screen.text(m_selA.line, m_selA.col, m_selB.line, m_selB.col)
                          : QString();
}

void TerminalView::copy()
{
    const QString t = selectedText();
    if (!t.isEmpty())
        QGuiApplication::clipboard()->setText(t);
}

void TerminalView::paste()
{
    QString t = QGuiApplication::clipboard()->text();
    if (t.isEmpty())
        return;
    t.replace(QStringLiteral("\r\n"), QStringLiteral("\n"))
        .replace(QLatin1Char('\n'), QLatin1Char('\r'));
    QByteArray bytes = t.toUtf8();
    if (m_screen.bracketedPaste())
        bytes = "\x1b[200~" + bytes + "\x1b[201~";
    sendKey(bytes);
}

// --- Mouse -----------------------------------------------------------------------------

TerminalView::Pos TerminalView::posAt(const QPointF &p) const
{
    const int col = std::clamp(int(p.x() / m_cellW), 0, m_screen.columns() - 1);
    const int row = std::clamp(int(std::floor(p.y() / m_cellH)), 0, m_screen.rows() - 1);
    return {topLine() + row, col};
}

void TerminalView::scrollBy(int lines)
{
    const int next = std::clamp(m_scroll + lines, 0, m_screen.scrollbackSize());
    if (next != m_scroll) {
        m_scroll = next;
        update();
    }
}

void TerminalView::sendMouse(int button, bool press, bool motion, const QPointF &pt,
                             Qt::KeyboardModifiers m)
{
    if (!m_pty || !m_pty->running())
        return;
    const int x = std::clamp(int(pt.x() / m_cellW), 0, m_screen.columns() - 1) + 1;
    const int y = std::clamp(int(pt.y() / m_cellH), 0, m_screen.rows() - 1) + 1;
    int b = button + (motion ? 32 : 0) + ((m & Qt::ShiftModifier) ? 4 : 0) +
            ((m & Qt::AltModifier) ? 8 : 0) + ((m & Qt::ControlModifier) ? 16 : 0);
    if (m_screen.sgrMouse()) {
        m_pty->write("\x1b[<" + QByteArray::number(b) + ';' + QByteArray::number(x) + ';' +
                     QByteArray::number(y) + (press ? 'M' : 'm'));
    } else if (x <= 223 && y <= 223) {
        if (!press && button < 64)
            b = 3 + (b & ~3 & ~64); // release without button info
        m_pty->write("\x1b[M" + QByteArray(1, char(32 + b)) + QByteArray(1, char(32 + x)) +
                     QByteArray(1, char(32 + y)));
    }
}

void TerminalView::mousePressEvent(QMouseEvent *e)
{
    forceActiveFocus(Qt::MouseFocusReason);
    const bool report = m_screen.mouseMode() != 0 && !(e->modifiers() & Qt::ShiftModifier);
    if (report) {
        const int b = e->button() == Qt::LeftButton ? 0 : e->button() == Qt::MiddleButton ? 1 : 2;
        sendMouse(b, true, false, e->position(), e->modifiers());
        m_mouseReporting = true;
        return;
    }
    if (e->button() == Qt::RightButton) {
        emit contextMenuRequested(e->position().x(), e->position().y());
        return;
    }
    if (e->button() == Qt::MiddleButton) {
        paste();
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    if ((e->modifiers() & Qt::ControlModifier) && activateLink(e->position()))
        return; // Ctrl+click opened a link or a file
    m_anchor = posAt(e->position());
    m_selecting = true;
    if (m_hasSelection)
        clearSelection();
    m_clicks = 1;
}

void TerminalView::mouseMoveEvent(QMouseEvent *e)
{
    if (m_mouseReporting) {
        if (m_screen.mouseMode() >= 1002)
            sendMouse(e->buttons() & Qt::LeftButton    ? 0
                      : e->buttons() & Qt::RightButton ? 2
                                                       : 1,
                      true, true, e->position(), e->modifiers());
        return;
    }
    if (!m_selecting)
        return;
    if (e->position().y() < 0)
        scrollBy(1);
    else if (e->position().y() > height())
        scrollBy(-1);
    const Pos p = posAt(e->position());
    if (p == m_anchor && !m_hasSelection)
        return;
    setSelection(m_anchor, p);
}

void TerminalView::mouseReleaseEvent(QMouseEvent *e)
{
    if (m_mouseReporting) {
        const int b = e->button() == Qt::LeftButton ? 0 : e->button() == Qt::MiddleButton ? 1 : 2;
        sendMouse(b, false, false, e->position(), e->modifiers());
        m_mouseReporting = false;
        return;
    }
    m_selecting = false;
}

void TerminalView::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (m_screen.mouseMode() != 0 && !(e->modifiers() & Qt::ShiftModifier)) {
        mousePressEvent(e);
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    const Pos p = posAt(e->position());
    const VtLine &line = m_screen.line(p.line);
    int a = p.col, b = p.col;
    const int n = int(line.cells.size());
    if (p.col < n && isWordChar(line.cells[size_t(p.col)].ch)) {
        while (a > 0 && isWordChar(line.cells[size_t(a - 1)].ch))
            --a;
        while (b + 1 < n && isWordChar(line.cells[size_t(b + 1)].ch))
            ++b;
    }
    m_selecting = false;
    setSelection({p.line, a}, {p.line, b});
}

void TerminalView::wheelEvent(QWheelEvent *e)
{
    const int ticks = e->angleDelta().y() / 120 != 0 ? e->angleDelta().y() / 120
                                                     : (e->angleDelta().y() > 0   ? 1
                                                        : e->angleDelta().y() < 0 ? -1
                                                                                  : 0);
    if (ticks == 0)
        return;
    if (m_screen.mouseMode() != 0 && !(e->modifiers() & Qt::ShiftModifier)) {
        for (int i = 0; i < std::abs(ticks); ++i)
            sendMouse(ticks > 0 ? 64 : 65, true, false, e->position(), e->modifiers());
    } else if (m_screen.alternateScreen()) {
        const QByteArray arrow = m_screen.applicationCursorKeys()
                                     ? (ticks > 0 ? "\x1bOA" : "\x1bOB")
                                     : (ticks > 0 ? "\x1b[A" : "\x1b[B");
        for (int i = 0; i < std::abs(ticks) * kScrollStep; ++i)
            sendKey(arrow);
    } else {
        scrollBy(ticks * kScrollStep);
    }
    e->accept();
}

} // namespace skyrix::qml
