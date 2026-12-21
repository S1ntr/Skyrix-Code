#pragma once

#include <QDateTime>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>

#include "core/ModelReleases.h"

class QNetworkAccessManager;
class QNetworkReply;

namespace skyrix {

// Where Skyrix learns which Claude models are out, independent of any account or installed
// CLI.
class IModelReleaseSource {
public:
    virtual ~IModelReleaseSource() = default;
    // Newest first; empty until the first answer (or the cache) is there.
    virtual QList<ReleasedModel> claudeModels() const = 0;
};

// The public model catalog (models.dev), read in the background: at start from the cached
// copy, then from the network when the copy is older than six hours, checked every hour.
// The cache (catalog's Claude part + ETag) lives in `cacheFile`, so a fresh model stays known
// offline and an unchanged catalog costs only a 304.
class ModelReleaseFeed : public QObject, public IModelReleaseSource {
    Q_OBJECT
public:
    ModelReleaseFeed(QNetworkAccessManager *nam, QString cacheFile, QObject *parent = nullptr);
    ~ModelReleaseFeed() override;

    QList<ReleasedModel> claudeModels() const override { return m_models; }
    QDateTime fetchedAt() const { return m_fetchedAt; }
    bool fetching() const { return m_reply != nullptr; }

    void setUrl(const QUrl &url) { m_url = url; } // tests
    void loadCache();
    void fetch();
    void fetchIfDue();
    // Real runs: the cache now, a fetch soon after start, then a check every hour.
    void start();

signals:
    void changed(); // the list of models differs from before

private:
    void finishFetch();
    void saveCache() const;
    void setModels(const QList<ReleasedModel> &models);

    QNetworkAccessManager *m_nam = nullptr;
    QString m_cacheFile;
    QUrl m_url;
    QList<ReleasedModel> m_models;
    QByteArray m_etag;
    QDateTime m_fetchedAt;
    QPointer<QNetworkReply> m_reply;
    QTimer m_timer;
};

} // namespace skyrix
