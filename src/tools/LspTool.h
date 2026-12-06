#pragma once

#include <QPointer>

#include "lsp/LspHost.h"
#include "tools/Tool.h"

namespace skyrix {

// `lsp`: what the project's language server knows about code: diagnostics of a file, where a
// symbol is defined, every reference to it, its type and docs (hover), a file's outline.
// Positions are 1-based (line, character), like the line numbers read_file shows.
class LspTool : public ITool {
public:
    explicit LspTool(LspHost *host) : m_host(host) {}
    QString name() const override { return QStringLiteral("lsp"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Read; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("code"); }
    QStringList paths(const QJsonObject &input, const ToolContext &ctx) const override;
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;

    // Formatting, public for tests. Paths relative to `root` when inside it.
    static QString formatDiagnostics(const QList<LspDiagnostic> &list, int max = 50);
    static QString formatLocations(const QJsonValue &result, const QString &root, int max = 100);
    static QString formatHover(const QJsonValue &result);
    static QString formatSymbols(const QJsonValue &result);

private:
    QPointer<LspHost> m_host;
};

// `lsp_rename`: renames a symbol everywhere the language server knows it is used (its
// WorkspaceEdit, applied to the files inside the project).
class LspRenameTool : public ITool {
public:
    explicit LspRenameTool(LspHost *host) : m_host(host) {}
    QString name() const override { return QStringLiteral("lsp_rename"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Edit; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("pencil"); }
    QStringList paths(const QJsonObject &input, const ToolContext &ctx) const override;
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;

    // Applies a WorkspaceEdit (changes or documentChanges) to files inside `root`; returns
    // the changed files relative to it, or an error.
    static QStringList applyWorkspaceEdit(const QJsonObject &edit, const QString &root,
                                          QString *error, int *count = nullptr,
                                          const std::function<void(const QString &)> &before = {});

private:
    QPointer<LspHost> m_host;
};

} // namespace skyrix
