#pragma once

#include <QByteArray>
#include <QString>
#include <QStringDecoder>

namespace skyrix {

// A running command's output as a terminal shows it, in plain text: escape sequences
// (colours, cursor moves) are dropped, a bare carriage return rewrites the current line (a
// progress bar updates in place), backspace steps back, "erase line" clears the rest of it.
// UTF-8 split between chunks decodes correctly. Only the last `maxChars` are kept.
class CommandOutput {
public:
    explicit CommandOutput(int maxChars = 8000) : m_max(maxChars) {}

    void feed(const QByteArray &bytes); // raw process output (UTF-8)
    void feed(const QString &text);     // output already decoded
    // Everything so far: finished lines, then the line being written ("…" first when the
    // start was cut off).
    QString text() const;
    bool isEmpty() const { return m_done.isEmpty() && m_line.isEmpty(); }

private:
    void put(QStringView s);
    void newline();

    enum class Esc { None, Esc, Csi, Osc, OscEsc };
    QStringDecoder m_decoder{QStringDecoder::Utf8};
    QString m_done; // finished lines, each ending in '\n'
    QString m_line; // the current line
    QString m_csi;  // parameters of the escape sequence being read
    qsizetype m_col = 0;
    Esc m_esc = Esc::None;
    bool m_cut = false;
    int m_max;
};

} // namespace skyrix
