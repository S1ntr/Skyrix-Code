#pragma once

#include "tools/Tool.h"

namespace skyrix {

// Line diff summary used by edit previews and transcript meta. Trims the common
// prefix and suffix and reports the changed middle; good enough for previews,
// not a minimal diff.
struct LineDiff {
    int added = 0;
    int removed = 0;
    QString preview; // "- old" / "+ new" lines with a few lines of context
};
LineDiff diffLines(const QString &before, const QString &after, int maxPreviewLines = 60);

class ReadFileTool : public ITool {
public:
    QString name() const override { return QStringLiteral("read_file"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Read; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("eye"); }
    QStringList paths(const QJsonObject &input, const ToolContext &ctx) const override;
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;
    static ToolResult run(const QJsonObject &input, const ToolContext &ctx);
};

class WriteFileTool : public ITool {
public:
    QString name() const override { return QStringLiteral("write_file"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Edit; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("file-diff"); }
    QString preview(const QJsonObject &input, const ToolContext &ctx) const override;
    QStringList paths(const QJsonObject &input, const ToolContext &ctx) const override;
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;
    static ToolResult run(const QJsonObject &input, const ToolContext &ctx);
};

class EditFileTool : public ITool {
public:
    QString name() const override { return QStringLiteral("edit_file"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Edit; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("file-diff"); }
    QString preview(const QJsonObject &input, const ToolContext &ctx) const override;
    QStringList paths(const QJsonObject &input, const ToolContext &ctx) const override;
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;
    static ToolResult run(const QJsonObject &input, const ToolContext &ctx);
    // Applies the edit to `text`; returns an error message, or empty on success.
    static QString apply(QString &text, const QJsonObject &input);
};

class ListDirTool : public ITool {
public:
    QString name() const override { return QStringLiteral("list_dir"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Read; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("folder"); }
    QStringList paths(const QJsonObject &input, const ToolContext &ctx) const override;
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;
    static ToolResult run(const QJsonObject &input, const ToolContext &ctx);
};

class GlobTool : public ITool {
public:
    QString name() const override { return QStringLiteral("glob"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Read; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("search"); }
    QStringList paths(const QJsonObject &input, const ToolContext &ctx) const override;
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;
    static ToolResult run(const QJsonObject &input, const ToolContext &ctx);
    // "**/*.cpp", "src/{a,b}/*.h" → anchored regex over '/'-separated relative paths.
    static QString globToRegex(const QString &glob);
};

class GrepTool : public ITool {
public:
    QString name() const override { return QStringLiteral("grep"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Read; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("search"); }
    QStringList paths(const QJsonObject &input, const ToolContext &ctx) const override;
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;
    static ToolResult run(const QJsonObject &input, const ToolContext &ctx);
};

} // namespace skyrix
