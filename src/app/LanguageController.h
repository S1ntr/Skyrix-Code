#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>

#include <memory>

class QTranslator;

namespace skyrix {

// The language of the user interface. English is built in; other languages are Qt
// translation files (:/i18n/skyrix_<id>.qm) plus Qt's own (qtbase_<id>). The choice is
// stored in the settings and loaded before the services and QML start, so every text,
// C++ and QML, comes out in one language; a change applies after a restart.
class LanguageController : public QObject {
    Q_OBJECT
    // [{id, label}]: each language in its own name ("English", "Čeština").
    Q_PROPERTY(QVariantList languages READ languages CONSTANT)
    // The chosen language (stored), and the one this run uses.
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY languageChanged)
    Q_PROPERTY(QString active READ active CONSTANT)
    Q_PROPERTY(bool restartNeeded READ restartNeeded NOTIFY languageChanged)

public:
    static constexpr const char *kSettingKey = "ui.language";

    explicit LanguageController(QString dbConnection, QObject *parent = nullptr);
    ~LanguageController() override;

    static QVariantList languages();
    static bool isKnown(const QString &id);

    QString language() const { return m_language; }
    void setLanguage(const QString &id);
    QString active() const { return m_active; }
    bool restartNeeded() const { return m_language != m_active; }

    // Installs the translations of `id` (or the stored choice when empty) in the application;
    // English needs none. Returns the language in use (English when a file is missing).
    QString install(const QString &id = {});
    // Starts the app again with the same arguments and quits this one.
    Q_INVOKABLE void restart();

signals:
    void languageChanged();

private:
    QString m_conn;
    QString m_language = QStringLiteral("en");
    QString m_active = QStringLiteral("en");
    std::unique_ptr<QTranslator> m_plurals; // English plural forms
    std::unique_ptr<QTranslator> m_app;
    std::unique_ptr<QTranslator> m_qt;
};

} // namespace skyrix
