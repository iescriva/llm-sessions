# llm-sessions

[Español](README.es.md)

Lists the sessions of the LLM command-line clients it finds (Claude Code, Codex, Gemini CLI, Antigravity `agy`, opencode, Copilot CLI), grouped by directory in a foldable list, and resumes or deletes them, or starts new ones.

A client is only shown if its program (`claude`, `codex`, `gemini`, `agy`, `opencode`, `copilot`) is in your `PATH`, since that is what resumes its sessions. If one is missing (for example `copilot` installed with `npm --prefix ~/.local`), add its directory to `PATH`.

Build and install (to `~/.local` by default; `PREFIX=/usr` for a system install):

    make && make install

Needs ncursesw, sqlite3, jansson and gettext. On macOS: `brew install ncurses sqlite jansson gettext pkgconf`, then the same `make`.

Releases also carry ready-made binaries: a static one for x86_64 Linux, and one for macOS (Apple silicon) that needs the same Homebrew packages.

Windows: not supported natively; use the Linux binary inside WSL (it sees the sessions of the clients installed in WSL).

Keys:

- `↑` `↓` or `j` `k`, `PgUp` `PgDn`, `Home` `End`: move.
- `→` or `Enter`: open a directory; `←`: close it.
- `Enter` on a session: resume it in its directory. If it seems to be open already, it asks first; with Claude Code on Linux, it offers to close the other one and bring it here (any text typed there and not sent is lost).
- `n`: new session in the directory under the cursor.
- `N`: the same, typing the directory first.
- `d`: delete a session, or every session of a directory. With Claude Code on Linux, open ones are closed first.
- `x`: close a session open in another window (Claude Code on Linux).
- `/`: filter; `Esc`: clear the filter.
- `t`: change the tool shown.
- `s`: sort by activity or A–Z.
- `a`: edit the arguments for the tool.
- `r`: reload.
- `?` or `F1`: all the keys.
- `q`: quit.

Sessions open in a new window, and the list stays: a tmux or screen window when inside one, else a graphical terminal (the one in use if it is known: Konsole, kitty, Alacritty, WezTerm, Ghostty, Ptyxis, GNOME Terminal, xterm). Otherwise (plain console, SSH or macOS, outside tmux and screen) the tool replaces the list in the same terminal.

`LLM_SESSIONS_TERMINAL` sets the command that opens the window (`LLM_SESSIONS_TERMINAL="st -e"`); set but empty, it always uses the same terminal.

A new session opens a form with the directory (completed with Tab, created if needed), the client, its arguments (for this session only) and where to open it: a window, this terminal, or tmux or screen in this terminal. ↑↓ or Tab move, ←→ change, Enter edits a text or opens the session, a number opens it with that client, Esc cancels. While editing, Enter finishes and Esc undoes.

Options:

- `-l`, `--list`: print every session, tab-separated: tool, id, directory, messages, size, date, title.
- `--list=json`: the same as a JSON array, with the first and last prompt.
- `-h`, `--help`: help.
- `-V`, `--version`: version and license.

Any other arguments are passed to the tool when resuming or starting a session; after `--`, even ones like `--help` or `-l` (`llm-sessions -- --help`) (shown in the header; `a` edits them, with shell-like quoting).

See [docs/design.md](docs/design.md) and [docs/test-coverage.md](docs/test-coverage.md).
