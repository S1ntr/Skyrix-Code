#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "app/LanguageController.h"
#include "core/Database.h"
#include "core/SessionStore.h"
#include "core/Tr.h"

using namespace skyrix;

class TestLanguage : public QObject {
    Q_OBJECT

private slots:
    void englishByDefaultAndRemembered()
    {
        QTemporaryDir dir;
        Database db(dir.filePath("l.db"), "lang");
        {
            LanguageController c(db.connectionName());
            QCOMPARE(c.language(), QStringLiteral("en"));
            QVERIFY(!c.restartNeeded());
            QSignalSpy changed(&c, &LanguageController::languageChanged);
            c.setLanguage("de"); // not offered
            c.setLanguage("en"); // already
            QCOMPARE(changed.size(), 0);
            c.setLanguage("cs");
            QCOMPARE(changed.size(), 1);
            QVERIFY(c.restartNeeded()); // this run still speaks English
        }
        LanguageController again(db.connectionName());
        QCOMPARE(again.language(), QStringLiteral("cs"));
        // A stored value that is not offered falls back to English.
        SessionStore(db.connectionName()).setSetting(LanguageController::kSettingKey, "xx");
        QCOMPARE(LanguageController(db.connectionName()).language(), QStringLiteral("en"));
    }

    void languagesInTheirOwnNames()
    {
        const QVariantList all = LanguageController::languages();
        QCOMPARE(all.size(), 2);
        QCOMPARE(all[0].toMap()["id"].toString(), QStringLiteral("en"));
        QCOMPARE(all[1].toMap()["label"].toString(), QStringLiteral("Čeština"));
    }

    void czechAndEnglishPlurals()
    {
        QTemporaryDir dir;
        Database db(dir.filePath("m.db"), "lang-install");
        {
            LanguageController c(db.connectionName());
            // English: the plural forms come from the English catalogue.
            QCOMPARE(c.install("en"), QStringLiteral("en"));
            QCOMPARE(QCoreApplication::translate("QObject", "%n lines", "", 1),
                     QStringLiteral("1 line"));
            QCOMPARE(QCoreApplication::translate("QObject", "%n lines", "", 7),
                     QStringLiteral("7 lines"));
        }
        LanguageController c(db.connectionName());
        QCOMPARE(c.install("cs"), QStringLiteral("cs"));
        QCOMPARE(c.active(), QStringLiteral("cs"));
        QCOMPARE(QCoreApplication::translate("SettingsDialog", "Language"),
                 QStringLiteral("Jazyk"));
        // Czech has three forms: 1, 2–4, 5 and more.
        QCOMPARE(QCoreApplication::translate("QObject", "%n lines", "", 1),
                 QStringLiteral("1 řádek"));
        QCOMPARE(QCoreApplication::translate("QObject", "%n lines", "", 3),
                 QStringLiteral("3 řádky"));
        QCOMPARE(QCoreApplication::translate("QObject", "%n lines", "", 12),
                 QStringLiteral("12 řádků"));
        // Text for the model stays English (left untranslated on purpose).
        QCOMPARE(QCoreApplication::translate("skyrix::SessionManager",
                                             "The user did not approve the plan yet. Ask what "
                                             "to change."),
                 QStringLiteral("The user did not approve the plan yet. Ask what to change."));
    }

    void trInTakesTheFirstContextThatHasIt()
    {
        // lupdate files a free function's text under "skyrix", a method's under its class.
        struct Catalogue : QTranslator {
            QString translate(const char *context, const char *source, const char *,
                              int) const override
            {
                if (qstrcmp(context, "skyrix") == 0 && qstrcmp(source, "Called") == 0)
                    return QStringLiteral("Zavoláno");
                if (qstrcmp(context, "skyrix::FileOps") == 0 && qstrcmp(source, "Gone") == 0)
                    return QStringLiteral("Pryč");
                return {};
            }
        } catalogue;
        QCoreApplication::installTranslator(&catalogue);
        QCOMPARE(trIn({"skyrix::FileOps", "skyrix"}, "Called"), QStringLiteral("Zavoláno"));
        QCOMPARE(trIn({"skyrix::FileOps", "skyrix"}, "Gone"), QStringLiteral("Pryč"));
        QCOMPARE(trIn({"skyrix"}, "Gone"), QStringLiteral("Gone")); // not in that context
        QCOMPARE(trIn({"skyrix"}, "Čas"), QStringLiteral("Čas"));   // UTF-8 sources survive
        QCoreApplication::removeTranslator(&catalogue);
    }
};

QTEST_MAIN(TestLanguage)
#include "test_language.moc"
