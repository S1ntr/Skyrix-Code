#pragma once

#include <QObject>
#include <QString>
#include <QTimer>

#include <atomic>

class QThread;

namespace skyrix {

// Keeps the usage records in line with what the official CLIs wrote down (core/UsageImport):
// at start, a moment after each turn, and now and then while the app runs. The reading runs
// on a thread of its own.
class UsageSync : public QObject {
    Q_OBJECT
public:
    UsageSync(QString dbPath, QString dataDir, QObject *parent = nullptr);
    ~UsageSync() override; // stops a run between two files

    // The first run, then regular ones.
    void start();
    // A turn ended: its CLI writes the last figures as it exits.
    void soon();
    bool running() const { return m_thread != nullptr; }

signals:
    // A run changed the records.
    void imported();
    void finished(bool ok);

private:
    void run();

    QString m_dbPath;
    QString m_dataDir;
    QThread *m_thread = nullptr;
    std::atomic_bool m_cancel = false;
    bool m_again = false; // asked for while a run was going on
    QTimer m_soon;
    QTimer m_regular;
};

} // namespace skyrix
