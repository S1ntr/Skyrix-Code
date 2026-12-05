#include <QBuffer>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

#include "app/McpController.h"
#include "mcp/McpClient.h"
#include "mcp/McpConfig.h"
#include "mcp/McpDemoServer.h"
#include "mcp/McpHost.h"
#include "tools/McpTools.h"

using namespace skyrix;

namespace {

// A Streamable HTTP MCP server on loopback: answers by method, as JSON or as an SSE
// stream, hands out a session id and checks that it comes back.
class HttpMcpServer : public QObject {
public:
    bool sse = false;
    QList<QHash<QByteArray, QByteArray>> headers; // per request, lower-case names
    QStringList methods;

    HttpMcpServer()
    {
        m_server.listen(QHostAddress::LocalHost, 0);
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = m_server.nextPendingConnection()) {
                auto buf = std::make_shared<QByteArray>();
                connect(s, &QTcpSocket::readyRead, s, [this, s, buf] {
                    buf->append(s->readAll());
                    serve(s, *buf);
                });
                connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            }
        });
    }
    QString url() const
    {
        return QStringLiteral("http://127.0.0.1:%1/mcp").arg(m_server.serverPort());
    }

private:
    void serve(QTcpSocket *s, QByteArray &buf)
    {
        const qsizetype end = buf.indexOf("\r\n\r\n");
        if (end < 0)
            return;
        QHash<QByteArray, QByteArray> h;
        qsizetype length = 0;
        const QList<QByteArray> lines = buf.left(end).split('\n');
        const QByteArray verb = lines.value(0).split(' ').value(0);
        for (int i = 1; i < lines.size(); ++i) {
            const qsizetype c = lines[i].indexOf(':');
            if (c > 0)
                h.insert(lines[i].left(c).trimmed().toLower(), lines[i].mid(c + 1).trimmed());
        }
        length = h.value("content-length").toLongLong();
        if (buf.size() < end + 4 + length)
            return;
        const QJsonObject m = QJsonDocument::fromJson(buf.mid(end + 4, length)).object();
        buf.clear();
        headers << h;
        const QString method =
            verb == "DELETE" ? QStringLiteral("DELETE") : m.value("method").toString();
        methods << method;

        QByteArray status = "200 OK";
        QByteArray body;
        QByteArray extra;
        if (method == QLatin1String("initialize")) {
            extra = "Mcp-Session-Id: s-42\r\n";
            body = rpc(m, {{"protocolVersion", "2025-06-18"},
                           {"capabilities", QJsonObject{{"tools", QJsonObject()}}},
                           {"serverInfo", QJsonObject{{"name", "web"}}}});
        } else if (method == QLatin1String("tools/list")) {
            body = rpc(m, {{"tools", QJsonArray{QJsonObject{
                                         {"name", "search"},
                                         {"inputSchema", QJsonObject{{"type", "object"}}}}}}});
        } else if (method == QLatin1String("tools/call") &&
                   m.value("params").toObject().value("name").toString() == QLatin1String("shot")) {
            QImage img(8, 8, QImage::Format_RGB32);
            img.fill(Qt::blue);
            QByteArray png;
            QBuffer pb(&png);
            pb.open(QIODevice::WriteOnly);
            img.save(&pb, "PNG");
            body =
                rpc(m, {{"content",
                         QJsonArray{QJsonObject{{"type", "image"},
                                                {"mimeType", "image/png"},
                                                {"data", QString::fromLatin1(png.toBase64())}}}}});
        } else if (method == QLatin1String("tools/call")) {
            body =
                rpc(m, {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "found"}}}}});
        } else {
            status = "202 Accepted"; // notifications, DELETE
        }
        const bool stream = sse && !body.isEmpty();
        if (stream)
            body = "event: message\ndata: " + body + "\n\n";
        QByteArray out = "HTTP/1.1 " + status + "\r\n" + extra;
        if (!body.isEmpty())
            out += stream ? "Content-Type: text/event-stream\r\n"
                          : "Content-Type: application/json\r\n";
        out += "Content-Length: " + QByteArray::number(body.size()) +
               "\r\nConnection: close\r\n\r\n" + body;
        s->write(out);
        s->disconnectFromHost();
    }
    static QByteArray rpc(const QJsonObject &req, const QJsonObject &result)
    {
        return QJsonDocument(
                   QJsonObject{{"jsonrpc", "2.0"}, {"id", req.value("id")}, {"result", result}})
            .toJson(QJsonDocument::Compact);
    }
    QTcpServer m_server;
};

McpServerConfig demoServer(const QString &scope = QStringLiteral("user"))
{
    McpServerConfig c;
    c.name = QStringLiteral("demo");
    c.scope = scope;
    c.command = QCoreApplication::applicationFilePath();
    c.args = {QStringLiteral("--mcp-demo-server")};
    return c;
}

std::optional<QString> fakeEnv(const QString &name)
{
    if (name == QLatin1String("TOKEN"))
        return QStringLiteral("abc");
    if (name == QLatin1String("EMPTY"))
        return QString();
    return std::nullopt;
}

} // namespace

class TestMcp : public QObject {
    Q_OBJECT

private slots:
    void parsesClaudeCodeFormat()
    {
        // Single quotes keep the test readable (moc does not parse raw strings).
        const QByteArray json =
            QByteArray("{'mcpServers': {"
                       "'fs': {'command': 'npx', 'args': ['-y', 'server-fs', '${HOME_DIR:-/tmp}'],"
                       "       'env': {'TOKEN': '${TOKEN}'}},"
                       "'remote': {'type': 'http', 'url': 'https://x.dev/mcp',"
                       "           'headers': {'Authorization': 'Bearer ${TOKEN}'}},"
                       "'old': {'type': 'sse', 'url': 'http://127.0.0.1:1/sse'},"
                       "'urlOnly': {'url': 'https://y.dev/mcp'},"
                       "'missing': {'command': 'run', 'env': {'K': '${NOPE}'}},"
                       "'weird': {'type': 'carrier-pigeon'},"
                       "'empty': {'command': '${EMPTY}'}}}")
                .replace('\'', '"');
        QString error;
        const QList<McpServerConfig> list = parseMcpConfig(json, "project", fakeEnv, &error);
        QVERIFY(error.isEmpty());
        QCOMPARE(list.size(), 7);
        auto byName = [&list](const char *n) {
            for (const McpServerConfig &c : list)
                if (c.name == QLatin1String(n))
                    return c;
            return McpServerConfig();
        };
        const McpServerConfig fs = byName("fs");
        QCOMPARE(fs.transport, McpServerConfig::Transport::Stdio);
        QCOMPARE(fs.args, QStringList({"-y", "server-fs", "/tmp"}));
        QCOMPARE(fs.env.value("TOKEN"), QStringLiteral("abc"));
        QCOMPARE(fs.scope, QStringLiteral("project"));
        QVERIFY(fs.error.isEmpty());
        QCOMPARE(fs.summary(), QStringLiteral("npx -y server-fs /tmp"));
        QCOMPARE(byName("remote").transport, McpServerConfig::Transport::Http);
        QCOMPARE(byName("remote").headers.value("Authorization"), QStringLiteral("Bearer abc"));
        QCOMPARE(byName("old").transport, McpServerConfig::Transport::Sse);
        QCOMPARE(byName("urlOnly").transport, McpServerConfig::Transport::Http);
        QVERIFY(byName("missing").error.contains("NOPE"));
        QVERIFY(!byName("weird").error.isEmpty());
        QVERIFY(!byName("empty").error.isEmpty());
        QVERIFY(byName("fs").fingerprint() != byName("missing").fingerprint());

        parseMcpConfig("{ nope", "user", fakeEnv, &error);
        QVERIFY(!error.isEmpty());
    }

    void projectOverridesUser()
    {
        QTemporaryDir dir;
        QFile u(dir.filePath("user.json"));
        QVERIFY(u.open(QIODevice::WriteOnly));
        u.write(QByteArray("{'mcpServers': {'a': {'command': 'one'}, 'b': {'command': 'two'}}}")
                    .replace('\'', '"'));
        u.close();
        QFile p(dir.filePath(".mcp.json"));
        QVERIFY(p.open(QIODevice::WriteOnly));
        p.write(QByteArray("{'mcpServers': {'a': {'command': 'three'}}}").replace('\'', '"'));
        p.close();
        const QList<McpServerConfig> list = loadMcpServers(dir.path(), dir.filePath("user.json"));
        QCOMPARE(list.size(), 2);
        QCOMPARE(list[0].name, QStringLiteral("b"));
        QCOMPARE(list[1].command, QStringLiteral("three"));
        QCOMPARE(list[1].scope, QStringLiteral("project"));
    }

    void userServersForTheCli()
    {
        QTemporaryDir dir;
        QFile u(dir.filePath("user.json"));
        QVERIFY(u.open(QIODevice::WriteOnly));
        u.write(QByteArray(
                    "{'mcpServers': {"
                    "'a': {'command': 'one'},"
                    "'tools': {'command': 'npx', 'args': ['-y', 'srv'], 'env': {'K': "
                    "'${SKYRIX_T_KEY}'}},"
                    "'web': {'type': 'http', 'url': 'https://x.test/mcp', 'headers': {'H': 'v'}},"
                    "'old': {'type': 'sse', 'url': 'https://x.test/sse'},"
                    "'off': {'command': 'nope', 'disabled': true},"
                    "'broken': {'type': 'ftp'}}}")
                    .replace('\'', '"'));
        u.close();
        QFile p(dir.filePath(".mcp.json"));
        QVERIFY(p.open(QIODevice::WriteOnly));
        p.write(QByteArray("{'mcpServers': {'a': {'command': 'project-a'}}}").replace('\'', '"'));
        p.close();
        const EnvLookup env = [](const QString &name) -> std::optional<QString> {
            if (name == QLatin1String("SKYRIX_T_KEY"))
                return QStringLiteral("secret");
            return std::nullopt;
        };
        const QJsonObject cli = userMcpServersForCli(
            loadMcpServers(dir.path(), dir.filePath("user.json"), nullptr, env));
        const QJsonObject s = cli["mcpServers"].toObject();
        // Not the project's own (the CLI reads .mcp.json), not switched off, not broken.
        QCOMPARE(s.keys(), QStringList({"old", "tools", "web"}));
        const QJsonObject tools = s["tools"].toObject();
        QCOMPARE(tools["command"].toString(), QStringLiteral("npx"));
        QCOMPARE(tools["args"].toArray().size(), 2);
        QCOMPARE(tools["env"].toObject()["K"].toString(), QStringLiteral("secret")); // expanded
        QVERIFY(!tools.contains("type"));
        QCOMPARE(s["web"].toObject()["type"].toString(), QStringLiteral("http"));
        QCOMPARE(s["web"].toObject()["headers"].toObject()["H"].toString(), QStringLiteral("v"));
        QCOMPARE(s["old"].toObject()["type"].toString(), QStringLiteral("sse"));
        // The same format Skyrix reads.
        QCOMPARE(parseMcpConfig(QJsonDocument(cli).toJson(), "user", env).size(), 3);
        QVERIFY(userMcpServersForCli({}).isEmpty());
    }

    void promptsBecomeCommands()
    {
        const QJsonObject list =
            QJsonDocument::fromJson(
                QByteArray("{'prompts': [{'name': 'review', 'description': 'Reviews a PR',"
                           "'arguments': [{'name': 'pr', 'required': true}, {'name': 'focus'}]},"
                           "{'name': ''}, {'name': 'hello', 'title': 'Say hello'}]}")
                    .replace('\'', '"'))
                .object();
        const QList<McpPromptDef> prompts = parseMcpPrompts(list);
        QCOMPARE(prompts.size(), 2); // the nameless one is left out
        QCOMPARE(prompts[0].arguments, QStringList({"pr", "focus"}));
        QCOMPARE(prompts[0].required, QStringList({"pr"}));
        QCOMPARE(prompts[1].title, QStringLiteral("Say hello"));
        // Words in order, the last argument takes the rest.
        const QJsonObject args = mcpPromptArguments(prompts[0], "  42 security and speed ");
        QCOMPARE(args["pr"].toString(), QStringLiteral("42"));
        QCOMPARE(args["focus"].toString(), QStringLiteral("security and speed"));
        QVERIFY(mcpPromptArguments(prompts[0], "").isEmpty());
        QCOMPARE(mcpPromptArguments(prompts[0], "7").keys(), QStringList({"pr"}));
        // prompts/get: the messages' text.
        const QJsonObject got =
            QJsonDocument::fromJson(
                QByteArray("{'messages': [{'role': 'user', 'content': {'type': 'text', 'text': "
                           "'Review PR 42.'}},"
                           "{'role': 'user', 'content': {'type': 'image', 'data': 'AA'}},"
                           "{'role': 'user', 'content': {'type': 'resource', 'resource': {'uri': "
                           "'x', 'text': 'diff'}}}]}")
                    .replace('\'', '"'))
                .object();
        QCOMPARE(mcpPromptText(got), QStringLiteral("Review PR 42.\n\ndiff"));
        QVERIFY(mcpPromptText({}).isEmpty());
    }

    void toolNames()
    {
        QCOMPARE(mcpToolName("git hub", "create.issue"),
                 QStringLiteral("mcp__git_hub__create_issue"));
        const QString longName = mcpToolName(QString(40, 'a'), QString(40, 'b'));
        QCOMPARE(longName.size(), 64);
        QVERIFY(longName != mcpToolName(QString(40, 'a'), QString(39, 'b') + 'c'));
        QCOMPARE(mcpCallTitle("mcp__github__create_issue"),
                 QStringLiteral("github · create_issue"));
    }

    void resultsForTheModel()
    {
        const QJsonObject r{
            {"content",
             QJsonArray{
                 QJsonObject{{"type", "text"}, {"text", "hello"}},
                 QJsonObject{
                     {"type", "image"}, {"data", QString(4096, 'A')}, {"mimeType", "image/png"}},
                 QJsonObject{{"type", "resource"},
                             {"resource", QJsonObject{{"uri", "file:///a"}, {"text", "inside"}}}}}},
            {"isError", false}};
        const ToolResult t = mcpToolResult(r);
        QVERIFY(t.content.startsWith("hello"));
        QVERIFY(t.content.contains("image/png"));
        QVERIFY(t.content.contains("inside"));
        QVERIFY(!t.isError);
        QVERIFY(mcpToolResult({{"isError", true}}).isError);
        QVERIFY(mcpToolResult({{"structuredContent", QJsonObject{{"n", 1}}}})
                    .content.contains("\"n\""));

        // With somewhere to put them, pictures go to the model: image content and image
        // resources; audio, SVG and broken data do not.
        QImage img(20, 10, QImage::Format_RGB32);
        img.fill(Qt::red);
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        const QString b64 = QString::fromLatin1(png.toBase64());
        const QJsonObject withPictures{
            {"content",
             QJsonArray{
                 QJsonObject{{"type", "text"}, {"text", "shot"}},
                 QJsonObject{{"type", "image"}, {"data", b64}, {"mimeType", "image/png"}},
                 QJsonObject{{"type", "resource"},
                             {"resource", QJsonObject{{"uri", "file:///b.png"},
                                                      {"mimeType", "image/png"},
                                                      {"blob", b64}}}},
                 QJsonObject{{"type", "image"}, {"data", "AAAA"}, {"mimeType", "image/svg+xml"}},
                 QJsonObject{{"type", "audio"}, {"data", "AAAA"}, {"mimeType", "audio/wav"}},
                 QJsonObject{{"type", "image"}, {"data", "AAAA"}, {"mimeType", "image/jpeg"}}}}};
        QList<McpImage> images;
        const ToolResult p = mcpToolResult(withPictures, &images);
        QCOMPARE(images.size(), 3);
        QCOMPARE(images[0].data, png);
        QVERIFY(p.content.contains("[Picture 1 (image/png), attached]"));
        QVERIFY(p.content.contains("[Picture 2 (file:///b.png), attached]"));
        QVERIFY(p.content.contains("image/svg+xml")); // a note
        QTemporaryDir dir;
        int failed = -1;
        const QJsonArray blocks = storeMcpImages(images, dir.path(), &failed);
        QCOMPARE(failed, 1); // "AAAA" is no JPEG
        QCOMPARE(blocks.size(), 2);
        QCOMPARE(blocks[0].toObject()["type"].toString(), QStringLiteral("image"));
        QVERIFY(QFileInfo::exists(blocks[0].toObject()["skyrix_file"].toString()));
        QVERIFY(!blocks[0].toObject().contains("skyrix_mention")); // no chip in the transcript
        // At most kMaxMcpImages; the rest are notes.
        QJsonArray many;
        for (int i = 0; i < kMaxMcpImages + 2; ++i)
            many.append(QJsonObject{{"type", "image"}, {"data", b64}, {"mimeType", "image/png"}});
        images.clear();
        mcpToolResult({{"content", many}}, &images);
        QCOMPARE(images.size(), kMaxMcpImages);
    }

    void stdioClientCallsTools()
    {
        QTemporaryDir dir;
        McpClient client(demoServer(), dir.path(), nullptr);
        client.start();
        QTRY_COMPARE_WITH_TIMEOUT(int(client.state()), int(McpClient::State::Ready), 15000);
        QCOMPARE(client.tools().size(), 3);
        QCOMPARE(client.instructions(), QStringLiteral("Use echo to repeat text."));

        // Prompts come in pages (nextCursor) and again when the server says they changed.
        const auto promptNames = [&client] {
            QStringList names;
            for (const McpPromptDef &p : client.prompts())
                names << p.name;
            return names;
        };
        QTRY_COMPARE(promptNames(), QStringList({"greet", "review"}));
        QCOMPARE(client.prompts()[1].required, QStringList({"path"}));
        QSignalSpy promptsSpy(&client, &McpClient::promptsChanged);
        client.request("demo/addPrompt", {}, {});
        QTRY_COMPARE(promptNames(), QStringList({"greet", "review", "summarize"}));
        QCOMPARE(promptsSpy.size(), 1);

        QString got, error = "unset";
        client.request("tools/call", {{"name", "echo"}, {"arguments", QJsonObject{{"text", "hi"}}}},
                       [&](const QJsonObject &result, const QString &e) {
                           got = mcpToolResult(result).content;
                           error = e;
                       });
        QTRY_COMPARE(got, QStringLiteral("hi"));
        QVERIFY(error.isEmpty());

        // An unknown tool is a protocol error.
        error.clear();
        client.request("tools/call", {{"name", "nope"}},
                       [&](const QJsonObject &, const QString &e) { error = e; });
        QTRY_COMPARE(error, QStringLiteral("Unknown tool"));

        // The server dies: pending requests fail, the client says so.
        bool failed = false;
        client.request("tools/call", {{"name", "crash"}},
                       [&](const QJsonObject &, const QString &e) { failed = !e.isEmpty(); });
        QTRY_VERIFY(failed);
        QCOMPARE(int(client.state()), int(McpClient::State::Failed));
        QVERIFY(client.tools().isEmpty());
    }

    void missingProgramFails()
    {
        McpServerConfig c;
        c.name = "x";
        c.command = "skyrix-no-such-program-42";
        McpClient client(c, QDir::tempPath(), nullptr);
        client.start();
        QTRY_COMPARE_WITH_TIMEOUT(int(client.state()), int(McpClient::State::Failed), 10000);
        QVERIFY(client.error().contains("skyrix-no-such-program-42"));
    }

    void httpClient_data()
    {
        QTest::addColumn<bool>("sse");
        QTest::newRow("json") << false;
        QTest::newRow("sse") << true;
    }
    void httpClient()
    {
        QFETCH(bool, sse);
        HttpMcpServer server;
        server.sse = sse;
        QNetworkAccessManager nam;
        McpServerConfig c;
        c.name = "web";
        c.transport = McpServerConfig::Transport::Http;
        c.url = server.url();
        c.headers.insert("Authorization", "Bearer t");
        {
            McpClient client(c, QDir::tempPath(), &nam);
            client.start();
            QTRY_COMPARE_WITH_TIMEOUT(int(client.state()), int(McpClient::State::Ready), 10000);
            QCOMPARE(client.tools().size(), 1);
            QString got;
            client.request(
                "tools/call", {{"name", "search"}},
                [&](const QJsonObject &r, const QString &) { got = mcpToolResult(r).content; });
            QTRY_COMPARE(got, QStringLiteral("found"));
            // A tool's picture is stored (off the UI thread) and goes with the result.
            QTemporaryDir pics;
            McpTool shot(&client, McpToolDef{"shot", {}, {}, {}, {}}, "mcp__web__shot");
            shot.setImageDir(pics.path());
            ToolJob *job = shot.start({}, {}, this);
            QSignalSpy finished(job, &ToolJob::finished);
            QTRY_COMPARE(finished.size(), 1);
            const auto shotResult = finished[0][0].value<ToolResult>();
            QCOMPARE(shotResult.images.size(), 1);
            QVERIFY(QFileInfo::exists(shotResult.images[0].toObject()["skyrix_file"].toString()));
            QVERIFY(shotResult.content.contains("attached"));
            job->deleteLater();
            // After initialize: the session id and protocol version on every request.
            const auto last = server.headers.last();
            QCOMPARE(last.value("mcp-session-id"), QByteArray("s-42"));
            QCOMPARE(last.value("mcp-protocol-version"), QByteArray("2025-06-18"));
            QCOMPARE(last.value("authorization"), QByteArray("Bearer t"));
            QVERIFY(server.headers.first().value("accept").contains("text/event-stream"));
            QVERIFY(!server.headers.first().contains("mcp-session-id"));
            client.stop();
        }
        QTRY_VERIFY(server.methods.contains("DELETE")); // the session is ended
    }

    void projectServersNeedApproval()
    {
        QTemporaryDir dir;
        const QString root = QDir::cleanPath(dir.path());
        QJsonObject servers{
            {"demo", QJsonObject{{"command", QCoreApplication::applicationFilePath()},
                                 {"args", QJsonArray{"--mcp-demo-server"}}}}};
        auto writeConfig = [&] {
            QFile f(dir.filePath(".mcp.json"));
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(QJsonDocument(QJsonObject{{"mcpServers", servers}}).toJson());
        };
        writeConfig();
        QHash<QString, QString> settings;
        McpHost host(
            nullptr, dir.filePath("user.json"), [&](const QString &k) { return settings.value(k); },
            [&](const QString &k, const QString &v) { settings.insert(k, v); });
        host.ensure(root);
        QCOMPARE(host.pendingApprovals(root), 1);
        QCOMPARE(host.servers(root).first().toMap().value("state").toString(),
                 QStringLiteral("pending"));
        QVERIFY(host.specs(root).isEmpty());

        host.approve(root, "demo");
        QTRY_COMPARE_WITH_TIMEOUT(host.specs(root).size(), 3, 15000);
        QVERIFY(host.find(root, "mcp__demo__echo"));
        QVERIFY(!host.find(root, "mcp__demo__nope"));
        QCOMPARE(host.find(root, "mcp__demo__echo")->kind(), ToolKind::Execute);

        // Running a tool through the ITool interface.
        ToolResult result;
        ToolJob *job =
            host.find(root, "mcp__demo__echo")->start({{"text", "via tool"}}, {root, "s"}, this);
        connect(job, &ToolJob::finished, this, [&](const ToolResult &r) { result = r; });
        QTRY_COMPARE(result.content, QStringLiteral("via tool"));

        // Remembered for the same entry; a changed entry asks again.
        McpHost again(
            nullptr, dir.filePath("user.json"), [&](const QString &k) { return settings.value(k); },
            [&](const QString &k, const QString &v) { settings.insert(k, v); });
        again.ensure(root);
        QCOMPARE(again.pendingApprovals(root), 0);
        servers.insert("demo", QJsonObject{{"command", QCoreApplication::applicationFilePath()},
                                           {"args", QJsonArray{"--mcp-demo-server", "--changed"}}});
        writeConfig();
        again.ensure(root);
        QCOMPARE(again.pendingApprovals(root), 1);

        again.deny(root, "demo");
        QCOMPARE(again.servers(root).first().toMap().value("state").toString(),
                 QStringLiteral("denied"));
        QCOMPARE(again.pendingApprovals(root), 0);
        // The stopped server's transport goes with the next deferred delete (the dir is free).
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
};

class TestMcpSettings : public QObject {
    Q_OBJECT

private slots:
    void editsTheFiles()
    {
        QTemporaryDir dir;
        const QString root = QDir::cleanPath(dir.filePath("project"));
        QDir().mkpath(root);
        // Something else in the user's file stays.
        QFile u(dir.filePath("user.json"));
        QVERIFY(u.open(QIODevice::WriteOnly));
        u.write(QByteArray("{'other': 1, 'mcpServers': {}}").replace('\'', '"'));
        u.close();
        QHash<QString, QString> settings;
        McpHost host(
            nullptr, dir.filePath("user.json"), [&](const QString &k) { return settings.value(k); },
            [&](const QString &k, const QString &v) { settings.insert(k, v); });
        McpController c(&host, [root] { return root; });

        QVariantMap form{{"name", "demo"},
                         {"type", "stdio"},
                         {"command", QCoreApplication::applicationFilePath()},
                         {"args", "--mcp-demo-server\n"},
                         {"env", "TOKEN=${TOKEN:-none}"}};
        QCOMPARE(c.save("user", "", form), QString());
        QTRY_COMPARE_WITH_TIMEOUT(host.specs(root).size(), 3, 15000);
        const QVariantMap e = c.entry("user", "demo");
        QCOMPARE(e["args"].toString(), QStringLiteral("--mcp-demo-server"));
        QCOMPARE(e["env"].toString(), QStringLiteral("TOKEN=${TOKEN:-none}")); // as written
        QVERIFY(QFile(dir.filePath("user.json")).open(QIODevice::ReadOnly));
        {
            QFile f(dir.filePath("user.json"));
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(QJsonDocument::fromJson(f.readAll()).object()["other"].toInt(), 1);
        }

        // Off: kept in the file, stopped.
        QCOMPARE(c.setDisabled("user", "demo", true), QString());
        QCOMPARE(c.servers().first().toMap()["state"].toString(), QStringLiteral("disabled"));
        QVERIFY(host.specs(root).isEmpty());
        QVERIFY(c.entry("user", "demo")["disabled"].toBool());

        // Mistakes are explained, nothing is written.
        QVERIFY(!c.save("user", "", {{"name", "bad name"}, {"type", "stdio"}, {"command", "x"}})
                     .isEmpty());
        QVERIFY(
            !c.save("user", "", {{"name", "web"}, {"type", "http"}, {"url", "ftp://x"}}).isEmpty());
        QVERIFY(!c.save("user", "", {{"name", "demo"}, {"type", "stdio"}, {"command", "x"}})
                     .isEmpty()); // taken
        QVERIFY(
            !c.save(
                  "user", "",
                  {{"name", "h"}, {"type", "http"}, {"url", "https://x"}, {"headers", "no colon"}})
                 .isEmpty());

        // A project server written here is the user's own: approved, no prompt.
        QCOMPARE(c.save("project", "",
                        {{"name", "web"},
                         {"type", "http"},
                         {"url", "https://example.invalid/mcp"},
                         {"headers", "Authorization: Bearer x"}}),
                 QString());
        QCOMPARE(c.pendingCount(), 0);
        QVERIFY(QFile::exists(root + "/.mcp.json"));
        QCOMPARE(c.entry("project", "web")["headers"].toString(),
                 QStringLiteral("Authorization: Bearer x"));

        // Rename and remove.
        QCOMPARE(
            c.save("project", "web",
                   {{"name", "web2"}, {"type", "http"}, {"url", "https://example.invalid/mcp"}}),
            QString());
        QVERIFY(c.entry("project", "web")["url"].toString().isEmpty());
        QCOMPARE(c.remove("project", "web2"), QString());
        QCOMPARE(c.remove("user", "demo"), QString());
        QTRY_VERIFY(c.servers().isEmpty());
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
};

class TestMcpAgentTools : public QObject {
    Q_OBJECT

    static ToolResult run(ITool &tool, const QJsonObject &input, const QString &root)
    {
        ToolResult result;
        bool done = false;
        QObject owner;
        ToolJob *job = tool.start(input, {root, "s"}, &owner);
        QObject::connect(job, &ToolJob::finished, &owner, [&](const ToolResult &r) {
            result = r;
            done = true;
        });
        for (int i = 0; i < 2000 && !done; ++i) // QTRY_* cannot return a value
            QTest::qWait(10);
        if (!done)
            result = {QStringLiteral("timed out"), true, {}};
        return result;
    }

private slots:
    void agentAddsListsReadsAndRemoves()
    {
        QTemporaryDir dir;
        const QString root = QDir::cleanPath(dir.filePath("project"));
        QDir().mkpath(root);
        QHash<QString, QString> settings;
        McpHost host(
            nullptr, dir.filePath("user.json"), [&](const QString &k) { return settings.value(k); },
            [&](const QString &k, const QString &v) { settings.insert(k, v); });
        McpServersTool list(&host);
        McpAddServerTool add(&host);
        McpRemoveServerTool remove(&host);
        McpResourcesTool resources(&host);
        McpReadResourceTool read(&host);
        QCOMPARE(add.kind(), ToolKind::Execute); // the user approves every addition
        QCOMPARE(remove.kind(), ToolKind::Execute);
        QCOMPARE(resources.kind(), ToolKind::Read);

        QVERIFY(run(list, {}, root).content.contains(".mcp.json"));

        const QJsonObject input{{"name", "demo"},
                                {"command", QCoreApplication::applicationFilePath()},
                                {"args", QJsonArray{"--mcp-demo-server"}}};
        QVERIFY(add.preview(input, {root, "s"}).contains("--mcp-demo-server"));
        const ToolResult added = run(add, input, root);
        QVERIFY2(!added.isError, qPrintable(added.content));
        QVERIFY(added.content.contains("echo"));
        QVERIFY(QFile::exists(root + "/.mcp.json")); // project scope by default
        QCOMPARE(host.pendingApprovals(root), 0);    // approved through the tool call
        QVERIFY(host.find(root, "mcp__demo__echo"));
        QVERIFY(run(add, input, root).isError); // the name is taken

        QVERIFY(run(list, {}, root).content.contains("demo (project, stdio): ready"));
        QVERIFY(run(resources, {}, root).content.contains("demo://readme"));
        QCOMPARE(run(read, {{"server", "demo"}, {"uri", "demo://readme"}}, root).content,
                 QStringLiteral("Demo server, resource demo://readme"));
        QVERIFY(run(read, {{"server", "nope"}, {"uri", "x"}}, root).isError);

        QVERIFY(run(add, {{"name", "bad name"}, {"command", "x"}}, root).isError);
        QVERIFY(
            run(add, {{"name", "web"}, {"transport", "http"}, {"url", "ftp://x"}}, root).isError);

        QVERIFY(!run(remove, {{"name", "demo"}}, root).isError);
        QVERIFY(!host.find(root, "mcp__demo__echo"));
        QVERIFY(run(remove, {{"name", "demo"}}, root).isError);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
};

int main(int argc, char *argv[])
{
    // The test starts itself as the stdio server.
    if (argc > 1 && qstrcmp(argv[1], "--mcp-demo-server") == 0)
        return runDemoMcpServer();
    QCoreApplication app(argc, argv);
    TestMcp t;
    TestMcpSettings settings;
    TestMcpAgentTools tools;
    return QTest::qExec(&t, argc, argv) | QTest::qExec(&settings, argc, argv) |
           QTest::qExec(&tools, argc, argv);
}

#include "test_mcp.moc"
