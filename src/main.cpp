#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>

#include "core/AppInfo.h"

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    app.setApplicationName(skyrix::AppInfo::name());
    app.setApplicationVersion(skyrix::AppInfo::version());
    app.setOrganizationName(QStringLiteral("Skyrix"));
    app.setWindowIcon(QIcon(QStringLiteral(":/qt/qml/Skyrix/assets/icon/icon-256.png")));

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(-1); }, Qt::QueuedConnection);
    engine.loadFromModule("Skyrix", "Main");

    return app.exec();
}
