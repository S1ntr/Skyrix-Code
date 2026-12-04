#include <QtTest>

#include "core/AppInfo.h"

class TestAppInfo : public QObject {
    Q_OBJECT
private slots:
    void name() { QCOMPARE(skyrix::AppInfo::name(), QStringLiteral("Skyrix Code")); }
    void version() { QVERIFY(!skyrix::AppInfo::version().isEmpty()); }
};

QTEST_APPLESS_MAIN(TestAppInfo)
#include "test_appinfo.moc"
