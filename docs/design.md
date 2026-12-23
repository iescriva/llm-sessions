# Design

## Layout

- `src/main.c`: arguments, translations, `--list`, and resuming (change to the session's directory and `exec` the tool).
- `src/ui.c`: the foldable list.
- `src/util.c`: strings, JSON, files, screen width.
- `src/tools/<tool>.c`: one reader per CLI, a `struct tool` with `detect`, `scan`, `delete` and `resume`. To support another CLI, add a file there and add it to the list in `main.c`.

## Where each tool keeps its sessions

| Tool | Sessions | Resume | Delete |
|---|---|---|---|
| Claude Code | `~/.claude/projects/<dir>/<id>.jsonl` (or `CLAUDE_CONFIG_DIR`) | `claude --resume <id>` | by hand: the file, `projects/<dir>/<id>/`, `file-history/<id>`, `session-env/<id>`, `todos/<id>*` |
| Codex | `~/.codex/sessions/YYYY/MM/DD/rollout-*.jsonl` (or `CODEX_HOME`); titles in `session_index.jsonl` | `codex resume <id>` | `codex delete --force <id>` |
| Gemini CLI | `~/.gemini/tmp/<project>/chats/session-*.jsonl`; directory in `.project_root` | `gemini --resume <id>` | by hand (`gemini --delete-session` needs a login): chat, `logs/session-<id>.jsonl`, `tool-outputs/session-<id>`, `<id>/` |
| Antigravity (`agy`) | `~/.gemini/antigravity-cli/`: index `conversation_summaries.db`, prompts `history.jsonl` | `agy --conversation <id>` | `agy conversations clean --yes <id>` (keeps `brain/<id>/`) |
| opencode | `~/.local/share/opencode/opencode.db` | `opencode --session <id>` | `opencode session delete <id>` |
| Copilot CLI | `~/.copilot/session-state/<id>/` (`workspace.yaml`, `events.jsonl`), indexed in `session-store.db` | `copilot --resume <id>` | by hand (the CLI has no delete): the session folder, its lock, its rows in every `session-store.db` table with a `session_id` column, and its id in `sidebar-sessions-state/*.json` |

## Details

- **Detection:** a tool is used when its data directory exists and its program is in `PATH`; without the program its sessions are not listed, because they could not be resumed.
- **Copilot CLI:** sessions without `events.jsonl` (opened and closed without a prompt) are not listed. `COPILOT_HOME` replaces `~/.copilot` if set.
- **opencode and `/tmp` noexec:** opencode is run with `TMPDIR=~/.cache/opencode/tmp`, because Bun loads native libraries from `$TMPDIR`.
- **opencode service:** with `opencode serve --service` running, `opencode session delete` goes through it, so it acts on the real database. To test on a copy, run opencode with `--standalone`.
- **Claude Code prefilter:** lines are matched on compact JSON (`"type":"user"`) before parsing, which is how Claude Code writes them; it keeps large sessions fast.
- **Starting directory:** the group of the current directory (`$PWD`, compared by real path) starts open with the cursor on it; otherwise the newest group.
- **Resume arguments:** command-line arguments are kept as one shell-quoted line, shown in the header and editable with `a`; on resume they are split again like the shell does (spaces, `'…'`, `"…"`, `\`).
- **Order:** directories by latest activity, or by name with `s`; sessions always newest first.
- **Translations:** GNU gettext, domain `llm-sessions`, `po/*.po`. Messages use `{name}` placeholders. After changing messages: `make po`.
