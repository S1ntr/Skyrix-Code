#include "core/DevServer.h"

#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QTimer>

#include <memory>

namespace skyrix {

namespace {

QByteArray readSmall(const QString &path)
{
    QFile f(path);
    if (f.size() > qint64(512) * 1024 || !f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}

bool validPort(int p) { return p > 0 && p < 65536; }

} // namespace

DevServerDetector::DevServerDetector(QObject *parent) : QObject(parent) {}

QList<DevServerCandidate> DevServerDetector::candidates(const QString &projectRoot)
{
    QList<DevServerCandidate> out;
    const auto add = [&out](int port, const QString &reason, bool guess = false) {
        if (!validPort(port))
            return;
        for (const DevServerCandidate &c : std::as_const(out))
            if (c.port == port)
                return;
        out.append({port, reason, guess});
    };
    const QDir root(projectRoot);

    // 1. Ports the project names itself.
    const QJsonObject pkg =
        QJsonDocument::fromJson(readSmall(root.filePath(QStringLiteral("package.json")))).object();
    const QJsonObject scripts = pkg.value(QStringLiteral("scripts")).toObject();
    static const QRegularExpression portFlag(
        QStringLiteral(R"((?:--port|-p)(?:\s+|=)(\d{2,5})\b)"));
    static const QRegularExpression portEnv(QStringLiteral(R"(\bPORT=(\d{2,5})\b)"));
    // dev/start/serve first: they are what people run while working.
    QStringList names = scripts.keys();
    std::stable_sort(names.begin(), names.end(), [](const QString &a, const QString &b) {
        const auto rank = [](const QString &n) {
            return n == QLatin1String("dev")     ? 0
                   : n == QLatin1String("start") ? 1
                   : n == QLatin1String("serve") ? 2
                                                 : 3;
        };
        return rank(a) < rank(b);
    });
    for (const QString &name : std::as_const(names)) {
        const QString cmd = scripts.value(name).toString();
        for (const QRegularExpression *re : {&portFlag, &portEnv}) {
            auto it = re->globalMatch(cmd);
            while (it.hasNext())
                add(it.next().captured(1).toInt(), QStringLiteral("package.json “%1”").arg(name));
        }
    }
    static const QRegularExpression configPort(QStringLiteral(R"(\bport\s*:\s*(\d{2,5})\b)"));
    for (const char *config : {"vite.config.ts", "vite.config.js", "vite.config.mts",
                               "vite.config.mjs", "astro.config.mjs", "astro.config.ts",
                               "svelte.config.js", "nuxt.config.ts", "webpack.config.js"}) {
        const QString text = QString::fromUtf8(readSmall(root.filePath(QLatin1String(config))));
        auto it = configPort.globalMatch(text);
        while (it.hasNext())
            add(it.next().captured(1).toInt(), QLatin1String(config));
    }
    static const QRegularExpression envPort(QStringLiteral(R"((?:^|\n)\s*PORT\s*=\s*(\d{2,5})\b)"));
    for (const char *env : {".env.local", ".env.development", ".env"}) {
        const QString text = QString::fromUtf8(readSmall(root.filePath(QLatin1String(env))));
        if (const auto m = envPort.match(text); m.hasMatch())
            add(m.captured(1).toInt(), QLatin1String(env));
    }

    // 2. Defaults of the frameworks it uses.
    QJsonObject deps = pkg.value(QStringLiteral("dependencies")).toObject();
    const QJsonObject dev = pkg.value(QStringLiteral("devDependencies")).toObject();
    for (auto it = dev.begin(); it != dev.end(); ++it)
        deps.insert(it.key(), it.value());
    struct Default {
        const char *package;
        int port;
        const char *name;
    };
    static const Default defaults[] = {
        {"vite", 5173, "Vite"},
        {"@sveltejs/kit", 5173, "SvelteKit"},
        {"next", 3000, "Next.js"},
        {"nuxt", 3000, "Nuxt"},
        {"react-scripts", 3000, "Create React App"},
        {"@remix-run/dev", 3000, "Remix"},
        {"astro", 4321, "Astro"},
        {"@angular/cli", 4200, "Angular"},
        {"gatsby", 8000, "Gatsby"},
        {"parcel", 1234, "Parcel"},
        {"webpack-dev-server", 8080, "webpack"},
        {"@docusaurus/core", 3000, "Docusaurus"},
        {"@11ty/eleventy", 8080, "Eleventy"},
        {"expo", 8081, "Expo"},
        {"storybook", 6006, "Storybook"},
    };
    for (const Default &d : defaults)
        if (deps.contains(QLatin1String(d.package)))
            add(d.port, QStringLiteral("%1 default").arg(QLatin1String(d.name)));
    if (root.exists(QStringLiteral("manage.py")))
        add(8000, QStringLiteral("Django default"));
    if (root.exists(QStringLiteral("artisan")))
        add(8000, QStringLiteral("Laravel default"));
    if (root.exists(QStringLiteral("bin/rails")))
        add(3000, QStringLiteral("Rails default"));
    if (root.exists(QStringLiteral("hugo.toml")) || root.exists(QStringLiteral("hugo.yaml")))
        add(1313, QStringLiteral("Hugo default"));
    if (root.exists(QStringLiteral("_config.yml")) && root.exists(QStringLiteral("Gemfile")))
        add(4000, QStringLiteral("Jekyll default"));
    if (root.exists(QStringLiteral("app.py")) || root.exists(QStringLiteral("wsgi.py")))
        add(5000, QStringLiteral("Flask default"));

    // 3. Common dev ports.
    for (int p : {5173, 3000, 8080, 8000, 4200, 4321, 5000, 3001, 1234, 8888, 4000, 5500})
        add(p, QStringLiteral("common port"), true);
    return out;
}

void DevServerDetector::detect(const QString &projectRoot,
                               std::function<void(const QString &, const QString &)> done)
{
    struct Probe {
        QList<DevServerCandidate> candidates;
        QList<int> answered; // per candidate: -1 unknown, 0 nothing listens, 1 yes
        QList<int> refused;  // per candidate: address families that said no (of 2)
        int pending = 0;
        bool over = false;
        std::function<void(const QString &, const QString &)> done;
        QList<QPointer<QTcpSocket>> sockets;
    };
    auto probe = std::make_shared<Probe>();
    probe->candidates = candidates(projectRoot);
    probe->answered = QList<int>(probe->candidates.size(), -1);
    probe->refused = QList<int>(probe->candidates.size(), 0);
    probe->done = std::move(done);

    // The earliest candidate that answered, once every earlier one has said no.
    const auto settle = [probe](bool final) {
        if (probe->over)
            return;
        for (int i = 0; i < probe->candidates.size(); ++i) {
            const int a = probe->answered[i];
            if (a > 0) {
                probe->over = true;
                // localhost reads better and resolves to whichever family listens.
                const QString url =
                    QStringLiteral("http://localhost:%1/").arg(probe->candidates[i].port);
                for (const auto &s : std::as_const(probe->sockets))
                    if (s)
                        s->abort();
                probe->done(url, probe->candidates[i].reason);
                return;
            }
            if (a < 0 && !final)
                return; // still waiting for a more likely port
        }
        if (final || probe->pending == 0) {
            probe->over = true;
            probe->done({}, {});
        }
    };

    for (int i = 0; i < probe->candidates.size(); ++i) {
        for (int family = 1; family <= 2; ++family) {
            auto *s = new QTcpSocket(this);
            probe->sockets.append(s);
            ++probe->pending;
            const auto finish = [probe, s, i, settle](bool ok) {
                if (s->property("skyrix_done").toBool())
                    return;
                s->setProperty("skyrix_done", true);
                --probe->pending;
                if (ok)
                    probe->answered[i] = 1;
                else if (++probe->refused[i] == 2 && probe->answered[i] < 0)
                    probe->answered[i] = 0; // neither 127.0.0.1 nor ::1
                s->deleteLater();
                settle(false);
            };
            if (!probe->candidates[i].guess) {
                connect(s, &QTcpSocket::connected, s, [finish] { finish(true); });
            } else {
                // Only a guess: other software listens on common ports too (a .NET service
                // on 5000, …). It counts only when it serves a web page.
                connect(s, &QTcpSocket::connected, s, [s] {
                    s->write("GET / HTTP/1.0\r\nHost: localhost\r\nAccept: text/html\r\n\r\n");
                });
                connect(s, &QTcpSocket::readyRead, s, [s, finish] {
                    const QByteArray head = s->peek(qint64(16) * 1024);
                    const qsizetype end = head.indexOf("\r\n\r\n");
                    if (end < 0)
                        return;
                    const QByteArray headers = head.left(end).toLower();
                    const bool ok =
                        (headers.startsWith("http/1.1 2") || headers.startsWith("http/1.0 2") ||
                         headers.startsWith("http/1.1 3") || headers.startsWith("http/1.0 3")) &&
                        (headers.contains("content-type: text/html") ||
                         headers.contains("\r\nlocation:"));
                    finish(ok);
                });
                connect(s, &QTcpSocket::disconnected, s, [finish] { finish(false); });
            }
            connect(s, &QTcpSocket::errorOccurred, s, [finish] { finish(false); });
            s->connectToHost(family == 1 ? QHostAddress(QHostAddress::LocalHost)
                                         : QHostAddress(QHostAddress::LocalHostIPv6),
                             quint16(probe->candidates[i].port));
        }
    }
    QTimer::singleShot(timeoutMs, this, [settle] { settle(true); });
    if (probe->candidates.isEmpty())
        settle(true);
}

} // namespace skyrix
