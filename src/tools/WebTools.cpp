#include "tools/WebTools.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTextDocument>
#include <QTextDocumentFragment>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>

namespace skyrix {

namespace {

constexpr qint64 kMaxDownload = 5 * 1024 * 1024;
const char *kUserAgent = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) SkyrixCode/0.1";

QJsonObject prop(const char *type, const QString &description)
{
    return {{"type", QString::fromLatin1(type)}, {"description", description}};
}

QString plain(const QString &html)
{
    return QTextDocumentFragment::fromHtml(html).toPlainText().simplified();
}

QNetworkRequest webRequest(const QUrl &url)
{
    QNetworkRequest req(url);
    req.setRawHeader("user-agent", kUserAgent);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setMaximumRedirectsAllowed(8);
    req.setTransferTimeout(30000);
    return req;
}

QString httpError(QNetworkReply *reply)
{
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    return status > 0 ? QObject::tr("HTTP %1").arg(status) : reply->errorString();
}

} // namespace

// --- NetworkJob --------------------------------------------------------------------

void NetworkJob::watch(QNetworkReply *reply, int timeoutMs, Handler onDone)
{
    m_reply = reply;
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(timeoutMs);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        if (m_reply)
            m_reply->abort();
    });
    connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64) {
        if (received > kMaxDownload && m_reply)
            m_reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, onDone] {
        m_timeout.stop();
        reply->deleteLater();
        if (m_done)
            return;
        onDone(reply, this);
    });
    m_timeout.start();
}

void NetworkJob::cancel()
{
    m_done = true;
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
    }
}

void NetworkJob::done(const ToolResult &r)
{
    if (m_done)
        return;
    m_done = true;
    emit finished(r);
}

// --- web_fetch ---------------------------------------------------------------------

QString WebFetchTool::description() const
{
    return QStringLiteral(
        "Fetch a web page (http/https) and return its readable text as Markdown. Use for "
        "documentation, issues, release notes. At most max_chars characters (default 20000).");
}

QJsonObject WebFetchTool::inputSchema() const
{
    return {{"type", "object"},
            {"properties",
             QJsonObject{{"url", prop("string", "Absolute http(s) URL.")},
                         {"max_chars", prop("integer", "Maximum characters to return.")}}},
            {"required", QJsonArray{"url"}}};
}

QString WebFetchTool::title(const QJsonObject &input) const
{
    return input.value("url").toString();
}

QString WebFetchTool::htmlToText(const QByteArray &html)
{
    QString s = QString::fromUtf8(html);
    static const QRegularExpression drop(
        QStringLiteral("<(script|style|noscript|svg|head|template|iframe)\\b[^>]*>.*?</\\1\\s*>"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    s.remove(drop);
    static const QRegularExpression comments(QStringLiteral("<!--.*?-->"),
                                             QRegularExpression::DotMatchesEverythingOption);
    s.remove(comments);
    QTextDocument doc;
    doc.setHtml(s);
    QString md = doc.toMarkdown(QTextDocument::MarkdownDialectGitHub);
    static const QRegularExpression blank(QStringLiteral("\\n{3,}"));
    md.replace(blank, QStringLiteral("\n\n"));
    return md.trimmed();
}

ToolJob *WebFetchTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    Q_UNUSED(ctx);
    const QUrl url(input.value("url").toString().trimmed());
    const int maxChars = std::clamp(input.value("max_chars").toInt(20000), 500, 100000);
    if (!url.isValid() ||
        (url.scheme() != QLatin1String("http") && url.scheme() != QLatin1String("https")))
        return new ImmediateJob(
            {QObject::tr("Only absolute http(s) URLs can be fetched."), true, QObject::tr("error")},
            parent);
    if (!m_nam)
        m_nam = std::make_unique<QNetworkAccessManager>();
    auto *job = new NetworkJob(parent);
    job->watch(m_nam->get(webRequest(url)), 40000, [maxChars](QNetworkReply *reply, NetworkJob *j) {
        if (reply->error() != QNetworkReply::NoError) {
            j->done({QObject::tr("Could not fetch the page: %1").arg(httpError(reply)), true,
                     httpError(reply)});
            return;
        }
        const QByteArray body = reply->readAll();
        const QString type = reply->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
        QString text;
        if (type.contains(QLatin1String("html")) ||
            (type.isEmpty() && body.trimmed().startsWith('<')))
            text = htmlToText(body);
        else if (type.startsWith(QLatin1String("text/")) || type.contains(QLatin1String("json")) ||
                 type.contains(QLatin1String("xml")) || type.contains(QLatin1String("javascript")))
            text = QString::fromUtf8(body);
        else {
            j->done({QObject::tr("The URL returned %1, which is not text.").arg(type), true,
                     QObject::tr("not text")});
            return;
        }
        const qsizetype total = text.size();
        if (total > maxChars)
            text = text.left(maxChars) + QObject::tr("\n\n[truncated: showing %1 of %2 characters]")
                                             .arg(maxChars)
                                             .arg(total);
        const QUrl finalUrl = reply->url();
        j->done({QObject::tr("Source: %1\n\n%2").arg(finalUrl.toString(), text), false,
                 QObject::tr("%1k chars").arg(std::max<qsizetype>(1, total / 1000))});
    });
    return job;
}

// --- web_search --------------------------------------------------------------------

QString WebSearchTool::description() const
{
    return QStringLiteral(
        "Search the web. Returns titles, URLs and snippets; fetch a result with web_fetch to "
        "read it. Use for current information, documentation and error messages.");
}

QJsonObject WebSearchTool::inputSchema() const
{
    return {{"type", "object"},
            {"properties", QJsonObject{{"query", prop("string", "Search query.")},
                                       {"max_results", prop("integer", "1-10, default 6.")}}},
            {"required", QJsonArray{"query"}}};
}

QString WebSearchTool::title(const QJsonObject &input) const
{
    return input.value("query").toString();
}

QList<SearchHit> WebSearchTool::parseDuckDuckGo(const QByteArray &html)
{
    QList<SearchHit> hits;
    const QString s = QString::fromUtf8(html);
    static const QRegularExpression link(
        QStringLiteral(
            "<a[^>]*class=\"[^\"]*result__a[^\"]*\"[^>]*href=\"([^\"]+)\"[^>]*>(.*?)</a>"),
        QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression snippet(
        QStringLiteral("class=\"[^\"]*result__snippet[^\"]*\"[^>]*>(.*?)</(?:a|div|td)>"),
        QRegularExpression::DotMatchesEverythingOption);
    auto it = link.globalMatch(s);
    while (it.hasNext()) {
        const auto m = it.next();
        QString href = plain(m.captured(1)); // decodes &amp;
        if (href.startsWith(QLatin1String("//")))
            href.prepend(QStringLiteral("https:"));
        const QUrl u(href);
        if (u.path().startsWith(QLatin1String("/y.js")))
            continue; // ad
        const QString target =
            QUrlQuery(u).queryItemValue(QStringLiteral("uddg"), QUrl::FullyDecoded);
        SearchHit h{plain(m.captured(2)), target.isEmpty() ? href : target, {}};
        const auto sm = snippet.match(s, m.capturedEnd());
        const auto next = link.match(s, m.capturedEnd());
        if (sm.hasMatch() && (!next.hasMatch() || sm.capturedStart() < next.capturedStart()))
            h.snippet = plain(sm.captured(1));
        if (!h.title.isEmpty() && h.url.startsWith(QLatin1String("http")))
            hits << h;
    }
    return hits;
}

QList<SearchHit> WebSearchTool::parseJson(const QString &id, const QByteArray &json)
{
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    QJsonArray items;
    QString urlKey = QStringLiteral("url"), snippetKey = QStringLiteral("content");
    if (id == QLatin1String("brave")) {
        items = root.value("web").toObject().value("results").toArray();
        snippetKey = QStringLiteral("description");
    } else if (id == QLatin1String("serper")) {
        items = root.value("organic").toArray();
        urlKey = QStringLiteral("link");
        snippetKey = QStringLiteral("snippet");
    } else if (id == QLatin1String("exa")) {
        items = root.value("results").toArray();
        snippetKey = QStringLiteral("text");
    } else { // tavily, searxng
        items = root.value("results").toArray();
    }
    QList<SearchHit> hits;
    for (const auto &v : items) {
        const QJsonObject o = v.toObject();
        SearchHit h{plain(o.value("title").toString()), o.value(urlKey).toString(),
                    plain(o.value(snippetKey).toString()).left(400)};
        if (!h.url.isEmpty())
            hits << h;
    }
    return hits;
}

QString WebSearchTool::format(const QList<SearchHit> &hits)
{
    QStringList out;
    int n = 0;
    for (const SearchHit &h : hits) {
        out << QStringLiteral("%1. %2\n   %3%4")
                   .arg(++n)
                   .arg(h.title.isEmpty() ? h.url : h.title, h.url,
                        h.snippet.isEmpty() ? QString() : QStringLiteral("\n   ") + h.snippet);
    }
    return out.join(QStringLiteral("\n\n"));
}

namespace {

// Tries endpoints in order until one returns results.
class SearchJob : public NetworkJob {
public:
    SearchJob(QNetworkAccessManager *nam, QList<SearchEndpoint> endpoints, QString ddgUrl,
              QString query, int maxResults, QObject *parent)
        : NetworkJob(parent), m_nam(nam), m_endpoints(std::move(endpoints)),
          m_ddgUrl(std::move(ddgUrl)), m_query(std::move(query)), m_max(maxResults)
    {
        QTimer::singleShot(0, this, [this] { next(); });
    }

private:
    void next()
    {
        if (m_index >= m_endpoints.size()) {
            done({QObject::tr("Web search failed: %1").arg(m_errors.join(QStringLiteral("; "))),
                  true, QObject::tr("failed")});
            return;
        }
        const SearchEndpoint ep = m_endpoints[m_index++];
        QNetworkReply *reply = send(ep);
        if (!reply) {
            next();
            return;
        }
        watch(reply, 25000, [this, ep](QNetworkReply *r, NetworkJob *) {
            if (r->error() != QNetworkReply::NoError) {
                m_errors << QStringLiteral("%1: %2").arg(ep.id, httpError(r));
                next();
                return;
            }
            const QByteArray body = r->readAll();
            QList<SearchHit> hits = ep.id == QLatin1String("duckduckgo")
                                        ? WebSearchTool::parseDuckDuckGo(body)
                                        : WebSearchTool::parseJson(ep.id, body);
            if (hits.isEmpty()) {
                m_errors << QStringLiteral("%1: no results").arg(ep.id);
                next();
                return;
            }
            hits = hits.mid(0, m_max);
            done({QObject::tr("Results from %1 for \"%2\":\n\n%3")
                      .arg(ep.id, m_query, WebSearchTool::format(hits)),
                  false,
                  countText(int(hits.size()), QObject::tr("1 result"), QObject::tr("%1 results"))});
        });
    }

    QNetworkReply *send(const SearchEndpoint &ep)
    {
        auto json = [](const QJsonObject &o) {
            return QJsonDocument(o).toJson(QJsonDocument::Compact);
        };
        auto base = [&](const char *fallback) {
            QString b = ep.baseUrl.isEmpty() ? QString::fromLatin1(fallback) : ep.baseUrl;
            while (b.endsWith(QLatin1Char('/')))
                b.chop(1);
            return b;
        };
        if (ep.id == QLatin1String("duckduckgo")) {
            QUrl url(m_ddgUrl);
            QUrlQuery q;
            q.addQueryItem(QStringLiteral("q"), m_query);
            url.setQuery(q);
            return m_nam->get(webRequest(url));
        }
        if (ep.id == QLatin1String("searxng")) {
            QUrl url(base("") + QStringLiteral("/search"));
            QUrlQuery q;
            q.addQueryItem(QStringLiteral("q"), m_query);
            q.addQueryItem(QStringLiteral("format"), QStringLiteral("json"));
            url.setQuery(q);
            return m_nam->get(webRequest(url));
        }
        if (ep.id == QLatin1String("brave")) {
            QUrl url(base("https://api.search.brave.com") + QStringLiteral("/res/v1/web/search"));
            QUrlQuery q;
            q.addQueryItem(QStringLiteral("q"), m_query);
            q.addQueryItem(QStringLiteral("count"), QString::number(m_max));
            url.setQuery(q);
            QNetworkRequest req = webRequest(url);
            req.setRawHeader("x-subscription-token", ep.key.toUtf8());
            req.setRawHeader("accept", "application/json");
            return m_nam->get(req);
        }
        QNetworkRequest req;
        QByteArray body;
        if (ep.id == QLatin1String("tavily")) {
            req = webRequest(QUrl(base("https://api.tavily.com") + QStringLiteral("/search")));
            req.setRawHeader("authorization", "Bearer " + ep.key.toUtf8());
            body = json({{"query", m_query}, {"max_results", m_max}});
        } else if (ep.id == QLatin1String("exa")) {
            req = webRequest(QUrl(base("https://api.exa.ai") + QStringLiteral("/search")));
            req.setRawHeader("x-api-key", ep.key.toUtf8());
            body = json({{"query", m_query},
                         {"numResults", m_max},
                         {"contents", QJsonObject{{"text", QJsonObject{{"maxCharacters", 400}}}}}});
        } else if (ep.id == QLatin1String("serper")) {
            req = webRequest(QUrl(base("https://google.serper.dev") + QStringLiteral("/search")));
            req.setRawHeader("x-api-key", ep.key.toUtf8());
            body = json({{"q", m_query}, {"num", m_max}});
        } else {
            return nullptr;
        }
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        return m_nam->post(req, body);
    }

    QNetworkAccessManager *m_nam;
    QList<SearchEndpoint> m_endpoints;
    QString m_ddgUrl;
    QString m_query;
    int m_max;
    qsizetype m_index = 0;
    QStringList m_errors;
};

} // namespace

ToolJob *WebSearchTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    Q_UNUSED(ctx);
    const QString query = input.value("query").toString().trimmed();
    if (query.isEmpty())
        return new ImmediateJob({QObject::tr("query is empty."), true, QObject::tr("error")},
                                parent);
    if (!m_nam)
        m_nam = std::make_unique<QNetworkAccessManager>();
    QList<SearchEndpoint> endpoints = m_endpoints ? m_endpoints() : QList<SearchEndpoint>();
    endpoints.erase(
        std::remove_if(endpoints.begin(), endpoints.end(),
                       [](const SearchEndpoint &e) { return e.id == QLatin1String("duckduckgo"); }),
        endpoints.end());
    endpoints.append({QStringLiteral("duckduckgo"), {}, {}}); // keyless fallback, always last
    return new SearchJob(m_nam.get(), endpoints, m_ddgUrl, query,
                         std::clamp(input.value("max_results").toInt(6), 1, 10), parent);
}

} // namespace skyrix
