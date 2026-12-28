# llm-sessions

[Español](README.es.md)

Lists the sessions of the LLM command-line clients it finds (Claude Code, Codex, Gemini CLI, Antigravity `agy`, opencode, Copilot CLI), grouped by directory in a foldable list, and resumes, hides or deletes them, or starts new ones.

![The list: sessions by directory, with their date, messages, size, tool and title](docs/screenshot.svg)

A client is only shown if its program (`claude`, `codex`, `gemini`, `agy`, `opencode`, `copilot`) is in your `PATH`, since that is what resumes its sessions. If one is missing (for example `copilot` installed with `npm --prefix ~/.local`), add its directory to `PATH`.

Build and install (to `~/.local` by default; `PREFIX=/usr` for a system install):

    make && make install

Needs ncursesw, sqlite3, jansson and gettext. On macOS: `brew install ncurses sqlite jansson gettext pkgconf`, then the same `make`.

To build only some clients: `make TOOLS="claude codex gemini" install`. Without `agy`, `opencode` and `copilot`, sqlite3 is not needed. In the Gentoo ebuild each one is a USE flag (`tool-claude`…), all enabled.

Releases also carry ready-made binaries: static ones for Linux (x86_64 and ARM, aarch64), and one for macOS (Apple silicon) that needs the same Homebrew packages; it is built and started on GitHub, but not yet tried on a Mac with real sessions.

Windows: not supported natively; use the Linux binary inside WSL (it sees the sessions of the clients installed in WSL). To install WSL: `wsl --install -d <distro>`, with any from `wsl --list --online`. If it does not install the system, make sure the virtualization instructions (Intel VT-x, AMD-V or SVM) are enabled in the BIOS.

Keys:

- `↑` `↓` or `j` `k`, `PgUp` `PgDn`, `Home` `End`: move.
- `→` or `Enter`: open a directory; `←`: close it.
- `Enter` on a session: resume it in its directory. If it seems to be open already, it asks first; with Claude Code on Linux, it offers to close the other one and bring it here (any text typed there and not sent is lost).
- `n`: new session in the directory under the cursor.
- `N`: the same, typing the directory first.
- `F2` or `e`: rename a session. The name is kept by `llm-sessions` (`~/.local/share/llm-sessions/names.json`), so the client itself does not show it; leave it empty to go back to the original.
- `i`: information about a session (names, id, activity, state, first and last prompt) or a directory (sessions per client, open ones, size, dates).
- `d`: delete or hide a session, or every session of a directory; `Esc` cancels. Hiding only takes it out of this list: nothing is deleted, and `d` among the hidden ones shows it again. The cursor starts on Hide, except with Codex, `agy` and opencode, which delete with their own command: there it starts on Delete, so `d` and `Enter` delete. `Space` marks the box to start on what you choose from then on, for that tool. Deleting needs Codex 0.140.0 or `agy` 1.5.19, or later. With Claude Code on Linux, open ones are closed first.
- `x`: close a session open in another window (Claude Code on Linux).
- `/`: filter; `Esc`: clear the filter.
- `t`, `T`: change the tool shown, forwards or backwards, among those with sessions; the last one, so the first with `T`, is the hidden sessions, if there are any.
- `s`: sort by activity or A–Z.
- `a`: edit the arguments for the tool.
- `r`: reload. It also reloads by itself when the window gets the focus back, and for a minute after opening a session.
- `?` or `F1`: all the keys, and the version.
- `q`: quit.

Sessions open in a new window, and the list stays: a tmux or screen window when inside one, else a graphical terminal (the one in use if it is known: Konsole, kitty, Alacritty, WezTerm, Ghostty, Ptyxis, GNOME Terminal, xterm). Otherwise (plain console, SSH or macOS, outside tmux and screen) the tool replaces the list in the same terminal.

`LLM_SESSIONS_TERMINAL` sets the command that opens the window (`LLM_SESSIONS_TERMINAL="st -e"`); set but empty, it always uses the same terminal.

A new session opens a form with:

- **Directory:** `Tab` completes it, and it is created if needed.
- **Client:** the ones installed, with their numbers.
- **Message:** the first one of the chat, sent as it opens; empty, it just opens.
- **Arguments:** for this session only.
- **Open in:** a window, this terminal, or tmux or screen in this terminal.

Keys in the form:

- `↑` `↓` or `Tab`: move between fields.
- `←` `→`: change the client or where to open it.
- `Enter`: edit the directory, the arguments or the message; on the other fields, open the session.
- `1`, `2`…: open it with that client right away.
- `Esc`: cancel.
- While editing a text, `Enter` finishes and `Esc` undoes; in the message and the arguments, `Tab` finishes too and goes to the next field.

Options:

- `-l`, `--list`: print every session but the hidden ones, tab-separated: tool, id, directory, messages, size, date, title.
- `-l json`, `--list=json`: the same as a JSON array, with the first and last prompt, and whether it is hidden.
- `-l hide`, `--list=hide`: only the hidden ones.
- `-l claude`, `--list=claude`: only the sessions of that tool. All of these can be combined, in any order: `-l hide,claude,agy,json`.
- `-d`, `--delete ID|DIR...`: delete sessions by id, by the start of it, or all those of a directory (`.`, `~` or with a `/`; not the ones inside it); if several match, it lists them first. Shows each one and asks; `--yes` does not ask, and needs the whole id, never a directory. When it asks, it can also be hidden. Prints the ids deleted; exits with 1 if any was not.
- `--hide ID|DIR...`, `--show ID|DIR...`: leave sessions out of the list, or show them again, given in the same way. They do not ask; nothing is deleted. Print the ids that change.
- `-h`, `--help`: help.
- `-V`, `--version`: version and license.

Any other arguments are passed to the tool when resuming or starting a session; after `--`, even ones like `--help` or `-l` (`llm-sessions -- --help`) (shown in the header; `a` edits them, with shell-like quoting).

See [docs/design.md](docs/design.md), [docs/adding-a-tool.md](docs/adding-a-tool.md) and [docs/test-coverage.md](docs/test-coverage.md).
