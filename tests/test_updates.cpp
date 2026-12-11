#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "core/Updates.h"

using namespace skyrix;

class TestUpdates : public QObject {
    Q_OBJECT
private slots:
    void ordersVersions()
    {
        QVERIFY(updates::compare("0.2.0", "v0.10.0") < 0);
        QVERIFY(updates::compare("0.3.0-beta.1", "0.3.0") < 0); // a beta before its release
        QVERIFY(updates::compare("0.3.0-beta.2", "0.3.0-beta.10") < 0);
        QVERIFY(updates::compare("0.3.0-beta.9", "0.3.0-rc.1") < 0);
        QVERIFY(updates::compare("0.3.0-beta.1", "0.2.9") > 0);
        QCOMPARE(updates::compare("v1.2.3", "1.2.3"), 0);
        QVERIFY(updates::compare("0.1.6.1", "0.1.6") > 0); // a patch of a release
        QVERIFY(updates::compare("0.1.6.2", "0.1.6.10") < 0);
        QVERIFY(updates::compare("0.1.6.1", "0.1.7") < 0);
        QCOMPARE(updates::compare("0.1.6.0", "0.1.6"), 0);
    }

    void picksByChannel()
    {
        auto asset = [](const char *name, const char *url) {
            return QJsonArray{
                QJsonObject{{"name", name}, {"browser_download_url", url}, {"size", 10}}};
        };
        const QByteArray json =
            QJsonDocument(
                QJsonArray{
                    QJsonObject{{"tag_name", "v0.3.0-beta.1"},
                                {"name", "Beta"},
                                {"body", "New"},
                                {"prerelease", true},
                                {"published_at", "2027-01-10T10:00:00Z"},
                                {"assets", asset("SkyrixCode-0.3.0-beta.1-setup.exe",
                                                 "https://x/setup.exe")}},
                    QJsonObject{{"tag_name", "v0.2.0"},
                                {"name", ""},
                                {"body", "Fixes"},
                                {"prerelease", false},
                                {"published_at", "2027-01-01T10:00:00Z"},
                                {"assets", asset("SkyrixCode-0.2.0.dmg", "https://x/a.dmg")}},
                    QJsonObject{{"tag_name", "v0.4.0"}, {"draft", true}}})
                .toJson();
        const QList<Release> all = updates::parse(json);
        QCOMPARE(all.size(), 2); // the draft is left out
        QCOMPARE(all[0].version, QString("0.3.0-beta.1"));
        QCOMPARE(all[1].name, QString("v0.2.0"));
        QCOMPARE(updates::newest(all, "stable", "0.1.0")->version, QString("0.2.0"));
        QCOMPARE(updates::newest(all, "beta", "0.1.0")->version, QString("0.3.0-beta.1"));
        QVERIFY(!updates::newest(all, "stable", "0.2.0"));
        QCOMPARE(updates::assetFor(all[0], "windows").url, QString("https://x/setup.exe"));
        QCOMPARE(updates::assetFor(all[1], "macos").url, QString("https://x/a.dmg"));
        QVERIFY(updates::assetFor(all[1], "linux").url.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestUpdates)
#include "test_updates.moc"
