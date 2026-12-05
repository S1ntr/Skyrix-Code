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
    BrowserJob(IBrowser *browser, const QString &action, const QJsonObject &args, QObject *parent)
        : ToolJob(parent)
    {
        QPointer<BrowserJob> self(this);
        QTimer::singleShot(0, this, [self, browser, action, args] {
            if (!self || self->m_cancelled)
                return;
            if (!browser) {
                emit self->finished(
                    {QStringLiteral("The browser is not available in this build of Skyrix."), true,
                     QObject::tr("unavailable")});
                return;
            }
            browser->request(action, args, [self](const BrowserReply &r) {
                if (!self || self->m_cancelled)
                    return;
                if (r.ok)
                    emit self->finished({r.text, false, QObject::tr("done")});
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
            "images, fetch/XHR): HTTP status, type, size and time, failed ones first.");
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
        return ToolKind::Read;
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
        return QObject::tr("Read the network requests");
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
        break;
    }
    if (!invalid.isEmpty())
        return new ImmediateJob({invalid, true, QObject::tr("error")}, parent);
    return new BrowserJob(m_browser ? m_browser() : nullptr, action, args, parent);
}

std::vector<std::unique_ptr<ITool>> BrowserTool::all(const Source &browser)
{
    std::vector<std::unique_ptr<ITool>> out;
    for (Action a : {Action::Open, Action::Snapshot, Action::Click, Action::Type, Action::Eval,
                     Action::Console, Action::Network})
        out.push_back(std::make_unique<BrowserTool>(a, browser));
    return out;
}

} // namespace skyrix
