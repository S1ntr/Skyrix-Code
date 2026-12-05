#include "providers/EffortRetry.h"

namespace skyrix {

void EffortMemory::reject(const QString &key)
{
    if (m_rejected.contains(key))
        return;
    m_rejected.insert(key);
    if (save)
        save(QStringList(m_rejected.cbegin(), m_rejected.cend()));
}

EffortRetryStream::EffortRetryStream(Factory factory, QString param,
                                     std::function<void()> onRejected, QObject *parent)
    : ProviderStream(parent), m_factory(std::move(factory)), m_param(std::move(param)),
      m_onRejected(std::move(onRejected))
{
    attach(m_factory(true, this));
}

bool EffortRetryStream::refuses(const AgentEvent &e, const QString &param)
{
    if (e.type != AgentEvent::Type::Error || e.retryable)
        return false;
    const QString t = e.text.toLower();
    return t.contains(param) &&
           (t.contains(QLatin1String("not supported")) ||
            t.contains(QLatin1String("unsupported")) || t.contains(QLatin1String("invalid")) ||
            t.contains(QLatin1String("unknown")) || t.contains(QLatin1String("not available")) ||
            t.contains(QLatin1String("does not")));
}

void EffortRetryStream::attach(ProviderStream *inner)
{
    m_inner = inner;
    connect(inner, &ProviderStream::event, this, [this, inner](const AgentEvent &e) {
        if (inner != m_inner)
            return;
        if (m_withEffort && !m_answered && refuses(e, m_param)) {
            // Again without it: the failed call's own end is not this stream's.
            m_withEffort = false;
            m_inner = nullptr;
            inner->disconnect(this);
            inner->cancel();
            inner->deleteLater();
            if (m_onRejected)
                m_onRejected();
            attach(m_factory(false, this));
            return;
        }
        if (e.type == AgentEvent::Type::TextDelta || e.type == AgentEvent::Type::ThinkingDelta ||
            e.type == AgentEvent::Type::BlockStart)
            m_answered = true;
        emit event(e);
    });
    connect(inner, &ProviderStream::finished, this,
            [this, inner](bool ok, const QJsonArray &content, const QString &stop) {
                if (inner == m_inner)
                    emit finished(ok, content, stop);
            });
}

void EffortRetryStream::cancel()
{
    if (m_inner)
        m_inner->cancel();
}

} // namespace skyrix
