#include "lsp/LspServers.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

#include "core/Plugins.h"

namespace skyrix {

QList<LspServerConfig> parseLspServers(const QJsonObject &servers, const QString &source)
{
    QList<LspServerConfig> out;
    for (auto it = servers.begin(); it != servers.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        LspServerConfig c;
        c.name = it.key();
        c.command = o.value("command").toString().trimmed();
        for (const auto &a : o.value("args").toArray())
            c.args << a.toString();
        const QJsonObject env = o.value("env").toObject();
        for (auto e = env.begin(); e != env.end(); ++e)
            c.env.insert(e.key(), e.value().toString());
        const QJsonObject map = o.value("extensionToLanguage").toObject();
        for (auto e = map.begin(); e != map.end(); ++e) {
            QString ext = e.key().toLower();
            if (!ext.startsWith(QLatin1Char('.')))
                ext.prepend(QLatin1Char('.'));
            c.extensionToLanguage.insert(ext, e.value().toString());
        }
        c.initializationOptions = o.value("initializationOptions").toObject();
        c.source = source;
        if (!c.command.isEmpty() && !c.extensionToLanguage.isEmpty())
            out << c;
    }
    return out;
}

namespace {
LspServerConfig builtin(const char *name, const char *command, QStringList args,
                        std::initializer_list<std::pair<const char *, const char *>> exts,
                        const char *hint)
{
    LspServerConfig c;
    c.name = QString::fromLatin1(name);
    c.command = QString::fromLatin1(command);
    c.args = std::move(args);
    for (const auto &[ext, lang] : exts)
        c.extensionToLanguage.insert(QString::fromLatin1(ext), QString::fromLatin1(lang));
    c.source = QStringLiteral("builtin");
    c.installHint = QString::fromLatin1(hint);
    return c;
}

void merge(QList<LspServerConfig> &into, const QList<LspServerConfig> &more)
{
    for (const LspServerConfig &c : more) {
        into.removeIf([&c](const LspServerConfig &o) { return o.name == c.name; });
        into << c;
    }
}
} // namespace

QList<LspServerConfig> lspServers(const QString &userFile)
{
    QList<LspServerConfig> out{
        builtin("typescript", "typescript-language-server", {QStringLiteral("--stdio")},
                {{".ts", "typescript"},
                 {".mts", "typescript"},
                 {".cts", "typescript"},
                 {".tsx", "typescriptreact"},
                 {".js", "javascript"},
                 {".mjs", "javascript"},
                 {".cjs", "javascript"},
                 {".jsx", "javascriptreact"}},
                "npm install -g typescript (version 7; older ones also need "
                "typescript-language-server)"),
        builtin("python", "pyright-langserver", {QStringLiteral("--stdio")},
                {{".py", "python"}, {".pyi", "python"}}, "npm install -g pyright"),
        builtin("cpp", "clangd", {},
                {{".c", "c"},
                 {".h", "cpp"},
                 {".cc", "cpp"},
                 {".cpp", "cpp"},
                 {".cxx", "cpp"},
                 {".hh", "cpp"},
                 {".hpp", "cpp"},
                 {".hxx", "cpp"}},
                "install clangd (LLVM) and put it on PATH"),
        builtin("rust", "rust-analyzer", {}, {{".rs", "rust"}},
                "rustup component add rust-analyzer"),
        builtin("go", "gopls", {}, {{".go", "go"}}, "go install golang.org/x/tools/gopls@latest"),
    };
    QFile f(userFile);
    if (!userFile.isEmpty() && f.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        // {"lspServers": {...}} or the map itself, like a plugin's .lsp.json.
        merge(out, parseLspServers(o.contains("lspServers") ? o.value("lspServers").toObject() : o,
                                   QStringLiteral("user")));
    }
    for (const Plugin &p : enabledPlugins()) {
        QJsonObject map;
        QFile lsp(p.dir + QStringLiteral("/.lsp.json"));
        if (lsp.open(QIODevice::ReadOnly))
            map = QJsonDocument::fromJson(lsp.readAll()).object();
        QFile manifest(p.dir + QStringLiteral("/.claude-plugin/plugin.json"));
        if (manifest.open(QIODevice::ReadOnly)) {
            const QJsonValue v =
                QJsonDocument::fromJson(manifest.readAll()).object().value("lspServers");
            if (v.isObject()) {
                const QJsonObject inline_ = v.toObject();
                for (auto it = inline_.begin(); it != inline_.end(); ++it)
                    map.insert(it.key(), it.value());
            }
        }
        QList<LspServerConfig> list = parseLspServers(map, QStringLiteral("plugin:") + p.name);
        for (LspServerConfig &c : list) {
            c.command = expandPluginVars(c.command, p);
            for (QString &a : c.args)
                a = expandPluginVars(a, p);
            c.env.insert(QStringLiteral("CLAUDE_PLUGIN_ROOT"), p.dir);
        }
        merge(out, list);
    }
    return out;
}

const LspServerConfig *lspServerFor(const QList<LspServerConfig> &servers, const QString &path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix.isEmpty())
        return nullptr;
    const QString ext = QLatin1Char('.') + suffix;
    // Later entries (user, plugins) win over the built-in ones.
    for (auto it = servers.crbegin(); it != servers.crend(); ++it)
        if (it->extensionToLanguage.contains(ext))
            return &*it;
    return nullptr;
}

QString lspLanguageId(const LspServerConfig &server, const QString &path)
{
    return server.extensionToLanguage.value(QLatin1Char('.') + QFileInfo(path).suffix().toLower());
}

} // namespace skyrix
