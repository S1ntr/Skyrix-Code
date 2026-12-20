#pragma once

#include <QObject>

#include <functional>

#include "providers/ProviderCatalog.h"

class QNetworkAccessManager;

namespace skyrix {

struct ConnectResult {
    enum class Status { Ok, InvalidKey, Unreachable, Error };
    Status status = Status::Error;
    QString message;
    QList<ModelInfo> models; // model providers only, straight from the provider API
    QString baseUrl;         // the address that answered when it differs from the one given
    int httpStatus = 0;      // of the failed request (0: no HTTP answer)
};

// Verifies credentials against the provider itself and fetches its model list.
// Nothing is stored here; the caller saves the key only after Status::Ok.
class ProviderConnector : public QObject {
    Q_OBJECT
public:
    explicit ProviderConnector(QNetworkAccessManager *nam, QObject *parent = nullptr);

    void verify(const ProviderSpec &spec, const QString &key, const QString &baseUrl,
                std::function<void(ConnectResult)> done);
    void fetchModels(const ProviderSpec &spec, const QString &key, const QString &baseUrl,
                     std::function<void(ConnectResult)> done);

    static ConnectResult classify(const ProviderSpec &spec, int httpStatus, int networkError,
                                  const QByteArray &body, const QString &errorString);

private:
    void checkKey(const ProviderSpec &spec, const QString &key, const QString &baseUrl,
                  const ConnectResult &listed, const std::function<void(ConnectResult)> &done);
    void fetchPage(const ProviderSpec &spec, const QString &key, const QString &baseUrl,
                   const QString &cursor, QList<ModelInfo> acc, int pagesLeft,
                   std::function<void(ConnectResult)> done);

    QNetworkAccessManager *m_nam;
};

} // namespace skyrix
