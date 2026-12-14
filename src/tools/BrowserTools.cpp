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

// A whole number from a number or a numeric string ("12", "12.0", "e12" → 12); 0 when none.
int intOf(const QJsonValue &v)
{
    if (v.isDouble())
        return int(v.toDouble());
    if (v.isString()) {
        static const QRegularExpression number(
            QStringLiteral(R"(^\s*[a-zA-Z#]{0,3}\s*(-?\d+(?:\.\d+)?)\s*(?:px)?\s*$)"));
        const auto m = number.match(v.toString());
        if (m.hasMatch())
            return int(m.captured(1).toDouble());
    }
    return 0;
}

bool hasNumber(const QJsonValue &v)
{
    return v.isDouble() || (v.isString() && !v.toString().trimmed().isEmpty() &&
                            (intOf(v) != 0 || v.toString().trimmed().startsWith(QLatin1Char('0'))));
}

bool boolOf(const QJsonValue &v)
{
    if (v.isBool())
        return v.toBool();
    if (v.isDouble())
        return v.toDouble() != 0;
    const QString s = v.toString().trimmed().toLower();
    return s == QLatin1String("true") || s == QLatin1String("yes") || s == QLatin1String("1");
}

// The first of `keys` the input has.
QJsonValue first(const QJsonObject &input, std::initializer_list<const char *> keys)
{
    for (const char *k : keys) {
        const QJsonValue v = input.value(QLatin1String(k));
        if (!v.isUndefined() && !v.isNull())
            return v;
    }
    return {};
}

QString stringOf(const QJsonValue &v)
{
    return v.isDouble() ? QString::number(v.toDouble()) : v.toString();
}

QString urlOf(const QJsonObject &input)
{
    QString url = stringOf(first(input, {"url", "href", "address", "link", "uri"})).trimmed();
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

// The element ref: `ref` (or a name models use for it), a number or "e12"; 0 when none.
int refOf(const QJsonObject &input)
{
    return intOf(
        first(input, {"ref", "element_ref", "elementRef", "element", "element_id", "ref_id"}));
}

// An element given by its text instead of a ref ("Next"), also when a model puts the text in
// `ref`.
QString targetTextOf(const QJsonObject &input)
{
    QString t = stringOf(
        first(input, {"text", "element_text", "label", "name", "target", "selector_text"}));
    const QJsonValue ref = first(input, {"ref", "element"});
    if (t.isEmpty() && ref.isString() && intOf(ref) == 0)
        t = ref.toString();
    return t.trimmed();
}

// A point (pixels of the screenshot): x and y, or coordinate / coordinates: [x, y].
bool pointOf(const QJsonObject &input, int *x, int *y)
{
    const QJsonValue pair = first(input, {"coordinate", "coordinates", "point", "position"});
    if (pair.isArray() && pair.toArray().size() >= 2) {
        *x = intOf(pair.toArray().at(0));
        *y = intOf(pair.toArray().at(1));
        return true;
    }
    if (pair.isObject()) {
        *x = intOf(pair.toObject().value(QStringLiteral("x")));
        *y = intOf(pair.toObject().value(QStringLiteral("y")));
        return true;
    }
    if (hasNumber(input.value(QStringLiteral("x"))) &&
        hasNumber(input.value(QStringLiteral("y")))) {
        *x = intOf(input.value(QStringLiteral("x")));
        *y = intOf(input.value(QStringLiteral("y")));
        return true;
    }
    return false;
}

QString scriptOf(const QJsonObject &input)
{
    return stringOf(first(input, {"script", "expression", "code", "js", "javascript", "function",
                                  "source", "command"}));
}

QString keysOf(const QJsonObject &input)
{
    const QJsonValue v = first(input, {"keys", "key", "combo", "shortcut", "text"});
    if (v.isArray()) { // ["Control", "a"]
        QStringList parts;
        for (const auto &p : v.toArray())
            parts << p.toString();
        return parts.join(QLatin1Char('+'));
    }
    return stringOf(v);
}

QString typedTextOf(const QJsonObject &input)
{
    return stringOf(first(input, {"text", "value", "content", "input", "string"}));
}

// Wait time in seconds: `seconds`, or time / timeout / duration (ms when it is large).
int secondsOf(const QJsonObject &input, int fallback)
{
    const QJsonValue s = input.value(QStringLiteral("seconds"));
    if (hasNumber(s))
        return intOf(s);
    const QJsonValue v = first(input, {"time", "timeout", "duration", "delay", "wait"});
    if (!hasNumber(v))
        return fallback;
    const double d = v.isDouble() ? v.toDouble() : stringOf(v).toDouble();
    return d > 120 ? qRound(d / 1000) : qMax(1, qRound(d));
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
            "behaves after a change. Answers with the page as browser_snapshot reads it.");
    case Action::Snapshot:
        return QStringLiteral(
            "Read the page open in the browser: its title, address, visible text, the "
            "interactive elements numbered as [ref=N] for browser_click, browser_type and the "
            "others (links, buttons, fields, and elements the page made clickable itself, shown "
            "as \"clickable\"), and recent console messages (errors first). A ref stays valid "
            "while its element is on the page; every action reports what it changed, so a new "
            "snapshot is needed only after a big change.");
    case Action::Click:
        return QStringLiteral(
            "Click an element of the page, as the user would: by its `ref` from browser_snapshot "
            "(best), or by its visible `text` (e.g. \"Next\"), or at `x`, `y` (pixels of the "
            "latest browser_screenshot). Answers with what changed on the page (new text, new "
            "or changed elements, a new address), so you see the effect without another "
            "snapshot.");
    case Action::Type:
        return QStringLiteral(
            "Type text into a field of the page: `ref` from browser_snapshot (without one, into "
            "the field that has the focus). Replaces what is there (append: true adds to it); "
            "submit: true presses Enter afterwards. Answers with what changed on the page.");
    case Action::Eval:
        return QStringLiteral(
            "Run JavaScript in the page and get the result as JSON: the value of the last "
            "expression; a function is called; a Promise or `await` is waited for (30 s at "
            "most). For reading state the snapshot does not show. To act, prefer browser_click "
            "and browser_type: they act as the user would.");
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
            "visible, which answer is marked. Read text and refs with browser_snapshot; "
            "browser_click takes x and y in pixels of this picture for what has no ref.");
    case Action::Scroll:
        return QStringLiteral(
            "Scroll the page: by `pixels` (negative scrolls up), or `direction` up or down (a "
            "screenful), or to element `ref` from browser_snapshot, or to `to`: top or bottom.");
    case Action::Press:
        return QStringLiteral(
            "Press a key or a combination in the page, as the user would: Enter, Tab, Escape, "
            "ArrowDown, PageDown, Ctrl+A, Shift+Tab, or one character (y, 2, ý). Goes to the "
            "focused element (click a field first). Answers with what changed on the page.");
    case Action::Hover:
        return QStringLiteral(
            "Move the pointer over an element (menus and tooltips that open on hover): `ref` "
            "from browser_snapshot, or its visible `text`, or `x`, `y` of the screenshot.");
    case Action::Select:
        return QStringLiteral(
            "Choose an option of a <select> element `ref` from the latest browser_snapshot, by "
            "its value or its visible text.");
    case Action::Wait:
        return QStringLiteral(
            "Wait until `text` appears on the page (or until it disappears with gone: true), at "
            "most `seconds` (default 10); without `text`, just wait `seconds`. Actions already "
            "wait for the page to settle: use this only for something slow.");
    case Action::Navigate:
        return QStringLiteral(
            "Go back, forward, or reload the page in the browser (`action`), or open `url`. "
            "Answers with the page once it has loaded.");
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
        props.insert("ref", prop("integer", "Element ref from browser_snapshot (preferred)"));
        props.insert("text", prop("string", "Or: the visible text of the element, e.g. Next"));
        props.insert("x", prop("integer", "Or: x in pixels of the latest browser_screenshot"));
        props.insert("y", prop("integer", "Or: y in pixels of the latest browser_screenshot"));
        break;
    case Action::Type:
        props.insert(
            "ref", prop("integer", "Field ref from browser_snapshot (default: the focused field)"));
        props.insert("text", prop("string", "Text to type"));
        props.insert("submit", prop("boolean", "Press Enter afterwards"));
        props.insert("append",
                     prop("boolean", "Add to what the field holds instead of replacing it"));
        required = {"text"};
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
        props.insert("direction", prop("string", "up or down: a screenful"));
        props.insert("ref", prop("integer", "Element to scroll to"));
        props.insert("to", prop("string", "top or bottom"));
        break;
    case Action::Press:
        props.insert("keys", prop("string", "Key or combination, e.g. Enter, Ctrl+A"));
        required = {"keys"};
        break;
    case Action::Hover:
        props.insert("ref", prop("integer", "Element ref from browser_snapshot (preferred)"));
        props.insert("text", prop("string", "Or: the visible text of the element"));
        props.insert("x", prop("integer", "Or: x in pixels of the latest browser_screenshot"));
        props.insert("y", prop("integer", "Or: y in pixels of the latest browser_screenshot"));
        break;
    case Action::Select:
        props.insert("ref", prop("integer", "The <select> element's ref"));
        props.insert("option", prop("string", "The option's value or visible text"));
        required = {"ref", "option"};
        break;
    case Action::Wait:
        props.insert("text", prop("string", "Text to wait for (none: just wait `seconds`)"));
        props.insert("gone", prop("boolean", "Wait until the text is gone instead"));
        props.insert("seconds", prop("integer", "At most this long (1–60, default 10)"));
        break;
    case Action::Navigate:
        props.insert("action", prop("string", "back, forward or reload"));
        props.insert("url", prop("string", "Or: an address to open"));
        break;
    case Action::Tabs:
        props.insert("action", prop("string", "list (default), new, switch or close"));
        props.insert("index", prop("integer", "Tab number from the list (switch, close)"));
        props.insert("url", prop("string", "Address for a new tab"));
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
    case Action::Hover: {
        const bool click = m_action == Action::Click;
        int x = 0, y = 0;
        if (refOf(input) > 0)
            return (click ? QObject::tr("Click element %1") : QObject::tr("Hover element %1"))
                .arg(refOf(input));
        if (const QString t = targetTextOf(input); !t.isEmpty())
            return (click ? QObject::tr("Click “%1”") : QObject::tr("Hover “%1”")).arg(t.left(60));
        if (pointOf(input, &x, &y))
            return (click ? QObject::tr("Click at %1, %2") : QObject::tr("Hover at %1, %2"))
                .arg(x)
                .arg(y);
        return click ? QObject::tr("Click") : QObject::tr("Hover");
    }
    case Action::Type:
        return refOf(input) > 0 ? QObject::tr("Type into element %1").arg(refOf(input))
                                : QObject::tr("Type into the focused field");
    case Action::Eval:
        return scriptOf(input).simplified().left(100);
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
    case Action::Scroll: {
        const QString to = input.value(QStringLiteral("to")).toString();
        const QString dir = input.value(QStringLiteral("direction")).toString();
        return refOf(input) > 0 ? QObject::tr("Scroll to element %1").arg(refOf(input))
               : !to.isEmpty()  ? QObject::tr("Scroll to the %1").arg(to)
               : !dir.isEmpty() ? QObject::tr("Scroll %1").arg(dir)
                                : QObject::tr("Scroll %1 px")
                                      .arg(intOf(first(input, {"pixels", "amount", "distance"})));
    }
    case Action::Press:
        return keysOf(input);
    case Action::Select:
        return QObject::tr("Choose “%1” in element %2")
            .arg(input.value(QStringLiteral("option")).toString().left(60))
            .arg(refOf(input));
    case Action::Wait: {
        const QString text = stringOf(first(input, {"text", "for", "until"}));
        return text.isEmpty() ? QObject::tr("Wait %1 s").arg(secondsOf(input, 1))
                              : QObject::tr("Wait for “%1”").arg(text.left(60));
    }
    case Action::Navigate:
        return urlOf(input).isEmpty() ? stringOf(first(input, {"action", "direction"}))
                                      : urlOf(input);
    case Action::Tabs:
        return stringOf(first(input, {"action"})).isEmpty() ? QStringLiteral("list")
                                                            : stringOf(first(input, {"action"}));
    }
    return name();
}

QString BrowserTool::preview(const QJsonObject &input, const ToolContext &ctx) const
{
    Q_UNUSED(ctx);
    switch (m_action) {
    case Action::Type:
        return refOf(input) > 0 ? QObject::tr("Type “%1” into element %2")
                                      .arg(typedTextOf(input).left(200))
                                      .arg(refOf(input))
                                : QObject::tr("Type “%1” into the focused field")
                                      .arg(typedTextOf(input).left(200));
    case Action::Eval:
        return scriptOf(input).left(2000);
    default:
        return title(input);
    }
}

// Only web pages: file:, javascript:, view-source:, chrome: … would let the agent read files
// outside the project (open + snapshot) without being asked. "" when `url` may be opened.
static QString refusedUrl(const QString &url)
{
    const QUrl u(url);
    const QString scheme = u.scheme().toLower();
    if (scheme == QLatin1String("http") || scheme == QLatin1String("https") ||
        u.toString() == QLatin1String("about:blank"))
        return {};
    return QStringLiteral("Only http and https pages can be opened (not %1:). "
                          "Read local files with the file tools.")
        .arg(scheme);
}

ToolJob *BrowserTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    // Models name arguments their own way (x/y for a click, `expression` for a script, `key`
    // for a key, numbers as strings): the common ones are understood, not refused.
    QJsonObject args;
    QString action;
    QString invalid;
    const int ref = refOf(input);
    auto aimAt = [&](const char *what) {
        int x = 0, y = 0;
        args.insert("ref", ref);
        if (ref > 0)
            return;
        if (const QString t = targetTextOf(input); !t.isEmpty()) {
            args.insert("target", t);
            return;
        }
        if (pointOf(input, &x, &y) && x >= 0 && y >= 0) {
            args.insert("x", x);
            args.insert("y", y);
            return;
        }
        invalid = QStringLiteral("Say which element to %1: `ref` from browser_snapshot, or its "
                                 "visible `text`, or `x` and `y` in pixels of the screenshot.")
                      .arg(QLatin1String(what));
    };
    switch (m_action) {
    case Action::Open:
        action = QStringLiteral("open");
        args.insert("url", urlOf(input));
        invalid = urlOf(input).isEmpty() ? QStringLiteral("Give the address to open in `url`.")
                                         : refusedUrl(urlOf(input));
        break;
    case Action::Snapshot:
        action = QStringLiteral("snapshot");
        break;
    case Action::Click:
        action = QStringLiteral("click");
        aimAt("click");
        break;
    case Action::Hover:
        action = QStringLiteral("hover");
        aimAt("hover");
        break;
    case Action::Type: {
        action = QStringLiteral("type");
        const QJsonValue text = first(input, {"text", "value", "content", "input", "string"});
        args.insert("ref", ref);
        args.insert("text", typedTextOf(input));
        args.insert("submit",
                    boolOf(first(input, {"submit", "enter", "press_enter", "pressEnter"})));
        args.insert("append", boolOf(first(input, {"append", "add"})));
        if (text.isUndefined() || text.isNull())
            invalid = QStringLiteral("Give the text to type in `text`.");
        break;
    }
    case Action::Eval:
        action = QStringLiteral("eval");
        args.insert("script", scriptOf(input));
        if (scriptOf(input).trimmed().isEmpty())
            invalid = QStringLiteral("Give the JavaScript to run in `script`.");
        break;
    case Action::Console:
        action = QStringLiteral("console");
        args.insert("errorsOnly", boolOf(first(input, {"errors_only", "errorsOnly", "errors"})));
        break;
    case Action::Network:
        action = QStringLiteral("network");
        args.insert("url", stringOf(first(input, {"url", "filter"})).trimmed());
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
        int w = intOf(input.value(QStringLiteral("width")));
        int h = intOf(input.value(QStringLiteral("height")));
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
    case Action::Scroll: {
        action = QStringLiteral("scroll");
        QString to = input.value(QStringLiteral("to")).toString().trimmed().toLower();
        int pixels = intOf(first(input, {"pixels", "amount", "distance", "delta", "dy", "y"}));
        const QString dir = stringOf(first(input, {"direction", "dir"})).trimmed().toLower();
        if (dir == QLatin1String("top") || dir == QLatin1String("bottom"))
            to = dir;
        else if (dir == QLatin1String("up") || dir == QLatin1String("down"))
            pixels = (dir == QLatin1String("up") ? -1 : 1) * (pixels != 0 ? qAbs(pixels) : 600);
        else if (!dir.isEmpty())
            invalid = QStringLiteral("`direction` is up or down.");
        args.insert("ref", ref);
        args.insert("pixels", pixels);
        args.insert("to", to);
        if (invalid.isEmpty() && ref <= 0 && pixels == 0 && to.isEmpty())
            invalid = QStringLiteral(
                "Give `pixels`, `direction` (up, down), `ref` or `to` (top, bottom).");
        break;
    }
    case Action::Press:
        action = QStringLiteral("press");
        args.insert("keys", keysOf(input));
        if (keysOf(input).isEmpty())
            invalid = QStringLiteral("Give the key to press in `keys`, e.g. Enter.");
        break;
    case Action::Select:
        action = QStringLiteral("select");
        args.insert("ref", ref);
        args.insert("option",
                    stringOf(first(input, {"option", "value", "label", "text", "values"})));
        if (ref <= 0)
            invalid = QStringLiteral("Give the <select> element's ref in `ref`.");
        break;
    case Action::Wait: {
        action = QStringLiteral("wait");
        const QString text =
            stringOf(first(input, {"text", "for", "until", "textGone", "text_gone"}));
        const bool gone = boolOf(input.value(QStringLiteral("gone"))) ||
                          input.contains(QStringLiteral("textGone")) ||
                          input.contains(QStringLiteral("text_gone"));
        args.insert("text", text);
        args.insert("gone", gone);
        args.insert("seconds", qBound(1, secondsOf(input, text.isEmpty() ? 1 : 10), 60));
        break;
    }
    case Action::Navigate: {
        const QString a = stringOf(first(input, {"action", "direction"})).trimmed().toLower();
        if (a.isEmpty() && !urlOf(input).isEmpty()) { // an address: opened
            action = QStringLiteral("open");
            args.insert("url", urlOf(input));
            invalid = refusedUrl(urlOf(input));
            break;
        }
        action = QStringLiteral("navigate");
        args.insert("action", a == QLatin1String("refresh") ? QStringLiteral("reload") : a);
        if (!QStringList{"back", "forward", "reload", "refresh"}.contains(a))
            invalid = QStringLiteral("`action` is back, forward or reload (or give a `url`).");
        break;
    }
    case Action::Tabs: {
        action = QStringLiteral("tabs");
        QString a = stringOf(first(input, {"action", "op"})).trimmed().toLower();
        if (a.isEmpty())
            a = QStringLiteral("list");
        args.insert("action", a);
        args.insert("index", intOf(first(input, {"index", "tab", "number"})));
        args.insert("url", urlOf(input));
        if (!QStringList{"list", "new", "switch", "close"}.contains(a))
            invalid = QStringLiteral("`action` is list, new, switch or close.");
        if (a == QLatin1String("new") && !urlOf(input).isEmpty())
            if (const QString why = refusedUrl(urlOf(input)); !why.isEmpty())
                invalid = QStringLiteral("Only http and https pages can be opened.");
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
