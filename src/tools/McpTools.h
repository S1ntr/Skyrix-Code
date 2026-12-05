#pragma once

#include <QPointer>

#include "tools/Tool.h"

namespace skyrix {

class McpHost;

// The agent's own handle on MCP: see the servers of the project, add or remove one
// (always with the user's approval, like running a command), and read the resources
// servers offer. Tools of a server it adds are offered from the next model call on.
class McpServersTool : public ITool {
public:
    explicit McpServersTool(McpHost *host) : m_host(host) {}
    QString name() const override { return QStringLiteral("mcp_servers"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Read; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("plug"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;

private:
    QPointer<McpHost> m_host;
};

class McpAddServerTool : public ITool {
public:
    explicit McpAddServerTool(McpHost *host) : m_host(host) {}
    QString name() const override { return QStringLiteral("mcp_add_server"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Execute; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("plug"); }
    QString preview(const QJsonObject &input, const ToolContext &ctx) const override;
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;

    // The .mcp.json entry for the input; error text when it is not usable.
    static QJsonObject entryFor(const QJsonObject &input, QString *error);

private:
    QPointer<McpHost> m_host;
};

class McpRemoveServerTool : public ITool {
public:
    explicit McpRemoveServerTool(McpHost *host) : m_host(host) {}
    QString name() const override { return QStringLiteral("mcp_remove_server"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Execute; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("plug"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;

private:
    QPointer<McpHost> m_host;
};

// resources/list of one server or all; resources/read of one.
class McpResourcesTool : public ITool {
public:
    explicit McpResourcesTool(McpHost *host) : m_host(host) {}
    QString name() const override { return QStringLiteral("mcp_resources"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Read; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("plug"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;

private:
    QPointer<McpHost> m_host;
};

class McpReadResourceTool : public ITool {
public:
    explicit McpReadResourceTool(McpHost *host) : m_host(host) {}
    QString name() const override { return QStringLiteral("mcp_read_resource"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Read; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("plug"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;

private:
    QPointer<McpHost> m_host;
};

} // namespace skyrix
