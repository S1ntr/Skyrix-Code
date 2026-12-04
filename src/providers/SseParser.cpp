#include "providers/SseParser.h"

namespace skyrix {

QList<SseEvent> SseParser::feed(const QByteArray &chunk)
{
    QList<SseEvent> out;
    for (const char c : chunk) {
        if (m_lastWasCR) {
            m_lastWasCR = false;
            if (c == '\n')
                continue; // CRLF: the CR already ended the line
        }
        if (c == '\r' || c == '\n') {
            processLine(m_buffer, out);
            m_buffer.clear();
            m_lastWasCR = (c == '\r');
            continue;
        }
        m_buffer.append(c);
    }
    return out;
}

QList<SseEvent> SseParser::finish()
{
    QList<SseEvent> out;
    if (!m_buffer.isEmpty()) {
        processLine(m_buffer, out);
        m_buffer.clear();
    }
    dispatch(out);
    return out;
}

void SseParser::processLine(const QByteArray &line, QList<SseEvent> &out)
{
    if (line.isEmpty()) {
        dispatch(out);
        return;
    }
    if (line.startsWith(':'))
        return; // comment / keep-alive

    QByteArray field = line;
    QByteArray value;
    const qsizetype colon = line.indexOf(':');
    if (colon >= 0) {
        field = line.left(colon);
        value = line.mid(colon + 1);
        if (value.startsWith(' '))
            value.remove(0, 1);
    }

    if (field == "event") {
        m_event = QString::fromUtf8(value);
    } else if (field == "data") {
        if (m_hasData)
            m_data.append('\n');
        m_data.append(value);
        m_hasData = true;
    } else if (field == "id") {
        m_id = QString::fromUtf8(value);
    }
    // "retry" and unknown fields are ignored.
}

void SseParser::dispatch(QList<SseEvent> &out)
{
    if (m_hasData)
        out.append({m_event, m_data, m_id});
    m_event.clear();
    m_data.clear();
    m_hasData = false;
}

} // namespace skyrix
