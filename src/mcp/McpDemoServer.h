#pragma once

#include <QtGlobal>

class QObject;

namespace skyrix {

// A tiny MCP server on stdin/stdout for tests and the demo (`--mcp-demo-server`):
// tools `echo` {text}, `fail` (an isError result), `crash` (exits); one resource,
// demo://readme. Returns at EOF.
int runDemoMcpServer();

// Demo only: a local HTTP server that answers every request with 401 and a sign-in
// challenge, so the demo shows a remote server waiting for a sign-in. Returns its port.
quint16 startDemoAuthServer(QObject *parent);

} // namespace skyrix
