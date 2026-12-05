#pragma once

#include <QStringList>

#include <functional>
#include <memory>
#include <vector>

#include "tools/Tool.h"

namespace skyrix {

// The agent's git tools: reading (status, diff, log) asks nothing; committing, branching
// and pull requests (GitHub CLI `gh`) wait for the user's approval like shell commands.
// Each runs `git` / `gh` directly with an argument list (no shell) in the project root.

struct GitStep {
    QString program; // "git" | "gh"
    QStringList args;
};
// What the steps printed (stdout, stderr) and their exit codes, in order; a failed step
// ends the run.
struct GitOutput {
    QList<QByteArray> out;
    QList<QByteArray> err;
    QList<int> codes;
    bool failedToStart = false;
};
using GitFinish = std::function<ToolResult(const GitOutput &)>;

// Runs the steps one after another (each with a timeout) and finishes with `finish`.
ToolJob *startGitJob(const QList<GitStep> &steps, const ToolContext &ctx, GitFinish finish,
                     QObject *parent);

// +/- line counts of a unified diff ("+12 −3").
QString diffStat(const QString &diff);

class GitStatusTool : public ITool {
public:
    QString name() const override { return QStringLiteral("git_status"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Read; }
    QString title(const QJsonObject &) const override { return QStringLiteral("git status"); }
    QString icon() const override { return QStringLiteral("git-branch"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;
};

class GitDiffTool : public ITool {
public:
    QString name() const override { return QStringLiteral("git_diff"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Read; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("file-diff"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;
    static QStringList arguments(const QJsonObject &input);
};

class GitLogTool : public ITool {
public:
    QString name() const override { return QStringLiteral("git_log"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Read; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("git-branch"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;
};

class GitCommitTool : public ITool {
public:
    QString name() const override { return QStringLiteral("git_commit"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Execute; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("git-branch"); }
    QString preview(const QJsonObject &input, const ToolContext &ctx) const override;
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;
    static QList<GitStep> steps(const QJsonObject &input, QString *error);
};

class GitBranchTool : public ITool {
public:
    QString name() const override { return QStringLiteral("git_branch"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Execute; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("git-branch"); }
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;
    static QList<GitStep> steps(const QJsonObject &input, QString *error);
};

class GitHubPrTool : public ITool {
public:
    QString name() const override { return QStringLiteral("github_pr"); }
    QString description() const override;
    QJsonObject inputSchema() const override;
    ToolKind kind() const override { return ToolKind::Execute; }
    QString title(const QJsonObject &input) const override;
    QString icon() const override { return QStringLiteral("git-branch"); }
    QString preview(const QJsonObject &input, const ToolContext &ctx) const override;
    ToolJob *start(const QJsonObject &input, const ToolContext &ctx, QObject *parent) override;
    static QList<GitStep> steps(const QJsonObject &input, QString *error);
};

std::vector<std::unique_ptr<ITool>> gitTools();

} // namespace skyrix
