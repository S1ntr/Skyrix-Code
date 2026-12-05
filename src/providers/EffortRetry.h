#pragma once

#include <QPointer>
#include <QSet>

#include <functional>
#include <memory>

#include "providers/IProvider.h"

namespace skyrix {

// Which models refused a reasoning setting (as their own API said): learned once, kept
// (`save` stores it between runs). Keys are "provider/model".
class EffortMemory {
public:
    bool rejected(const QString &key) const { return m_rejected.contains(key); }
    void reject(const QString &key);
    void load(const QStringList &keys) { m_rejected = QSet<QString>(keys.cbegin(), keys.cend()); }
    std::function<void(const QStringList &)> save;

private:
    QSet<QString> m_rejected;
};

// A model call that sends a reasoning setting the API does not report support for. When the
// API refuses it (an error naming `param` before any answer), the model is remembered as
// without it and the call is made again without it; the refusal never reaches the user.
class EffortRetryStream : public ProviderStream {
    Q_OBJECT
public:
    using Factory = std::function<ProviderStream *(bool withEffort, QObject *parent)>;
    EffortRetryStream(Factory factory, QString param, std::function<void()> onRejected,
                      QObject *parent);
    void cancel() override;
    // Whether an error event is the API refusing `param`.
    static bool refuses(const AgentEvent &e, const QString &param);

private:
    void attach(ProviderStream *inner);
    Factory m_factory;
    QString m_param;
    std::function<void()> m_onRejected;
    QPointer<ProviderStream> m_inner;
    bool m_withEffort = true;
    bool m_answered = false; // content came: errors are the turn's own
};

} // namespace skyrix
