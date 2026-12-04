#pragma once

#include <QNetworkAccessManager>
#include <QPointer>
#include <QTimer>

#include <functional>
#include <memory>

#include "tools/Tool.h"

class QNetworkReply;

namespace skyrix {

// A web search backend the user connected (Settings → Providers → Web search).
struct SearchEndpoint {
    QString id;      // brave | tavily | exa | serper | searxng | duckduckgo
    QString baseUrl; // empty = the provider's default
    QString key;     // empty for keyless backends
};

struct SearchHit {
    QString title;
    QString url;
    QString snippet;
};

// Downloads a page and returns readable text (HTML → Markdown, scripts/styles
// dropped). Size and time limited.
class WebFetchTool : public ITool {
public:
    QString name() const override { return QStringLiteral("web_fetch"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Network; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("globe"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;

    static QString htmlToText(const QByteArray &html);

private:
    std::unique_ptr<QNetworkAccessManager> m_nam;
};

// Searches the web: connected keyed providers first (the user chose them), then
// keyless DuckDuckGo, falling through on errors and rate limits.
class WebSearchTool : public ITool {
public:
    using EndpointSource = std::function<QList<SearchEndpoint>()>;

    QString name() const override { return QStringLiteral("web_search"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Network; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("search"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;

    void setEndpointSource(EndpointSource source) { m_endpoints = std::move(source); }
    // Tests: DuckDuckGo HTML endpoint.
    void setDuckDuckGoUrl(const QString &url) { m_ddgUrl = url; }

    static QList<SearchHit> parseDuckDuckGo(const QByteArray &html);
    static QList<SearchHit> parseJson(const QString &providerId, const QByteArray &json);
    static QString format(const QList<SearchHit> &hits);

private:
    std::unique_ptr<QNetworkAccessManager> m_nam;
    EndpointSource m_endpoints;
    QString m_ddgUrl = QStringLiteral("https://html.duckduckgo.com/html/");
};

class NetworkJob : public ToolJob {
    Q_OBJECT
public:
    using Handler = std::function<void(QNetworkReply *, NetworkJob *)>;
    NetworkJob(QObject *parent) : ToolJob(parent) {}
    void watch(QNetworkReply *reply, int timeoutMs, Handler onDone);
    void cancel() override;
    void done(const ToolResult &r);

private:
    QPointer<QNetworkReply> m_reply;
    QTimer m_timeout;
    bool m_done = false;
};

} // namespace skyrix
