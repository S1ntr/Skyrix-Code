#include "app/ModelReleaseFeed.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSaveFile>

namespace skyrix {

namespace {

constexpr qint64 kMaxAgeSecs = qint64(6) * 3600;

bool sameModels(const QList<ReleasedModel> &a, const QList<ReleasedModel> &b)
{
    if (a.size() != b.size())
        return false;
    for (qsizetype i = 0; i < a.size(); ++i)
        if (a[i].id != b[i].id || a[i].contextWindow != b[i].contextWindow ||
            a[i].maxOutputTokens != b[i].maxOutputTokens)
            return false;
    return true;
}

} // namespace

ModelReleaseFeed::ModelReleaseFeed(QNetworkAccessManager *nam, QString cacheFile, QObject *parent)
    : QObject(parent), m_nam(nam), m_cacheFile(std::move(cacheFile)),
      m_url(QString::fromLatin1(modelreleases::kCatalogUrl))
{
    m_timer.setInterval(3600 * 1000);
    connect(&m_timer, &QTimer::timeout, this, &ModelReleaseFeed::fetchIfDue);
}

ModelReleaseFeed::~ModelReleaseFeed()
{
    if (m_reply)
        m_reply->abort();
}

void ModelReleaseFeed::start()
{
    loadCache();
    QTimer::singleShot(5000, this, &ModelReleaseFeed::fetchIfDue);
    m_timer.start();
}

void ModelReleaseFeed::loadCache()
{
    QFile f(m_cacheFile);
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    m_etag = o.value(QLatin1String("etag")).toString().toUtf8();
    m_fetchedAt =
        QDateTime::fromString(o.value(QLatin1String("fetchedAt")).toString(), Qt::ISODate);
    // Stored in the catalog's own shape, so one parser reads both.
    const QByteArray catalog = QJsonDocument(o.value(QLatin1String("catalog")).toObject()).toJson();
    setModels(modelreleases::parseClaude(catalog));
}

void ModelReleaseFeed::saveCache() const
{
    QJsonObject models;
    for (const ReleasedModel &m : m_models)
        models.insert(m.id,
                      QJsonObject{{"id", m.id},
                                  {"release_date", m.released.toString(Qt::ISODate)},
                                  {"limit", QJsonObject{{"context", double(m.contextWindow)},
                                                        {"output", double(m.maxOutputTokens)}}}});
    const QJsonObject o{{"etag", QString::fromUtf8(m_etag)},
                        {"fetchedAt", m_fetchedAt.toString(Qt::ISODate)},
                        {"catalog", QJsonObject{{"anthropic", QJsonObject{{"models", models}}}}}};
    QDir().mkpath(QFileInfo(m_cacheFile).absolutePath());
    QSaveFile f(m_cacheFile);
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
    f.commit();
}

void ModelReleaseFeed::fetchIfDue()
{
    if (m_fetchedAt.isValid() && m_fetchedAt.secsTo(QDateTime::currentDateTimeUtc()) < kMaxAgeSecs)
        return;
    fetch();
}

void ModelReleaseFeed::fetch()
{
    if (fetching() || !m_nam)
        return;
    QNetworkRequest req(m_url);
    req.setRawHeader("User-Agent", "SkyrixCode");
    req.setRawHeader("Accept", "application/json");
    if (!m_etag.isEmpty() && !m_models.isEmpty())
        req.setRawHeader("If-None-Match", m_etag);
    req.setTransferTimeout(60000);
    m_reply = m_nam->get(req);
    connect(m_reply, &QNetworkReply::finished, this, &ModelReleaseFeed::finishFetch);
}

void ModelReleaseFeed::finishFetch()
{
    QNetworkReply *reply = m_reply;
    m_reply = nullptr;
    if (!reply)
        return;
    reply->deleteLater();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 304) { // unchanged since the cached copy
        m_fetchedAt = QDateTime::currentDateTimeUtc();
        saveCache();
        return;
    }
    // Offline or a bad answer: the cached list stays, the next hourly check tries again.
    if (reply->error() != QNetworkReply::NoError || status != 200)
        return;
    const QList<ReleasedModel> models = modelreleases::parseClaude(reply->readAll());
    if (models.isEmpty())
        return; // not the catalog we know: keep what there is
    m_etag = reply->rawHeader("ETag");
    m_fetchedAt = QDateTime::currentDateTimeUtc();
    setModels(models);
    saveCache();
}

void ModelReleaseFeed::setModels(const QList<ReleasedModel> &models)
{
    if (sameModels(models, m_models))
        return;
    m_models = models;
    emit changed();
}

} // namespace skyrix
