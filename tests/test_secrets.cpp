#include <QtTest>

#include "platform/SecretStore.h"

using namespace skyrix;

class TestSecrets : public QObject {
    Q_OBJECT
private slots:
    void inMemory()
    {
        InMemorySecretStore s;
        QVERIFY(!s.read("a"));
        QVERIFY(s.write("a", "sk-1", nullptr));
        QCOMPARE(*s.read("a"), QStringLiteral("sk-1"));
        QVERIFY(s.remove("a"));
        QVERIFY(!s.read("a"));
    }
    void dpapiRoundTripAndEntropyBinding()
    {
#ifdef Q_OS_WIN
        const QByteArray plain = "sk-ant-api03-secret";
        const QByteArray c = protectSecret(plain, "provider/anthropic");
        QVERIFY(!c.isEmpty());
        QVERIFY(!c.contains(plain));
        QCOMPARE(unprotectSecret(c, "provider/anthropic"), plain);
        QVERIFY(unprotectSecret(c, "provider/openai").isEmpty()); // wrong entropy
#else
        QSKIP("DPAPI is Windows only");
#endif
    }
};

QTEST_APPLESS_MAIN(TestSecrets)
#include "test_secrets.moc"
