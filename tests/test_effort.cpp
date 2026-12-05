#include <QSignalSpy>
#include <QtTest>

#include "providers/EffortRetry.h"

using namespace skyrix;

namespace {
// A call that either refuses the effort or answers "hi".
class Fake : public ProviderStream {
public:
    Fake(bool refuse, QObject *parent) : ProviderStream(parent), m_refuse(refuse)
    {
        QTimer::singleShot(0, this, [this] {
            AgentEvent e;
            if (m_refuse) {
                e.type = AgentEvent::Type::Error;
                e.text =
                    "Unsupported parameter: 'reasoning.effort' is not supported with this model.";
                emit event(e);
                emit finished(false, {}, {});
                return;
            }
            e.type = AgentEvent::Type::TextDelta;
            e.text = "hi";
            emit event(e);
            emit finished(true, {}, "end_turn");
        });
    }
    void cancel() override {}
    bool m_refuse;
};
} // namespace

class TestEffort : public QObject {
    Q_OBJECT
private slots:
    void refusedEffortIsRememberedAndRetried()
    {
        EffortMemory memory;
        QStringList saved;
        memory.save = [&](const QStringList &k) { saved = k; };
        QList<bool> calls;
        auto *s = new EffortRetryStream(
            [&](bool withEffort, QObject *p) -> ProviderStream * {
                calls << withEffort;
                return new Fake(withEffort, p);
            },
            "reasoning", [&] { memory.reject("openai/m"); }, this);
        QSignalSpy events(s, &ProviderStream::event);
        QSignalSpy finished(s, &ProviderStream::finished);
        QVERIFY(finished.wait(2000));
        QCOMPARE(calls, QList<bool>({true, false}));
        QVERIFY(finished.first().at(0).toBool());
        QCOMPARE(events.size(), 1); // only the answer: the refusal never shows
        QVERIFY(memory.rejected("openai/m"));
        QCOMPARE(saved, QStringList({"openai/m"}));

        AgentEvent other;
        other.type = AgentEvent::Type::Error;
        other.text = "Rate limit reached";
        QVERIFY(!EffortRetryStream::refuses(other, "reasoning"));
    }
};

QTEST_GUILESS_MAIN(TestEffort)
#include "test_effort.moc"
