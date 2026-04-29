# STWAI (Smart Terminal With AI) v1.1.0

A beautiful and functional terminal written in C with deep artificial intelligence integration.

## Features
- **Tabbed Interface**: Work efficiently with multiple sessions simultaneously.
- **AI Integration**: Quick access to various AI CLIs directly from your terminal.
- **Supported Backends**: Pi, Codex, OpenCode, OpenClaude, Claude, Gemini, Qwen, GitHub Copilot.
- **Customization**: Configure UI language, themes, and font sizes.
- **Themes**: Tokyo Night, GitHub Dark/Light, Dracula, Nord.
- **Modern UI**: A deep blue interface optimized for long working sessions.

## Controls
- `Ctrl+C` — Copy text.
- `Ctrl+V` — Paste text.
- `Ctrl+Q` — Send `SIGINT` (standard terminal Ctrl+C behavior).
- `Ctrl+L` — Open selected AI backend with the current selection automatically passed.
- `Ctrl+,` — Open Settings dialog.

## Tab Navigation
- `Ctrl+Shift+T` — New tab.
- `Ctrl+W` — Close current tab.
- `Ctrl+Tab` / `Ctrl+PgDn` — Next tab.
- `Ctrl+Shift+Tab` / `Ctrl+PgUp` — Previous tab.

## Build and Run
Requires `gtk+-3.0` and `vte-2.91` development libraries.

```bash
make
./blue-terminal
```

If `zsh` is not installed on your system, the terminal will automatically fallback to `sh`.
