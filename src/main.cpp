#include <QCommandLineParser>
#include <QDir>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTimer>

#include "core/AppInfo.h"
#include "core/CommandRegistry.h"
#include "core/LayoutStateStore.h"
#include "ui/QmlSingletons.h"

namespace {

int g_warningCount = 0;
QtMessageHandler g_previousHandler = nullptr;

void countingHandler(QtMsgType type, const QMessageLogContext &ctx, const QString &msg)
{
    // Offscreen platform on Windows has no font dir; environment noise, not a UI defect.
    const bool envNoise = msg.startsWith(QLatin1String("QFontDatabase: Cannot find font directory"));
    if (!envNoise && (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg))
        ++g_warningCount;
    if (g_previousHandler)
        g_previousHandler(type, ctx, msg);
}

void registerDefaultCommands(skyrix::CommandRegistry &r)
{
    const QList<skyrix::Command> commands = {
        {"view.toggleLeftSidebar", "Toggle Sidebar", "View", "Ctrl+B"},
        {"view.toggleRightPanel", "Toggle Right Panel", "View", "Ctrl+Alt+B"},
        {"view.browser", "Show Browser", "View", ""},
        {"view.terminal", "Show Terminal", "View", ""},
        {"view.files", "Show Files", "View", ""},
        {"view.session", "Show Session", "View", ""},
        {"theme.dark", "Dark", "Theme", ""},
        {"theme.light", "Light", "Theme", ""},
        {"theme.highContrast", "High Contrast", "Theme", ""},
        {"app.newSession", "New Session", "Session", "Ctrl+N"},
        {"app.settings", "Open Settings", "Preferences", "Ctrl+,"},
        {"help.about", "About Skyrix Code", "Help", ""},
    };
    for (const auto &c : commands)
        r.add(c);
}

} // namespace

int main(int argc, char *argv[])
{
    // Own design on every OS: the Basic style allows full customization of templates.
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    QGuiApplication app(argc, argv);
    app.setApplicationName(skyrix::AppInfo::name());
    app.setApplicationVersion(skyrix::AppInfo::version());
    app.setOrganizationName(QStringLiteral("Skyrix"));
    app.setWindowIcon(QIcon(QStringLiteral(":/qt/qml/Skyrix/assets/icon/icon-256.png")));

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption screenshotOpt("screenshot", "Dev: save window PNG and quit.", "path");
    QCommandLineOption sizeOpt("size", "Dev: window size WxH.", "WxH");
    QCommandLineOption themeOpt("theme", "Dev: dark|light|highContrast.", "mode");
    QCommandLineOption selftestOpt("selftest", "Load UI, quit; exit 1 on any QML warning.");
    QCommandLineOption settingsOpt("settings-file", "Dev: layout state INI path.", "path");
    parser.addOptions({screenshotOpt, sizeOpt, themeOpt, selftestOpt, settingsOpt});
    parser.process(app);

    const bool devRun = parser.isSet(screenshotOpt) || parser.isSet(selftestOpt);
    if (parser.isSet(selftestOpt))
        g_previousHandler = qInstallMessageHandler(countingHandler);

    QString settingsFile = parser.value(settingsOpt);
    if (settingsFile.isEmpty()) {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
        QDir().mkpath(dir);
        settingsFile = dir + QStringLiteral("/layout.ini");
    }

    skyrix::CommandRegistry commands;
    registerDefaultCommands(commands);
    skyrix::LayoutStateStore layoutState(settingsFile);
    skyrix::qml::CommandsSingleton::instance = &commands;
    skyrix::qml::LayoutStateSingleton::instance = &layoutState;

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(-1); }, Qt::QueuedConnection);
    if (parser.isSet(themeOpt))
        engine.setInitialProperties({{"startupTheme", parser.value(themeOpt)}});
    engine.loadFromModule("Skyrix", "Main");
    if (engine.rootObjects().isEmpty())
        return -1;

    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    if (window && parser.isSet(sizeOpt)) {
        const QStringList wh = parser.value(sizeOpt).split(QLatin1Char('x'));
        if (wh.size() == 2)
            window->resize(wh[0].toInt(), wh[1].toInt());
    }

    if (devRun && window) {
        const QString shotPath = parser.value(screenshotOpt);
        QTimer::singleShot(800, &app, [window, shotPath] {
            if (!shotPath.isEmpty())
                window->grabWindow().save(shotPath);
            QCoreApplication::exit(g_warningCount > 0 ? 1 : 0);
        });
    }

    const int rc = app.exec();
    if (parser.isSet(selftestOpt) && g_warningCount > 0) {
        fprintf(stderr, "selftest: %d warning(s)\n", g_warningCount);
        return 1;
    }
    return rc;
}
