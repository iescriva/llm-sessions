# Test coverage

Last run: 2026-12-22.

| Scenario | How | Result |
|---|---|---|
| Reading sessions | `--list` on real data: 19 Claude Code, 1 Codex, 1 Gemini CLI, 1 agy, 1 opencode | all listed with directory, title, messages, size and date |
| Messages match translations | `xgettext` (keywords `_`, `ngettext:1,2`, `ncount:1,2`) and `msgcmp` for es, pt, et, ko, hi, si, ta, ru, ja, zh_CN | 26/26 in every language |
| Render, fold, filter (UTF-8 `ñ`, backspace), Esc, tool cycle `t` ×3, reload, PgUp/PgDn/Home/End | pty, real sessions, `LANG=es_ES.UTF-8`, 100 columns | ok |
| Korean at 40 columns | pty, `LANGUAGE=ko` | ok |
| Starting directory | started in two directories with sessions, through a symlink to one of them, and in a subdirectory without sessions | its group open with the cursor on it; without sessions, the newest group |
| Sort `s` | real sessions: activity → A–Z → activity | order changes, cursor stays; header shows "order: activity" / "order: A–Z" |
| Resume with Enter | pty, fake `claude` outside noexec `/tmp` | changes to the session's directory and runs `claude --resume <id>` |
| Delete a Claude Code session | sandbox HOME, 2 copied sessions | session, `file-history/<id>` and empty project folder removed; the other session kept |
| Delete an opencode session | sandbox HOME, credentials removed, opencode with `--standalone` | session and its messages removed |
| Delete an agy conversation | same sandbox | conversation and index entry removed; `brain/<id>/` kept (agy does that) |
| Delete a whole directory (Codex, Gemini CLI, agy, opencode) | same sandbox, `d` on the directory holding the 4 | asks "Delete the 4 sessions of …"; all 4 gone from the list; Gemini chat and log removed. Codex fails without credentials in the copy |
| Delete a Codex session | a real one (a one-message test session) | rollout, `session_index.jsonl` line and `state_5.sqlite` row removed |
| Options | `-h`, `--help` (es, ko), `-l`, `--list`, `--list=tsv`, `--list=json` (parsed back: 20 sessions), `--list=xml` | help translated; tsv and json list the same 20; xml: "Unknown format", exit 2 |
| Resume arguments | fake `claude`: from the command line (`--model opus`, `--name "con espacio"`); `a` + Ctrl-U + `--x "hola mundo" 'a b'`; `a` + `c\ d "x'y"`; `a` + Esc; `a` with none given | arrive as separate words, quotes and `\` respected; Esc keeps them; header shows them |
| `--` ends our options | fake `claude`: `-- --help`, `--`, `-- -l`, `--model x` | `[--help]`, nothing, `[-l]`, `[--model][x]`; `--` itself never passed |
| `-V`, `--version`; license in `--help` | built from git (`6f39e65-dirty`); Russian via a scratch LOCALEDIR | version, copyright and GNU license text; translated |
| Static build (`make static`) | Alpine/musl, 2026.12.22 tarball run in debian:stable-slim, ubuntu:latest, fedora:latest, archlinux:latest: `-l` with a test session, `-h` with `LANG=ko_KR.UTF-8`, UI under `timeout --foreground` | lists the session; Korean help from the tarball's `share/locale`; UI runs with no terminal errors |
| Gentoo ebuild | `ebuild … install` as a user: `-9999` from the local repo, `2026.12.22` from the GitHub tag tarball | builds with Portage flags; installs binary, README and the `LINGUAS` translations; `-V` shows `2026.12.22` |
| Copilot CLI | real `~/.copilot` (1.0.129, one session plus two empty ones); delete on a copy without `config.json` | lists the session with title, directory and prompt; empty ones hidden; delete removes the folder, its rows in `sessions`, `turns`, `assistant_usage_events`, `search_index` and its id in the sidebar list; the empty ones stay |
| macOS build | GitHub Actions `macos-15` (arm64), Homebrew ncurses 6.6, sqlite 3.55, jansson 2.15.1, gettext 1.0: `make`, `-V`, `-h`, `LANG=es_ES.UTF-8 -h`, `make install` into the tarball | builds; help and version shown (the `es` help came out in English: run from the build dir, translations not installed yet, so not verified); tarball artifact `-arm64-macos` produced. Not run on a real Mac with sessions |
| Memory | AddressSanitizer + UBSan: `--list` on real data and the UI key run above | no errors; no leaks in `--list` |
