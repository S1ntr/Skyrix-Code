#pragma once

#include <QString>

namespace skyrix {

// Where Skyrix keeps the user's settings and data: ~/.skyrix-code (layout.ini, skyrix.db,
// accounts, attachments, next to skills/, commands/, agents/, mcp.json, settings.json).
QString appHomeDir();

// One-time move from the folder older versions used (the OS app-config folder) into `newDir`.
// Runs only when `newDir` has no database yet and `oldDir` has one. Everything is copied first
// (Qt's own cache/ stays behind); only when every copy succeeded are the absolute paths the
// database holds (account folders, attachments) rewritten to the new folder and the old copies
// removed. Returns the folder to use: `newDir`, or `oldDir` when nothing could be moved (for
// example while another Skyrix still has the database open), so no data is ever split.
QString migrateAppHome(const QString &oldDir, const QString &newDir, QString *error = nullptr);

} // namespace skyrix
