#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

namespace skyrix {

struct SseEvent {
    QString event; // empty means "message"
    QByteArray data;
    QString id;

    bool operator==(const SseEvent &) const = default;
};

// Incremental Server-Sent Events parser (WHATWG rules): accepts arbitrary byte
// chunks, buffers incomplete lines as bytes so split UTF-8 sequences survive,
// handles LF / CRLF / CR line endings, multi-line data, and comment lines.
class SseParser {
public:
    QList<SseEvent> feed(const QByteArray &chunk);
    // Dispatches a pending event when the stream ends without a trailing blank line.
    QList<SseEvent> finish();

private:
    void processLine(const QByteArray &line, QList<SseEvent> &out);
    void dispatch(QList<SseEvent> &out);

    QByteArray m_buffer;
    bool m_lastWasCR = false;
    QString m_event;
    QByteArray m_data;
    bool m_hasData = false;
    QString m_id;
};

} // namespace skyrix
