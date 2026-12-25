# Design

## Layout

- `src/main.c`: arguments, translations, `--list`, and running the tool in this terminal when there is no window to open (change to the directory and `exec`).
- `src/ui.c`: the foldable list.
- `src/launch.c`: opening the tool in a new window, and closing a running client.
- `src/names.c`: the names given with F2.
- `src/util.c`: strings, JSON, files, screen width.
- `src/tools/<tool>.c`: one reader per CLI, a `struct tool` with its name and title (what the help and messages show), where its data is (`home_var`, `home`, `store`), `scan`, `delete` and `resume` (which starts a new session if given none), and optionally `find_open` (the running client that has a session open; only Claude Code). To support another CLI, add a file there (see [adding-a-tool.md](adding-a-tool.md)): it registers itself (`REGISTER_TOOL`, a constructor that runs before `main()`), and `order` sets its place in menus. Without `scan`, `delete` or `resume` it does not compile; without `title`, `home` or `store` the program does not start and says what is missing. `order`, `home_var` and `find_open` are optional.
- `src/tools.c`: the registered CLIs, their paths and `tool_detect()`.

## Where each tool keeps its sessions

| Tool | Sessions | Resume | Delete |
|---|---|---|---|
| Claude Code | `~/.claude/projects/<dir>/<id>.jsonl` (or `CLAUDE_CONFIG_DIR`) | `claude --resume <id>` | by hand (`claude rm` keeps the conversation, `claude purge` deletes the whole project): the file, `projects/<dir>/<id>/`, `file-history/<id>`, `session-env/<id>`, `todos/<id>*`. Its prompts stay in `history.jsonl`: every running client writes there, so rewriting it could lose lines |
| Codex | `~/.codex/sessions/YYYY/MM/DD/rollout-*.jsonl` (or `CODEX_HOME`); titles in `session_index.jsonl` | `codex resume <id>` | `codex delete --force <id>` |
| Gemini CLI | `~/.gemini/tmp/<project>/chats/session-*.jsonl`; directory in `.project_root` | `gemini --resume <id>` | by hand (`gemini --delete-session` needs a login, and an id it does not find in the current project is taken as a position: `6e74…` is 6): `logs/session-<id>.jsonl`, `tool-outputs/session-<id>`, `<id>/`, the same of each subagent in `chats/<id>/`, that directory and the chat. Its prompts stay in `logs.json`, as with Gemini's own delete |
| Antigravity (`agy`) | `~/.gemini/antigravity-cli/`: index `conversation_summaries.db`, prompts `history.jsonl` | `agy --conversation <id>` | `agy conversations clean --yes <id>` (keeps `brain/<id>/`) |
| opencode | `~/.local/share/opencode/opencode.db` | `opencode --session <id>` | `opencode session delete <id>` |
| Copilot CLI | `~/.copilot/session-state/<id>/` (`workspace.yaml`, `events.jsonl`), indexed in `session-store.db` | `copilot --resume <id>` | by hand (the CLI has no delete: `copilot sessions` only imports and lists): the session folder, its lock, its rows in every `session-store.db` table with a `session_id` column, and its id in `sidebar-sessions-state/*.json` |

## Details

- **Detection:** `tool_detect()`, the same for all: a tool is used when its `store` exists and its program is in `PATH`; without the program its sessions are not listed, because they could not be resumed. A tool never used has no data directory, so it is not offered for new sessions either.
- **Copilot CLI:** sessions without `events.jsonl` (opened and closed without a prompt) are not listed. `COPILOT_HOME` replaces `~/.copilot` if set.
- **opencode and `/tmp` noexec:** opencode is run with `TMPDIR=~/.cache/opencode/tmp`, because Bun loads native libraries from `$TMPDIR`.
- **opencode service:** with `opencode serve --service` running, `opencode session delete` goes through it, so it acts on the real database. To test on a copy, run opencode with `--standalone`.
- **Claude Code prefilter:** lines are matched on compact JSON (`"type":"user"`) before parsing, which is how Claude Code writes them; it keeps large sessions fast.
- **Starting directory:** the group of the current directory (`$PWD`, compared by real path) starts open with the cursor on it; otherwise the newest group.
- **Arguments for the tool:** command-line arguments are kept as one shell-quoted line, shown in the header and editable with `a`; on resuming or starting a session they are split again like the shell does (spaces, `'…'`, `"…"`, `\`).
- **New session form:** starts on the client of the `t` filter, else that of the session under the cursor, else the first; and on the place chosen the last time. Relative paths start at the starting directory; `~` is expanded. Tab completes directories only, hidden ones if the name starts with a dot. Edited arguments apply to that session; `a` changes them for all. The message is one argument, never split nor read by a shell, after the others: `-- <message>`, or stuck to the option of each tool (`message`), so it may start with a dash. It is the option that stays in the chat, not the one that answers and exits (`-p` in most). Enter on it goes on to "Open in", where Enter opens.
- **Questions** open in the middle, on "No"; the keys for yes and no are translated (`yY`, `nN`). Without room for the box, they go to the bottom row, and the form shows only the current field there.
- **New window:** places are listed in this order, and resuming uses the first: `LLM_SESSIONS_TERMINAL`, tmux (`TMUX`), screen (`STY`), then with `WAYLAND_DISPLAY` or `DISPLAY` and no `SSH_CONNECTION`, the terminal in use (by the variable it sets) and the others in `PATH`, this terminal, and tmux or screen in this terminal (not offered inside one of them).
- **Window errors:** the tool runs under `sh`, which keeps the window open if it fails (except 130, Ctrl-C, and 143, closed from the list). The command goes to the terminal as one text without `$`: Konsole takes some options for itself even after `-e` (`--session`, `--platform`, `--style`, as every Qt program; [530888](https://bugs.kde.org/show_bug.cgi?id=530888)) and replaces `$HOME` even between quotes ([361835](https://bugs.kde.org/show_bug.cgi?id=361835)). A terminal that fails within 0.3 s is reported in the list; a later failure is not seen.
- **Already open:** Claude Code on Linux keeps `~/.claude/sessions/<pid>.json` for each running client. Enter looks for the session there, checks the process start time (`procStart` against `/proc/<pid>/stat`, so a reused pid is never touched) and offers to close it: SIGTERM, up to 5 s, never SIGKILL; if it stays, nothing is opened. Any `status` but `idle` counts as working. Only `interactive` clients are closed.
- **Closing with `x`:** the same lookup and SIGTERM, without opening anything.
- **Deleting an open session:** its client would write the history back, so it is closed first, after saying so in the question; if it does not close, the session is not deleted. For tools without `find_open` there is only the "ACTIVE" warning.
- **Names:** `names.json` in `$XDG_DATA_HOME/llm-sessions` (`~/.local/share`), as `{ tool: { id: name } }`. Ours, so it works for every tool, even with the session open, and wins over the client's title. It is read again before each change and replaced with a rename; if it is not valid JSON it is left alone and the error shown. Deleting a session deletes its name, and opening the list forgets those of sessions that are gone. That skips tools with no sessions read (missing program, failed read) or with its `home_var` set; `--list` never changes the file.
- **Questions about a session** show its name, client, directory, id and activity below a blank line; without room, only what is before it. `i` shows the same and more; the state is only known where `find_open` works, and is left out otherwise. A directory counts every session of the clients shown, not only those that match the filter.
- **Directories in the list:** `~` for the home directory, and cut with `…` so the number of sessions and the date stay in sight. Under 20 columns for the path, it wins. Display only: `i`, `--list` and the filter use the whole path.
- **Bottom row:** the keys that fit, ending in `?/F1 keys`; `?` or F1 lists them all, grouped by use, with the version in the title if it fits. Both come from one message, split at ` · `, so translations must keep that separator and the order (`key_list()` groups them by position).
- **Already open, other cases:** for the other tools, macOS, or if that file cannot be understood, Enter only asks whether to open it again, if it was opened in a window from this list (even if closed since) or changed in the last 2 minutes (`●`). One opened elsewhere and idle for longer is not detected. It also asks during the 10 s after opening a Claude Code session, which may not be registered yet.
- **Order:** directories by latest activity, or by name with `s`; sessions always newest first.
- **Translations:** GNU gettext, domain `llm-sessions`, `po/*.po`. Messages use `{name}` placeholders. After changing messages: `make po`.
