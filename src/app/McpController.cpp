#include "app/McpController.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUrl>

#include "mcp/McpHost.h"

namespace skyrix {

McpController::McpController(McpHost *host, std::function<QString()> currentRoot, QObject *parent)
    : QObject(parent), m_host(host), m_root(std::move(currentRoot))
{
    connect(host, &McpHost::changed, this, [this](const QString &root) {
        if (root == m_root())
            emit changed();
    });
}

QVariantList McpController::servers() const { return m_host->servers(m_root()); }
int McpController::pendingCount() const { return m_host->pendingApprovals(m_root()); }
QStringList McpController::configErrors() const { return m_host->configErrors(m_root()); }
QString McpController::userConfigPath() const { return m_host->userConfigPath(); }

void McpController::approve(const QString &name) { m_host->approve(m_root(), name); }
void McpController::deny(const QString &name) { m_host->deny(m_root(), name); }
void McpController::restart(const QString &name) { m_host->restart(m_root(), name); }

void McpController::openConfig(const QString &scope)
{
    const QString root = m_root();
    const QString path = scope == QLatin1String("project")
                             ? (root.isEmpty() ? QString() : QDir(root).filePath(".mcp.json"))
                             : m_host->userConfigPath();
    if (path.isEmpty())
        return;
    if (!QFileInfo::exists(path)) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        if (f.open(QIODevice::WriteOnly))
            f.write("{\n  \"mcpServers\": {}\n}\n");
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    // Edits are read when a turn starts; re-read now too, for the panel.
    if (!root.isEmpty())
        m_host->ensure(root);
}

} // namespace skyrix
