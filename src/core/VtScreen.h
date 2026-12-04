#pragma once

#include <QByteArray>
#include <QString>
#include <QStringDecoder>

#include <cstdint>
#include <deque>
#include <functional>
#include <vector>

namespace skyrix {

// Terminal emulator state: a grid of cells fed with the raw output of a program
// (UTF-8 + VT100/xterm sequences). No GUI: the view reads cells, the owner sends
// replies (cursor position, device attributes) back to the program.
//
// Colour value: 0 = default, 0x1000000|n = palette index (0-255), 0x2000000|rgb = true colour.
struct VtCell {
    char32_t ch = U' ';
    uint32_t fg = 0;
    uint32_t bg = 0;
    uint8_t attrs = 0; // VtScreen::Attr bits
    uint8_t width = 1; // 2 = left half of a wide character, 0 = right half (skip when drawing)
    bool operator==(const VtCell &o) const
    {
        return ch == o.ch && fg == o.fg && bg == o.bg && attrs == o.attrs && width == o.width;
    }
};

struct VtLine {
    std::vector<VtCell> cells;
    bool wrapped = false; // continues on the next line (soft wrap), for copying
};

class VtScreen {
public:
    enum Attr : uint8_t { Bold = 1, Dim = 2, Italic = 4, Underline = 8, Inverse = 16, Strike = 32 };

    VtScreen(int columns = 80, int rows = 24, int scrollbackLimit = 5000);

    void feed(const QByteArray &data);
    void resize(int columns, int rows);
    void reset();

    int columns() const { return m_cols; }
    int rows() const { return m_rows; }
    // Lines above the screen; absolute line index 0 = the oldest of them.
    int scrollbackSize() const { return int(m_scrollback.size()); }
    int totalLines() const { return scrollbackSize() + m_rows; }
    const VtLine &line(int absolute) const;
    // Text of a range of the absolute grid, rows joined by newlines (soft wraps are joined).
    QString text(int fromLine, int fromCol, int toLine, int toCol) const;

    int cursorRow() const { return m_cy; }
    int cursorColumn() const { return m_cx; }
    bool cursorVisible() const { return m_cursorVisible; }
    bool alternateScreen() const { return m_alt; }
    bool applicationCursorKeys() const { return m_appCursor; }
    bool bracketedPaste() const { return m_bracketedPaste; }
    // 0 none, 1000 clicks, 1002 drag, 1003 motion; sgrMouse = 1006 encoding.
    int mouseMode() const { return m_mouseMode; }
    bool sgrMouse() const { return m_sgrMouse; }
    const QString &title() const { return m_title; }
    // Bumped by every change of the grid or cursor (cheap dirty check for the view).
    quint64 revision() const { return m_revision; }

    // Bytes the program should receive (answers to queries).
    std::function<void(const QByteArray &)> onReply;
    std::function<void(const QString &)> onTitle;
    std::function<void()> onBell;

private:
    struct Pen {
        uint32_t fg = 0, bg = 0;
        uint8_t attrs = 0;
    };
    struct Saved {
        int x = 0, y = 0;
        Pen pen;
        bool pendingWrap = false;
    };
    enum class State {
        Ground,
        Escape,
        EscapeIntermediate,
        Csi,
        Osc,
        OscEscape,
        Ignore,
        IgnoreEscape
    };

    void handle(char32_t c);
    void print(char32_t c);
    void control(char32_t c);
    void escape(char32_t c);
    void csi(char32_t final);
    void osc();
    void sgr();
    void setMode(bool on);
    void setPrivateMode(int mode, bool on);
    int param(size_t i, int def) const;

    void linefeed();
    void reverseIndex();
    void scrollUp(int n);
    void scrollDown(int n);
    void eraseLine(int row, int from, int to);
    void eraseDisplay(int mode);
    void insertChars(int n);
    void deleteChars(int n);
    void moveTo(int x, int y);
    void enterAlt(bool clear);
    void leaveAlt();
    VtLine blankLine() const;
    VtCell blank() const;
    void touch() { ++m_revision; }

    int m_cols, m_rows, m_limit;
    std::vector<VtLine> m_grid;
    std::deque<VtLine> m_scrollback;
    int m_cx = 0, m_cy = 0;
    bool m_pendingWrap = false;
    Pen m_pen;
    Saved m_saved;
    int m_top = 0, m_bottom = 0; // scroll region (rows, inclusive)
    bool m_wrap = true;
    bool m_cursorVisible = true;
    bool m_appCursor = false;
    bool m_bracketedPaste = false;
    bool m_insertMode = false;
    int m_mouseMode = 0;
    bool m_sgrMouse = false;
    bool m_alt = false;
    std::vector<VtLine> m_mainGrid;
    Saved m_mainSaved;
    int m_mainCx = 0, m_mainCy = 0;
    std::vector<bool> m_tabs;
    QString m_title;
    quint64 m_revision = 1;

    State m_state = State::Ground;
    QStringDecoder m_decoder{QStringDecoder::Utf8};
    std::vector<int> m_params;
    bool m_paramPending = false;
    char32_t m_prefix = 0;       // '?' '>' '=' '<' of a CSI
    char32_t m_intermediate = 0; // e.g. '!' ' ' '(' ')'
    QString m_oscText;
    char16_t m_highSurrogate = 0;
};

} // namespace skyrix
