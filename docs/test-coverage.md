# Test coverage

Last run: 2026-12-24.

| Scenario | How | Result |
|---|---|---|
| Reading sessions | `--list` on real data: 19 Claude Code, 1 Codex, 1 Gemini CLI, 1 agy, 1 opencode | all listed with directory, title, messages, size and date |
| Messages match translations | `xgettext` (keywords `_`, `ngettext:1,2`, `ncount:1,2`) and `msgcmp` for es, pt, et, ko, hi, si, ta, ru, ja, zh_CN | 67/67 in every language |
| Render, fold, filter (UTF-8 `ñ`, backspace), Esc, tool cycle `t` ×3, reload, PgUp/PgDn/Home/End | pty, real sessions, `LANG=es_ES.UTF-8`, 100 columns | ok |
| Korean at 40 columns | pty, `LANGUAGE=ko` | ok |
| Starting directory | started in two directories with sessions, through a symlink to one of them, and in a subdirectory without sessions | its group open with the cursor on it; without sessions, the newest group |
| Sort `s` | real sessions: activity → A–Z → activity | order changes, cursor stays; header shows "order: activity" / "order: A–Z" |
| Resume with Enter | pty, fake `claude` outside noexec `/tmp` | changes to the session's directory and runs `claude --resume <id>` |
| New session form | pyte screen, fake clients, ASan + UBSan. `n` + Enter, `n` `2`, client and place with ←→, arguments `--uno "a b"` over `--model 'x y'`, Esc, `q`; `N` with Tab on `~/pro` (2 matches), `y`, `w` (`web`, `weblog`), `ñ`, `a`, `~/solo/` (hidden and file skipped), `~/solo/.`, `~/zzz`, `../solo`, `~/a/b c` (refused, created), a path under a file, empty; empty list; `codex` filter | right client, directory and arguments; edited arguments not kept for the next; Esc undoes the edit; errors shown in the form |
| Questions in the middle | delete, create, open again, close and bring: Enter, Tab ×2, Left, Esc, `n`, `s`, unknown key; Estonian `e` / `j` | start on No; only Yes acts |
| Close with `x` | real Claude Code, working (by hand); simulated clients: idle (Enter = no, `y`), busy, ignoring SIGTERM; not open; no `sessions/`; on a directory | only `y` closes; messages shown; nothing on a directory |
| Keys `?`, F1 (xterm and linux) and bottom row | 200, 100, 40 and 12 columns; 24 and 10 rows; all 10 languages at 100 (hi, si and ta checked in the raw output: pyte drops their combining vowels) | cut at whole keys, ends in `?/F1 keys`; list, or running text when it does not fit |
| Delete an open session | real Claude Code, idle; simulated clients: idle (Enter = no, `y`), ignoring SIGTERM; directory with 3 sessions, one idle, one busy, one ignoring SIGTERM | closed, then deleted, and the real one does not come back; the ones ignoring SIGTERM are kept, with an error |
| Six clients in the form | the 6 real ones: 100, 80 and 79 columns, first and last chosen | all shown with their numbers |
| Small screens | 40×16, 30×6, 20×5, 12×3; resized to 50×12 and 24×8 while open; Korean at 80 | box, or the bottom row when it does not fit; no errors |
| Text editing | `a` and `/` with Left, Backspace, `ñ`, Ctrl-U | edits at the cursor |
| Directory gone | `n` and Enter with the session's directory renamed | message, the list stays |
| Session already open, not Claude Code on Linux | Enter on a session 1 h old: twice, second answered `n`, Enter, `y`; again after `r`; `n` (new) afterwards. On one just changed: `n`, `y`, in a window and in place. Spanish: `s` | first Enter opens without asking, later ones ask; only `y` (`s`) opens; `n` (new) never asks |
| Close the open one and bring it here | real Claude Code 2.1.355 (idle, `y`); simulated clients: idle (`n`, `y`), busy, ignoring SIGTERM, reused pid (`procStart` 5), dead pid, `kind` `bg`, no `procStart`, broken JSON, no `sessions/`, another session's client, two clients, opened twice at once and again after 10 s | only `y` closes; real one ends with 143 and `claude --resume <id>` is run (a fake `claude` received it); ignoring SIGTERM: left alive, nothing opened; reused or dead pid: opens without asking, process untouched; not understood: plain question if recent. Not tried on a real client while working |
| Window after the tool ends | exit 0, 3, 130, 143, killed by SIGTERM | stays open only for 3 |
| New window | `LLM_SESSIONS_TERMINAL`: `env`, `false`, `nope -e`, empty; `SSH_CONNECTION` with `DISPLAY`; Konsole 26.08 (by hand, and offscreen), tool ending well and with exit 3; screen 4.09 and tmux in Alpine, both as a window and in this terminal | tool runs in the right directory and the list stays; failures shown; empty and SSH run in the same terminal; the Konsole window stays only on failure. Other terminals not tested |
| Delete a Claude Code session | sandbox HOME, 2 copied sessions | session, `file-history/<id>` and empty project folder removed; the other session kept |
| Delete an opencode session | sandbox HOME, credentials removed, opencode with `--standalone` | session and its messages removed |
| Delete an agy conversation | same sandbox | conversation and index entry removed; `brain/<id>/` kept (agy does that) |
| Delete a whole directory (Codex, Gemini CLI, agy, opencode) | same sandbox, `d` on the directory holding the 4 | asks "Delete the 4 sessions of …"; all 4 gone from the list; Gemini chat and log removed. Codex fails without credentials in the copy |
| Delete a Codex session | a real one (a one-message test session) | rollout, `session_index.jsonl` line and `state_5.sqlite` row removed |
| Options | `-h`, `--help` (es, ko), `-l`, `--list`, `--list=tsv`, `--list=json` (parsed back: 20 sessions), `--list=xml` | help translated; tsv and json list the same 20; xml: "Unknown format", exit 2 |
| Resume arguments | fake `claude`: from the command line (`--model opus`, `--name "con espacio"`); `a` + Ctrl-U + `--x "hola mundo" 'a b'`; `a` + `c\ d "x'y"`; `a` + Esc; `a` with none given | arrive as separate words, quotes and `\` respected; Esc keeps them; header shows them |
| `--` ends our options | fake `claude`: `-- --help`, `--`, `-- -l`, `--model x` | `[--help]`, nothing, `[-l]`, `[--model][x]`; `--` itself never passed |
| `-V`, `--version`; license in `--help` | built from git (`6f39e65-dirty`); Russian via a scratch LOCALEDIR | version, copyright and GNU license text; translated |
| Static build (`make static`) | Alpine/musl, 2026.12.22 tarball run in debian:stable-slim, ubuntu:latest, fedora:latest, archlinux:latest: `-l` with a test session, `-h` with `LANG=ko_KR.UTF-8`, UI under `timeout --foreground`. In debian:stable-slim: 2026.12.24 (`-l`, `n`), .1 (F1, `n` form), .2 (deleting an open session, simulated client) | lists the session; Korean help from the tarball's `share/locale`; UI runs with no terminal errors |
| Gentoo ebuild | `ebuild … install` as a user: `-9999` from the local repo, `2026.12.22`, `2026.12.24`, `.1`, `.2` and `.3` from the GitHub tag tarball, `-9999` from GitHub | builds with Portage flags; installs binary, README and the `LINGUAS` translations; `-V` shows each version (`9999-9a8f70e` for the live one) |
| Copilot CLI | real `~/.copilot` (1.0.129, one session plus two empty ones); delete on a copy without `config.json` | lists the session with title, directory and prompt; empty ones hidden; delete removes the folder, its rows in `sessions`, `turns`, `assistant_usage_events`, `search_index` and its id in the sidebar list; the empty ones stay |
| macOS build | GitHub Actions `macos-15` (arm64), Homebrew ncurses 6.6, sqlite 3.55, jansson 2.15.1, gettext 1.0: `make`, `-V`, `-h`, `LANG=es_ES.UTF-8 -h`, `make install` into the tarball | builds; help and version shown (the `es` help came out in English: run from the build dir, translations not installed yet, so not verified); tarball artifact `-arm64-macos` produced. Not run on a real Mac with sessions |
| Memory | AddressSanitizer + UBSan: `--list` on real data and the UI key run above | no errors; no leaks in `--list` |
