#include "core/SettingsIndex.h"

#include "core/Tr.h"
#include <QCoreApplication>

#include <algorithm>

#include "core/FuzzyMatcher.h"
#include "providers/ProviderCatalog.h"

namespace skyrix {

namespace {

QString tr(const char *text) { return trIn({"Settings", "skyrix::SettingsIndex", "skyrix"}, text); }

struct Page {
    const char *id;
    const char *label;
};

// Same order and labels as the navigation of SettingsDialog.qml.
constexpr Page kPages[] = {
    {"appearance", QT_TRANSLATE_NOOP("Settings", "Appearance")},
    {"statusbar", QT_TRANSLATE_NOOP("Settings", "Status bar")},
    {"shortcuts", QT_TRANSLATE_NOOP("Settings", "Keyboard shortcuts")},
    {"voice", QT_TRANSLATE_NOOP("Settings", "Voice input")},
    {"providers", QT_TRANSLATE_NOOP("Settings", "Models")},
    {"subscriptions", QT_TRANSLATE_NOOP("Settings", "Subscriptions")},
    {"statistics", QT_TRANSLATE_NOOP("Settings", "Usage")},
    {"permissions", QT_TRANSLATE_NOOP("Settings", "Permissions")},
    {"skills", QT_TRANSLATE_NOOP("Settings", "Skills")},
    {"plugins", QT_TRANSLATE_NOOP("Settings", "Plugins")},
    {"mcp", QT_TRANSLATE_NOOP("Settings", "MCP servers")},
    {"search", QT_TRANSLATE_NOOP("Settings", "Web search")},
    {"connections", QT_TRANSLATE_NOOP("Settings", "Connections")},
    {"updates", QT_TRANSLATE_NOOP("Settings", "Updates")},
    {"advanced", QT_TRANSLATE_NOOP("Settings", "Advanced")},
};

SettingsEntry entry(const char *page, const char *anchor, const QString &label,
                    const QStringList &keywords = {})
{
    return {QString::fromLatin1(page), QString::fromLatin1(anchor), label, keywords};
}

// How well one query word matches `text`: 0 = not at all.
int wordScore(const QString &word, const QString &text, int exact, int prefix, int boundary,
              int inside)
{
    const QString t = text.toLower();
    if (t == word)
        return exact;
    const qsizetype at = t.indexOf(word);
    if (at == 0)
        return prefix;
    if (at > 0)
        return t.at(at - 1).isLetterOrNumber() ? inside : boundary;
    return 0;
}

int score(const QString &word, const SettingsEntry &e, const QString &pageLabel)
{
    int best = wordScore(word, e.label, 120, 100, 85, 60);
    for (const QString &k : e.keywords)
        best = std::max(best, wordScore(word, k, 70, 60, 50, 30));
    best = std::max(best, wordScore(word, pageLabel, 25, 25, 20, 0));
    if (best == 0 && word.size() >= 3 && fuzzyScore(word, e.label) >= 0)
        best = 5;
    return best;
}

} // namespace

SettingsIndex::SettingsIndex() : m_static(staticEntries()) {}

void SettingsIndex::addSource(Source source) { m_sources.append(std::move(source)); }

QString SettingsIndex::pageLabel(const QString &page) const
{
    for (const Page &p : kPages)
        if (page == QLatin1String(p.id))
            return tr(p.label);
    return {};
}

QList<SettingsHit> SettingsIndex::search(const QString &query, int limit) const
{
    const QStringList words = query.toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (words.isEmpty() || limit <= 0)
        return {};

    QList<SettingsEntry> all = m_static;
    for (const Source &s : m_sources)
        all += s();

    QList<SettingsHit> hits;
    for (const SettingsEntry &e : std::as_const(all)) {
        const QString page = pageLabel(e.page);
        int total = 0;
        for (const QString &w : words) {
            const int s = score(w, e, page);
            if (s == 0) {
                total = 0;
                break;
            }
            total += s;
        }
        if (total == 0)
            continue;
        if (e.isPage())
            total += 10;
        hits.append({e, page, total});
    }
    // Stable: equal hits keep catalog order (pages and options as they appear).
    std::stable_sort(hits.begin(), hits.end(), [](const SettingsHit &a, const SettingsHit &b) {
        if (a.score != b.score)
            return a.score > b.score;
        return a.entry.isPage() && !b.entry.isPage();
    });
    // One result per place: a provider can come from the catalog and a run-time source.
    QList<SettingsHit> out;
    for (const SettingsHit &h : std::as_const(hits)) {
        const bool seen = std::any_of(out.cbegin(), out.cend(), [&h](const SettingsHit &o) {
            return o.entry.page == h.entry.page && o.entry.anchor == h.entry.anchor &&
                   o.entry.label == h.entry.label;
        });
        if (!seen)
            out.append(h);
        if (out.size() >= limit)
            break;
    }
    return out;
}

QList<SettingsEntry> SettingsIndex::staticEntries()
{
    QList<SettingsEntry> e;
    // Pages: their keywords are what people call the things on them.
    e << entry("appearance", "", tr("Appearance"),
               {tr("theme"), tr("dark"), tr("light"), tr("colors"), tr("contrast")})
      << entry("providers", "", tr("Models"),
               {tr("providers"), tr("API key"), tr("models"), tr("connect")})
      << entry("subscriptions", "", tr("Subscriptions"),
               {tr("accounts"), tr("plan"), tr("sign in"), tr("login"), tr("limits")})
      << entry("search", "", tr("Web search"), {tr("search providers"), tr("API key"), tr("web")})
      << entry("permissions", "", tr("Permissions"),
               {tr("rules"), tr("allow"), tr("ask"), tr("always block"), tr("full auto")})
      << entry("advanced", "", tr("Advanced"), {tr("full auto"), tr("auto mode")})
      << entry("skills", "", tr("Skills"), {tr("install"), tr("skills.sh"), tr("GitHub")})
      << entry("appearance", "nickname", tr("Your name"),
               {tr("nickname"), tr("name"), tr("what agents call me")})
      << entry("appearance", "onboarding", tr("Introduction"),
               {tr("onboarding"), tr("tour"), tr("welcome"), tr("tutorial")})
      << entry("shortcuts", "", tr("Keyboard shortcuts"),
               {tr("keys"), tr("hotkeys"), tr("keybindings"), tr("Ctrl")})
      << entry("connections", "", tr("Connections"),
               {QStringLiteral("GitHub"), tr("repository"), tr("account"), tr("token"),
                tr("pull request")})
      << entry("updates", "", tr("Updates"),
               {tr("update"), tr("version"), tr("release"), tr("beta"), tr("what's new")})
      << entry("updates", "updates-channel", tr("Update channel"), {tr("beta"), tr("stable")})
      << entry("voice", "", tr("Voice input"),
               {tr("microphone"), tr("dictation"), tr("speech"), tr("Whisper"), tr("speak")})
      << entry("voice", "voice-device", tr("Microphone"),
               {tr("input device"), tr("audio"), tr("test")})
      << entry("voice", "voice-language", tr("Voice language"),
               {tr("detect language"), tr("Czech"), tr("English")})
      << entry("voice", "voice-model", tr("Speech model"), {tr("Whisper"), tr("download")})
      << entry("plugins", "", tr("Plugins"),
               {tr("plugin"), tr("marketplace"), tr("git"), tr("commands"), tr("agents"),
                tr("hooks")})
      << entry("plugins", "install", tr("Install a plugin from git"),
               {tr("plugin"), tr("marketplace"), tr("git URL"), tr("Claude Code")})
      << entry(
             "mcp", "", tr("MCP servers"),
             {tr("MCP"), tr("Model Context Protocol"), tr("tools"), tr("servers"), tr(".mcp.json")})
      << entry("mcp", "add", tr("Add an MCP server"),
               {tr("MCP"), tr("server"), tr("command"), tr("URL"), tr("npx")})
      << entry("statusbar", "", tr("Status bar"), {tr("items"), tr("bottom bar"), tr("footer")})
      << entry("statistics", "", tr("Usage"),
               {tr("statistics"), tr("tokens"), tr("requests"), tr("activity")});

    // Appearance
    e << entry("appearance", "theme", tr("Theme"),
               {tr("dark"), tr("light"), tr("high contrast"), tr("mode"), tr("colors"),
                tr("Classic"), tr("Midnight"), tr("Ember"), tr("Forest"), tr("Aurora"),
                tr("Sakura"), tr("Brass"), tr("Volt")});
    e << entry("appearance", "text-size", tr("Text size"),
               {tr("font"), tr("zoom"), tr("bigger"), tr("smaller"), tr("scale")});
    e << entry("appearance", "density", tr("Density"),
               {tr("compact"), tr("comfortable"), tr("spacing"), tr("padding")});
    e << entry("appearance", "reduce-motion", tr("Reduce motion"),
               {tr("animations"), tr("motion"), tr("accessibility")});
    e << entry("appearance", "sidebar-active", tr("Show active sessions of collapsed projects"),
               {tr("sidebar"), tr("collapsed"), tr("running"), tr("sessions"), tr("projects")});
    e << entry("appearance", "language", tr("Language"),
               {tr("language"), tr("English"), tr("Czech"), tr("translation"), tr("locale")});
    e << entry("appearance", "hide-emails", tr("Hide email addresses"),
               {tr("privacy"), tr("email"), tr("mask"), tr("streaming"), tr("screen sharing")});
    e << entry("appearance", "terminal-font", tr("Terminal text size"),
               {tr("font"), tr("terminal"), tr("zoom"), tr("shell")});

    // Subscriptions: the limits each account shows.
    e << entry("advanced", "auto-switch", tr("Switch accounts by usage"),
               {tr("automatic"), tr("account"), tr("limit"), tr("usage"), tr("switch"),
                tr("subscription"), tr("threshold")});
    e << entry("subscriptions", "service:claude", tr("5-hour limit"),
               {tr("5h"), tr("five hour"), tr("usage"), tr("limit"), tr("session limit")})
      << entry("subscriptions", "service:claude", tr("Weekly limit"),
               {tr("week"), tr("usage"), tr("limit")})
      << entry("subscriptions", "service:claude", tr("Add account"),
               {tr("sign in"), tr("login"), tr("account")})
      << entry("subscriptions", "service:claude", tr("Account description"),
               {tr("label"), tr("name"), tr("account")});

    // Skills
    e << entry("skills", "install", tr("Install a skill from a link"),
               {tr("skills.sh"), tr("GitHub"), tr("link"), tr("URL"), tr("add")})
      << entry("skills", "folder", tr("Skills folder"), {tr("open folder"), tr("files")});

    // Status bar: the items it can show (ids of Prefs.statusCatalog).
    e << entry("statusbar", "status:branch", tr("Git branch"), {tr("status bar"), tr("git")})
      << entry("statusbar", "status:agent", tr("Model in the status bar"), {tr("status bar")})
      << entry("statusbar", "status:context", tr("Context window"),
               {tr("status bar"), tr("context"), tr("tokens")})
      << entry("statusbar", "status:plan", tr("Plan usage (current model)"),
               {tr("status bar"), tr("5h"), tr("5-hour"), tr("weekly"), tr("limits"), tr("plan")})
      << entry("statusbar", "status:claude", tr("Claude usage"),
               {tr("status bar"), tr("5h"), tr("5-hour"), tr("weekly"), tr("limits")})
      << entry("statusbar", "status:codex", tr("ChatGPT usage"),
               {tr("status bar"), tr("5h"), tr("5-hour"), tr("weekly"), tr("limits"), tr("Codex")})
      << entry("statusbar", "status:gemini", tr("Gemini usage"), {tr("status bar"), tr("limits")})
      << entry("statusbar", "status:opencode", tr("OpenCode usage"),
               {tr("status bar"), tr("limits")})
      << entry("statusbar", "status:antigravity", tr("Antigravity usage"),
               {tr("status bar"), tr("limits"), tr("Gemini")})
      << entry("statusbar", "status:spend", tr("Tokens today"), {tr("status bar"), tr("spend")})
      << entry("statusbar", "status:palette", tr("Command palette shortcut"),
               {tr("status bar"), tr("Ctrl+K"), tr("keyboard")})
      << entry("statusbar", "restore", tr("Restore status bar defaults"), {tr("reset")});

    // Usage
    e << entry("statistics", "period", tr("Usage period"),
               {tr("7 days"), tr("30 days"), tr("year"), tr("all time")})
      << entry("statistics", "activity", tr("Activity"), {tr("heatmap"), tr("streak"), tr("days")})
      << entry("statistics", "by-model", tr("Usage by model"),
               {tr("models"), tr("tokens"), tr("requests")});

    return e + providerEntries();
}

QList<SettingsEntry> SettingsIndex::providerEntries()
{
    QList<SettingsEntry> e;
    for (const ProviderSpec &spec : providerSpecs()) {
        const bool search = spec.kind == ProviderKind::Search;
        QStringList keywords = {spec.id, tr("provider")};
        if (spec.needsKey())
            keywords << tr("API key");
        if (spec.local)
            keywords << tr("local");
        e.append({search ? QStringLiteral("search") : QStringLiteral("providers"),
                  QStringLiteral("provider:") + spec.id, spec.name, keywords});
    }
    return e;
}

} // namespace skyrix
