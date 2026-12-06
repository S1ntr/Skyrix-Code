# Skyrix Code

A native desktop workbench for coding agents. You give an agent work inside a project
folder and watch it happen: the conversation, every tool call, the files it changes and the
limits of your plan, with the project's files, an editor, terminals and a browser beside it.

Built with Qt 6 and QML for the interface and C++20 for everything else. No Electron, no
web view for the UI. Targets Windows, macOS and Linux (X11 and Wayland).

## What it does

- **Projects and sessions.** Every session runs in a project folder; sessions are kept in a
  local SQLite database and can be rewound to any of your messages, files included.
- **The agent loop.** Reading, searching, editing and writing files, running shell commands
  (also in the background), web search and fetch, questions back to you, a to-do list it
  keeps while it works, and a browser it can open, read and use. Every change is a
  checkpoint you can undo by hunk, by file or by turn.
- **Permissions.** Ask before edits, auto-edit, plan (read only) or full auto; commands and
  pages are asked for per session.
- **Model sources.** Your own API keys (Anthropic, OpenAI-compatible providers, Gemini and
  more; keys stay in the system keychain), or a subscription through its official CLI,
  unmodified, with its own sign-in.
- **Side panels.** Files with git status, an editor with syntax highlighting and Markdown
  preview, terminals (own VT emulator over ConPTY / a pty), and a browser (Qt WebEngine,
  optional) that can find your running dev server.
- **Agent Skills.** Built-in skills, plus installing skills from a skills.sh or GitHub link.
- **Usage.** Tokens per day, model and provider, and the 5-hour and weekly limits of your
  subscription in the status bar.

## Building

Requirements: CMake 3.25+, Ninja, a C++20 compiler (MSVC 2022, Clang or GCC), Qt 6.8 or
newer with Qt Quick, Qt Quick Controls 2, Qt SVG and Qt SQL, and Python 3. Qt WebEngine is
optional; without it the browser panel says so.

```sh
cmake --preset dev -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/<compiler>
cmake --build --preset dev
ctest --preset dev
```

On Windows, run the commands inside the MSVC developer environment, for example through
`tools\win-dev.cmd`:

```bat
tools\win-dev.cmd cmake --preset dev -DCMAKE_PREFIX_PATH=C:/Qt/6.8.3/msvc2022_64
tools\win-dev.cmd cmake --build --preset dev
tools\win-dev.cmd ctest --preset dev
```

`tools\selftest.ps1` starts the app headless and fails on any QML warning; with `-Shot` it
saves a screenshot.

## Layout

| Folder | |
|---|---|
| `src/core` | services: sessions, checkpoints, permissions, skills, terminal emulator, … |
| `src/app` | the controllers QML talks to |
| `src/providers` | model providers and the subscription CLI bridge |
| `src/tools` | the agent's tools |
| `src/platform` | pty, keychain, window and process handling per OS |
| `src/ui` | QML interface and the few Qt Quick items written in C++ |
| `design/tokens.json` | design tokens; `Theme.qml` is generated from them |
| `skills` | built-in Agent Skills |
| `third_party` | bundled libraries and fonts, with their licenses |
| `tests` | unit tests (Qt Test) |

## License

Skyrix Code is free software: you can redistribute it and/or modify it under the terms of
the GNU General Public License, version 3, as published by the Free Software Foundation
(see `LICENSE`). If you distribute a modified version, it must be under the same license,
with its source code and the original copyright notices. Changes you keep to yourself carry
no obligations.

The name "Skyrix" and its logo are not covered by the license: a fork needs its own name
(see `TRADEMARKS.md`). Bundled third-party components and their licenses are listed in
`NOTICE.md`. Contributions: `CONTRIBUTING.md`; security reports: `SECURITY.md`.

**No warranty.** Skyrix Code is provided "as is", without warranty of any kind (GPL-3.0,
sections 15 and 16). AI agents can change and delete files and run commands with the
permissions you give them. You are responsible for how you use it and for following the
terms of the AI providers and subscriptions you connect.
