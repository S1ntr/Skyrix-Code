#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QTimer>

#include "providers/ProviderTypes.h"
#include "providers/claude_cli/ClaudeCliProvider.h"

namespace skyrix::claudecli {

// What the official CLI says about an account without running a turn: the models its
// plan offers and how much of the plan limits is used. Asked over the CLI's own control
// protocol (`-p --input-format stream-json`, requests `initialize` and `get_usage`, as
// the Claude Agent SDK does): no message is sent to a model and no quota is spent.
struct AccountInfo {
    bool ok = false;
    QString plan;      // subscription type, e.g. "pro"
    QJsonArray models; // as reported (modelsFrom() reads them)
    LimitReport limits;
};

class InfoRequest : public QObject {
    Q_OBJECT
public:
    InfoRequest(const AccountRef &account, const QString &workingDir, QObject *parent = nullptr);
    ~InfoRequest() override;
    void start();

    // Newest generation first, grouped by family: Fable, Opus, Sonnet, Haiku, then others.
    // Skips the "default" entry (it repeats a listed model). `plan` marks models that the
    // plan only serves with usage credits.
    static QList<ModelInfo> modelsFrom(const QJsonArray &reported, const QString &plan);
    static LimitReport limitsFrom(const QJsonObject &rateLimits);

signals:
    void finished(const skyrix::claudecli::AccountInfo &info); // once; then delete the request

private:
    void onReadyRead();
    void done(bool ok);

    AccountRef m_account;
    QProcess m_process;
    QTimer m_timeout;
    QByteArray m_buffer;
    AccountInfo m_info;
    bool m_models = false;
    bool m_usage = false;
    bool m_done = false;
};

} // namespace skyrix::claudecli
