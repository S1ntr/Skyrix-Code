#include "core/VtScreen.h"

#include <algorithm>

namespace skyrix {

namespace {
int charWidth(char32_t c)
{
    if (c == 0 || (c >= 0x300 && c <= 0x36F) || (c >= 0x200B && c <= 0x200F) ||
        (c >= 0xFE00 && c <= 0xFE0F))
        return 0; // combining marks, zero-width, variation selectors
    if ((c >= 0x1100 && c <= 0x115F) || (c >= 0x2E80 && c <= 0xA4CF) ||
        (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0xF900 && c <= 0xFAFF) ||
        (c >= 0xFE30 && c <= 0xFE6F) || (c >= 0xFF00 && c <= 0xFF60) ||
        (c >= 0xFFE0 && c <= 0xFFE6) || (c >= 0x1F300 && c <= 0x1F64F) ||
        (c >= 0x1F900 && c <= 0x1F9FF) || (c >= 0x20000 && c <= 0x3FFFD))
        return 2;
    return 1;
}
} // namespace

VtScreen::VtScreen(int columns, int rows, int scrollbackLimit)
    : m_cols(std::max(1, columns)), m_rows(std::max(1, rows)), m_limit(scrollbackLimit)
{
    reset();
}

void VtScreen::reset()
{
    m_grid.assign(size_t(m_rows), VtLine());
    m_pen = {};
    for (auto &l : m_grid)
        l = blankLine();
    m_scrollback.clear();
    m_mainGrid.clear();
    m_alt = false;
    m_cx = m_cy = 0;
    m_pendingWrap = false;
    m_top = 0;
    m_bottom = m_rows - 1;
    m_wrap = true;
    m_cursorVisible = true;
    m_appCursor = m_bracketedPaste = m_insertMode = m_sgrMouse = false;
    m_mouseMode = 0;
    m_saved = {};
    m_tabs.assign(size_t(m_cols), false);
    for (int i = 8; i < m_cols; i += 8)
        m_tabs[size_t(i)] = true;
    m_state = State::Ground;
    touch();
}

VtCell VtScreen::blank() const
{
    VtCell c;
    c.bg = m_pen.bg; // erased cells take the current background
    return c;
}

VtLine VtScreen::blankLine() const
{
    VtLine l;
    l.cells.assign(size_t(m_cols), blank());
    return l;
}

const VtLine &VtScreen::line(int absolute) const
{
    static const VtLine empty;
    const int sb = scrollbackSize();
    if (absolute < 0 || absolute >= sb + m_rows)
        return empty;
    return absolute < sb ? m_scrollback[size_t(absolute)] : m_grid[size_t(absolute - sb)];
}

QString VtScreen::text(int fromLine, int fromCol, int toLine, int toCol) const
{
    if (fromLine > toLine || (fromLine == toLine && fromCol > toCol)) {
        std::swap(fromLine, toLine);
        std::swap(fromCol, toCol);
    }
    QString out;
    for (int r = std::max(0, fromLine); r <= std::min(toLine, totalLines() - 1); ++r) {
        const VtLine &l = line(r);
        int a = r == fromLine ? fromCol : 0;
        int b = r == toLine ? toCol : int(l.cells.size()) - 1;
        b = std::min(b, int(l.cells.size()) - 1);
        // Trailing blanks are not part of the text unless the selection ends inside them.
        int last = b;
        if (r != toLine)
            while (last >= a && l.cells[size_t(last)].ch == U' ')
                --last;
        QString row;
        for (int c = std::max(0, a); c <= last; ++c) {
            const VtCell &cell = l.cells[size_t(c)];
            if (cell.width == 0)
                continue;
            row += QString::fromUcs4(&cell.ch, 1);
        }
        out += row;
        if (r != toLine && !l.wrapped)
            out += QLatin1Char('\n');
    }
    return out;
}

// --- Input -----------------------------------------------------------------------------

void VtScreen::feed(const QByteArray &data)
{
    const QString text = m_decoder(data);
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar ch = text.at(i);
        char32_t c = ch.unicode();
        if (ch.isHighSurrogate() && i + 1 < text.size() && text.at(i + 1).isLowSurrogate()) {
            c = QChar::surrogateToUcs4(ch, text.at(i + 1));
            ++i;
        }
        handle(c);
    }
}

void VtScreen::handle(char32_t c)
{
    // CAN / SUB abort a sequence; ESC starts a new one (except inside OSC where ESC \ ends it).
    if (c == 0x18 || c == 0x1A) {
        m_state = State::Ground;
        return;
    }
    switch (m_state) {
    case State::Ground:
        if (c == 0x1B) {
            m_state = State::Escape;
            m_intermediate = 0;
        } else if (c < 0x20 || c == 0x7F) {
            control(c);
        } else {
            print(c);
        }
        return;
    case State::Escape:
    case State::EscapeIntermediate:
        if (c == '[') {
            m_state = State::Csi;
            m_params.clear();
            m_paramPending = false;
            m_prefix = 0;
            m_intermediate = 0;
        } else if (c == ']') {
            m_state = State::Osc;
            m_oscText.clear();
        } else if (c == 'P' || c == 'X' || c == '^' || c == '_') {
            m_state = State::Ignore; // DCS / SOS / PM / APC: skipped up to ST
        } else if (c >= 0x20 && c <= 0x2F) {
            m_intermediate = c; // charset designation etc.: the next byte is swallowed
            m_state = State::EscapeIntermediate;
        } else if (c < 0x20) {
            control(c);
        } else {
            m_state = State::Ground;
            if (m_intermediate == 0)
                escape(c);
            m_intermediate = 0;
        }
        return;
    case State::Csi:
        if (c >= '0' && c <= '9') {
            if (!m_paramPending)
                m_params.push_back(0);
            m_params.back() = std::min<int>(m_params.back() * 10 + int(c - '0'), 1000000);
            m_paramPending = true;
        } else if (c == ';' || c == ':') {
            if (!m_paramPending)
                m_params.push_back(0); // an empty parameter
            m_paramPending = false;
        } else if (c >= '<' && c <= '?') {
            m_prefix = c;
        } else if (c >= 0x20 && c <= 0x2F) {
            m_intermediate = c;
        } else if (c >= 0x40 && c <= 0x7E) {
            m_state = State::Ground;
            if (!m_paramPending && !m_params.empty())
                m_params.push_back(0); // trailing empty parameter ("1;")
            csi(c);
        } else if (c < 0x20) {
            control(c);
        } else {
            m_state = State::Ground;
        }
        return;
    case State::Osc:
        if (c == 0x07) {
            m_state = State::Ground;
            osc();
        } else if (c == 0x1B) {
            m_state = State::OscEscape;
        } else if (c >= 0x20) {
            m_oscText += QString::fromUcs4(&c, 1);
        }
        return;
    case State::OscEscape:
        m_state = State::Ground;
        osc(); // ESC \ (or any byte after ESC) ends the string
        if (c != '\\')
            handle(c);
        return;
    case State::Ignore:
        if (c == 0x07)
            m_state = State::Ground;
        else if (c == 0x1B)
            m_state = State::IgnoreEscape;
        return;
    case State::IgnoreEscape:
        m_state = State::Ground;
        if (c != '\\')
            handle(c);
        return;
    }
}

void VtScreen::control(char32_t c)
{
    switch (c) {
    case 0x07:
        if (onBell)
            onBell();
        break;
    case 0x08:
        if (m_cx > 0)
            --m_cx;
        m_pendingWrap = false;
        break;
    case 0x09: {
        int x = m_cx + 1;
        while (x < m_cols - 1 && !m_tabs[size_t(x)])
            ++x;
        m_cx = std::min(x, m_cols - 1);
        m_pendingWrap = false;
        break;
    }
    case 0x0A:
    case 0x0B:
    case 0x0C:
        linefeed();
        break;
    case 0x0D:
        m_cx = 0;
        m_pendingWrap = false;
        break;
    default:
        break;
    }
    touch();
}

void VtScreen::print(char32_t c)
{
    const int w = charWidth(c);
    if (w == 0) { // combining: attach to the previous cell is not modelled, drop it
        return;
    }
    if (m_pendingWrap && m_wrap) {
        m_grid[size_t(m_cy)].wrapped = true;
        m_cx = 0;
        linefeed();
    }
    if (w == 2 && m_cx == m_cols - 1) { // a wide character does not fit: wrap first
        if (m_wrap) {
            m_grid[size_t(m_cy)].wrapped = true;
            m_cx = 0;
            linefeed();
        } else {
            return;
        }
    }
    VtLine &l = m_grid[size_t(m_cy)];
    if (m_insertMode)
        insertChars(w);
    VtCell cell;
    cell.ch = c;
    cell.fg = m_pen.fg;
    cell.bg = m_pen.bg;
    cell.attrs = m_pen.attrs;
    cell.width = uint8_t(w);
    // Overwriting half of a wide character blanks the other half.
    auto clearPair = [&](int x) {
        VtCell &o = l.cells[size_t(x)];
        if (o.width == 2 && x + 1 < m_cols)
            l.cells[size_t(x + 1)] = blank();
        if (o.width == 0 && x > 0)
            l.cells[size_t(x - 1)] = blank();
    };
    clearPair(m_cx);
    l.cells[size_t(m_cx)] = cell;
    if (w == 2) {
        clearPair(m_cx + 1);
        VtCell right = cell;
        right.ch = U' ';
        right.width = 0;
        l.cells[size_t(m_cx + 1)] = right;
    }
    m_cx += w;
    if (m_cx >= m_cols) {
        m_cx = m_cols - 1;
        m_pendingWrap = true;
    } else {
        m_pendingWrap = false;
    }
    touch();
}

void VtScreen::escape(char32_t c)
{
    switch (c) {
    case '7':
        m_saved = {m_cx, m_cy, m_pen, m_pendingWrap};
        break;
    case '8':
        m_cx = std::min(m_saved.x, m_cols - 1);
        m_cy = std::min(m_saved.y, m_rows - 1);
        m_pen = m_saved.pen;
        m_pendingWrap = m_saved.pendingWrap;
        break;
    case 'D':
        linefeed();
        break;
    case 'E':
        m_cx = 0;
        linefeed();
        break;
    case 'M':
        reverseIndex();
        break;
    case 'H':
        m_tabs[size_t(m_cx)] = true;
        break;
    case 'c':
        reset();
        break;
    default:
        break; // '=' '>' keypad modes and others: ignored
    }
    touch();
}

int VtScreen::param(size_t i, int def) const
{
    if (i >= m_params.size() || m_params[i] <= 0)
        return def;
    return m_params[i];
}

void VtScreen::moveTo(int x, int y)
{
    m_cx = std::clamp(x, 0, m_cols - 1);
    m_cy = std::clamp(y, 0, m_rows - 1);
    m_pendingWrap = false;
}

void VtScreen::csi(char32_t f)
{
    const int n = param(0, 1);
    if (m_prefix == '?' || m_prefix == '>' || m_prefix == '=' || m_prefix == '<') {
        if (m_prefix == '?' && (f == 'h' || f == 'l')) {
            for (size_t i = 0; i < std::max<size_t>(1, m_params.size()); ++i)
                setPrivateMode(param(i, 0), f == 'h');
        } else if (m_prefix == '>' && f == 'c' && onReply) {
            onReply("\x1b[>0;0;0c");
        }
        return;
    }
    if (m_intermediate != 0) {
        if (m_intermediate == '!' && f == 'p')
            reset();
        return; // cursor style (SP q) and others
    }
    switch (f) {
    case 'A':
        moveTo(m_cx, std::max(m_cy - n, m_cy >= m_top ? m_top : 0));
        break;
    case 'B':
        moveTo(m_cx, std::min(m_cy + n, m_cy <= m_bottom ? m_bottom : m_rows - 1));
        break;
    case 'C':
    case 'a':
        moveTo(m_cx + n, m_cy);
        break;
    case 'D':
        moveTo(m_cx - n, m_cy);
        break;
    case 'E':
        moveTo(0, m_cy + n);
        break;
    case 'F':
        moveTo(0, m_cy - n);
        break;
    case 'G':
    case '`':
        moveTo(n - 1, m_cy);
        break;
    case 'd':
        moveTo(m_cx, n - 1);
        break;
    case 'H':
    case 'f':
        moveTo(param(1, 1) - 1, param(0, 1) - 1);
        break;
    case 'J':
        eraseDisplay(m_params.empty() ? 0 : std::max(0, m_params[0]));
        break;
    case 'K': {
        const int mode = m_params.empty() ? 0 : std::max(0, m_params[0]);
        if (mode == 0)
            eraseLine(m_cy, m_cx, m_cols - 1);
        else if (mode == 1)
            eraseLine(m_cy, 0, m_cx);
        else
            eraseLine(m_cy, 0, m_cols - 1);
        break;
    }
    case 'L':
        if (m_cy >= m_top && m_cy <= m_bottom) {
            const int save = m_top;
            m_top = m_cy;
            scrollDown(n);
            m_top = save;
            m_cx = 0;
        }
        break;
    case 'M':
        if (m_cy >= m_top && m_cy <= m_bottom) {
            const int save = m_top;
            m_top = m_cy;
            scrollUp(n);
            m_top = save;
            m_cx = 0;
        }
        break;
    case '@':
        insertChars(n);
        break;
    case 'P':
        deleteChars(n);
        break;
    case 'X':
        eraseLine(m_cy, m_cx, std::min(m_cx + n - 1, m_cols - 1));
        break;
    case 'S':
        scrollUp(n);
        break;
    case 'T':
        scrollDown(n);
        break;
    case 'm':
        sgr();
        break;
    case 'h':
    case 'l':
        setMode(f == 'h');
        break;
    case 'r': {
        const int top = param(0, 1) - 1;
        const int bottom = param(1, m_rows) - 1;
        if (top < bottom && bottom < m_rows) {
            m_top = top;
            m_bottom = bottom;
            moveTo(0, 0);
        }
        break;
    }
    case 's':
        m_saved = {m_cx, m_cy, m_pen, m_pendingWrap};
        break;
    case 'u':
        m_cx = std::min(m_saved.x, m_cols - 1);
        m_cy = std::min(m_saved.y, m_rows - 1);
        m_pendingWrap = false;
        break;
    case 'g':
        if (param(0, 0) == 3)
            std::fill(m_tabs.begin(), m_tabs.end(), false);
        else
            m_tabs[size_t(m_cx)] = false;
        break;
    case 'n':
        if (onReply) {
            if (param(0, 0) == 5)
                onReply("\x1b[0n");
            else if (param(0, 0) == 6)
                onReply(QByteArray("\x1b[") + QByteArray::number(m_cy + 1) + ';' +
                        QByteArray::number(m_cx + 1) + 'R');
        }
        break;
    case 'c':
        if (onReply && param(0, 0) == 0)
            onReply("\x1b[?62;22c");
        break;
    case 't':
        break; // window manipulation: ignored
    default:
        break;
    }
    touch();
}

void VtScreen::setMode(bool on)
{
    for (size_t i = 0; i < m_params.size(); ++i)
        if (param(i, 0) == 4)
            m_insertMode = on;
}

void VtScreen::setPrivateMode(int mode, bool on)
{
    switch (mode) {
    case 1:
        m_appCursor = on;
        break;
    case 7:
        m_wrap = on;
        break;
    case 25:
        m_cursorVisible = on;
        break;
    case 47:
    case 1047:
    case 1049:
        if (on && !m_alt)
            enterAlt(mode != 47);
        else if (!on && m_alt)
            leaveAlt();
        break;
    case 1000:
    case 1002:
    case 1003:
        m_mouseMode = on ? mode : (m_mouseMode == mode ? 0 : m_mouseMode);
        break;
    case 1006:
        m_sgrMouse = on;
        break;
    case 2004:
        m_bracketedPaste = on;
        break;
    default:
        break;
    }
    touch();
}

void VtScreen::enterAlt(bool clear)
{
    m_mainGrid = m_grid;
    m_mainSaved = {m_cx, m_cy, m_pen, m_pendingWrap};
    m_alt = true;
    if (clear) {
        const Pen keep = m_pen;
        m_pen.bg = 0;
        for (auto &l : m_grid)
            l = blankLine();
        m_pen = keep;
        moveTo(0, 0);
    }
}

void VtScreen::leaveAlt()
{
    if (m_mainGrid.size() == size_t(m_rows))
        m_grid = m_mainGrid;
    m_mainGrid.clear();
    m_alt = false;
    m_cx = std::min(m_mainSaved.x, m_cols - 1);
    m_cy = std::min(m_mainSaved.y, m_rows - 1);
    m_pen = m_mainSaved.pen;
    m_pendingWrap = false;
    m_top = 0;
    m_bottom = m_rows - 1;
}

void VtScreen::sgr()
{
    if (m_params.empty()) {
        m_pen = {};
        return;
    }
    for (size_t i = 0; i < m_params.size(); ++i) {
        const int p = std::max(0, m_params[i]);
        if (p == 0) {
            m_pen = {};
        } else if (p == 1) {
            m_pen.attrs |= Bold;
        } else if (p == 2) {
            m_pen.attrs |= Dim;
        } else if (p == 3) {
            m_pen.attrs |= Italic;
        } else if (p == 4) {
            m_pen.attrs |= Underline;
        } else if (p == 7) {
            m_pen.attrs |= Inverse;
        } else if (p == 9) {
            m_pen.attrs |= Strike;
        } else if (p == 22) {
            m_pen.attrs &= uint8_t(~(Bold | Dim));
        } else if (p == 23) {
            m_pen.attrs &= uint8_t(~Italic);
        } else if (p == 24) {
            m_pen.attrs &= uint8_t(~Underline);
        } else if (p == 27) {
            m_pen.attrs &= uint8_t(~Inverse);
        } else if (p == 29) {
            m_pen.attrs &= uint8_t(~Strike);
        } else if (p >= 30 && p <= 37) {
            m_pen.fg = 0x1000000u | uint32_t(p - 30);
        } else if (p == 39) {
            m_pen.fg = 0;
        } else if (p >= 40 && p <= 47) {
            m_pen.bg = 0x1000000u | uint32_t(p - 40);
        } else if (p == 49) {
            m_pen.bg = 0;
        } else if (p >= 90 && p <= 97) {
            m_pen.fg = 0x1000000u | uint32_t(p - 90 + 8);
        } else if (p >= 100 && p <= 107) {
            m_pen.bg = 0x1000000u | uint32_t(p - 100 + 8);
        } else if (p == 38 || p == 48) {
            uint32_t &target = p == 38 ? m_pen.fg : m_pen.bg;
            const int kind = i + 1 < m_params.size() ? m_params[i + 1] : 0;
            if (kind == 5 && i + 2 < m_params.size()) {
                target = 0x1000000u | uint32_t(std::clamp(m_params[i + 2], 0, 255));
                i += 2;
            } else if (kind == 2 && i + 4 < m_params.size()) {
                const uint32_t r = uint32_t(std::clamp(m_params[i + 2], 0, 255));
                const uint32_t g = uint32_t(std::clamp(m_params[i + 3], 0, 255));
                const uint32_t b = uint32_t(std::clamp(m_params[i + 4], 0, 255));
                target = 0x2000000u | (r << 16) | (g << 8) | b;
                i += 4;
            } else {
                break;
            }
        }
    }
}

void VtScreen::osc()
{
    const qsizetype semi = m_oscText.indexOf(QLatin1Char(';'));
    if (semi < 0)
        return;
    const QString code = m_oscText.left(semi);
    if (code == QLatin1String("0") || code == QLatin1String("2")) {
        m_title = m_oscText.mid(semi + 1);
        if (onTitle)
            onTitle(m_title);
    }
}

// --- Editing ---------------------------------------------------------------------------

void VtScreen::linefeed()
{
    m_pendingWrap = false;
    if (m_cy == m_bottom)
        scrollUp(1);
    else if (m_cy < m_rows - 1)
        ++m_cy;
}

void VtScreen::reverseIndex()
{
    m_pendingWrap = false;
    if (m_cy == m_top)
        scrollDown(1);
    else if (m_cy > 0)
        --m_cy;
}

void VtScreen::scrollUp(int n)
{
    n = std::min(n, m_bottom - m_top + 1);
    for (int i = 0; i < n; ++i) {
        // Only a full-screen scroll on the main screen feeds the scrollback.
        if (!m_alt && m_top == 0 && m_bottom == m_rows - 1 && m_limit > 0) {
            m_scrollback.push_back(std::move(m_grid[0]));
            if (int(m_scrollback.size()) > m_limit)
                m_scrollback.pop_front();
        }
        m_grid.erase(m_grid.begin() + m_top);
        m_grid.insert(m_grid.begin() + m_bottom, blankLine());
    }
    touch();
}

void VtScreen::scrollDown(int n)
{
    n = std::min(n, m_bottom - m_top + 1);
    for (int i = 0; i < n; ++i) {
        m_grid.erase(m_grid.begin() + m_bottom);
        m_grid.insert(m_grid.begin() + m_top, blankLine());
    }
    touch();
}

void VtScreen::eraseLine(int row, int from, int to)
{
    VtLine &l = m_grid[size_t(row)];
    for (int c = std::max(0, from); c <= std::min(to, m_cols - 1); ++c)
        l.cells[size_t(c)] = blank();
    if (to >= m_cols - 1)
        l.wrapped = false;
}

void VtScreen::eraseDisplay(int mode)
{
    if (mode == 0) {
        eraseLine(m_cy, m_cx, m_cols - 1);
        for (int r = m_cy + 1; r < m_rows; ++r)
            eraseLine(r, 0, m_cols - 1);
    } else if (mode == 1) {
        for (int r = 0; r < m_cy; ++r)
            eraseLine(r, 0, m_cols - 1);
        eraseLine(m_cy, 0, m_cx);
    } else if (mode == 2) {
        for (int r = 0; r < m_rows; ++r)
            eraseLine(r, 0, m_cols - 1);
    } else if (mode == 3) {
        m_scrollback.clear();
    }
}

void VtScreen::insertChars(int n)
{
    VtLine &l = m_grid[size_t(m_cy)];
    n = std::min(n, m_cols - m_cx);
    l.cells.insert(l.cells.begin() + m_cx, size_t(n), blank());
    l.cells.resize(size_t(m_cols));
}

void VtScreen::deleteChars(int n)
{
    VtLine &l = m_grid[size_t(m_cy)];
    n = std::min(n, m_cols - m_cx);
    l.cells.erase(l.cells.begin() + m_cx, l.cells.begin() + m_cx + n);
    l.cells.resize(size_t(m_cols), blank());
}

void VtScreen::resize(int columns, int rows)
{
    columns = std::max(1, columns);
    rows = std::max(1, rows);
    if (columns == m_cols && rows == m_rows)
        return;
    // Fewer rows: the lines above the cursor move into the scrollback (main screen).
    while (m_rows > rows) {
        if (!m_alt && m_cy > 0 && m_limit > 0) {
            m_scrollback.push_back(std::move(m_grid.front()));
            m_grid.erase(m_grid.begin());
            --m_cy;
        } else {
            m_grid.pop_back();
        }
        --m_rows;
    }
    // More rows: pull lines back from the scrollback, else add blanks below.
    while (m_rows < rows) {
        if (!m_alt && !m_scrollback.empty()) {
            m_grid.insert(m_grid.begin(), std::move(m_scrollback.back()));
            m_scrollback.pop_back();
            ++m_cy;
        } else {
            m_grid.push_back(VtLine());
        }
        ++m_rows;
    }
    m_cols = columns;
    for (auto &l : m_grid)
        l.cells.resize(size_t(m_cols), VtCell());
    for (auto &l : m_scrollback)
        l.cells.resize(size_t(m_cols), VtCell());
    m_mainGrid.clear();
    m_tabs.assign(size_t(m_cols), false);
    for (int i = 8; i < m_cols; i += 8)
        m_tabs[size_t(i)] = true;
    m_top = 0;
    m_bottom = m_rows - 1;
    m_cx = std::min(m_cx, m_cols - 1);
    m_cy = std::clamp(m_cy, 0, m_rows - 1);
    m_pendingWrap = false;
    touch();
}

} // namespace skyrix
