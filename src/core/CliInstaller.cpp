#include "core/CliInstaller.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <memory>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace skyrix {

namespace {

// The official npm package of a CLI that is installed with npm.
QString npmPackage(const QString &service)
{
    if (service == QLatin1String("codex"))
        return QStringLiteral("@openai/codex");
    if (service == QLatin1String("gemini"))
        return QStringLiteral("@google/gemini-cli");
    if (service == QLatin1String("opencode"))
        return QStringLiteral("@opencode/cli");
    return {};
}

// The official installer script: {Windows PowerShell, macOS / Linux shell}.
std::pair<QString, QString> scriptUrls(const QString &service)
{
    if (service == QLatin1String("claude"))
        return {QStringLiteral("https://claude.ai/install.ps1"),
                QStringLiteral("https://claude.ai/install.sh")};
    if (service == QLatin1String("antigravity"))
        return {QStringLiteral("https://antigravity.google/cli/install.ps1"),
                QStringLiteral("https://antigravity.google/cli/install.sh")};
    return {};
}

QString displayName(const QString &service)
{
    if (service == QLatin1String("claude"))
        return QStringLiteral("Claude Code");
    if (service == QLatin1String("codex"))
        return QStringLiteral("Codex");
    if (service == QLatin1String("gemini"))
        return QStringLiteral("Gemini CLI");
    if (service == QLatin1String("opencode"))
        return QStringLiteral("OpenCode");
    if (service == QLatin1String("antigravity"))
        return QStringLiteral("Antigravity CLI");
    return service;
}

QString join(const QString &dir, const QString &rest)
{
    return QDir::cleanPath(dir + QLatin1Char('/') + rest);
}

} // namespace

InstallHost InstallHost::current()
{
    InstallHost h;
#if defined(Q_OS_WIN)
    h.os = Os::Windows;
#elif defined(Q_OS_MACOS)
    h.os = Os::MacOs;
#else
    h.os = Os::Linux;
#endif
    const QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    h.home = QDir::homePath();
    h.appData = QDir::fromNativeSeparators(env.value(QStringLiteral("APPDATA")));
    h.localAppData = QDir::fromNativeSeparators(env.value(QStringLiteral("LOCALAPPDATA")));
    h.programFiles = QDir::fromNativeSeparators(env.value(QStringLiteral("ProgramFiles")));
    QStringList nodeDirs;
    if (h.os == Os::Windows && !h.programFiles.isEmpty())
        nodeDirs << join(h.programFiles, QStringLiteral("nodejs"));
    else
        nodeDirs << QStringLiteral("/opt/homebrew/bin") << QStringLiteral("/usr/local/bin");
    const auto find = [&nodeDirs](const QString &name) {
        const QString p = QStandardPaths::findExecutable(name);
        return p.isEmpty() ? QStandardPaths::findExecutable(name, nodeDirs) : p;
    };
    h.node = find(QStringLiteral("node"));
    h.npm = find(QStringLiteral("npm"));
    h.winget =
        h.os == Os::Windows ? QStandardPaths::findExecutable(QStringLiteral("winget")) : QString();
    h.brew = h.os == Os::MacOs ? find(QStringLiteral("brew")) : QString();
    return h;
}

QStringList CliInstaller::binDirs(const QString &service, const InstallHost &host)
{
    const bool win = host.os == InstallHost::Os::Windows;
    if (!scriptUrls(service).first.isEmpty()) {
        if (win && service == QLatin1String("antigravity"))
            return {join(host.localAppData, QStringLiteral("agy/bin"))};
        return {join(host.home, QStringLiteral(".local/bin"))};
    }
    if (npmPackage(service).isEmpty())
        return {};
    QStringList dirs;
    if (win) {
        if (!host.appData.isEmpty())
            dirs << join(host.appData, QStringLiteral("npm"));
        // The npm shims start `node`: it has to be on PATH as well.
        if (!host.programFiles.isEmpty())
            dirs << join(host.programFiles, QStringLiteral("nodejs"));
    } else {
        if (host.os == InstallHost::Os::Linux)
            dirs << join(host.home, QStringLiteral(".local/bin"));
        if (!host.npm.isEmpty())
            dirs << QFileInfo(host.npm).absolutePath();
        if (host.os == InstallHost::Os::MacOs)
            dirs << QStringLiteral("/opt/homebrew/bin") << QStringLiteral("/usr/local/bin");
    }
    dirs.removeDuplicates();
    return dirs;
}

InstallPlan CliInstaller::plan(const QString &service, const InstallHost &host)
{
    InstallPlan p;
    p.binDirs = binDirs(service, host);
    const bool win = host.os == InstallHost::Os::Windows;
    const QString name = displayName(service);
    const QString label = QObject::tr("Installing %1…").arg(name);

    const auto [ps1, sh] = scriptUrls(service);
    if (!ps1.isEmpty()) {
        if (win)
            p.steps.append({label,
                            QStringLiteral("powershell.exe"),
                            {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
                             QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"),
                             QStringLiteral("-Command"), QStringLiteral("irm %1 | iex").arg(ps1)}});
        else
            p.steps.append(
                {label,
                 QStringLiteral("/bin/bash"),
                 {QStringLiteral("-c"), QStringLiteral("curl -fsSL %1 | bash").arg(sh)}});
        return p;
    }

    const QString pkg = npmPackage(service);
    if (pkg.isEmpty()) {
        p.error = QObject::tr("Skyrix can't install %1 by itself.").arg(name);
        return p;
    }

    // npm comes with Node.js: install it first where the system has a package manager.
    QString npm = host.npm;
    QString node = host.node;
    if (npm.isEmpty()) {
        const QString nodeLabel = QObject::tr("Installing Node.js…");
        if (win && !host.winget.isEmpty() && !host.programFiles.isEmpty()) {
            p.steps.append({nodeLabel,
                            host.winget,
                            {QStringLiteral("install"), QStringLiteral("--id"),
                             QStringLiteral("OpenJS.NodeJS.LTS"), QStringLiteral("--exact"),
                             QStringLiteral("--silent"), QStringLiteral("--disable-interactivity"),
                             QStringLiteral("--accept-package-agreements"),
                             QStringLiteral("--accept-source-agreements")}});
            node = join(host.programFiles, QStringLiteral("nodejs/node.exe"));
            npm = join(host.programFiles, QStringLiteral("nodejs/npm.cmd"));
        } else if (host.os == InstallHost::Os::MacOs && !host.brew.isEmpty()) {
            p.steps.append(
                {nodeLabel, host.brew, {QStringLiteral("install"), QStringLiteral("node")}});
            npm = join(QFileInfo(host.brew).absolutePath(), QStringLiteral("npm"));
            p.binDirs.prepend(QFileInfo(host.brew).absolutePath());
            p.binDirs.removeDuplicates();
        } else {
            p.steps.clear();
            p.error = QObject::tr("%1 is installed with npm. Install Node.js from nodejs.org, "
                                  "then try again.")
                          .arg(name);
            return p;
        }
    }

    // Some packages (OpenCode) put their program in place from an install script. It has to
    // run: newer npm runs only the scripts of packages allowed by name (older npm warns
    // about the unknown option and goes on), and settings that skip scripts are overruled.
    // What the script prints is kept for an error.
    QStringList args{QStringLiteral("install"),
                     QStringLiteral("--global"),
                     pkg,
                     QStringLiteral("--allow-scripts=") + pkg,
                     QStringLiteral("--ignore-scripts=false"),
                     QStringLiteral("--foreground-scripts")};
    if (win) {
        // npm.cmd is a batch file: run npm's own script with node instead, no cmd.exe between.
        const QString npmDir = QFileInfo(npm).absolutePath();
        const QString cli = join(npmDir, QStringLiteral("node_modules/npm/bin/npm-cli.js"));
        if (npm.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive)) {
            p.steps.append({label, npm, args});
        } else {
            if (node.isEmpty())
                node = join(npmDir, QStringLiteral("node.exe"));
            p.steps.append({label, node, QStringList{cli} + args});
        }
    } else {
        // Linux: the system's npm folder needs root, the user's own ~/.local does not.
        if (host.os == InstallHost::Os::Linux)
            args << QStringLiteral("--prefix") << join(host.home, QStringLiteral(".local"));
        p.steps.append({label, npm, args});
    }
    return p;
}

void CliInstaller::addToPath(const QStringList &dirs)
{
    const QChar sep = QDir::listSeparator();
    QStringList path = QString::fromLocal8Bit(qgetenv("PATH")).split(sep, Qt::SkipEmptyParts);
    bool changed = false;
    for (const QString &d : dirs) {
        if (!QFileInfo(d).isDir())
            continue;
        const QString native = QDir::toNativeSeparators(d);
        const bool present = std::any_of(path.cbegin(), path.cend(), [&](const QString &e) {
            return QDir::cleanPath(QDir::fromNativeSeparators(e))
                       .compare(QDir::cleanPath(d), Qt::CaseInsensitive) == 0;
        });
        if (!present) {
            path.append(native);
            changed = true;
        }
    }
    if (changed)
        qputenv("PATH", path.join(sep).toLocal8Bit());
}

QString CliInstaller::shimTarget(const QString &path)
{
    if (!path.endsWith(QLatin1String(".cmd"), Qt::CaseInsensitive))
        return {};
    QFile f(path);
    if (f.size() > 16 * 1024 || !f.open(QIODevice::ReadOnly))
        return {};
    const QString text = QString::fromUtf8(f.readAll());
    // `"%dp0%\node_modules\@opencode\cli\bin\opencode.exe"   %*` (npm's cmd-shim; older
    // ones say %~dp0). Only a program inside node_modules: a shim of a JavaScript package
    // (Codex, Gemini CLI) also names `"%dp0%\node.exe"`, the node it prefers when present.
    static const QRegularExpression target(
        QStringLiteral("\"%~?dp0%?\\\\(node_modules\\\\[^\"]+\\.exe)\""),
        QRegularExpression::CaseInsensitiveOption);
    QString rel;
    for (auto it = target.globalMatch(text); it.hasNext();)
        rel = it.next().captured(1);
    if (rel.isEmpty())
        return {};
    return QDir::cleanPath(QFileInfo(path).absolutePath() + QLatin1Char('/') +
                           QDir::fromNativeSeparators(rel));
}

bool CliInstaller::isProgram(const QString &path)
{
    QFile f(path);
    if (!QFileInfo(path).isFile() || !f.open(QIODevice::ReadOnly))
        return false;
    if (!path.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
        return true;
    return f.read(2) == "MZ"; // a Windows program's header
}

InstallPlan CliInstaller::repairPlan(const QString &shim, const InstallHost &host)
{
    InstallPlan p;
    const QString program = shimTarget(shim);
    if (program.isEmpty() || isProgram(program))
        return p; // not npm's shim of a program, or nothing missing
    // <prefix>/node_modules/<package>/bin/<program>: the package's install script is
    // `postinstall.mjs` next to its package.json (OpenCode's puts the program in place).
    const QString packageDir =
        QDir::cleanPath(QFileInfo(program).absolutePath() + QStringLiteral("/.."));
    const QString script = packageDir + QStringLiteral("/postinstall.mjs");
    if (!QFileInfo(script).isFile() || host.node.isEmpty()) {
        p.error = QObject::tr("The install did not finish. Install it again.");
        return p;
    }
    InstallStep step{QObject::tr("Finishing the install…"), host.node, {script}, {}};
    // The script fetches a missing part with npm: npm's own script through node (a batch
    // file cannot be started directly on Windows).
    const QString npmCli = QDir::cleanPath(QFileInfo(host.node).absolutePath() +
                                           QStringLiteral("/node_modules/npm/bin/npm-cli.js"));
    if (QFileInfo(npmCli).isFile())
        step.env << QStringLiteral("npm_execpath=") + QDir::toNativeSeparators(npmCli);
    p.steps.append(step);
    p.binDirs << QFileInfo(shim).absolutePath();
    return p;
}

QString CliInstaller::tail(const QByteArray &output, int lines)
{
    static const QRegularExpression ansi(
        QStringLiteral("\x1b\\[[0-9;?]*[A-Za-z]|\x1b\\][^\x07]*\x07"));
    QString text = QString::fromUtf8(output);
    text.remove(ansi);
    QStringList out;
    for (const QString &raw : text.split(QRegularExpression(QStringLiteral("[\r\n]+")))) {
        const QString line = raw.trimmed();
        // Spinners and progress bars: nothing to read.
        static const QRegularExpression noise(
            QStringLiteral("^[\\s\\-\\\\|/\\x{2580}-\\x{259F}\\x{25A0}\\x{25A1}#=>.%0-9]*$"));
        if (line.isEmpty() || noise.match(line).hasMatch())
            continue;
        out.append(line);
    }
    return out.mid(std::max<qsizetype>(0, out.size() - lines)).join(QLatin1Char('\n'));
}

CliInstaller::~CliInstaller()
{
    for (QProcess *p : std::as_const(m_running)) {
        p->disconnect();
        p->kill();
        p->waitForFinished(2000);
    }
}

void CliInstaller::install(const InstallPlan &plan, std::function<void(const QString &)> progress,
                           std::function<void(bool, const QString &)> done)
{
    if (!plan.ok()) {
        done(false, plan.error);
        return;
    }
    struct Run {
        InstallPlan plan;
        int next = 0;
        QByteArray output;
        std::function<void(const QString &)> progress;
        std::function<void(bool, const QString &)> done;
    };
    auto run = std::make_shared<Run>(Run{plan, 0, {}, std::move(progress), std::move(done)});
    auto step = std::make_shared<std::function<void()>>();
    *step = [this, run, step] {
        if (run->next >= run->plan.steps.size()) {
            run->done(true, {});
            *step = nullptr; // breaks the cycle
            return;
        }
        const InstallStep s = run->plan.steps.at(run->next++);
        run->progress(s.label);
        auto *p = new QProcess(this);
        m_running.append(p);
        p->setProcessChannelMode(QProcess::MergedChannels);
        p->setInputChannelMode(QProcess::ManagedInputChannel);
        p->setWorkingDirectory(QDir::homePath());
        if (!s.env.isEmpty()) {
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
            for (const QString &kv : s.env)
                env.insert(kv.section(QLatin1Char('='), 0, 0), kv.section(QLatin1Char('='), 1));
            p->setProcessEnvironment(env);
        }
#ifdef Q_OS_WIN
        p->setCreateProcessArgumentsModifier(
            [](QProcess::CreateProcessArguments *args) { args->flags |= CREATE_NO_WINDOW; });
#endif
        auto *timer = new QTimer(p);
        timer->setSingleShot(true);
        connect(timer, &QTimer::timeout, p, [p] { p->kill(); });
        connect(p, &QProcess::readyRead, p, [p, run] {
            run->output += p->readAll();
            if (run->output.size() > 64 * 1024)
                run->output = run->output.right(32 * 1024);
        });
        const auto finish = [this, p, run, step](bool ok, const QString &why) {
            m_running.removeOne(p);
            p->deleteLater();
            if (ok) {
                (*step)();
                return;
            }
            const QString said = tail(run->output);
            run->done(false, said.isEmpty() ? why : said);
            *step = nullptr;
        };
        connect(p, &QProcess::finished, this,
                [finish, timer](int code, QProcess::ExitStatus status) {
                    if (timer->isActive())
                        timer->stop();
                    else if (status == QProcess::CrashExit)
                        return finish(false, tr("The installer took too long and was stopped."));
                    finish(code == 0 && status == QProcess::NormalExit,
                           tr("The installer ended with code %1.").arg(code));
                });
        connect(p, &QProcess::errorOccurred, this, [p, finish](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart)
                finish(false, tr("Couldn't start %1.").arg(QFileInfo(p->program()).fileName()));
        });
        p->start(s.program, s.args);
        p->closeWriteChannel();
        timer->start(kStepTimeoutMs);
    };
    (*step)();
}

} // namespace skyrix
