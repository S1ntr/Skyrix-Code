#include <QtTest>

#include "core/ModelNames.h"

using namespace skyrix;

class TestModelNames : public QObject {
    Q_OBJECT

private slots:
    void namesFromIds_data()
    {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QString>("name");
        QTest::newRow("claude dated") << "claude-opus-4-1-20250805" << "Claude Opus 4.1";
        QTest::newRow("claude whole") << "claude-sonnet-4" << "Claude Sonnet 4";
        QTest::newRow("claude old") << "claude-3-5-sonnet-20241022" << "Claude 3.5 Sonnet";
        QTest::newRow("claude 1m") << "claude-opus-5-5[1m]" << "Claude Opus 5.5";
        QTest::newRow("plan alias") << "sub:claude:opus" << "Claude Opus";
        QTest::newRow("gpt mini") << "gpt-4o-mini" << "GPT-4o mini";
        QTest::newRow("gpt dated") << "gpt-4o-2024-08-06" << "GPT-4o";
        QTest::newRow("gpt codex") << "gpt-5.1-codex" << "GPT-5.1 Codex";
        QTest::newRow("o series") << "o4-mini" << "o4-mini";
        QTest::newRow("gemini") << "gemini-2.5-pro" << "Gemini 2.5 Pro";
        QTest::newRow("deepseek") << "deepseek-chat" << "DeepSeek Chat";
        QTest::newRow("router") << "meta-llama/llama-3-1-8b-instruct" << "Llama 3.1 8B instruct";
        QTest::newRow("ollama tag") << "qwen3:30b" << "Qwen3 30B";
    }
    void namesFromIds()
    {
        QFETCH(QString, id);
        QFETCH(QString, name);
        QCOMPARE(modelNameFromId(id), name);
    }

    void vendorFromModel_data()
    {
        QTest::addColumn<QString>("provider");
        QTest::addColumn<QString>("model");
        QTest::addColumn<QString>("vendor");
        QTest::addColumn<QString>("logo");
        QTest::newRow("plan alias") << "claude-subscription" << "sub:claude:opus" << "anthropic"
                                    << "claude-color";
        QTest::newRow("plan served id") << "claude-subscription" << "claude-opus-5-5" << "anthropic"
                                        << "claude-color";
        QTest::newRow("router slug") << "openrouter" << "deepseek/deepseek-r1" << "deepseek"
                                     << "deepseek-color";
        QTest::newRow("router meta")
            << "openrouter" << "meta-llama/llama-3.3-70b" << "meta" << "meta";
        QTest::newRow("o series") << "openai" << "o3" << "openai" << "openai";
        QTest::newRow("gemma on ollama") << "ollama" << "gemma3:4b" << "google" << "gemini-color";
        QTest::newRow("unknown model, ollama") << "ollama" << "my-finetune" << "ollama" << "ollama";
        QTest::newRow("provider only")
            << "claude-subscription" << "" << "anthropic" << "claude-color";
        QTest::newRow("lm studio") << "lmstudio" << "my-local-model" << "lmstudio" << "lmstudio";
        QTest::newRow("mistral") << "mistral" << "devstral-small" << "mistral" << "mistral-color";
    }
    void vendorFromModel()
    {
        QFETCH(QString, provider);
        QFETCH(QString, model);
        QFETCH(QString, vendor);
        QFETCH(QString, logo);
        const ModelVendor v = modelVendor(provider, model);
        QCOMPARE(v.id, vendor);
        QCOMPARE(v.logo, logo);
        QVERIFY(!v.name.isEmpty());
        QVERIFY(!v.monogram.isEmpty());
    }

    void unknownProviderGetsAMonogram()
    {
        const ModelVendor v = modelVendor(QStringLiteral("My Proxy"), QStringLiteral("x1"));
        QCOMPARE(v.name, QStringLiteral("My Proxy"));
        QCOMPARE(v.monogram, QStringLiteral("MP"));
        QVERIFY(modelVendor({}, {}).id.isEmpty());
    }

    void monograms()
    {
        QCOMPARE(monogramOf(QStringLiteral("OpenAI")), QStringLiteral("OA"));
        QCOMPARE(monogramOf(QStringLiteral("xAI")), QStringLiteral("xAI"));
        QCOMPARE(monogramOf(QStringLiteral("groq")), QStringLiteral("Gr"));
    }

    void usageNamesTellPlanFromApi()
    {
        const auto name = [](const char *id, const char *reported, bool plan) {
            return usageModelName(QString::fromLatin1(id), QString::fromLatin1(reported), plan);
        };
        // Every spelling of one model is one name; a plan's says Claude, the API's does not.
        QCOMPARE(name("claude-opus-5-6", "Opus 5.6", true), "Claude Opus 5.6");
        QCOMPARE(name("claude-opus-5-6", "", true), "Claude Opus 5.6");
        QCOMPARE(name("sub:claude:claude-opus-5-6", "Opus 5.6", true), "Claude Opus 5.6");
        QCOMPARE(name("claude-opus-5-5", "Claude Opus 5.5", false), "Opus 5.5");
        QCOMPARE(name("anthropic/claude-opus-5.5", "Anthropic: Claude Opus 5.5", false),
                 "Opus 5.5");
        QCOMPARE(name("sub:codex:gpt-6-luna", "GPT-6-Luna", true), "GPT-6 Luna");
        QCOMPARE(name("sub:antigravity:gemini-helium", "", true), "Gemini Helium");
        QCOMPARE(name("my-model", "My own", false), "My own");
    }
};

QTEST_GUILESS_MAIN(TestModelNames)
#include "test_modelnames.moc"
