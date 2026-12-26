#include <QCommandLineParser>

#include <array>
#include <memory>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#ifdef SKYRIX_HAS_WEBENGINE
#include <QtWebEngineQuick/qtwebenginequickglobal.h>
#endif
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTimer>

#include "core/AppInfo.h"
#include "core/CommandRegistry.h"
#include "core/LayoutStateStore.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QNetworkAccessManager>
#include <QSaveFile>

#include "app/AccountsController.h"
#include "app/AttachmentsController.h"
#include "app/EditorController.h"
#include "app/FileTreeModel.h"
#include "app/LanguageController.h"
#include "app/MarkdownService.h"
#include "app/McpController.h"
#include "app/ModelReleaseFeed.h"
#include "app/PluginsController.h"
#include "app/ProjectDiffModel.h"
#include "app/ProvidersController.h"
#include "app/SessionManager.h"
#include "app/SettingsSearchController.h"
#include "app/SkillsController.h"
#include "app/StatsController.h"
#include "app/UsageSync.h"
#include "core/AppHome.h"
#include "core/Database.h"
#include "core/FileIndex.h"
#include "core/PanelLayout.h"
#include "core/SessionStore.h"
#include "core/SettingsIndex.h"
#include "core/SkillInstaller.h"
#include "core/Skills.h"
#include "lsp/LspHost.h"
#include "mcp/McpDemoServer.h"
#include "mcp/McpHost.h"
#include "mcp/McpOAuth.h"
#include "platform/SearchPath.h"
#include "platform/SecretStore.h"
#include "platform/WindowChrome.h"
#include "providers/ProviderRegistry.h"
#include "providers/acp/AcpProvider.h"
#include "providers/anthropic/AnthropicProvider.h"
#include "providers/claude_cli/ClaudeCliProvider.h"
#include "providers/codex_cli/CodexProvider.h"
#include "providers/google/Gemini.h"
#include "providers/openai/ChatCompletions.h"
#include "providers/openai/Responses.h"
#include "tools/WebTools.h"
#include "ui/DevInput.h"
#include "ui/QmlSingletons.h"

namespace {

int g_warningCount = 0;
QtMessageHandler g_previousHandler = nullptr;

void countingHandler(QtMsgType type, const QMessageLogContext &ctx, const QString &msg)
{
    // Offscreen platform on Windows has no font dir; environment noise, not a UI defect.
    const bool envNoise =
        msg.startsWith(QLatin1String("QFontDatabase: Cannot find font directory"));
    if (!envNoise && (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg))
        ++g_warningCount;
    if (g_previousHandler)
        g_previousHandler(type, ctx, msg);
}

void registerDefaultCommands(skyrix::CommandRegistry &r)
{
    const QList<skyrix::Command> commands = {
        {"view.toggleLeftSidebar", QT_TRANSLATE_NOOP("Commands", "Toggle sidebar"),
         QT_TRANSLATE_NOOP("Commands", "View"), "Ctrl+B"},
        {"view.toggleRightPanel", QT_TRANSLATE_NOOP("Commands", "Toggle side panel"),
         QT_TRANSLATE_NOOP("Commands", "View"), "Ctrl+Alt+B"},
        {"view.browser", QT_TRANSLATE_NOOP("Commands", "Show browser"),
         QT_TRANSLATE_NOOP("Commands", "View"), ""},
        {"view.terminal", QT_TRANSLATE_NOOP("Commands", "Show terminal"),
         QT_TRANSLATE_NOOP("Commands", "View"), ""},
        {"view.files", QT_TRANSLATE_NOOP("Commands", "Show files"),
         QT_TRANSLATE_NOOP("Commands", "View"), ""},
        {"view.editor", QT_TRANSLATE_NOOP("Commands", "Show editor"),
         QT_TRANSLATE_NOOP("Commands", "View"), ""},
        {"view.session", QT_TRANSLATE_NOOP("Commands", "Show session details"),
         QT_TRANSLATE_NOOP("Commands", "View"), ""},
        {"theme.dark", QT_TRANSLATE_NOOP("Commands", "Use dark mode"),
         QT_TRANSLATE_NOOP("Commands", "Theme"), ""},
        {"theme.light", QT_TRANSLATE_NOOP("Commands", "Use light mode"),
         QT_TRANSLATE_NOOP("Commands", "Theme"), ""},
        {"theme.classic", QT_TRANSLATE_NOOP("Commands", "Use Classic theme"),
         QT_TRANSLATE_NOOP("Commands", "Theme"), ""},
        {"theme.midnight", QT_TRANSLATE_NOOP("Commands", "Use Midnight theme"),
         QT_TRANSLATE_NOOP("Commands", "Theme"), ""},
        {"theme.ember", QT_TRANSLATE_NOOP("Commands", "Use Ember theme"),
         QT_TRANSLATE_NOOP("Commands", "Theme"), ""},
        {"theme.forest", QT_TRANSLATE_NOOP("Commands", "Use Forest theme"),
         QT_TRANSLATE_NOOP("Commands", "Theme"), ""},
        {"theme.aurora", QT_TRANSLATE_NOOP("Commands", "Use Aurora theme"),
         QT_TRANSLATE_NOOP("Commands", "Theme"), ""},
        {"theme.sakura", QT_TRANSLATE_NOOP("Commands", "Use Sakura theme"),
         QT_TRANSLATE_NOOP("Commands", "Theme"), ""},
        {"theme.brass", QT_TRANSLATE_NOOP("Commands", "Use Brass theme"),
         QT_TRANSLATE_NOOP("Commands", "Theme"), ""},
        {"theme.volt", QT_TRANSLATE_NOOP("Commands", "Use Volt theme"),
         QT_TRANSLATE_NOOP("Commands", "Theme"), ""},
        {"theme.highContrast", QT_TRANSLATE_NOOP("Commands", "Use high contrast theme"),
         QT_TRANSLATE_NOOP("Commands", "Theme"), ""},
        {"app.newSession", QT_TRANSLATE_NOOP("Commands", "New session"),
         QT_TRANSLATE_NOOP("Commands", "Session"), "Ctrl+N"},
        {"app.palette", QT_TRANSLATE_NOOP("Commands", "Command palette"),
         QT_TRANSLATE_NOOP("Commands", "View"), "Ctrl+K"},
        {"session.search", QT_TRANSLATE_NOOP("Commands", "Search sessions"),
         QT_TRANSLATE_NOOP("Commands", "Session"), "Ctrl+P"},
        {"voice.toggle", QT_TRANSLATE_NOOP("Commands", "Voice input"),
         QT_TRANSLATE_NOOP("Commands", "Session"), "Ctrl+M"},
        {"session.compact", QT_TRANSLATE_NOOP("Commands", "Compact conversation"),
         QT_TRANSLATE_NOOP("Commands", "Session"), ""},
        {"app.settings", QT_TRANSLATE_NOOP("Commands", "Open settings"),
         QT_TRANSLATE_NOOP("Commands", "Preferences"), "Ctrl+,"},
        {"app.statusBar", QT_TRANSLATE_NOOP("Commands", "Customize status bar"),
         QT_TRANSLATE_NOOP("Commands", "Preferences"), ""},
        {"help.about", QT_TRANSLATE_NOOP("Commands", "About Skyrix Code"),
         QT_TRANSLATE_NOOP("Commands", "Help"), ""},
    };
    for (auto c : commands) { // shown in the palette in the UI language
        c.title = QCoreApplication::translate("Commands", c.title.toUtf8().constData());
        c.category = QCoreApplication::translate("Commands", c.category.toUtf8().constData());
        r.add(c);
    }
}

} // namespace

int main(int argc, char *argv[])
{
    // The demo/test MCP server (stdin/stdout): no GUI at all.
    if (argc > 1 && qstrcmp(argv[1], "--mcp-demo-server") == 0)
        return skyrix::runDemoMcpServer();
    // Folders on PATH the OS will not enter (an untrusted junction) make agent CLIs fail when
    // they look for a program (OpenCode: "lstat …\pwsh.exe"): every program Skyrix starts
    // gets PATH without them.
    for (const QString &dir : skyrix::cleanProcessSearchPath())
        qInfo("Left out of PATH (the system does not allow entering it): %s", qPrintable(dir));
    // Own design on every OS: the Basic style allows full customization of templates.
    QQuickStyle::setStyle(QStringLiteral("Basic"));

#ifdef SKYRIX_HAS_WEBENGINE
    QtWebEngineQuick::initialize(); // before the application object
#endif
    QGuiApplication app(argc, argv);
    app.setApplicationName(skyrix::AppInfo::name());
    app.setApplicationVersion(skyrix::AppInfo::version());
    app.setOrganizationName(QStringLiteral("Skyrix"));
    app.setWindowIcon(QIcon(QStringLiteral(":/qt/qml/Skyrix/assets/icon/icon-256.png")));

    // Bundled UI + code fonts (OFL, third_party/fonts) so the design is identical on every OS.
    const QStringList fonts = {"IBMPlexSans-Regular.ttf",  "IBMPlexSans-Medium.ttf",
                               "IBMPlexSans-SemiBold.ttf", "IBMPlexSans-Bold.ttf",
                               "IBMPlexSans-Italic.ttf",   "JetBrainsMono-Regular.ttf",
                               "JetBrainsMono-Medium.ttf", "JetBrainsMono-SemiBold.ttf"};
    for (const QString &f : fonts)
        QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/") + f);
    QFont uiFont(QStringLiteral("IBM Plex Sans"));
    uiFont.setPixelSize(13);
    uiFont.setHintingPreference(QFont::PreferNoHinting);
    QGuiApplication::setFont(uiFont);

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption screenshotOpt("screenshot", "Dev: save window PNG and quit.", "path");
    QCommandLineOption sizeOpt("size", "Dev: window size WxH.", "WxH");
    QCommandLineOption delayOpt("shot-delay", "Dev: ms before the screenshot (default 800).", "ms");
    QCommandLineOption themeOpt("theme", "Dev: dark|light|highContrast.", "mode");
    QCommandLineOption langOpt("lang", "Dev: UI language for this run (en|cs).", "id");
    QCommandLineOption selftestOpt("selftest", "Load UI, quit; exit 1 on any QML warning.");
    QCommandLineOption settingsOpt("settings-file", "Dev: layout state INI path.", "path");
    QCommandLineOption demoUsageOpt(
        "demo-usage", "Dev: fill a fresh database next to --settings-file with sample usage.");
    QCommandLineOption openOpt(
        "open", "Dev: open at start (palette|about|settings|statusbar|session:<id>).", "overlay");
    QCommandLineOption inputOpt(
        "input",
        "Dev: real input events before the screenshot, e.g. "
        "\"click 900,120; rclick 900,160; move 10,10; type abc; key Ctrl+A; wait 300\".",
        "script");
    QCommandLineOption devProvidersOpt(
        "dev-providers",
        "Dev: a screenshot or selftest run loads the saved model providers too (a local model).");
    parser.addOptions({inputOpt, screenshotOpt, sizeOpt, delayOpt, themeOpt, selftestOpt,
                       settingsOpt, openOpt, demoUsageOpt, langOpt, devProvidersOpt});
    parser.process(app);

    const bool devRun = parser.isSet(screenshotOpt) || parser.isSet(selftestOpt);
    if (parser.isSet(selftestOpt))
        g_previousHandler = qInstallMessageHandler(countingHandler);

    QString settingsFile = parser.value(settingsOpt);
    if (settingsFile.isEmpty()) {
        // Everything of the user's lives in ~/.skyrix-code; older versions kept it in the OS
        // app-config folder and move over once.
        QString why;
        const QString dir = skyrix::migrateAppHome(
            QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation),
            skyrix::appHomeDir(), &why);
        if (!why.isEmpty())
            qWarning("Settings stay in %s for now: %s", qPrintable(dir), qPrintable(why));
        QDir().mkpath(dir);
        settingsFile = dir + QStringLiteral("/layout.ini");
    }

    skyrix::CommandRegistry commands;
    skyrix::LayoutStateStore layoutState(settingsFile);
    skyrix::qml::CommandsSingleton::instance = &commands;
    skyrix::qml::LayoutStateSingleton::instance = &layoutState;
    skyrix::PanelLayout panels;
    skyrix::qml::PanelsSingleton::instance = &panels;
    skyrix::WindowChrome windowChrome;

    // App data lives next to the layout settings (dev runs keep their own copy).
    const QString dataDir = QFileInfo(settingsFile).absolutePath();
    const QString dbPath = dataDir + (parser.isSet(demoUsageOpt) ? QStringLiteral("/demo.db")
                                                                 : QStringLiteral("/skyrix.db"));
    if (parser.isSet(demoUsageOpt))
        QFile::remove(dbPath);
    skyrix::Database database(dbPath);
    // The UI language first: every service's texts come out in it (a change needs a restart).
    skyrix::LanguageController language(database.connectionName());
    language.install(parser.value(langOpt));
    skyrix::qml::LanguageSingleton::instance = &language;
    // The user's own key sequences live in ~/.skyrix-code/layout.ini (shortcut.<id>).
    commands.setStorage(
        [&layoutState](const QString &id) {
            const QVariant v = layoutState.globalValue(QStringLiteral("shortcut.") + id);
            return v.isValid() && v.toString() != QLatin1String("@default") ? v : QVariant();
        },
        [&layoutState](const QString &id, const QVariant &seq) {
            layoutState.setGlobalValue(QStringLiteral("shortcut.") + id,
                                       seq.isNull() ? QStringLiteral("@default") : seq.toString());
        });
    registerDefaultCommands(commands);
    QNetworkAccessManager nam;
    auto secrets = skyrix::createPlatformSecretStore();
    // The user's own providers join the catalogue before the registry is built.
    skyrix::setCustomProviders(
        QJsonDocument::fromJson(skyrix::SessionStore(database.connectionName())
                                    .setting(QStringLiteral("providers.custom"), "[]")
                                    .toUtf8())
            .array());
    skyrix::ProviderRegistry registry;
    // Models whose API refused a reasoning setting (learned, kept between runs).
    auto effortMemory = std::make_shared<skyrix::EffortMemory>();
    {
        skyrix::SessionStore store(database.connectionName());
        effortMemory->load(store.setting(QStringLiteral("effort.rejected"))
                               .split(QLatin1Char(' '), Qt::SkipEmptyParts));
        const QString conn = database.connectionName();
        effortMemory->save = [conn](const QStringList &keys) {
            skyrix::SessionStore(conn).setSetting(QStringLiteral("effort.rejected"),
                                                  keys.join(QLatin1Char(' ')));
        };
    }
    registry.add(std::make_unique<skyrix::anthropic::Provider>(&nam));
    {
        auto gemini = std::make_unique<skyrix::gemini::Provider>(&nam);
        gemini->setEffortMemory(effortMemory);
        registry.add(std::move(gemini));
    }
    // OpenAI itself speaks the Responses API; the rest of the OpenAI-compatible family Chat
    // Completions. Registered first: the registry keeps the first provider of an id.
    if (const skyrix::ProviderSpec *openAi = skyrix::findProviderSpec(QStringLiteral("openai"))) {
        auto openai = std::make_unique<skyrix::openai::ResponsesProvider>(&nam, *openAi);
        openai->setEffortMemory(effortMemory);
        registry.add(std::move(openai));
    }
    for (const skyrix::ProviderSpec &spec : skyrix::providerSpecs()) {
        if (registry.provider(spec.id))
            continue;
        if (skyrix::isCustomProvider(spec.id))
            registry.add(skyrix::makeCustomProvider(&nam, spec));
        else if (!spec.chatPath.isEmpty())
            registry.add(std::make_unique<skyrix::openai::CompatProvider>(&nam, spec));
    }
    // Accounts exist before any provider asks for one (Claude plan runs as the active account).
    skyrix::AccountsController accounts(database.connectionName(), dataDir);
    accounts.setInfoEnabled(!devRun);
    accounts.setLimitsSource(&nam, secrets.get());
    skyrix::SessionStore cliSessions(database.connectionName());
    // Which Claude models are out: a model released today shows up before the CLI knows it.
    skyrix::ModelReleaseFeed modelReleases(
        &nam, QDir(dataDir).filePath(QStringLiteral("model-releases.json")));
    if (devRun)
        modelReleases.loadCache(); // never the network in screenshot and selftest runs
    else
        modelReleases.start();
    {
        auto claudePlan = std::make_unique<skyrix::claudecli::Provider>();
        claudePlan->setReleaseSource([&modelReleases] { return modelReleases.claudeModels(); });
        claudePlan->setAccountSource([&accounts] {
            skyrix::claudecli::AccountRef ref;
            if (const auto a = accounts.activeAccount(QStringLiteral("claude"))) {
                ref.id = a->id;
                ref.executable = accounts.executable(QStringLiteral("claude"));
                ref.env = accounts.environmentFor(*a);
                ref.signedIn = a->signedIn;
                ref.plan = a->plan;
                ref.models = a->models;
            }
            return ref;
        });
        claudePlan->setSessionMap(
            [&cliSessions](const QString &key) {
                return cliSessions.setting(QStringLiteral("cli.session.") + key);
            },
            [&cliSessions](const QString &key, const QString &value) {
                cliSessions.setSetting(QStringLiteral("cli.session.") + key, value);
            });
        claudePlan->setLimitSink([&accounts](const skyrix::claudecli::LimitReport &r) {
            accounts.reportUsage(r.accountId, r.fiveHour, r.weekly, r.fiveHourResets,
                                 r.weeklyResets);
        });
        claudePlan->setTurnsDisabled(parser.isSet(demoUsageOpt));
        registry.add(std::move(claudePlan));
    }
    {
        // ChatGPT (Codex) plans: turns over the official `codex app-server`, as the active account.
        auto codexPlan = std::make_unique<skyrix::codexcli::Provider>();
        codexPlan->setAccountSource([&accounts] {
            skyrix::codexcli::AccountRef ref;
            if (const auto a = accounts.activeAccount(QStringLiteral("codex"))) {
                ref.id = a->id;
                ref.executable = accounts.executable(QStringLiteral("codex"));
                ref.env = accounts.environmentFor(*a);
                ref.signedIn = a->signedIn;
                ref.plan = a->plan;
                ref.models = a->models;
            }
            return ref;
        });
        codexPlan->setSessionMap(
            [&cliSessions](const QString &key) {
                return cliSessions.setting(QStringLiteral("cli.session.") + key);
            },
            [&cliSessions](const QString &key, const QString &value) {
                cliSessions.setSetting(QStringLiteral("cli.session.") + key, value);
            });
        codexPlan->setLimitSink([&accounts](const skyrix::codexcli::LimitReport &r) {
            accounts.reportUsage(r.accountId, r.fiveHour, r.weekly, r.fiveHourResets,
                                 r.weeklyResets);
        });
        codexPlan->setTurnsDisabled(parser.isSet(demoUsageOpt));
        registry.add(std::move(codexPlan));
    }
    // Gemini, OpenCode and Antigravity: turns through their own CLI in ACP mode, as the active
    // account.
    for (const skyrix::acp::AgentSpec &spec :
         {skyrix::acp::AgentSpec::gemini(), skyrix::acp::AgentSpec::opencode(),
          skyrix::acp::AgentSpec::antigravity()}) {
        auto agent = std::make_unique<skyrix::acp::Provider>(spec);
        const QString service = spec.service;
        agent->setAccountSource([&accounts, service] {
            skyrix::acp::AccountRef ref;
            if (const auto a = accounts.activeAccount(service)) {
                ref.id = a->id;
                ref.executable = accounts.executable(service);
                ref.env = accounts.environmentFor(*a);
                ref.signedIn = a->signedIn;
                ref.plan = a->plan;
                ref.models = a->models;
                ref.configDir = a->configDir;
            }
            return ref;
        });
        agent->setSessionMap(
            [&cliSessions](const QString &key) {
                return cliSessions.setting(QStringLiteral("cli.session.") + key);
            },
            [&cliSessions](const QString &key, const QString &value) {
                cliSessions.setSetting(QStringLiteral("cli.session.") + key, value);
            });
        agent->setTurnsDisabled(parser.isSet(demoUsageOpt));
        registry.add(std::move(agent));
    }
    skyrix::ProvidersController providers(&nam, secrets.get(), database.connectionName(),
                                          &registry);
    skyrix::StatsController stats(database.connectionName());
    // Usage shows names as the model sources report them (ids only as the last resort).
    stats.setModelNames([&registry](const QString &provider, const QString &model) {
        if (const skyrix::IProvider *p = registry.provider(provider))
            for (const skyrix::ModelInfo &m : p->models())
                if (m.id == model && !m.displayName.isEmpty())
                    return m.displayName;
        for (const skyrix::ModelInfo &m : registry.allModels())
            if (m.id == model && !m.displayName.isEmpty())
                return m.displayName;
        return QString();
    });
    stats.setProviderNames([&registry](const QString &provider) {
        const skyrix::IProvider *p = registry.provider(provider);
        return p ? p->displayName() : QString();
    });
    if (parser.isSet(demoUsageOpt))
        stats.seedDemo();
    // What the official CLIs wrote down of their model calls completes the usage records.
    skyrix::UsageSync usageSync(dbPath, dataDir);
    QObject::connect(&usageSync, &skyrix::UsageSync::imported, &stats,
                     &skyrix::StatsController::refresh);
    if (!devRun)
        usageSync.start();
    if (!devRun || parser.isSet(devProvidersOpt))
        providers.load(); // network refresh only for real runs
    if (!devRun)
        providers.startAutoRefresh();
    skyrix::qml::ProvidersSingleton::instance = &providers;
    skyrix::qml::StatsSingleton::instance = &stats;
    skyrix::VoiceController voice(&layoutState);
    skyrix::qml::VoiceSingleton::instance = &voice;
    skyrix::UpdatesController updatesCtl(&nam, &layoutState);
    skyrix::qml::UpdatesSingleton::instance = &updatesCtl;
    skyrix::GitHubAccount gitHub(&nam, secrets.get());
    gitHub.setOpenUrl([](const QString &url) { QDesktopServices::openUrl(QUrl(url)); });
    gitHub.setCopyText([](const QString &text) { QGuiApplication::clipboard()->setText(text); });
    skyrix::qml::GitHubSingleton::instance = &gitHub;
    // The installer replaces the files: Skyrix makes way for it.
    QObject::connect(&updatesCtl, &skyrix::UpdatesController::quitForInstall, &app,
                     &QCoreApplication::quit, Qt::QueuedConnection);
    if (!devRun)
        updatesCtl.startAutoChecks();
    // Turns a crash (or closing the app) cut off come back as far as they got. Another
    // running instance may be writing its own: then they wait for the next start.
    QLockFile instanceLock(dataDir + QStringLiteral("/skyrix.lock"));
    instanceLock.setStaleLockTime(0); // stale only when its process is gone
    if (instanceLock.tryLock(0))
        skyrix::SessionStore(database.connectionName()).recoverTurns();
    skyrix::SessionManager sessions(database.connectionName(), &registry, &stats);
    if (parser.isSet(demoUsageOpt))
        sessions.seedDemo();
    sessions.ensureModel();
    QObject::connect(&providers, &skyrix::ProvidersController::changed, &sessions,
                     &skyrix::SessionManager::ensureModel);
    QObject::connect(&providers, &skyrix::ProvidersController::changed, &sessions,
                     &skyrix::SessionManager::contextChanged); // context windows come from the API
    QObject::connect(&sessions, &skyrix::SessionManager::localModelLoaded, &providers,
                     &skyrix::ProvidersController::refresh);
    if (auto *search = dynamic_cast<skyrix::WebSearchTool *>(sessions.tools()->find("web_search")))
        search->setEndpointSource([&providers] { return providers.searchEndpoints(); });
    skyrix::qml::SessionsSingleton::instance = &sessions;
    // Agent Skills: built-ins next to the executable, the user's in ~/.skyrix-code/skills
    // (dev runs keep their own folder next to the settings).
    // (Not "skills": in a dev build that is the built-ins' folder next to the executable.)
    const QString userSkills = devRun ? dataDir + QStringLiteral("/dev-user/skills")
                                      : skyrix::SkillCatalog::defaultUserDir();
    // Plugins next to the skills (~/.skyrix-code/plugins); their parts join the user's own.
    skyrix::setPluginsDir(QFileInfo(userSkills).absolutePath() + QStringLiteral("/plugins"));
    if (parser.isSet(demoUsageOpt))
        skyrix::PluginsController::seedDemo(skyrix::pluginsDir());
    skyrix::SkillCatalog skillCatalog(userSkills, QCoreApplication::applicationDirPath() +
                                                      QStringLiteral("/skills"));
    skyrix::SkillInstaller skillInstaller(&nam, userSkills);
    if (parser.isSet(demoUsageOpt))
        skyrix::SkillsController::seedDemo(userSkills);
    skyrix::SkillsController skills(&skillCatalog, &skillInstaller,
                                    QFileInfo(userSkills).absolutePath() +
                                        QStringLiteral("/skills.json"));
    sessions.setSkills(&skillCatalog);
    // MCP servers: the user's (~/.skyrix-code/mcp.json) and each project's .mcp.json.
    // Demo runs get a server of their own (this executable) and one that needs approval.
    QString mcpUser = devRun ? dataDir + QStringLiteral("/dev-user/mcp.json")
                             : QFileInfo(userSkills).absolutePath() + QStringLiteral("/mcp.json");
    skyrix::SessionStore mcpSettings(database.connectionName());
    skyrix::McpHost mcpHost(
        &nam, QString(), [&mcpSettings](const QString &key) { return mcpSettings.setting(key); },
        [&mcpSettings](const QString &key, const QString &value) {
            mcpSettings.setSetting(key, value);
        });
    if (parser.isSet(demoUsageOpt)) {
        mcpUser = dataDir + QStringLiteral("/demo-mcp/mcp.json");
        const QString self = QCoreApplication::applicationFilePath();
        auto write = [](const QString &path, const QJsonObject &servers) {
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile f(path);
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                f.write(QJsonDocument(QJsonObject{{"mcpServers", servers}}).toJson());
        };
        write(mcpUser,
              {{"skyrix-demo",
                QJsonObject{{"command", self}, {"args", QJsonArray{"--mcp-demo-server"}}}},
               {"docs", QJsonObject{{"type", "http"}, {"url", "http://127.0.0.1:9/mcp"}}},
               {"tracker", QJsonObject{{"type", "http"},
                                       {"url", QStringLiteral("http://127.0.0.1:%1/mcp")
                                                   .arg(skyrix::startDemoAuthServer(&app))}}}});
        const QString project = dataDir + QStringLiteral("/demo-mcp/project.json");
        write(project,
              {{"github",
                QJsonObject{{"command", "npx"},
                            {"args", QJsonArray{"-y", "@modelcontextprotocol/server-github"}}}}});
        mcpHost.setDemoProjectConfig(project);
    }
    mcpHost.setUserConfigPath(mcpUser);
    mcpHost.setImageDir(dataDir + QStringLiteral("/attachments")); // pictures tools return
    sessions.browser()->setImageDir(dataDir + QStringLiteral("/attachments")); // screenshots
    // Remote servers that ask for a sign-in: tokens in the secret store, refreshed as needed.
    skyrix::McpOAuth mcpOAuth(&nam, secrets.get());
    mcpHost.setOAuth(&mcpOAuth);
    skyrix::McpController mcp(&mcpHost, [&sessions] { return sessions.currentProjectPath(); });
    QObject::connect(&sessions, &skyrix::SessionManager::currentChanged, &mcp,
                     &skyrix::McpController::refresh);
    skyrix::qml::McpSingleton::instance = &mcp;
    // Pictures and files attached in the composer (copies, next to the app data).
    skyrix::AttachmentsController attachments(dataDir + QStringLiteral("/attachments"));
    skyrix::qml::AttachmentsSingleton::instance = &attachments;
    sessions.setMcpHost(&mcpHost);
    // A plan's limit used up mid-turn: the next account of that plan takes over (Settings →
    // Advanced → Switch accounts by usage).
    sessions.setLimitFailover([&accounts](const QString &provider, const QString &account) {
        if (provider == QLatin1String("claude-subscription"))
            return accounts.failOver(QStringLiteral("claude"), account);
        if (provider == QLatin1String("codex-subscription"))
            return accounts.failOver(QStringLiteral("codex"), account);
        return QString();
    });
    // Another account of the plan is active: turns that stopped at the old one's limit go on
    // there (queued: a switch may come from inside a turn's own event).
    QObject::connect(
        &accounts, &skyrix::AccountsController::activeChanged, &sessions,
        [&accounts, &sessions](const QString &service) {
            if (const auto a = accounts.activeAccount(service); a && a->signedIn)
                sessions.accountSwitched(service + QStringLiteral("-subscription"),
                                         accounts.displayName(*a));
        },
        Qt::QueuedConnection);
    // Language servers per project (~/.skyrix-code/lsp.json adds more), started on demand.
    skyrix::LspHost lspHost(QFileInfo(userSkills).absolutePath() + QStringLiteral("/lsp.json"));
    sessions.setLspHost(&lspHost);
    // Codex gets Skyrix's skills as an extra skills root, Gemini in its own skills folder
    // (the account's home), both rebuilt for each turn.
    if (auto *codex = dynamic_cast<skyrix::codexcli::Provider *>(
            registry.provider(QStringLiteral("codex-subscription"))))
        codex->setSkillsSource([&skillCatalog, dataDir](const QString &workingDir) {
            const QString dir = dataDir + QStringLiteral("/codex-skills");
            return skillCatalog.syncInto(workingDir, dir) ? dir : QString();
        });
    if (auto *gemini = dynamic_cast<skyrix::acp::Provider *>(
            registry.provider(QStringLiteral("gemini-subscription"))))
        gemini->setSkillsSync(
            [&skillCatalog](const skyrix::acp::AccountRef &a, const QString &workingDir) {
                if (a.configDir.isEmpty())
                    return;
                skillCatalog.syncInto(workingDir, a.configDir + QStringLiteral("/.gemini/skills"));
                // Skyrix's skills only: every other one Gemini would find (its built-in ones, the
                // project's) goes into its own list of disabled skills.
                QStringList other = skyrix::SkillCatalog::namesIn(
                    {QFileInfo(a.executable).absolutePath() +
                         QStringLiteral("/node_modules/@google/gemini-cli/bundle/builtin"),
                     workingDir + QStringLiteral("/.gemini/skills"),
                     workingDir + QStringLiteral("/.agents/skills"),
                     workingDir + QStringLiteral("/.claude/skills")});
                for (const QString &own : skillCatalog.ownNames(workingDir))
                    other.removeAll(own);
                const QString path = a.configDir + QStringLiteral("/.gemini/settings.json");
                QFile f(path);
                QJsonObject settings;
                if (f.open(QIODevice::ReadOnly))
                    settings = QJsonDocument::fromJson(f.readAll()).object();
                f.close();
                QJsonObject skills = settings.value(QStringLiteral("skills")).toObject();
                skills.insert(QStringLiteral("disabled"), QJsonArray::fromStringList(other));
                settings.insert(QStringLiteral("skills"), skills);
                QDir().mkpath(QFileInfo(path).absolutePath());
                QSaveFile out(path);
                if (out.open(QIODevice::WriteOnly)) {
                    out.write(QJsonDocument(settings).toJson());
                    out.commit();
                }
            });
    // OpenCode runs with the account's own config folder: Skyrix's skills go there, and a
    // rule lets only those run (it also finds ~/.claude/skills, ~/.agents/skills and the
    // project's, which it has no switch for).
    if (auto *opencode = dynamic_cast<skyrix::acp::Provider *>(
            registry.provider(QStringLiteral("opencode-subscription"))))
        opencode->setSkillsSync(
            [&skillCatalog](const skyrix::acp::AccountRef &a, const QString &workingDir) {
                if (a.configDir.isEmpty())
                    return;
                const QString base = a.configDir + QStringLiteral("/config/opencode");
                skillCatalog.syncInto(workingDir, base + QStringLiteral("/skills"));
                QJsonArray rules{
                    QJsonObject{{"action", "skill"}, {"resource", "*"}, {"effect", "deny"}}};
                for (const QString &own : skillCatalog.ownNames(workingDir))
                    rules.append(
                        QJsonObject{{"action", "skill"}, {"resource", own}, {"effect", "allow"}});
                const QString path = base + QStringLiteral("/opencode.json");
                QFile f(path);
                QJsonObject config;
                if (f.open(QIODevice::ReadOnly))
                    config = QJsonDocument::fromJson(f.readAll()).object();
                f.close();
                config.insert(QStringLiteral("permissions"), rules);
                QDir().mkpath(base);
                QSaveFile out(path);
                if (out.open(QIODevice::WriteOnly)) {
                    out.write(QJsonDocument(config).toJson());
                    out.commit();
                }
            });
    // The Claude plan source gets the same skills as a plugin (--plugin-dir), rebuilt
    // for each turn so installs and switches apply at once.
    if (auto *plan = dynamic_cast<skyrix::claudecli::Provider *>(
            registry.provider(QStringLiteral("claude-subscription"))))
        plan->setForeignSkillsSource(
            [&skillCatalog](const QString &workingDir, const QString &configDir) {
                QStringList other = skyrix::SkillCatalog::namesIn(
                    {workingDir + QStringLiteral("/.claude/skills"),
                     configDir.isEmpty() ? QString() : configDir + QStringLiteral("/skills")});
                for (const QString &own : skillCatalog.ownNames(workingDir))
                    other.removeAll(own);
                return other;
            });
    if (auto *plan = dynamic_cast<skyrix::claudecli::Provider *>(
            registry.provider(QStringLiteral("claude-subscription"))))
        plan->setProcessEndedSink(
            [s = QPointer<skyrix::SessionManager>(&sessions)](const QString &session) {
                if (s)
                    s->agentProcessEnded(session);
            });
    if (auto *plan = dynamic_cast<skyrix::claudecli::Provider *>(
            registry.provider(QStringLiteral("claude-subscription"))))
        plan->setTaskEndedSink(
            [s = QPointer<skyrix::SessionManager>(&sessions)](
                const QString &session, const QString &task, bool failed, const QString &summary) {
                if (s)
                    s->cliTaskEnded(session, task, failed, summary);
            });
    if (auto *plan = dynamic_cast<skyrix::claudecli::Provider *>(
            registry.provider(QStringLiteral("claude-subscription"))))
        plan->setPluginDirSource([&skillCatalog, dataDir](const QString &workingDir) {
            const QString dir = dataDir + QStringLiteral("/claude-plugin");
            return skillCatalog.writePlugin(workingDir, dir) ? dir : QString();
        });
    skyrix::qml::SkillsSingleton::instance = &skills;
    skyrix::PluginInstaller pluginInstaller;
    skyrix::PluginsController plugins(&pluginInstaller);
    skyrix::qml::PluginsSingleton::instance = &plugins;
    // A plugin brings skills, commands, agents, hooks and MCP servers: all of them reload.
    QObject::connect(&plugins, &skyrix::PluginsController::pluginsChanged, &skills,
                     &skyrix::SkillsController::refresh);
    QObject::connect(&plugins, &skyrix::PluginsController::pluginsChanged, &mcp,
                     &skyrix::McpController::reload);
    // Signing in, out or switching accounts changes which plan models exist.
    QObject::connect(&accounts, &skyrix::AccountsController::changed, &providers,
                     &skyrix::ProvidersController::changed);
    QObject::connect(&modelReleases, &skyrix::ModelReleaseFeed::changed, &providers,
                     &skyrix::ProvidersController::changed);
    if (parser.isSet(demoUsageOpt))
        accounts.seedDemo();
    if (!devRun)
        accounts.refreshAll(); // status from each CLI's own `auth status`
    skyrix::qml::AccountsSingleton::instance = &accounts;
    // Whether a turn ended since this listener last asked: runningChanged also comes when
    // another session is shown, which must not start CLIs or re-read folders.
    const auto turnEnded = [&sessions, before = std::make_shared<std::array<int, 3>>()](int who) {
        int &was = before->at(size_t(who));
        const bool ended = sessions.runCount() < was;
        was = sessions.runCount();
        return ended;
    };
    // A finished turn used some of the plan.
    QObject::connect(&sessions, &skyrix::SessionManager::runningChanged, &accounts,
                     [&accounts, turnEnded] {
                         if (turnEnded(0))
                             accounts.refreshInfo();
                     });
    // Its last calls, and those only the CLI knows about.
    if (!devRun)
        QObject::connect(&sessions, &skyrix::SessionManager::runningChanged, &usageSync,
                         [&usageSync, turnEnded] {
                             if (turnEnded(2))
                                 usageSync.soon();
                         });
    skyrix::GitFileIndex fileIndex;
    skyrix::FileTreeModel files(&fileIndex);
    // A finished agent turn may have changed files.
    QObject::connect(&sessions, &skyrix::SessionManager::runningChanged, &files,
                     [&files, turnEnded] {
                         if (turnEnded(1))
                             files.refreshSoon();
                     });
    skyrix::qml::FilesSingleton::instance = &files;
    // Nobody looks while another app is in front: git and the CLIs rest too.
    const auto followFocus = [&files, &accounts](Qt::ApplicationState state) {
        files.setPaused(state != Qt::ApplicationActive);
        accounts.setPaused(state != Qt::ApplicationActive);
    };
    if (!devRun) {
        QObject::connect(&app, &QGuiApplication::applicationStateChanged, &files, followFocus);
    }
    skyrix::ProjectDiffModel projectDiff;
    projectDiff.setDemo(parser.isSet(demoUsageOpt));
    skyrix::qml::ProjectDiffSingleton::instance = &projectDiff;
    skyrix::EditorController editor;
    editor.setLspHost(&lspHost); // the agent's language servers, for the open file too
    skyrix::qml::EditorSingleton::instance = &editor;
    skyrix::MarkdownService markdown;
    skyrix::qml::MarkdownSingleton::instance = &markdown;
    skyrix::qml::WindowChromeSingleton::instance = &windowChrome;
    // Settings search: the static catalog plus subscription services and installed skills.
    skyrix::SettingsIndex settingsIndex;
    settingsIndex.addSource([] {
        QList<skyrix::SettingsEntry> out;
        for (const skyrix::AgentService &s : skyrix::AccountsController::serviceSpecs())
            out.append({QStringLiteral("subscriptions"),
                        QStringLiteral("service:") + s.id,
                        s.name,
                        {QStringLiteral("account"), QStringLiteral("subscription")}});
        return out;
    });
    settingsIndex.addSource([&skills] {
        QList<skyrix::SettingsEntry> out;
        for (const QVariant &v : skills.skills()) {
            const QVariantMap m = v.toMap();
            const QString name = m.value(QStringLiteral("name")).toString();
            out.append(
                {QStringLiteral("skills"),
                 QStringLiteral("skill:") + name,
                 name,
                 {QStringLiteral("skill"), m.value(QStringLiteral("description")).toString()}});
        }
        return out;
    });
    skyrix::SettingsSearchController settingsSearch(&settingsIndex);
    skyrix::qml::SettingsSearchSingleton::instance = &settingsSearch;

    QQmlApplicationEngine engine;
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &app,
        [] { QCoreApplication::exit(-1); }, Qt::QueuedConnection);
    // Screenshots and self-tests never show the first-run introduction on their own.
    engine.rootContext()->setContextProperty(QStringLiteral("skyrixDevRun"), devRun);
#ifdef SKYRIX_HAS_WEBENGINE
    // Every session's browser keeps its tabs and logins over a restart or a crash.
    sessions.browser()->store().open(dataDir + (parser.isSet(demoUsageOpt)
                                                    ? QStringLiteral("/demo-browser")
                                                    : QStringLiteral("/browser")));
    sessions.browser()->store().cleanup(
        [&sessions](const QString &id) { return sessions.hasSession(id); });
    // The agent's browser tools stay available with the panel closed: it opens for them.
    sessions.browser()->setOpenable(true);
    engine.rootContext()->setContextProperty(QStringLiteral("skyrixHasWebEngine"), true);
#else
    engine.rootContext()->setContextProperty(QStringLiteral("skyrixHasWebEngine"), false);
#endif
    QVariantMap initial;
    if (parser.isSet(themeOpt))
        initial.insert("startupTheme", parser.value(themeOpt));
    if (parser.isSet(openOpt))
        initial.insert("startupOverlay", parser.value(openOpt));
    if (devRun)
        initial.insert("startupHidden", true);
    if (!initial.isEmpty())
        engine.setInitialProperties(initial);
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
        // Screenshots and checks run while the user works: shown without activation and at
        // the bottom of the window stack, so it never comes to the front or takes the focus.
        // (Off the screens it would not be exposed, and input would not reach it.)
        window->setFlag(Qt::WindowDoesNotAcceptFocus, true);
        window->show();
#ifdef Q_OS_WIN
        SetWindowPos(reinterpret_cast<HWND>(window->winId()), HWND_BOTTOM, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
#endif
    }

    if (devRun && window) {
        const QString shotPath = parser.value(screenshotOpt);
        const int delay = parser.isSet(delayOpt) ? parser.value(delayOpt).toInt() : 800;
        const auto finish = [window, shotPath] {
            if (!shotPath.isEmpty())
                window->grabWindow().save(shotPath);
            QCoreApplication::exit(g_warningCount > 0 ? 1 : 0);
        };
        QTimer::singleShot(delay, &app, [window, finish, script = parser.value(inputOpt)] {
            if (script.isEmpty())
                finish();
            else
                skyrix::runDevInput(window, script, finish);
        });
    }

    const int rc = app.exec();
    if (parser.isSet(selftestOpt) && g_warningCount > 0) {
        fprintf(stderr, "selftest: %d warning(s)\n", g_warningCount);
        return 1;
    }
    return rc;
}
