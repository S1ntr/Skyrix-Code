#include "core/CommandOutput.h"

#include <algorithm>

namespace skyrix {

void CommandOutput::feed(const QByteArray &bytes)
{
    const QString decoded = m_decoder.decode(bytes);
    put(decoded);
}

void CommandOutput::feed(const QString &text) { put(text); }

void CommandOutput::newline()
{
    m_done += m_line;
    m_done += QLatin1Char('\n');
    m_line.clear();
    m_col = 0;
    if (m_done.size() > m_max) { // keep whole lines from the end
        const qsizetype from = m_done.indexOf(QLatin1Char('\n'), m_done.size() - m_max);
        m_done.remove(0, from < 0 ? m_done.size() : from + 1);
        m_cut = true;
    }
}

void CommandOutput::put(QStringView s)
{
    for (const QChar c : s) {
        const char16_t u = c.unicode();
        switch (m_esc) {
        case Esc::Esc:
            m_esc = u == u'[' ? Esc::Csi : u == u']' ? Esc::Osc : Esc::None;
            m_csi.clear();
            continue;
        case Esc::Csi:
            if (u >= 0x40 && u <= 0x7e) { // the final byte
                m_esc = Esc::None;
                if (u == u'K') { // erase in line: 0/none = to the end, 2 = all of it
                    if (m_csi == QLatin1String("2")) {
                        m_line.clear();
                        m_col = 0;
                    } else if (m_csi.isEmpty() || m_csi == QLatin1String("0")) {
                        m_line.truncate(m_col);
                    }
                } else if (u == u'G' || u == u'`') { // column (1-based)
                    m_col = std::max<qsizetype>(0, m_csi.toInt() - 1);
                }
            } else if (m_csi.size() < 32) {
                m_csi += c;
            }
            continue;
        case Esc::Osc:
            if (u == 0x07)
                m_esc = Esc::None;
            else if (u == 0x1b)
                m_esc = Esc::OscEsc;
            continue;
        case Esc::OscEsc:
            m_esc = u == u'\\' ? Esc::None : Esc::Osc;
            continue;
        case Esc::None:
            break;
        }
        if (u == 0x1b) {
            m_esc = Esc::Esc;
        } else if (u == u'\n') {
            newline();
        } else if (u == u'\r') {
            m_col = 0; // "\r\n" is still a plain line break: '\n' ends the line as it is
        } else if (u == 0x08) {
            if (m_col > 0)
                --m_col;
        } else if (u < 0x20 && u != u'\t') {
            continue; // bell and other controls
        } else {
            while (m_line.size() < m_col)
                m_line += QLatin1Char(' ');
            if (m_col < m_line.size())
                m_line[m_col] = c;
            else
                m_line += c;
            ++m_col;
        }
    }
    if (m_line.size() > m_max) { // one endless line (no breaks at all)
        m_line.remove(0, m_line.size() - m_max);
        m_col = std::min(m_col, m_line.size());
        m_cut = true;
    }
}

QString CommandOutput::text() const
{
    QString out = m_cut ? QStringLiteral("…\n") : QString();
    out += m_done;
    out += m_line;
    while (out.endsWith(QLatin1Char('\n')))
        out.chop(1);
    return out;
}

} // namespace skyrix
