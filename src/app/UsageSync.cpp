#include "app/UsageSync.h"

#include <QThread>

#include <memory>

#include "core/UsageImport.h"

namespace skyrix {

namespace {
constexpr int kSoonMs = 5000;
constexpr int kRegularMs = 10 * 60 * 1000;
} // namespace

UsageSync::UsageSync(QString dbPath, QString dataDir, QObject *parent)
    : QObject(parent), m_dbPath(std::move(dbPath)), m_dataDir(std::move(dataDir))
{
    m_soon.setSingleShot(true);
    m_soon.setInterval(kSoonMs);
    connect(&m_soon, &QTimer::timeout, this, &UsageSync::run);
    m_regular.setInterval(kRegularMs);
    connect(&m_regular, &QTimer::timeout, this, &UsageSync::run);
}

UsageSync::~UsageSync()
{
    m_cancel = true;
    if (m_thread) {
        m_thread->disconnect(this);
        m_thread->wait();
        delete m_thread;
    }
}

void UsageSync::start()
{
    m_regular.start();
    run();
}

void UsageSync::soon() { m_soon.start(); }

void UsageSync::run()
{
    if (m_thread) {
        m_again = true;
        return;
    }
    auto result = std::make_shared<usageimport::Result>();
    m_thread = QThread::create([this, result, db = m_dbPath, dir = m_dataDir] {
        *result = usageimport::run(db, dir, &m_cancel);
    });
    connect(m_thread, &QThread::finished, this, [this, result] {
        m_thread->deleteLater();
        m_thread = nullptr;
        if (result->changed)
            emit imported();
        emit finished(result->ok);
        if (std::exchange(m_again, false))
            m_soon.start();
    });
    m_thread->start(QThread::LowPriority);
}

} // namespace skyrix
