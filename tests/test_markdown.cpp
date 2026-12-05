#include <QtTest>

#include "core/Markdown.h"
#include "core/SyntaxHighlighter.h"

using namespace skyrix;

class TestMarkdown : public QObject {
    Q_OBJECT
    static QVariantMap at(const QVariantList &l, int i) { return l.value(i).toMap(); }

private slots:
    void inlineFormatting()
    {
        const auto b = parseMarkdown(
            "**bold** *it* ~~gone~~ <u>under</u> `code` [link](https://x.dev) <script>x</script>");
        QCOMPARE(b.size(), 1);
        const QString h = at(b, 0).value("html").toString();
        QVERIFY(h.contains("<b>bold</b>"));
        QVERIFY(h.contains("<i>it</i>"));
        QVERIFY(h.contains("<s>gone</s>"));
        QVERIFY(h.contains("<u>under</u>"));
        QVERIFY(h.contains("font-family:'JetBrains Mono'"));
        // Inline code adds no spaces of its own (they showed as gaps around it).
        QVERIFY(h.contains(";\">code</span> <a"));
        QVERIFY(!h.contains("&#8202;"));
        QVERIFY(h.contains("href=\"https://x.dev\""));
        QVERIFY(!h.contains("<script>")); // raw HTML is shown as text
        QVERIFY(h.contains("&lt;script&gt;"));
    }

    void orderedListStartsAtItsNumber()
    {
        const QStringList inputs = {"1. one\n2. two",
                                    "Intro:\n\n1. one\n2. two\n",
                                    "1) one\n2) two",
                                    "3. three\n4. four",
                                    "- a\n\n  1. inner\n  2. inner2",
                                    "1. one\r\n2. two\r\n",
                                    QStringLiteral("﻿1. one\n2. two")};
        const QList<int> starts = {1, 1, 1, 3, 1, 1, 1};
        for (int i = 0; i < inputs.size(); ++i) {
            QVariantList b = parseMarkdown(inputs[i]);
            QVariantMap list;
            for (const QVariant &v : b)
                if (v.toMap().value("type") == "list")
                    list = v.toMap();
            if (i == 4) // nested in the bullet item
                list = list.value("items")
                           .toList()
                           .value(0)
                           .toMap()
                           .value("blocks")
                           .toList()
                           .value(0)
                           .toMap();
            QVERIFY2(list.value("type") == "list", qPrintable(inputs[i]));
            QCOMPARE(list.value("start").toInt(), starts[i]);
        }
    }

    void blocks()
    {
        const auto b = parseMarkdown(
            "# Title\n\nPara one.\n\n- a\n- b\n  1. inner\n- [x] done\n- [ ] todo\n\n"
            "> quoted *text*\n\n| Name | Count |\n|:-----|------:|\n| x | 1 |\n| y | 2 |\n\n"
            "```cpp\nint main() { return 0; }\n```\n\n---\n");
        QCOMPARE(at(b, 0).value("type").toString(), QStringLiteral("h"));
        QCOMPARE(at(b, 0).value("level").toInt(), 1);
        QCOMPARE(at(b, 1).value("type").toString(), QStringLiteral("p"));
        const QVariantMap list = at(b, 2);
        QCOMPARE(list.value("type").toString(), QStringLiteral("list"));
        const QVariantList items = list.value("items").toList();
        QCOMPARE(items.size(), 4);
        QCOMPARE(items[0].toMap().value("html").toString(), QStringLiteral("a"));
        const QVariantList nested = items[1].toMap().value("blocks").toList();
        QCOMPARE(nested.size(), 1);
        QVERIFY(nested[0].toMap().value("ordered").toBool());
        QCOMPARE(items[2].toMap().value("task").toInt(), 1);
        QCOMPARE(items[3].toMap().value("task").toInt(), 0);
        QCOMPARE(at(b, 3).value("type").toString(), QStringLiteral("quote"));
        const QVariantMap table = at(b, 4);
        QCOMPARE(table.value("type").toString(), QStringLiteral("table"));
        QCOMPARE(table.value("header").toList().size(), 2);
        QCOMPARE(table.value("rows").toList().size(), 2);
        QCOMPARE(table.value("align").toList()[1].toString(), QStringLiteral("right"));
        const QVariantMap code = at(b, 5);
        QCOMPARE(code.value("lang").toString(), QStringLiteral("cpp"));
        QCOMPARE(code.value("code").toString(), QStringLiteral("int main() { return 0; }"));
        QCOMPARE(at(b, 6).value("type").toString(), QStringLiteral("hr"));
    }

    void unsafeLinksNeutralised()
    {
        const QString h = at(parseMarkdown("[x](javascript:alert(1))"), 0).value("html").toString();
        QVERIFY(!h.contains("javascript:"));
    }

    void highlighter()
    {
        SyntaxColors c{"#t", "#k", "#ty", "#s", "#n", "#c", "#f", "#p", "#a", "#r"};
        const QString h = highlightCode("int x = 42; // hi <b>\nreturn foo(\"s\");", "cpp", c);
        QVERIFY(h.contains("color:#ty\">int"));
        QVERIFY(h.contains("color:#n\">42"));
        // Spaces between words may break when the block wraps; indentation and runs not.
        QVERIFY(h.contains("color:#c\">// hi &lt;b&gt;"));
        const QString indent = highlightCode("a\n    b  c", "", c);
        QVERIFY2(indent.contains("<br/>&nbsp;&nbsp;&nbsp;&nbsp;b&nbsp;&nbsp;c"),
                 qPrintable(indent));
        QVERIFY(h.contains("color:#k\">return"));
        QVERIFY(h.contains("color:#f\">foo"));
        QVERIFY(h.contains("color:#s\">&quot;s&quot;"));
        QVERIFY(h.contains("<br/>"));
        const QString d = highlightCode("+add\n-del", "diff", c);
        QVERIFY(d.contains("color:#a\">+add"));
        QVERIFY(d.contains("color:#r\">-del"));
        QCOMPARE(languageDisplayName("ts"), QStringLiteral("TypeScript"));
        QVERIFY(highlightCode("<x>", "nope", c).contains("&lt;x&gt;"));
    }
};

QTEST_APPLESS_MAIN(TestMarkdown)
#include "test_markdown.moc"
