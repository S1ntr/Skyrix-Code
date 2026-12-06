#include <QtTest>

#include "core/AgentTodos.h"
#include "tools/TodoTool.h"

using namespace skyrix;

namespace {

QJsonObject set(const QStringList &texts)
{
    QJsonArray items;
    for (const QString &t : texts)
        items.append(QJsonObject{{"text", t}});
    return {{"action", "set"}, {"items", items}};
}

QJsonObject call(const QString &id, const QJsonObject &input)
{
    return {{"type", "tool_use"}, {"id", id}, {"name", "todo"}, {"input", input}};
}

QJsonObject result(const QString &id, bool error = false)
{
    QJsonObject r{{"type", "tool_result"}, {"tool_use_id", id}, {"content", "ok"}};
    if (error)
        r.insert("is_error", true);
    return r;
}

QStringList texts(const TodoList &l)
{
    QStringList out;
    for (const TodoItem &t : l.items())
        out << QStringLiteral("%1:%2:%3").arg(t.id).arg(t.text, t.status);
    return out;
}

} // namespace

class TestTodos : public QObject {
    Q_OBJECT

private slots:
    void createCheckRewriteRemove()
    {
        TodoList l;
        QVERIFY(l.apply(set({"Read the code", "Fix the bug", "Run the tests"})).isEmpty());
        QCOMPARE(texts(l), QStringList({"1:Read the code:pending", "2:Fix the bug:pending",
                                        "3:Run the tests:pending"}));
        QVERIFY(l.apply({{"action", "update"}, {"id", 1}, {"status", "completed"}}).isEmpty());
        QVERIFY(l.apply({{"action", "update"},
                         {"id", 2},
                         {"status", "in_progress"},
                         {"text", "Fix the null check"}})
                    .isEmpty());
        QVERIFY(l.apply({{"action", "add"}, {"text", "Update docs"}}).isEmpty());
        QVERIFY(l.apply({{"action", "remove"}, {"id", 3}}).isEmpty());
        // Ids stay stable after a remove: the model's later references still hit.
        QCOMPARE(texts(l),
                 QStringList({"1:Read the code:completed", "2:Fix the null check:in_progress",
                              "4:Update docs:pending"}));
        QVERIFY(l.apply({{"action", "update"}, {"id", "4"}, {"status", "done"}}).isEmpty());
        QCOMPARE(l.items().last().status, QStringLiteral("completed"));
        // Reopen.
        QVERIFY(l.apply({{"action", "update"}, {"id", 1}, {"status", "pending"}}).isEmpty());
        QCOMPARE(l.items().first().status, QStringLiteral("pending"));
        QVERIFY(l.summary().contains("1 of 3 done"));
        QVERIFY(l.summary().contains("[>] 2. Fix the null check"));
        // While steps are open the answer says what to do next, and the prompt carries the list.
        QVERIFY(l.summary().contains("mark the next one in progress"));
        QVERIFY(l.openReminder().contains("[>] 2. Fix the null check"));
        // set starts over.
        QVERIFY(l.apply(set({"Only step"})).isEmpty());
        QCOMPARE(texts(l), QStringList({"1:Only step:pending"}));
        QVERIFY(l.summary().contains("Mark the step you start now as in_progress"));
        // All done: nothing more to remind of.
        QVERIFY(l.apply({{"action", "update"}, {"id", 1}, {"status", "completed"}}).isEmpty());
        QVERIFY(!l.summary().contains("in_progress"));
        QVERIFY(l.openReminder().isEmpty());
    }

    void errorsLeaveTheListAlone()
    {
        TodoList l;
        l.apply(set({"A", "B"}));
        const QStringList before = texts(l);
        QVERIFY(l.apply({{"action", "update"}, {"id", 9}, {"status", "completed"}})
                    .contains("The steps are 1, 2"));
        QVERIFY(!l.apply({{"action", "update"}, {"id", 1}, {"status", "maybe"}}).isEmpty());
        QVERIFY(!l.apply({{"action", "update"}, {"id", 1}}).isEmpty());
        QVERIFY(!l.apply({{"action", "add"}}).isEmpty());
        QVERIFY(!l.apply({{"action", "remove"}, {"id", 7}}).isEmpty());
        QVERIFY(!l.apply({{"action", "explode"}}).isEmpty());
        QVERIFY(!l.apply({{"action", "set"},
                          {"items", QJsonArray{QJsonObject{{"text", "ok"}}, QJsonObject{}}}})
                     .isEmpty()); // all or nothing
        QCOMPARE(texts(l), before);
    }

    void replayCountsOnlyAnsweredCalls()
    {
        const QList<QJsonArray> history = {
            QJsonArray{call("t1", set({"A", "B", "C"}))},
            QJsonArray{result("t1")},
            QJsonArray{call("t2", {{"action", "remove"}, {"id", 2}}),
                       call("t3", {{"action", "remove"}, {"id", 9}})},
            QJsonArray{result("t2"), result("t3", true)},
            // Still running: stored, not answered yet. Must not count.
            QJsonArray{call("t4", {{"action", "add"}, {"text", "D"}})},
        };
        const TodoList l = TodoList::replay(history);
        QCOMPARE(texts(l), QStringList({"1:A:pending", "3:C:pending"}));
        // When it runs, the same call applies once.
        TodoList live = l;
        QVERIFY(live.apply({{"action", "add"}, {"text", "D"}}).isEmpty());
        QCOMPARE(texts(live).last(), QStringLiteral("4:D:pending"));
        // Rewind = replay of the shorter history.
        QCOMPARE(texts(TodoList::replay(history.mid(0, 2))).size(), 3);
    }

    void claudeCodeTodoWrite()
    {
        const QJsonObject write{
            {"todos", QJsonArray{
                          QJsonObject{{"content", "Find the bug"},
                                      {"status", "completed"},
                                      {"activeForm", "Finding the bug"}},
                          QJsonObject{{"content", "Fix it"},
                                      {"status", "in_progress"},
                                      {"activeForm", "Fixing it"},
                                      {"priority", "high"}},
                          QJsonObject{{"status", "pending"}}, // no text: skipped
                      }}};
        TodoList l;
        l.applyTodoWrite(write);
        QCOMPARE(texts(l), QStringList({"1:Find the bug:completed", "2:Fix it:in_progress"}));
        QCOMPARE(l.items().at(1).activeText, QStringLiteral("Fixing it"));
        // Stored the way the Claude plan source keeps CLI tool calls.
        const QJsonArray stored{QJsonObject{
            {"type", "skyrix_tool"}, {"id", "x"}, {"name", "TodoWrite"}, {"input", write}}};
        QCOMPARE(texts(TodoList::replay({stored})), texts(l));
    }

    // Claude Code over Skyrix's bridge calls Skyrix's own tool (mcp__skyrix__todo); a failed
    // call leaves the list as it was.
    void bridgedTodoReplays()
    {
        const auto bridged = [](const QJsonObject &input, bool error) {
            return QJsonArray{QJsonObject{{"type", "skyrix_tool"},
                                          {"id", "b"},
                                          {"name", "mcp__skyrix__todo"},
                                          {"input", input},
                                          {"is_error", error}}};
        };
        const QList<QJsonArray> history{
            bridged(set({"Read", "Fix"}), false),
            bridged({{"action", "update"}, {"id", 1}, {"status", "completed"}}, false),
            bridged({{"action", "add"}, {"text", "Never"}}, true),
        };
        QCOMPARE(texts(TodoList::replay(history)),
                 QStringList({"1:Read:completed", "2:Fix:pending"}));
    }

    void toolAnswersThroughItsHandler()
    {
        TodoList l;
        TodoTool tool([&l](const ToolContext &, const QJsonObject &input) {
            const QString e = l.apply(input);
            return ToolResult{e.isEmpty() ? l.summary() : e, !e.isEmpty(), {}};
        });
        QCOMPARE(tool.name(), QStringLiteral("todo"));
        QCOMPARE(tool.kind(), ToolKind::Read);
        QCOMPARE(tool.title(set({"a", "b"})), QStringLiteral("Planned 2 steps"));
        QCOMPARE(tool.title({{"action", "update"}, {"id", 2}, {"status", "completed"}}),
                 QStringLiteral("Checked off step 2"));
        const QJsonObject schema = tool.inputSchema();
        QVERIFY(!schema.contains("oneOf") && !schema.contains("anyOf"));
        ToolResult got;
        QObject owner;
        ToolJob *job = tool.start(set({"a"}), {}, &owner);
        connect(job, &ToolJob::finished, this, [&got](const ToolResult &r) { got = r; });
        QTRY_VERIFY(!got.content.isEmpty());
        QVERIFY(!got.isError);
        QVERIFY(got.content.contains("[ ] 1. a"));
    }
};

QTEST_GUILESS_MAIN(TestTodos)
#include "test_todos.moc"
