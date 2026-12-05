#pragma once

namespace skyrix {

// A tiny MCP server on stdin/stdout for tests and the demo (`--mcp-demo-server`):
// tools `echo` {text}, `fail` (an isError result), `crash` (exits); one resource,
// demo://readme. Returns at EOF.
int runDemoMcpServer();

} // namespace skyrix
