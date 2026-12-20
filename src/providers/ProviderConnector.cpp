#include "providers/ProviderConnector.h"

#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>

namespace skyrix {

ProviderConnector::ProviderConnector(QNetworkAccessManager *nam, QObject *parent)
    : QObject(parent), m_nam(nam)
{
}

namespace {
QString errorMessageFromBody(const QByteArray &body)
{
    const QJsonDocument doc = QJsonDocument::fromJson(body);
    if (!doc.isObject())
        return {};
    const QJsonObject o = doc.object();
    const QJsonValue err = o.value("error");
    if (err.isObject())
        return err.toObject().value("message").toString();
    if (err.isString())
        return err.toString();
    if (o.contains("detail"))
        return o.value("detail").toVariant().toString();
    return o.value("message").toString();
}
} // namespace

ConnectResult ProviderConnector::classify(const ProviderSpec &spec, int httpStatus,
                                          int networkError, const QByteArray &body,
                                          const QString &errorString)
{
    ConnectResult r;
    r.httpStatus = httpStatus;
    if (httpStatus >= 200 && httpStatus < 300) {
        r.status = ConnectResult::Status::Ok;
        return r;
    }
    const QString detail = errorMessageFromBody(body);
    const QString lower = (detail + QString::fromUtf8(body)).toLower();
    const bool keyWords =
        lower.contains("key") || lower.contains("token") || lower.contains("auth");
    if (httpStatus == 401 || httpStatus == 403 || (httpStatus == 400 && keyWords) ||
        (httpStatus == 422 && keyWords)) {
        r.status = ConnectResult::Status::InvalidKey;
        r.message = QObject::tr("%1 rejected this API key.").arg(spec.name);
        if (!detail.isEmpty())
            r.message += QStringLiteral(" ") + detail;
        return r;
    }
    if (httpStatus == 0 || networkError != 0) {
        r.status = ConnectResult::Status::Unreachable;
        r.message =
            spec.local
                ? QObject::tr("Nothing answered at this address. Is %1 running?").arg(spec.name)
                : QObject::tr("Couldn't reach %1: %2").arg(spec.name, errorString);
        return r;
    }
    r.status = ConnectResult::Status::Error;
    r.message = detail.isEmpty()
                    ? QObject::tr("%1 answered with HTTP %2.").arg(spec.name).arg(httpStatus)
                    : detail;
    return r;
}

void ProviderConnector::verify(const ProviderSpec &spec, const QString &key, const QString &baseUrl,
                               std::function<void(ConnectResult)> done)
{
    // A public model list first, then the key against one of its models.
    if (spec.keyCheckAuthOnly) {
        fetchModels(spec, key, baseUrl, [this, spec, key, baseUrl, done](const ConnectResult &r) {
            if (r.status != ConnectResult::Status::Ok || r.models.isEmpty()) {
                done(r);
                return;
            }
            checkKey(spec, key, baseUrl, r, done);
        });
        return;
    }
    // Providers whose model list needs auth are verified by fetching it.
    if (spec.keyCheckPath.isEmpty()) {
        if (spec.kind == ProviderKind::Model && !spec.modelsPath.isEmpty()) {
            fetchModels(spec, key, baseUrl, std::move(done));
            return;
        }
        ConnectResult ok;
        ok.status = ConnectResult::Status::Ok; // nothing to verify (e.g. DuckDuckGo)
        done(ok);
        return;
    }

    QNetworkRequest req = authorizedRequest(spec, spec.keyCheckPath, key, {}, baseUrl);
    QNetworkReply *reply =
        spec.checkMethod == "POST" ? m_nam->post(req, spec.checkBody) : m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, spec, key, baseUrl, done] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        ConnectResult r = classify(spec, status, int(reply->error()) == 0 || status > 0 ? 0 : 1,
                                   reply->readAll(), reply->errorString());
        if (r.status == ConnectResult::Status::Ok && spec.kind == ProviderKind::Model &&
            !spec.modelsPath.isEmpty()) {
            fetchModels(spec, key, baseUrl, done);
            return;
        }
        done(r);
    });
}

void ProviderConnector::checkKey(const ProviderSpec &spec, const QString &key,
                                 const QString &baseUrl, const ConnectResult &listed,
                                 const std::function<void(ConnectResult)> &done)
{
    QJsonObject body = QJsonDocument::fromJson(spec.checkBody).object();
    body.insert("model", listed.models.first().id);
    QNetworkRequest req = authorizedRequest(spec, spec.keyCheckPath, key, {}, baseUrl);
    QNetworkReply *reply = m_nam->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [reply, spec, listed, done] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401 || status == 403 || status == 0) {
            done(
                classify(spec, status, status > 0 ? 0 : 1, reply->readAll(), reply->errorString()));
            return;
        }
        done(listed); // accepted: the request itself was meant to fail
    });
}

void ProviderConnector::fetchModels(const ProviderSpec &spec, const QString &key,
                                    const QString &baseUrl, std::function<void(ConnectResult)> done)
{
    // The user's own OpenAI-compatible server given without its /v1 part (most are under
    // it, e.g. https://integrate.api.nvidia.com/v1): not found there, try it once with /v1.
    QString base = baseUrl;
    while (base.endsWith(u'/'))
        base.chop(1);
    const bool tryV1 = isCustomProvider(spec.id) && !spec.anthropicApi && !base.isEmpty() &&
                       !base.endsWith(QLatin1String("/v1"));
    if (!tryV1) {
        fetchPage(spec, key, baseUrl, {}, {}, 20, std::move(done));
        return;
    }
    fetchPage(spec, key, baseUrl, {}, {}, 20,
              [this, spec, key, base, done](const ConnectResult &r) {
                  if (r.httpStatus != 404) {
                      done(r);
                      return;
                  }
                  const QString v1 = base + QStringLiteral("/v1");
                  fetchPage(spec, key, v1, {}, {}, 20, [v1, first = r, done](ConnectResult again) {
                      if (again.status != ConnectResult::Status::Ok) {
                          done(first); // the address as given is what the user should see failing
                          return;
                      }
                      again.baseUrl = v1;
                      done(again);
                  });
              });
}

void ProviderConnector::fetchPage(const ProviderSpec &spec, const QString &key,
                                  const QString &baseUrl, const QString &cursor,
                                  QList<ModelInfo> acc, int pagesLeft,
                                  std::function<void(ConnectResult)> done)
{
    QNetworkReply *reply = m_nam->get(
        authorizedRequest(spec, spec.modelsPath, key, nextPageQuery(spec, cursor), baseUrl));
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, spec, key, baseUrl, acc, pagesLeft, done]() mutable {
                reply->deleteLater();
                const int status =
                    reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                const QByteArray body = reply->readAll();
                ConnectResult r =
                    classify(spec, status, status > 0 ? 0 : 1, body, reply->errorString());
                if (r.status != ConnectResult::Status::Ok) {
                    done(r);
                    return;
                }
                QString next;
                acc += parseModels(spec, QJsonDocument::fromJson(body).object(), &next);
                if (!next.isEmpty() && pagesLeft > 1) {
                    fetchPage(spec, key, baseUrl, next, acc, pagesLeft - 1, done);
                    return;
                }
                r.models = acc;
                done(r);
            });
}

} // namespace skyrix
