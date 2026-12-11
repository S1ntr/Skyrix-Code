#pragma once

#include <QString>

#include <functional>

namespace skyrix {

// Whether a folder on PATH can be looked into. False only for a folder the OS refuses to
// enter for a reason other than "missing" or "no permission": on Windows a junction it does
// not trust (ERROR_UNTRUSTED_MOUNT_POINT, e.g. Codex's or Cua's `bin`), a broken link, a
// malformed entry. A CLI searching PATH for a program (OpenCode looking for pwsh, git) fails
// on such a folder instead of skipping it.
bool searchableDir(const QString &dir);

// `path` (a PATH value) without the folders `usable` turns down; empty entries and order
// stay as they are.
QString cleanSearchPath(const QString &path,
                        const std::function<bool(const QString &)> &usable = searchableDir);

// This process's PATH cleaned the same way, so every program Skyrix starts inherits it.
// Returns the folders left out.
QStringList cleanProcessSearchPath();

} // namespace skyrix
