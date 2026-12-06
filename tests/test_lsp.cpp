#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include "lsp/LspHost.h"
#include "lsp/LspServers.h"
#include "tools/LspTool.h"

using namespace skyrix;

namespace {
void write(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}

ToolResult run(ITool &tool, const QJsonObject &input, const ToolContext &ctx, int ms = 60000)
{
    ToolResult out;
    bool done = false;
    ToolJob *job = tool.start(input, ctx, nullptr);
    QObject::connect(job, &ToolJob::finished, [&](const ToolResult &r) {
        out = r;
        done = true;
    });
    QTest::qWaitFor([&] { return done; }, ms);
    job->deleteLater();
    return out;
}
} // namespace

class TestLsp : public QObject {
    Q_OBJECT
private slots:
    void serverConfig()
    {
        QTemporaryDir tmp;
        const QString user = tmp.filePath("lsp.json");
        write(
            user,
            "{\"zig\": {\"command\": \"zls\", \"extensionToLanguage\": {\".zig\": \"zig\"}},"
            " \"python\": {\"command\": \"pylsp\", \"extensionToLanguage\": {\"py\": \"python\"}},"
            " \"broken\": {\"extensionToLanguage\": {\".x\": \"x\"}}}");
        const QList<LspServerConfig> all = lspServers(user);
        const LspServerConfig *ts = lspServerFor(all, "src/app.TSX");
        QVERIFY(ts);
        QCOMPARE(ts->command, QString("typescript-language-server"));
        QCOMPARE(lspLanguageId(*ts, "a.tsx"), QString("typescriptreact"));
        // The user's entry replaces the built-in one of the same name; new ones join.
        QCOMPARE(lspServerFor(all, "a.py")->command, QString("pylsp"));
        QCOMPARE(lspServerFor(all, "a.zig")->source, QString("user"));
        QVERIFY(!lspServerFor(all, "a.x")); // no command
        QVERIFY(!lspServerFor(all, "README"));
    }

    void formatting()
    {
        LspDiagnostic warn{4, 2, 2, "unused", "pyright", "reportUnused"};
        LspDiagnostic err{9, 0, 1, "Undefined   name", "pyright", ""};
        QCOMPARE(LspTool::formatDiagnostics({warn, err}),
                 QString("10:1 error: Undefined name [pyright]\n5:3 warning: unused [pyright "
                         "reportUnused]"));
        QCOMPARE(LspTool::formatHover(
                     QJsonDocument::fromJson("{\"contents\": {\"kind\": \"markdown\", \"value\": "
                                             "\"```python\\nx: int\\n```\"}}")
                         .object()),
                 QString("```python\nx: int\n```"));
        const QJsonArray symbols =
            QJsonDocument::fromJson(
                "[{\"name\": \"A\", \"kind\": 5, \"range\": {\"start\": {\"line\": 0}},"
                " \"children\": [{\"name\": \"f\", \"kind\": 6, \"range\": {\"start\": {\"line\": "
                "2}}}]}]")
                .array();
        QCOMPARE(LspTool::formatSymbols(symbols),
                 QString("class A  (line 1)\n  method f  (line 3)"));
    }

    // A real server, when one is installed: diagnostics, definition, references, hover, symbols.
    void pyright()
    {
        if (QStandardPaths::findExecutable("pyright-langserver").isEmpty())
            QSKIP("pyright is not installed");
        QTemporaryDir tmp;
        const QString root = QDir::cleanPath(tmp.path());
        write(root + "/lib.py", "def greet(name: str) -> str:\n    return 'hi ' + name\n");
        write(root + "/main.py",
              "from lib import greet\n\nprint(greet('a'))\nprint(greet(1))\nprint(missing)\n");
        LspHost host(tmp.filePath("none.json"));
        LspTool tool(&host);
        const ToolContext ctx{root, "s"};

        ToolResult r = run(tool, {{"operation", "diagnostics"}, {"path", "main.py"}}, ctx);
        QVERIFY2(!r.isError, qPrintable(r.content));
        QVERIFY2(r.content.contains("missing"), qPrintable(r.content));
        QVERIFY2(r.content.contains("4:"), qPrintable(r.content)); // greet(1): wrong type

        r = run(tool,
                {{"operation", "definition"}, {"path", "main.py"}, {"line", 3}, {"character", 7}},
                ctx);
        QVERIFY2(r.content.startsWith("lib.py:1:"), qPrintable(r.content));

        r = run(tool,
                {{"operation", "references"}, {"path", "lib.py"}, {"line", 1}, {"character", 5}},
                ctx);
        QVERIFY2(r.content.count('\n') >= 2, qPrintable(r.content)); // definition + uses in main.py

        r = run(tool, {{"operation", "hover"}, {"path", "main.py"}, {"line", 3}, {"character", 7}},
                ctx);
        QVERIFY2(r.content.contains("str"), qPrintable(r.content));

        r = run(tool, {{"operation", "symbols"}, {"path", "lib.py"}}, ctx);
        QVERIFY2(r.content.contains("greet"), qPrintable(r.content));

        // The file changes: the next diagnostics are for the new text.
        write(root + "/main.py", "from lib import greet\n\nprint(greet('a'))\n");
        r = run(tool, {{"operation", "diagnostics"}, {"path", "main.py"}}, ctx);
        QVERIFY2(r.content.startsWith("No problems"), qPrintable(r.content));

        // Errors the tool explains instead of failing silently.
        r = run(tool, {{"operation", "hover"}, {"path", "main.py"}}, ctx);
        QVERIFY(r.isError);
        r = run(tool, {{"operation", "symbols"}, {"path", "notes.txt"}}, ctx);
        QVERIFY(r.isError);

        // Rename everywhere the server knows the symbol: the definition and its uses.
        LspRenameTool rename(&host);
        QStringList kept; // files handed to the session's checkpoint before they change
        ToolContext renameCtx = ctx;
        renameCtx.beforeWrite = [&kept](const QString &path) {
            kept << QFileInfo(path).fileName();
        };
        r = run(rename,
                {{"path", "lib.py"}, {"line", 1}, {"character", 5}, {"new_name", "welcome"}},
                renameCtx);
        kept.sort();
        QCOMPARE(kept, QStringList({"lib.py", "main.py"}));
        QVERIFY2(!r.isError, qPrintable(r.content));
        QFile lib(root + "/lib.py"), main(root + "/main.py");
        QVERIFY(lib.open(QIODevice::ReadOnly) && main.open(QIODevice::ReadOnly));
        QVERIFY(lib.readAll().startsWith("def welcome("));
        const QByteArray m = main.readAll();
        QVERIFY2(m.contains("from lib import welcome") && m.contains("welcome('a')"),
                 m.constData());
        host.stopAll();
    }

    void typescript()
    {
        if (QStandardPaths::findExecutable("typescript-language-server").isEmpty())
            QSKIP("typescript-language-server is not installed");
        QTemporaryDir tmp;
        const QString root = QDir::cleanPath(tmp.path());
        write(root + "/a.ts",
              "export function add(a: number, b: number): number { return a + b; }\n");
        write(root + "/b.ts", "import { add } from './a';\nconst n: string = add(1, 2);\n");
        LspHost host(tmp.filePath("none.json"));
        LspTool tool(&host);
        const ToolContext ctx{root, "s"};
        ToolResult r = run(tool, {{"operation", "diagnostics"}, {"path", "b.ts"}}, ctx);
        QVERIFY2(r.content.contains("not assignable"), qPrintable(r.content));
        r = run(tool,
                {{"operation", "definition"}, {"path", "b.ts"}, {"line", 2}, {"character", 19}},
                ctx);
        QVERIFY2(r.content.startsWith("a.ts:1:"), qPrintable(r.content));
        host.stopAll();
    }

    // A server that is not installed says how to get it.
    void missingServer()
    {
        QTemporaryDir tmp;
        write(tmp.filePath("lsp.json"), "{\"go\": {\"command\": \"no-such-gopls\", "
                                        "\"extensionToLanguage\": {\".go\": \"go\"}}}");
        write(tmp.filePath("p/x.go"), "package main\n");
        LspHost host(tmp.filePath("lsp.json"));
        LspTool tool(&host);
        const ToolResult r = run(tool, {{"operation", "diagnostics"}, {"path", "x.go"}},
                                 {QDir::cleanPath(tmp.filePath("p")), "s"}, 20000);
        QVERIFY(r.isError);
        QVERIFY2(r.content.contains("no-such-gopls"), qPrintable(r.content));
    }
};

QTEST_GUILESS_MAIN(TestLsp)
#include "test_lsp.moc"
