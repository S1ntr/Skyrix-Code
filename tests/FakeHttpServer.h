#pragma once

#include <QHash>
#include <QList>
#include <QTcpServer>
#include <QTcpSocket>

#include <functional>
#include <optional>

// Minimal HTTP/1.1 server for transport tests: serves queued canned responses
// in order and records each request. Never touches the network beyond loopback.
class FakeHttpServer : public QObject {
public:
    struct Response {
        int status = 200;
        QList<QPair<QByteArray, QByteArray>> headers;
        QByteArray body;
        bool stall = false; // send headers + body, then keep the socket open
    };
    struct Request {
        QByteArray method, path;
        QHash<QByteArray, QByteArray> headers; // lower-case names
        QByteArray body;
    };

    FakeHttpServer()
    {
        m_server.listen(QHostAddress::LocalHost, 0);
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = m_server.nextPendingConnection()) {
                auto *buf = new QByteArray;
                connect(s, &QTcpSocket::readyRead, s, [this, s, buf] {
                    buf->append(s->readAll());
                    tryServe(s, *buf);
                });
                connect(s, &QTcpSocket::disconnected, s, [s, buf] {
                    delete buf;
                    s->deleteLater();
                });
            }
        });
    }

    QString baseUrl() const
    {
        return QStringLiteral("http://127.0.0.1:%1").arg(m_server.serverPort());
    }
    void enqueue(Response r) { m_queue.append(std::move(r)); }
    // Answers by what was asked (requests that race each other); empty: the queue's next.
    std::function<std::optional<Response>(const Request &)> route;
    const QList<Request> &requests() const { return m_requests; }

private:
    void tryServe(QTcpSocket *s, QByteArray &buf)
    {
        const qsizetype end = buf.indexOf("\r\n\r\n");
        if (end < 0)
            return;
        Request r;
        const QList<QByteArray> lines = buf.left(end).split('\n');
        const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
        r.method = first.value(0);
        r.path = first.value(1);
        qsizetype length = 0;
        for (int i = 1; i < lines.size(); ++i) {
            const QByteArray l = lines[i].trimmed();
            const qsizetype c = l.indexOf(':');
            if (c < 0)
                continue;
            const QByteArray name = l.left(c).trimmed().toLower();
            const QByteArray value = l.mid(c + 1).trimmed();
            r.headers.insert(name, value);
            if (name == "content-length")
                length = value.toLongLong();
        }
        if (buf.size() < end + 4 + length)
            return;
        r.body = buf.mid(end + 4, length);
        buf.clear();
        m_requests.append(r);

        std::optional<Response> routed = route ? route(r) : std::nullopt;
        const Response resp = routed              ? *routed
                              : m_queue.isEmpty() ? Response{404, {}, "{}"}
                                                  : m_queue.takeFirst();
        QByteArray out = "HTTP/1.1 " + QByteArray::number(resp.status) + " X\r\n";
        for (const auto &h : resp.headers)
            out += h.first + ": " + h.second + "\r\n";
        if (resp.stall) {
            out += "Content-Type: text/event-stream\r\nTransfer-Encoding: chunked\r\n\r\n";
            if (!resp.body.isEmpty()) // an empty chunk would end the response
                out += QByteArray::number(resp.body.size(), 16) + "\r\n" + resp.body + "\r\n";
            s->write(out);
            return;
        }
        out += "Content-Length: " + QByteArray::number(resp.body.size()) +
               "\r\nConnection: close\r\n\r\n";
        out += resp.body;
        s->write(out);
        s->disconnectFromHost();
    }

    QTcpServer m_server;
    QList<Response> m_queue;
    QList<Request> m_requests;
};
