#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QTimer>

namespace skyrix::codexcli {

// A ChatGPT account as the official `codex app-server` reports it (requests `account/read`
// and `account/rateLimits/read` over its JSON-RPC on stdin/stdout). Nothing is sent to a
// model and no quota is spent.
struct CodexAccountInfo {
    bool ok = false;       // the app-server answered
    bool signedIn = false; // a ChatGPT account (or an API key) is set up
    QString email;
    QString plan;         // "plus", "pro", … ; "api key" for an API key
    double fiveHour = -1; // used share of the 5-hour window, 0..1; < 0 unknown
    double weekly = -1;
    QDateTime fiveHourResets, weeklyResets;
    QJsonArray models; // `model/list` data (asked once signed in)
};

// account/read result → signed in, email, plan.
void readCodexAccount(const QJsonObject &result, CodexAccountInfo &info);
// account/rateLimits/read result → the 5-hour and weekly windows (told apart by their length).
void readCodexLimits(const QJsonObject &result, CodexAccountInfo &info);

class CodexInfoRequest : public QObject {
    Q_OBJECT
public:
    CodexInfoRequest(QString executable, QProcessEnvironment env, QObject *parent = nullptr);
    ~CodexInfoRequest() override;
    void start();

signals:
    void finished(const skyrix::codexcli::CodexAccountInfo &info); // once; then delete it

private:
    void send(const QJsonObject &message);
    void onReadyRead();
    void done();

    QString m_executable;
    QProcess *m_process = new QProcess; // no parent: freed by releaseProcess()
    QTimer m_timeout;
    QByteArray m_buffer;
    CodexAccountInfo m_info;
    bool m_account = false, m_limits = false, m_done = false;
    void askModels();
};

} // namespace skyrix::codexcli
