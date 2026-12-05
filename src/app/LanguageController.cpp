#include "app/LanguageController.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QLibraryInfo>
#include <QLocale>
#include <QProcess>
#include <QTranslator>
#include <QWindow>

#include "core/SessionStore.h"

namespace skyrix {

LanguageController::LanguageController(QString dbConnection, QObject *parent)
    : QObject(parent), m_conn(std::move(dbConnection))
{
    const QString stored =
        SessionStore(m_conn).setting(QString::fromLatin1(kSettingKey), QStringLiteral("en"));
    m_language = isKnown(stored) ? stored : QStringLiteral("en");
}

LanguageController::~LanguageController()
{
    if (m_plurals)
        QCoreApplication::removeTranslator(m_plurals.get());
    if (m_app)
        QCoreApplication::removeTranslator(m_app.get());
    if (m_qt)
        QCoreApplication::removeTranslator(m_qt.get());
}

QVariantList LanguageController::languages()
{
    // Each in its own name: someone who cannot read the current one still finds theirs.
    return {QVariantMap{{"id", "en"}, {"label", "English"}},
            QVariantMap{{"id", "cs"}, {"label", QStringLiteral("Čeština")}}};
}

bool LanguageController::isKnown(const QString &id)
{
    for (const QVariant &v : languages())
        if (v.toMap().value("id").toString() == id)
            return true;
    return false;
}

void LanguageController::setLanguage(const QString &id)
{
    if (!isKnown(id) || id == m_language)
        return;
    m_language = id;
    SessionStore(m_conn).setSetting(QString::fromLatin1(kSettingKey), id);
    emit languageChanged();
}

QString LanguageController::install(const QString &id)
{
    const QString lang = id.isEmpty() ? m_language : id;
    m_active = QStringLiteral("en");
    // English plural forms ("1 line" / "%n lines") in every language: the base the others
    // fall back to.
    if (!m_plurals) {
        auto plurals = std::make_unique<QTranslator>();
        if (plurals->load(QStringLiteral(":/i18n/skyrix_en"))) {
            QCoreApplication::installTranslator(plurals.get());
            m_plurals = std::move(plurals);
        }
    }
    // Dates and month names follow the UI language, not the system's.
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    if (lang == QLatin1String("en") || !isKnown(lang))
        return m_active;
    auto own = std::make_unique<QTranslator>();
    if (!own->load(QStringLiteral(":/i18n/skyrix_") + lang))
        return m_active;
    QCoreApplication::installTranslator(own.get());
    m_app = std::move(own);
    // Qt's own texts (standard dialogs, context menus of text fields).
    auto qt = std::make_unique<QTranslator>();
    if (qt->load(QStringLiteral("qtbase_") + lang,
                 QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
        QCoreApplication::installTranslator(qt.get());
        m_qt = std::move(qt);
    }
    if (lang == QLatin1String("cs"))
        QLocale::setDefault(QLocale(QLocale::Czech, QLocale::Czechia));
    m_active = lang;
    return m_active;
}

void LanguageController::restart()
{
    const QStringList args = QCoreApplication::arguments().mid(1); // without the program
    if (!QProcess::startDetached(QCoreApplication::applicationFilePath(), args))
        return;
    // Closing the windows (not quit()) lets them save their state as on any close; the app
    // ends with its last window.
    for (QWindow *w : QGuiApplication::topLevelWindows())
        w->close();
    QCoreApplication::quit(); // in case no window was open
}

} // namespace skyrix
