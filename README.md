# llm-sessions

Lists the sessions of the LLM command-line clients it finds (Claude Code, Codex, Gemini CLI, Antigravity `agy`, opencode, Copilot CLI), grouped by directory in a foldable list, and resumes or deletes them.

A client is only shown if its program (`claude`, `codex`, `gemini`, `agy`, `opencode`, `copilot`) is in your `PATH`, since that is what resumes its sessions. If one is missing (for example `copilot` installed with `npm --prefix ~/.local`), add its directory to `PATH`.

Build and install (to `~/.local` by default; `PREFIX=/usr` for a system install):

    make && make install

Needs ncursesw, sqlite3, jansson and gettext. On macOS: `brew install ncurses sqlite jansson gettext pkgconf`, then the same `make`.

Releases also carry ready-made binaries: a static one for x86_64 Linux, and one for macOS (Apple silicon) that needs the same Homebrew packages.

Windows: not supported natively; use the Linux binary inside WSL (it sees the sessions of the clients installed in WSL).

Keys: ↑↓ jk · PgUp/PgDn Home/End · →/Enter open · ← close · Enter on a session resumes it in its directory · d delete (a session, or every session of a directory) · / filter · Esc clear · t tool · s sort (activity or A–Z) · a edit the resume arguments · r reload · q quit.

Options:

- `-l`, `--list`: print every session, tab-separated: tool, id, directory, messages, size, date, title.
- `--list=json`: the same as a JSON array, with the first and last prompt.
- `-h`, `--help`: help.
- `-V`, `--version`: version and license.

Any other arguments are passed to the tool when resuming a session; after `--`, even ones like `--help` or `-l` (`llm-sessions -- --help`) (shown in the header; `a` edits them, with shell-like quoting).

See [docs/design.md](docs/design.md) and [docs/test-coverage.md](docs/test-coverage.md).
