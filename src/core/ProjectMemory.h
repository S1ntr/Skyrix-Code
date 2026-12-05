#pragma once

#include <QList>
#include <QString>

namespace skyrix {

// Project memory: instruction files at the project root that the agent reads with every
// request (SKYRIX.md, AGENTS.md, CLAUDE.md – the conventions other agents use too).
struct MemoryFile {
    QString name;    // file name, e.g. "AGENTS.md"
    QString content; // trimmed, possibly cut at the size limit
    bool cut = false;
};

struct MemoryLimits {
    qint64 perFile = qint64(32) * 1024;
    qint64 total = qint64(64) * 1024;
};

// The files that exist, in that order; a file with the same content as an earlier one
// (e.g. CLAUDE.md copied from AGENTS.md) is left out.
QList<MemoryFile> loadProjectMemory(const QString &root, const MemoryLimits &limits = {});

// The system prompt section for `files` (empty when there are none).
QString projectMemoryPrompt(const QList<MemoryFile> &files);

} // namespace skyrix
