<div align="center">

<img src="assets/icon/icon-256.png" width="96" alt="Skyrix Code logo">

# Skyrix Code

**A native desktop workbench for AI coding agents.**

Give an agent work inside a project folder and watch it happen: the conversation, every tool
call, the files it changes and the limits of your plan, with the project's files, an editor,
terminals and a browser right beside it.

![License: GPL-3.0](https://img.shields.io/badge/license-GPL--3.0-blue)
![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20macOS%20%7C%20Linux-lightgrey)
![Qt 6](https://img.shields.io/badge/Qt-6.8%2B-41CD52)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C)
![Version: 0.1.2](https://img.shields.io/badge/version-0.1.2-orange)
![Vibe coded](https://img.shields.io/badge/vibe-coded-ff69b4)

</div>

---

> [!IMPORTANT]
> **This project is vibe coded. Openly, and on purpose.**
>
> Skyrix Code is built by one person directing AI coding agents. Nearly all of the code was
> written by AI and reviewed, tested and steered by a human. Nothing is hidden about that:
> it is the whole point of the project, an AI coding tool built the way it wants you to work.
>
> That does not mean "anything goes". Every change is built, tested and checked on screen
> in the dark and the light theme before it lands, and bugs are fixed as soon as they are
> found. But it is early software, and you should treat it that way.

---

## Contents

- [Why Skyrix Code](#why-skyrix-code)
- [Features](#features)
- [Status](#status)
- [Installing](#installing)
- [Building from source](#building-from-source)
- [Project layout](#project-layout)
- [Principles](#principles)
- [Feature requests and bug reports](#feature-requests-and-bug-reports)
- [Contributing](#contributing)
- [Security](#security)
- [License](#license)
- [Disclaimer](#disclaimer)

## Why Skyrix Code

Most AI coding tools are either a terminal program or a web page wrapped in Electron.
Skyrix Code is neither:

- **Native.** Qt 6 and QML for the interface, C++20 for everything else. No Electron and no
  web view for the UI, so it starts fast, stays responsive and uses little memory.
- **One harness for all your models.** Your own API keys, local models, and the
  subscriptions you already pay for (Claude, ChatGPT, Gemini) or free plans (OpenCode,
  Antigravity) through their official, unmodified command-line tools, all in the same window
  with the same tools.
- **You stay in control.** Every edit is a checkpoint you can undo, every risky action can
  ask first, and you see exactly what the agent does while it does it.

## Features

### The agent

- **Full agent loop:** read, search, edit and write files, run shell commands (also in the
  background, with their output visible), web search and fetch, questions back to you, and
  a to-do list the agent keeps while it works.
- **Checkpoints and rewind:** every change can be undone by hunk, by file or by turn. Rewind
  a session to any of your messages, files and attachments included.
- **Permission modes:** *Ask before edits*, *Auto-edit*, *Plan* (read only, with a plan you
  approve) and *Full auto* (off by default, needs confirming). Allow and deny rules per tool
  and per command.
- **Subagents:** parallel helper agents defined in `.skyrix/agents/*.md` (compatible with
  `.claude/agents`), which you can watch, pause and stop.
- **Side chat:** `/sidechat` asks a quick question next to the running session without
  disturbing it.
- **Browser control:** the agent can open pages, click, type, read the console and network,
  take screenshots and more. You can pick an element in the browser and send it to the chat.
  CAPTCHAs are left to you: the agent stops and asks.
- **Git and code intelligence:** git status, diff, log, commit, branches and GitHub pull
  requests; Language Server Protocol support for diagnostics, definitions, references and
  renames.
- **Project memory:** `AGENTS.md`, `CLAUDE.md` or `SKYRIX.md` in the project are read into
  the agent's instructions.
- **Session titles:** the agent names each session after its first task.

### Model sources

- **API keys:** Anthropic, OpenAI (Responses API), Google Gemini, NVIDIA NIM, OpenRouter,
  Mistral, xAI, DeepSeek, Groq and any OpenAI- or Anthropic-compatible endpoint you add.
  Keys live in the system keychain, never in plain text.
- **Local models:** LM Studio and Ollama on your machine or your network. Skyrix waits for a
  slow machine to read a long conversation and shows how far it got.
- **Subscriptions:** Claude (Claude Code CLI), ChatGPT (Codex CLI), Gemini CLI, Antigravity
  CLI and OpenCode (both over the Agent Client Protocol). Each runs through its own official
  CLI and its own sign-in. Skyrix never touches their credentials.
- **Free plans:** OpenCode's free models need no account at all, and Antigravity runs on the
  free tier of a personal Google account.
- **Effort and thinking levels** per model, and a context-window meter that shows what fills
  the context.

### The workspace

- **Projects and sessions** stored in a local SQLite database, with fuzzy search across
  titles and message text.
- **Files:** a live file tree with git status, filtering, content search, image preview and
  drag and drop.
- **Editor:** syntax highlighting, Markdown preview, find in file, line wrapping, and LSP
  diagnostics with Ctrl+click to a definition. Large files open instantly.
- **Terminals:** a built-in VT emulator over ConPTY or a pty, with search, clickable links
  and paths, and mouse support for programs such as vim and htop.
- **Browser:** Qt WebEngine (optional), which can find your running dev server.
- **Flexible side panel:** any number of panels in columns, rearranged by dragging, and
  minimized or closed without losing their state.
- **Review changes:** a diff view of everything a session changed, per file and per turn.

### Extending it

- **Agent Skills:** built-in skills, plus installing skills from a skills.sh or GitHub link.
- **MCP host:** local and remote Model Context Protocol servers, OAuth sign-in for remote
  ones, MCP prompts as slash commands, and images from tool results.
- **Plugins:** skills, commands, agents, hooks and MCP servers installed from a git URL.
- **Hooks:** `PreToolUse`, `PostToolUse`, `UserPromptSubmit`, `Stop`, `SessionStart` and
  `Notification`, in the Claude Code format.
- **Custom slash commands:** `.skyrix/commands/*.md` (also `.claude/commands`), with
  `$ARGUMENTS` and positional arguments.

### Comfort

- **Voice input:** offline speech recognition with whisper.cpp, on the GPU through Vulkan
  when available and on the CPU otherwise. Your voice never leaves your computer.
- **Attachments:** paste or drop images and files into the composer, and `@`-mention files.
- **Command palette** (Ctrl+K) and **customizable keyboard shortcuts** for every command.
- **Themes:** dark and light modes, each in Classic, Midnight, Ember, Forest, Aurora, Sakura,
  Brass and Volt, plus high contrast. Text size, density and reduced motion.
- **Languages:** English and Czech.
- **Usage:** tokens per day, model, provider and project, CSV export, monthly API budgets, and
  the 5-hour and weekly limits of your subscriptions in the status bar, with warnings at 80%
  and 95%.
- **Updates:** Settings → Updates with a stable and a beta channel and release notes.
- **First-run walkthrough** that shows you around and asks what the agents should call you.
- **Own title bar on Windows**, with snap, the system shadow and the usual window buttons.

## Status

Version **0.2.11** is the latest stable release. It is used every day, but it is still young
software: you may run into bugs. If you do, please
[report them](https://github.com/S1ntr/Skyrix-Code/issues/new/choose).

| Platform | State |
|---|---|
| Windows 10 / 11 | Main platform, developed and tested here; installer available |
| macOS | Coming soon: the installer will be released as soon as we can build and test it |
| Linux (X11, Wayland) | Coming soon: the AppImage will be released as soon as we can build and test it |

Until then, macOS and Linux users can [build from source](#building-from-source). If you try
it there, reports are very welcome.

## Installing

Download the latest version from the
[Releases](https://github.com/S1ntr/Skyrix-Code/releases) page. Right now that is the
**Windows installer** (`setup.exe`). The macOS (`.dmg`) and Linux (AppImage) packages will be
released as soon as we are able to build and test them; until then, build from source.

The builds are **not code-signed**. This is a free, voluntary open-source project and
signing certificates cost money. On first launch:

- **Windows:** SmartScreen may warn you. Click *More info* → *Run anyway*.
- **macOS:** right-click the app → *Open* → *Open*.

Settings and data are stored in `~/.skyrix-code` (your home folder), nowhere else.

## Building from source

**Requirements:** CMake 3.25+, Ninja, a C++20 compiler (MSVC 2022, Clang or GCC), Qt 6.8 or
newer with Qt Quick, Qt Quick Controls 2, Qt SVG and Qt SQL, and Python 3.

**Optional:** Qt WebEngine for the browser panel (without it the panel says so), and the
Vulkan SDK for GPU speech recognition (without it voice input runs on the CPU).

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

**Useful scripts:**

| Script | What it does |
|---|---|
| `tools\selftest.ps1` | Starts the app headless and fails on any QML warning; `-Shot out.png` saves a screenshot |
| `tools\package.ps1` | Builds the Windows installer (Inno Setup) |
| `tools/package-macos.sh` | Builds the macOS `.dmg` |
| `tools/package-linux.sh` | Builds the Linux AppImage |

> [!TIP]
> Large parallel builds can push some machines hard. Limit the jobs if needed, for example
> `cmake --build --preset dev -j 4`.

## Project layout

| Folder | Contents |
|---|---|
| `src/core` | Services: sessions, checkpoints, permissions, skills, terminal emulator, … |
| `src/app` | The controllers the QML interface talks to |
| `src/providers` | Model providers and the subscription CLI bridges |
| `src/tools` | The agent's tools |
| `src/platform` | Pty, keychain, window and process handling per OS |
| `src/ui` | QML interface and the few Qt Quick items written in C++ |
| `design/tokens.json` | Design tokens; `Theme.qml` is generated from them |
| `skills` | Built-in Agent Skills |
| `third_party` | Bundled libraries and fonts, with their licenses |
| `tests` | Unit tests (Qt Test) |

## Principles

These rules hold for every change to the project:

- **Native UI only.** The interface is QML; logic lives in C++. The UI never talks to the
  network or the file system directly.
- **Secrets stay secret.** API keys are kept only in the system keychain.
- **Subscriptions are used honestly.** Only through the provider's official, unmodified CLI
  and its own sign-in. Skyrix never reads another tool's credentials, never calls unofficial
  endpoints and never patches or bundles those CLIs.
- **One home for your data.** Every setting and data file lives under `~/.skyrix-code`.
- **Nothing paid.** The project uses only free tools and services, and nothing is sold.
- **Quality is not optional.** Every change is built, tested and checked in both themes
  before it is merged, and found bugs are fixed right away.
- **Releases are deliberate.** A version is published only when the maintainer decides so.

## Feature requests and bug reports

**Ideas and bug reports are genuinely welcome.** If you are missing a feature, have an idea
that would make Skyrix Code better, or found something broken, please
[open an issue](https://github.com/S1ntr/Skyrix-Code/issues/new/choose). I am happy to add
new things and to fix and solve the bugs you find.

A good issue helps a lot:

- **Bug:** what you did, what you expected and what happened instead, your operating system,
  the app version (Settings → Updates) and a screenshot if it is visual.
- **Feature:** what you want to do and why. The problem matters more than the solution.

## Contributing

Pull requests are welcome. Please read [`CONTRIBUTING.md`](CONTRIBUTING.md) first: one change
per pull request, built and tested, with [Conventional Commits](https://www.conventionalcommits.org)
and a `Signed-off-by` line ([Developer Certificate of Origin](https://developercertificate.org)).
AI-assisted contributions are fine, as long as you have checked that they work.

## Security

Please do **not** report security problems in a public issue. See [`SECURITY.md`](SECURITY.md)
for how to report them privately.

## License

Skyrix Code is free software: you can redistribute it and/or modify it under the terms of the
[GNU General Public License, version 3](LICENSE), as published by the Free Software
Foundation. If you distribute a modified version, it must be under the same license, with its
source code and the original copyright notices. Changes you keep to yourself carry no
obligations.

The name "Skyrix" and its logo are not covered by the license: a fork needs its own name (see
[`TRADEMARKS.md`](TRADEMARKS.md)). Bundled third-party components and their licenses are
listed in [`NOTICE.md`](NOTICE.md).

## Disclaimer

Skyrix Code is provided "as is", without warranty of any kind (GPL-3.0, sections 15 and 16).
AI agents can change and delete files and run commands with the permissions you give them.
Use version control, review what the agent does, and choose the permission mode that fits the
task. You are responsible for how you use it.

**Independence.** Skyrix Code is an independent open-source project, not affiliated with,
endorsed by or sponsored by Anthropic, OpenAI, Google or OpenCode. Claude, ChatGPT, Codex,
Gemini, Antigravity and OpenCode are trademarks of their owners.

**Subscriptions.** Claude, ChatGPT, Gemini, Antigravity and OpenCode plans are used only through the
providers' official, unmodified command-line tools and their own sign-in. Skyrix Code never
reads, copies or reuses their credentials or tokens.

**Provider terms.** You are responsible for following the terms of each provider and
subscription you connect. Providers may limit or suspend accounts that are used in ways their
terms do not allow. API keys are the fully supported way to connect a model.
