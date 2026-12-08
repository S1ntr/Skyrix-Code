#include "tools/BrowserTools.h"

#include <QJsonArray>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>

#include "core/BrowserBridge.h"

namespace skyrix {

namespace {

// Runs one browser request; started on the next event loop turn so `finished` is never
// emitted before the agent loop has connected to it.
class BrowserJob : public ToolJob {
public:
    BrowserJob(IBrowser *browser, const QString &session, const QString &action,
               const QJsonObject &args, QObject *parent)
        : ToolJob(parent)
    {
        QPointer<BrowserJob> self(this);
        QTimer::singleShot(0, this, [self, browser, session, action, args] {
            if (!self || self->m_cancelled)
                return;
            if (!browser) {
                emit self->finished(
                    {QStringLiteral("The browser is not available in this build of Skyrix."), true,
                     QObject::tr("unavailable")});
                return;
            }
            browser->request(session, action, args, [self](const BrowserReply &r) {
                if (!self || self->m_cancelled)
                    return;
                if (r.ok)
                    emit self->finished({r.text, false, QObject::tr("done"), r.images});
                else
                    emit self->finished({r.error, true, QObject::tr("error")});
            });
        });
    }
    void cancel() override { m_cancelled = true; }

private:
    bool m_cancelled = false;
};

QString urlOf(const QJsonObject &input)
{
    QString url = input.value(QStringLiteral("url")).toString().trimmed();
    // A scheme of its own (javascript:, file:, …) stays as given so start() can refuse it;
    // "localhost:5173" is a host and a port, not a scheme.
    static const QRegularExpression scheme(QStringLiteral(R"(^[a-zA-Z][a-zA-Z0-9+.-]*:(?!\d))"));
    if (!url.isEmpty() && !scheme.match(url).hasMatch())
        url = (url.startsWith(QLatin1String("localhost")) || url.startsWith(QLatin1String("127."))
                   ? QStringLiteral("http://")
                   : QStringLiteral("https://")) +
              url;
    return url;
}

int refOf(const QJsonObject &input)
{
    const QJsonValue v = input.value(QStringLiteral("ref"));
    return v.isDouble() ? v.toInt() : v.toString().remove(QLatin1Char('e')).toInt();
}

QJsonObject prop(const char *type, const char *description)
{
    return {{"type", QLatin1String(type)}, {"description", QLatin1String(description)}};
}

} // namespace

BrowserTool::BrowserTool(Action action, Source browser)
    : m_action(action), m_browser(std::move(browser))
{
}

QString BrowserTool::name() const
{
    switch (m_action) {
    case Action::Open:
        return QStringLiteral("browser_open");
    case Action::Snapshot:
        return QStringLiteral("browser_snapshot");
    case Action::Click:
        return QStringLiteral("browser_click");
    case Action::Type:
        return QStringLiteral("browser_type");
    case Action::Eval:
        return QStringLiteral("browser_eval");
    case Action::Console:
        return QStringLiteral("browser_console");
    case Action::Network:
        return QStringLiteral("browser_network");
    case Action::Screenshot:
        return QStringLiteral("browser_screenshot");
    case Action::Scroll:
        return QStringLiteral("browser_scroll");
    case Action::Press:
        return QStringLiteral("browser_press");
    case Action::Hover:
        return QStringLiteral("browser_hover");
    case Action::Select:
        return QStringLiteral("browser_select");
    case Action::Wait:
        return QStringLiteral("browser_wait");
    case Action::Navigate:
        return QStringLiteral("browser_navigate");
    case Action::Tabs:
        return QStringLiteral("browser_tabs");
    case Action::Storage:
        return QStringLiteral("browser_storage");
    case Action::StorageSet:
        return QStringLiteral("browser_storage_set");
    case Action::Viewport:
        return QStringLiteral("browser_viewport");
    }
    return {};
}

QString BrowserTool::description() const
{
    switch (m_action) {
    case Action::Open:
        return QStringLiteral(
            "Open a page in the browser next to the chat (the user sees it), e.g. the project's "
            "dev server at http://localhost:5173. Use it to check how the app looks and "
            "behaves after a change. Answers with the page title.");
    case Action::Snapshot:
        return QStringLiteral(
            "Read the page open in the browser: its title, address, visible text, the "
            "interactive elements numbered as [ref=N] for browser_click and browser_type, and "
            "recent console messages (errors first). Take a new snapshot after the page changes: "
            "refs from an older one go stale.");
    case Action::Click:
        return QStringLiteral(
            "Click an element of the page by its ref from the latest browser_snapshot.");
    case Action::Type:
        return QStringLiteral(
            "Type text into a field of the page by its ref from the latest browser_snapshot "
            "(replaces what is there). submit: true presses Enter afterwards.");
    case Action::Eval:
        return QStringLiteral(
            "Run JavaScript in the page and get the result (the value of the last expression, "
            "as JSON). For reading state the snapshot does not show; prefer browser_snapshot.");
    case Action::Console:
        return QStringLiteral(
            "Read the console of the page open in the browser (logs, warnings, errors with their "
            "source line), oldest first, since it was loaded. errors_only: true for errors only.");
    case Action::Network:
        return QStringLiteral(
            "List the requests the page open in the browser made (documents, scripts, styles, "
            "images, fetch/XHR): HTTP status, type, size and time, failed ones first. With "
            "`url` (part of an address), the bodies of the matching fetch/XHR requests and "
            "responses instead, newest first (recorded since the page loaded).");
    case Action::Screenshot:
        return QStringLiteral(
            "Take a screenshot of the page in the browser and see it: layout, colours, what is "
            "visible. Use it to check how a page looks; read text and refs with browser_snapshot.");
    case Action::Scroll:
        return QStringLiteral(
            "Scroll the page: by `pixels` (negative scrolls up), or to element `ref` from the "
            "latest browser_snapshot, or to `to`: top or bottom.");
    case Action::Press:
        return QStringLiteral(
            "Press a key or a combination in the page, as the user would: Enter, Tab, Escape, "
            "ArrowDown, PageDown, Ctrl+A, Shift+Tab … Focus a field first (browser_click) to "
            "type into it.");
    case Action::Hover:
        return QStringLiteral(
            "Move the pointer over element `ref` from the latest browser_snapshot (menus and "
            "tooltips that open on hover).");
    case Action::Select:
        return QStringLiteral(
            "Choose an option of a <select> element `ref` from the latest browser_snapshot, by "
            "its value or its visible text.");
    case Action::Wait:
        return QStringLiteral(
            "Wait until `text` appears on the page (or until it disappears with gone: true), at "
            "most `seconds` (default 10). Use it after an action that loads something.");
    case Action::Navigate:
        return QStringLiteral("Go back, forward, or reload the page in the browser.");
    case Action::Tabs:
        return QStringLiteral(
            "The browser's tabs: list them, open a new one (with `url`), switch to one "
            "(`index` from the list) or close one. The other browser tools act on the agent's "
            "tab.");
    case Action::Storage:
        return QStringLiteral(
            "Read the page's cookies (the ones scripts can see; HttpOnly cookies are not "
            "visible), localStorage and sessionStorage. `area`: cookies, local, session or all "
            "(default); `key` for one entry.");
    case Action::StorageSet:
        return QStringLiteral(
            "Change the page's cookies, localStorage or sessionStorage: `op` set (with `key` and "
            "`value`), remove (`key`) or clear (the whole area). E.g. log out a test user or set "
            "a feature flag, then reload the page.");
    case Action::Viewport:
        return QStringLiteral(
            "Emulate a window size: the page lays out at `width`×`height` CSS pixels (shrunk to "
            "fit the panel if larger), e.g. to check a responsive layout. `preset`: mobile "
            "(390×844), tablet (820×1180), laptop (1280×800) or reset (the panel's own size).");
    }
    return {};
}

QJsonObject BrowserTool::inputSchema() const
{
    QJsonObject props;
    QJsonArray required;
    switch (m_action) {
    case Action::Open:
        props.insert("url", prop("string", "Address to open, e.g. http://localhost:5173"));
        required = {"url"};
        break;
    case Action::Snapshot:
        break;
    case Action::Click:
        props.insert("ref", prop("integer", "Element ref from the latest snapshot"));
        required = {"ref"};
        break;
    case Action::Type:
        props.insert("ref", prop("integer", "Field ref from the latest snapshot"));
        props.insert("text", prop("string", "Text to type"));
        props.insert("submit", prop("boolean", "Press Enter afterwards"));
        required = {"ref", "text"};
        break;
    case Action::Eval:
        props.insert("script", prop("string", "JavaScript; the last expression is the result"));
        required = {"script"};
        break;
    case Action::Console:
        props.insert("errors_only", prop("boolean", "Only errors"));
        break;
    case Action::Network:
        props.insert("url", prop("string", "Part of an address: show those response bodies"));
        break;
    case Action::Screenshot:
        break;
    case Action::Storage:
        props.insert("area", prop("string", "cookies, local, session or all (default)"));
        props.insert("key", prop("string", "Only this entry"));
        break;
    case Action::StorageSet:
        props.insert("area", prop("string", "cookies, local or session"));
        props.insert("op", prop("string", "set, remove or clear"));
        props.insert("key", prop("string", "The entry (set, remove)"));
        props.insert("value", prop("string", "The value (set)"));
        required = {"area", "op"};
        break;
    case Action::Viewport:
        props.insert("width", prop("integer", "Width in CSS pixels"));
        props.insert("height", prop("integer", "Height in CSS pixels"));
        props.insert("preset", prop("string", "mobile, tablet, laptop or reset"));
        break;
    case Action::Scroll:
        props.insert("pixels", prop("integer", "How far to scroll (negative: up)"));
        props.insert("ref", prop("integer", "Element to scroll to"));
        props.insert("to", prop("string", "top or bottom"));
        break;
    case Action::Press:
        props.insert("keys", prop("string", "Key or combination, e.g. Enter, Ctrl+A"));
        required = {"keys"};
        break;
    case Action::Hover:
        props.insert("ref", prop("integer", "Element ref from the latest snapshot"));
        required = {"ref"};
        break;
    case Action::Select:
        props.insert("ref", prop("integer", "The <select> element's ref"));
        props.insert("option", prop("string", "The option's value or visible text"));
        required = {"ref", "option"};
        break;
    case Action::Wait:
        props.insert("text", prop("string", "Text to wait for"));
        props.insert("gone", prop("boolean", "Wait until the text is gone instead"));
        props.insert("seconds", prop("integer", "At most this long (1–60, default 10)"));
        required = {"text"};
        break;
    case Action::Navigate:
        props.insert("action", prop("string", "back, forward or reload"));
        required = {"action"};
        break;
    case Action::Tabs:
        props.insert("action", prop("string", "list, new, switch or close"));
        props.insert("index", prop("integer", "Tab number from the list (switch, close)"));
        props.insert("url", prop("string", "Address for a new tab"));
        required = {"action"};
        break;
    }
    QJsonObject schema{{"type", "object"}, {"properties", props}};
    if (!required.isEmpty())
        schema.insert("required", required);
    return schema;
}

ToolKind BrowserTool::kind() const
{
    switch (m_action) {
    case Action::Open:
        return ToolKind::Network; // reads from the network, changes nothing here
    case Action::Snapshot:
    case Action::Console:
    case Action::Network:
    case Action::Screenshot:
    case Action::Scroll:
    case Action::Hover:
    case Action::Wait:
    case Action::Storage:
    case Action::Viewport:
        return ToolKind::Read; // looks, changes nothing
    case Action::Navigate:
    case Action::Tabs:
        return ToolKind::Network;
    case Action::Press:
    case Action::Select:
    case Action::StorageSet:
        return ToolKind::Execute; // acts in the page: asked for, refused in Plan
    case Action::Click:
    case Action::Type:
    case Action::Eval:
        return ToolKind::Execute; // acts in the page: asked for, refused in Plan
    }
    return ToolKind::Execute;
}

bool BrowserTool::available() const
{
    IBrowser *b = m_browser ? m_browser() : nullptr;
    return b && b->available();
}

QString BrowserTool::title(const QJsonObject &input) const
{
    switch (m_action) {
    case Action::Open:
        return urlOf(input);
    case Action::Snapshot:
        return QObject::tr("Read the page");
    case Action::Click:
        return QObject::tr("Click element %1").arg(refOf(input));
    case Action::Type:
        return QObject::tr("Type into element %1").arg(refOf(input));
    case Action::Eval:
        return input.value(QStringLiteral("script")).toString().simplified().left(100);
    case Action::Console:
        return QObject::tr("Read the console");
    case Action::Network:
        return input.value(QStringLiteral("url")).toString().trimmed().isEmpty()
                   ? QObject::tr("Read the network requests")
                   : QObject::tr("Read the responses of %1")
                         .arg(input.value(QStringLiteral("url")).toString().trimmed().left(80));
    case Action::Storage:
        return QObject::tr("Read the page's storage");
    case Action::StorageSet: {
        const QString op = input.value(QStringLiteral("op")).toString();
        const QString key = input.value(QStringLiteral("key")).toString().left(60);
        const QString area = input.value(QStringLiteral("area")).toString();
        return op == QLatin1String("clear")    ? QObject::tr("Clear %1").arg(area)
               : op == QLatin1String("remove") ? QObject::tr("Remove %1 “%2”").arg(area, key)
                                               : QObject::tr("Set %1 “%2”").arg(area, key);
    }
    case Action::Viewport: {
        const QString preset = input.value(QStringLiteral("preset")).toString();
        if (!preset.isEmpty())
            return preset;
        return QStringLiteral("%1 × %2")
            .arg(input.value(QStringLiteral("width")).toInt())
            .arg(input.value(QStringLiteral("height")).toInt());
    }
    case Action::Screenshot:
        return QObject::tr("Looked at the page");
    case Action::Scroll:
        return refOf(input) > 0 ? QObject::tr("Scroll to element %1").arg(refOf(input))
               : input.value(QStringLiteral("to")).toString().isEmpty()
                   ? QObject::tr("Scroll %1 px").arg(input.value(QStringLiteral("pixels")).toInt())
                   : QObject::tr("Scroll to the %1")
                         .arg(input.value(QStringLiteral("to")).toString());
    case Action::Press:
        return input.value(QStringLiteral("keys")).toString();
    case Action::Hover:
        return QObject::tr("Hover element %1").arg(refOf(input));
    case Action::Select:
        return QObject::tr("Choose “%1” in element %2")
            .arg(input.value(QStringLiteral("option")).toString().left(60))
            .arg(refOf(input));
    case Action::Wait:
        return QObject::tr("Wait for “%1”")
            .arg(input.value(QStringLiteral("text")).toString().left(60));
    case Action::Navigate:
        return input.value(QStringLiteral("action")).toString();
    case Action::Tabs:
        return input.value(QStringLiteral("action")).toString();
    }
    return name();
}

QString BrowserTool::preview(const QJsonObject &input, const ToolContext &ctx) const
{
    Q_UNUSED(ctx);
    switch (m_action) {
    case Action::Type:
        return QObject::tr("Type “%1” into element %2")
            .arg(input.value(QStringLiteral("text")).toString().left(200))
            .arg(refOf(input));
    case Action::Eval:
        return input.value(QStringLiteral("script")).toString().left(2000);
    default:
        return title(input);
    }
}

ToolJob *BrowserTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    Q_UNUSED(ctx);
    QJsonObject args;
    QString action;
    QString invalid;
    switch (m_action) {
    case Action::Open:
        action = QStringLiteral("open");
        args.insert("url", urlOf(input));
        if (urlOf(input).isEmpty()) {
            invalid = QStringLiteral("Give the address to open in `url`.");
        } else {
            // Web pages only. file:, javascript:, view-source:, chrome: … would let the
            // agent read files outside the project (open + snapshot) without being asked.
            const QUrl url(urlOf(input));
            const QString scheme = url.scheme().toLower();
            if (scheme != QLatin1String("http") && scheme != QLatin1String("https") &&
                url.toString() != QLatin1String("about:blank"))
                invalid = QStringLiteral("Only http and https pages can be opened (not %1:). "
                                         "Read local files with the file tools.")
                              .arg(scheme);
        }
        break;
    case Action::Snapshot:
        action = QStringLiteral("snapshot");
        break;
    case Action::Click:
        action = QStringLiteral("click");
        args.insert("ref", refOf(input));
        if (refOf(input) <= 0)
            invalid = QStringLiteral("Give the element's ref from browser_snapshot in `ref`.");
        break;
    case Action::Type:
        action = QStringLiteral("type");
        args.insert("ref", refOf(input));
        args.insert("text", input.value(QStringLiteral("text")).toString());
        args.insert("submit", input.value(QStringLiteral("submit")).toBool());
        if (refOf(input) <= 0)
            invalid = QStringLiteral("Give the field's ref from browser_snapshot in `ref`.");
        break;
    case Action::Eval:
        action = QStringLiteral("eval");
        args.insert("script", input.value(QStringLiteral("script")).toString());
        if (input.value(QStringLiteral("script")).toString().trimmed().isEmpty())
            invalid = QStringLiteral("Give the JavaScript to run in `script`.");
        break;
    case Action::Console:
        action = QStringLiteral("console");
        args.insert("errorsOnly", input.value(QStringLiteral("errors_only")).toBool());
        break;
    case Action::Network:
        action = QStringLiteral("network");
        args.insert("url", input.value(QStringLiteral("url")).toString().trimmed());
        break;
    case Action::Storage: {
        action = QStringLiteral("storage");
        const QString area = input.value(QStringLiteral("area")).toString(QStringLiteral("all"));
        args.insert("area", area.isEmpty() ? QStringLiteral("all") : area);
        args.insert("key", input.value(QStringLiteral("key")).toString());
        if (!QStringList{"all", "cookies", "local", "session", ""}.contains(area))
            invalid = QStringLiteral("`area` is cookies, local, session or all.");
        break;
    }
    case Action::StorageSet: {
        action = QStringLiteral("storage_set");
        const QString area = input.value(QStringLiteral("area")).toString();
        const QString op = input.value(QStringLiteral("op")).toString();
        const QString key = input.value(QStringLiteral("key")).toString();
        args.insert("area", area);
        args.insert("op", op);
        args.insert("key", key);
        args.insert("value", input.value(QStringLiteral("value")).toVariant().toString());
        if (!QStringList{"cookies", "local", "session"}.contains(area))
            invalid = QStringLiteral("`area` is cookies, local or session.");
        else if (!QStringList{"set", "remove", "clear"}.contains(op))
            invalid = QStringLiteral("`op` is set, remove or clear.");
        else if (op != QLatin1String("clear") && key.isEmpty())
            invalid = QStringLiteral("Give the entry's name in `key`.");
        break;
    }
    case Action::Viewport: {
        action = QStringLiteral("viewport");
        const QString preset = input.value(QStringLiteral("preset")).toString().toLower();
        int w = input.value(QStringLiteral("width")).toInt();
        int h = input.value(QStringLiteral("height")).toInt();
        if (preset == QLatin1String("mobile"))
            w = 390, h = 844;
        else if (preset == QLatin1String("tablet"))
            w = 820, h = 1180;
        else if (preset == QLatin1String("laptop"))
            w = 1280, h = 800;
        else if (preset == QLatin1String("reset") || preset == QLatin1String("desktop"))
            w = 0, h = 0;
        else if (!preset.isEmpty())
            invalid = QStringLiteral("`preset` is mobile, tablet, laptop or reset.");
        else if (w < 200 || h < 200 || w > 4000 || h > 4000)
            invalid = QStringLiteral("Give `width` and `height` (200–4000 px) or a `preset`.");
        args.insert("width", w);
        args.insert("height", h);
        break;
    }
    case Action::Screenshot:
        action = QStringLiteral("screenshot");
        break;
    case Action::Scroll:
        action = QStringLiteral("scroll");
        args.insert("ref", refOf(input));
        args.insert("pixels", input.value(QStringLiteral("pixels")).toInt());
        args.insert("to", input.value(QStringLiteral("to")).toString());
        if (refOf(input) <= 0 && input.value(QStringLiteral("pixels")).toInt() == 0 &&
            input.value(QStringLiteral("to")).toString().isEmpty())
            invalid = QStringLiteral("Give `pixels`, `ref` or `to` (top, bottom).");
        break;
    case Action::Press:
        action = QStringLiteral("press");
        args.insert("keys", input.value(QStringLiteral("keys")).toString());
        if (input.value(QStringLiteral("keys")).toString().trimmed().isEmpty())
            invalid = QStringLiteral("Give the key to press in `keys`, e.g. Enter.");
        break;
    case Action::Hover:
        action = QStringLiteral("hover");
        args.insert("ref", refOf(input));
        if (refOf(input) <= 0)
            invalid = QStringLiteral("Give the element's ref from browser_snapshot in `ref`.");
        break;
    case Action::Select:
        action = QStringLiteral("select");
        args.insert("ref", refOf(input));
        args.insert("option", input.value(QStringLiteral("option")).toString());
        if (refOf(input) <= 0)
            invalid = QStringLiteral("Give the <select> element's ref in `ref`.");
        break;
    case Action::Wait:
        action = QStringLiteral("wait");
        args.insert("text", input.value(QStringLiteral("text")).toString());
        args.insert("gone", input.value(QStringLiteral("gone")).toBool());
        args.insert("seconds", qBound(1, input.value(QStringLiteral("seconds")).toInt(10), 60));
        if (input.value(QStringLiteral("text")).toString().isEmpty())
            invalid = QStringLiteral("Give the text to wait for in `text`.");
        break;
    case Action::Navigate: {
        action = QStringLiteral("navigate");
        const QString a = input.value(QStringLiteral("action")).toString();
        args.insert("action", a);
        if (a != QLatin1String("back") && a != QLatin1String("forward") &&
            a != QLatin1String("reload"))
            invalid = QStringLiteral("`action` is back, forward or reload.");
        break;
    }
    case Action::Tabs: {
        action = QStringLiteral("tabs");
        const QString a = input.value(QStringLiteral("action")).toString();
        args.insert("action", a);
        args.insert("index", input.value(QStringLiteral("index")).toInt());
        args.insert("url", urlOf(input));
        if (!QStringList{"list", "new", "switch", "close"}.contains(a))
            invalid = QStringLiteral("`action` is list, new, switch or close.");
        if (a == QLatin1String("new") && !urlOf(input).isEmpty()) {
            const QString scheme = QUrl(urlOf(input)).scheme().toLower();
            if (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
                invalid = QStringLiteral("Only http and https pages can be opened.");
        }
        break;
    }
    }
    if (!invalid.isEmpty())
        return new ImmediateJob({invalid, true, QObject::tr("error")}, parent);
    return new BrowserJob(m_browser ? m_browser() : nullptr, ctx.sessionId, action, args, parent);
}

std::vector<std::unique_ptr<ITool>> BrowserTool::all(const Source &browser)
{
    std::vector<std::unique_ptr<ITool>> out;
    for (Action a : {Action::Open, Action::Snapshot, Action::Click, Action::Type, Action::Eval,
                     Action::Console, Action::Network, Action::Screenshot, Action::Scroll,
                     Action::Press, Action::Hover, Action::Select, Action::Wait, Action::Navigate,
                     Action::Tabs, Action::Storage, Action::StorageSet, Action::Viewport})
        out.push_back(std::make_unique<BrowserTool>(a, browser));
    return out;
}

} // namespace skyrix
