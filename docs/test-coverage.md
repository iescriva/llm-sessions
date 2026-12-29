# Test coverage

Last run: 2026-12-29.

## Automatic

`make check` (CI: every push, with ASan and UBSan) uses made-up sessions in a temporary `HOME`.

| Scenario | Values | Result |
|---|---|---|
| A session open in the background (Linux) | simulated client of kind `background`, `-d --yes`; again once it ended | refused, file and process untouched; deleted |
| `#`, `?` and `%41` in `HOME`, and `HOME` starting with `//` | agy and opencode | listed |
| Arguments to a window | 33, with quotes, `\`, `$HOME`, `$(id)`, backquotes, `;`, `*`, newlines, UTF-8, `--session`, empty, and one of 8000 bytes | arrive as they were, no `$` in the terminal's command |
| Arguments typed in the list | 3000 bytes, in an 80x24 terminal | arrive whole |
| Client versions | before 1.24 / before 1.46: `1.9`, `v1.23.9`, `1.24`, `1.24.0 (x)`, `1.40.2.`, `1.45.99-beta.3`, `1.46`, `1.46.0`, `1.50` after a warning, `2.0`, empty, `no idea` | the right command and message; unknown: opens the newest way, does not delete |
| Control characters and odd bytes | `ESC[31m`, `ESC]0;…BEL`, U+009B, tab and newline, DEL; not UTF-8: `\377`, a cut `ñ`, a surrogate, `\300\200`, a cut emoji; `\302 ESC \233`; `ñ 日本 👍 ©` | no escape reaches the terminal, `-l` keeps seven columns; replaced, and the session is in `-l json`; untouched |
| Control characters of a path | `/odd` `ESC[2J` `dir`, in the list and in what `-d` says | shown as `�` |
| Copilot's `workspace.yaml` | name plain, `>-`, `\|`, long in two lines, `'It''s: one'`, `"Say \"x\" \u00f1"`, `"a \x41 b\_c"`, `"odd \q"`; directory with two spaces | whole, in one line; as it is |
| Creating directories | inside one without write permission, two levels down; where there is a file, and inside it; twice | `EACCES`, `EEXIST`, `EEXIST`; ok |
| `-d ~` | `HOME=home`, without a slash | no byte written too many (ASan) |
| `-d` without asking | no terminal; `--yes` with the start of an id and with a directory | refused |
| Dates in agy | `10:00:00.83+02:00` with the C and es_ES locales | the same time |
| Deleting, agy and opencode | fake clients that delete from the database, or say `it is busy` and fail; one of two sessions | the command each expects (opencode with its `TMPDIR`); only that one; the reason is shown and the session stays |
| Deleting an open session (Linux) | simulated clients: one that writes the session back on SIGTERM, one that ignores it | closed first and deleted; kept |
| Deleting, Claude Code | `abcd` next to `abcde` and `other`, each with folder, file history, env and two todos; an empty and a broken file; one whose file history cannot be deleted | only `abcd`; the failed one stays listed and goes on retrying |
| Deleting, Codex | simulated 0.139.0 and 0.140.0 | says which version it needs; `codex delete --force <id>` |
| Deleting, Gemini CLI | a session with a subagent next to another; ids `.`, `..`, `../../../victim`, `chats`. `.json` sessions, made up: alone, with its `.jsonl`, next to the `.jsonl` of another, of a subagent, broken | only what was asked; a session in both files is listed once and both are deleted |
| Hide and show | typed: `d` with Esc, `n`, Enter, left and Enter; `T` to the hidden ones; `-d` on a hidden one | files untouched; one session each time; forgotten when deleted |
| `--hide`, `--show`, and hiding from `-d` | an id, twice, and twice at once; the start of one, of two, of two and then one of them; unknown; with `--yes`; a directory with one already hidden. Asked by `-d`: Enter, `h`, `h` on a hidden one, `y` | only those named; refused: the start of two, unknown, `--yes`; `h` hides and is not offered twice |
| Ids | refused: empty, `.`, `..`, `../x`, `../../../victim`, `a/b`, `/a`, `-rf`, `.a`, with a space, newline, `*`, `$` or `ñ`; accepted: `abc`, `0f-1`, `ses_d53a35`, `a.b`, `a..b` | ok |
| Injected text, Codex | `# AGENTS.md instructions for /w` with `<INSTRUCTIONS>`, `<environment_context>`, and a typed `# AGENTS.md instructions are ignored, why?` | only the last one counts |
| `-l` by tool | `claude,hide`, `codex` without sessions, `codex,claude`, `agy`, `agy,claude`; `clau`, `Claude`, `claude,nope` | only those; empty; the last three refused |
| `-l` with hidden sessions | `-l`, `-l json`, `-l hide`, `-l hide,json`, `-l json,hide`, `--list=json,hide`; `hidden`, `json,`, `hide,xml`, `,` | without them, or only them; the last four refused |
| Languages | es, pt, et, ko, hi, si, ta, ru, ja, zh_CN: `{placeholders}` and ` · ` as in the original; F1, `i`, `d`, `n` and `e` boxes at 80x24; `-h` | translated, no crash |
| Line breaks | `/br⏎EAK` as a path, `x⏎MORE` as arguments | shown as `�`, with the rest of the line |
| Long answer to `-d` | 63 zeros and `y`, with two sessions in the directory | only answers the first; none deleted |
| Long filter | 1500 bytes | accepted |
| Message count, agy | a session with only the message it was started with, and one with another | 1 and 2 |
| Messages, Claude Code | 2 typed (one quoting `"type":"tool_result"`), 2 tool results and a background task notice | 2 |
| New window and reloading | a fake client that saves its session 1 s after starting, in a fake terminal and in real `tmux` and `screen`, whichever there are; a session saved meanwhile, with and without the focus notice (`ESC[I`); a directory with a space | opened and resumed in its directory, `--resume <id>`; the new one shows up by itself; reloaded only with the focus |
| Old Claude Code sessions (made up) | no `origin`; `summary` of a message of its own, of another session and none; a caveat, a slash command, a subagent message in the same file; `agent-old.jsonl` and `agent-other.jsonl` next to them | title from the summary, or the first typed message; only what was typed counts; subagents not listed, deleted only with their session |
| Paths to delete | refused: empty, `/`, `.`, `..`, `../a`, `/a/`, and `.` or `..` inside; a link in a tree is not followed | ok |
| Preferred option of `d` | typed: marked and Esc; marked twice; marked with Delete, then `d` Enter; marked with Hide | not kept; not kept; kept for that tool, and Enter deletes; back to Hide |
| `PWD` in this terminal | a session of another directory, opened from the list | the session's directory |
| Running a client | exits 3 leaving `sleep 4` behind; 2000 lines; no output; a missing program; `--version` leaving `sleep 4` behind; with input, output, errors or all closed | does not wait for what is left; the last line is the reason; runs all the same |
| Splitting typed arguments | `"a\nb"`, `"C:\dir"`, `"\"\\\$\`"`, `a\ b\n`, `'a\nb'` | as the shell |
| The list without a terminal | `</dev/null`, a pipe, stdin closed; the terminal goes away with SIGHUP ignored | refused; ends within 2 s |
| Titles aligned | an agy and a claude session in the same directory | same column |
| Tool filter `t`, `T` | Claude Code and Codex with sessions, Gemini CLI without, one hidden: `t` ×1–4, `T` ×1–4, `T` `t`; only Claude Code; hiding the only one of Codex | Enter opens the session of the step expected; Gemini CLI skipped; straight to the hidden one; back to all; in the header the tool goes last, and nothing before it moves |

Each of these, put back, makes it fail: no id check, no path check, todos by prefix, Gemini folders without the UUID check, `$` in sight, the short buffer of `-d ~`, arguments cut at 1 KB, deleting without closing, agy without its first message, Claude's `.jsonl` deleted first, tool results or notices counted as messages. Also escape sequences in `-l`, a path that is not UTF-8 in `-l json`, the list without a terminal, the old `PWD`, and the readers of old Claude Code, `AGENTS.md`, Copilot's long names and `#` in `HOME`, the wrong reason when a directory cannot be created, the 1 KB filter, agy's dates with a decimal comma, and sessions open in the background, long answers and control characters in paths. In CI a skipped test is a failure. A fixed bug comes with its test. Not covered: the rest of the interface, and deleting in Copilot.

## By hand, to repeat

What CI cannot see, as it uses fake clients: that the real ones still take those commands, and graphical terminals. Repeat them when something they cover changes, and update the version.

| Check | Last done |
|---|---|
| Delete a session with the real Codex, `agy` and opencode | 2026.12.27 |
| Resume a session and start a new one, in a real window | 2026.12.27 |

The automatic table is in alphabetical order; the others, from the oldest version to the newest.

The sections below were also tested by hand. "Tested in" is the first release with that test, so an old one may be worth repeating; those before 2026.12.26 were taken from the git history.

## List and keys

| Scenario | How | Result | Tested in |
|---|---|---|---|
| Korean at 40 columns | pty, `LANGUAGE=ko` | ok | 2026.12.22 |
| Reading sessions | `--list` on real data: 19 Claude Code, 1 Codex, 1 Gemini CLI, 1 agy, 1 opencode | all listed with directory, title, messages, size and date | 2026.12.22 |
| Render, fold, filter (UTF-8 `ñ`, backspace), Esc, tool cycle `t` ×3, reload, PgUp/PgDn/Home/End | pty, real sessions, `LANG=es_ES.UTF-8`, 100 columns | ok | 2026.12.22 |
| Sort `s` | real sessions: activity → A–Z → activity | order changes, cursor stays; header shows "order: activity" / "order: A–Z" | 2026.12.22 |
| Starting directory | started in two directories with sessions, through a symlink to one of them, and in a subdirectory without sessions | its group open with the cursor on it; without sessions, the newest group | 2026.12.22 |
| Keys `?`, F1 (xterm and linux) and bottom row | 200, 100, 40 and 12 columns; 24 and 10 rows; all 10 languages at 100 (hi, si and ta checked in the raw output: pyte drops their combining vowels) | cut at whole keys, ends in `?/F1 keys`; list, or running text when it does not fit | 2026.12.24.1 |
| Questions in the middle | delete, create, open again, close and bring: Enter, Tab ×2, Left, Esc, `n`, `s`, unknown key; Estonian `e` / `j` | start on No; only Yes acts | 2026.12.24.1 |
| Small screens | 40×16, 30×6, 20×5, 12×3; resized to 50×12 and 24×8 while open; Korean at 80 | box, or the bottom row when it does not fit; no errors | 2026.12.24.1 |
| Text editing | `a` and `/` with Left, Backspace, `ñ`, Ctrl-U | edits at the cursor | 2026.12.24.1 |
| Information `i` | session: renamed and not, idle, busy, not open, state unknown, prompts of 300 characters and with newlines; directory: 3 sessions of 2 clients with one open, one session, a directory that is gone; 100×30, 100×24, 40×16, 30×8, 30×6; the real data | rows as expected, unknown ones left out, long texts cut with "…"; any key closes it | 2026.12.24.4 |
| Session details in questions | delete, close, bring here, open again; 100×24, 80×12, 40×16, 30×6 | name, client, directory, id and activity; only the question when they do not fit | 2026.12.24.4 |
| Rename (F2 `\033OQ`, `e`) | `Arreglar ñ "login"`, Esc, Enter unchanged, empty; `/` and `--list`, `--list=json` with the new name; two sessions with one renamed; broken `names.json`; read-only directory; deleting the renamed session; 30×6; real Claude Code session (by hand) | saved and shown; unchanged is not saved; empty restores the original; broken file untouched, errors shown; name gone with the session | 2026.12.24.5 |
| Forgetting old names | one name for an existing session, one for a gone one, and one of a tool without sessions; opened, `--list`, with `CLAUDE_CONFIG_DIR` and `GEMINI_CLI_HOME` set, without sessions, with the file unchanged | only the gone one is removed, and only when opened normally; an up-to-date file is not rewritten | 2026.12.24.7 |
| Version in the `?`/F1 title | `2026.12.24.9` and `2026.12.24.9-14-gff6730a-dirty`; es at 100, 44, 40 and 20 columns and 10 rows; ja, ru | shown where it fits; at 20 columns the title is only "Keys" | 2026.12.24.10 |
| Keys grouped in two columns | the 11 languages at 100×30, their order in each `.po`; es at 60×11, 60×10, 40×30, 40×18; Esc on the keys, `i`, `n` and `d` | two columns, aligned; one if too narrow (40×30); running text if too short (60×10, 40×18) | 2026.12.24.11 |
| Directories in the list | 160, 80, 50 and 20 columns: the home directory, one inside, a long one, `<home>otro/x` (not inside), Japanese and `ñ`, `/a`; `HOME=/` | `~` only for what is inside; cut with `…` at 80, count and date whole; at 50 and 20 long paths push them out | 2026.12.24.12 |
| Large old session | 95 MB, with a `summary` and no other title: listing took 1.6 s | 0.09 s | after 2026.12.27 |

## Opening sessions and windows

| Scenario | How | Result | Tested in |
|---|---|---|---|
| Resume with Enter | pty, fake `claude` outside noexec `/tmp` | changes to the session's directory and runs `claude --resume <id>` | 2026.12.22 |
| Close the open one and bring it here | real Claude Code 2.1.355 (idle, `y`); simulated clients: idle (`n`, `y`), busy, ignoring SIGTERM, reused pid (`procStart` 5), dead pid, `kind` `bg`, no `procStart`, broken JSON, no `sessions/`, another session's client, two clients, opened twice at once and again after 10 s | only `y` closes; real one ends with 143 and `claude --resume <id>` is run (a fake `claude` received it); ignoring SIGTERM: left alive, nothing opened; reused or dead pid: opens without asking, process untouched; not understood: plain question if recent. Not tried on a real client while working | 2026.12.24 |
| Directory gone | `n` and Enter with the session's directory renamed | message, the list stays | 2026.12.24 |
| Session already open, not Claude Code on Linux | Enter on a session 1 h old: twice, second answered `n`, Enter, `y`; again after `r`; `n` (new) afterwards. On one just changed: `n`, `y`, in a window and in place. Spanish: `s` | first Enter opens without asking, later ones ask; only `y` (`s`) opens; `n` (new) never asks | 2026.12.24 |
| Window after the tool ends | exit 0, 3, 130, 143, killed by SIGTERM | stays open only for 3 | 2026.12.24 |
| New session form | pyte screen, fake clients, ASan + UBSan. `n` + Enter, `n` `2`, client and place with ←→, arguments `--uno "a b"` over `--model 'x y'`, Esc, `q`; `N` with Tab on `~/pro` (2 matches), `y`, `w` (`web`, `weblog`), `ñ`, `a`, `~/solo/` (hidden and file skipped), `~/solo/.`, `~/zzz`, `../solo`, `~/a/b c` (refused, created), a path under a file, empty; empty list; `codex` filter | right client, directory and arguments; edited arguments not kept for the next; Esc undoes the edit; errors shown in the form | 2026.12.24.1 |
| Six clients in the form | the 6 real ones: 100, 80 and 79 columns, first and last chosen | all shown with their numbers | 2026.12.24.3 |
| Close with `x` | real Claude Code, working (by hand); simulated clients: idle (Enter = no, `y`), busy, ignoring SIGTERM; not open; no `sessions/`; on a directory | only `y` closes; messages shown; nothing on a directory | 2026.12.24.4 |
| New window | `LLM_SESSIONS_TERMINAL`: `env`, `false`, `nope -e`, empty; `SSH_CONNECTION` with `DISPLAY`; Konsole 26.08 (by hand, and offscreen), tool ending well and with exit 3; screen 4.09 and tmux in Alpine, both as a window and in this terminal | tool runs in the right directory and the list stays; failures shown; empty and SSH run in the same terminal; the Konsole window stays only on failure. Other terminals not tested | 2026.12.24.4 |
| Quoting in a new window | `LLM_SESSIONS_TERMINAL` with a space in its path, a directory and arguments with spaces, quotes, `\\`, `$HOME`, `` `id` ``, `;`, `*`, an empty one and a line break | arrive as given | 2026.12.24.9 |
| Command in a new window | real Konsole 26.08.3 without a screen, and direct: `--session ses_x`, `-session`, `--platform`, `--style`, `-e`, `-c`; `$HOME`, `\$HOME`, `$s $m $?` with `s` and `m` set, quotes, backquotes, `\`, `\n`, `%d %b`, empty, a line break, `*`, `~`, `;`, `ñ 日本`; 8 KB of `x$`; exit 3; bash, dash (Debian) and busybox (Alpine) as `sh` | all arrive the same; the window stays open on failure. A real opencode 2.6.6 session resumed by hand. Before, Konsole opened nothing with `--session` (resuming opencode) and replaced `$HOME` | 2026.12.25.2 |
| First message of a new session | the 6 clients, fake: ``hola "dos  palabras" $HOME `id` ñ 日本`` with `--model 'x y'`; `-p x`, empty, Esc, 80×8, resuming. Real clients, no network and empty home: `-zz hola` | arrives whole as one argument; nothing added if empty or resuming; the real ones do not reject the option. By hand, 2026.12.25, real clients: Claude Code, Codex, agy (slow to connect), opencode, Copilot and Gemini CLI answer it and stay in the chat | 2026.12.25.2 |
| Messages of an agy conversation | real, started with a message, also while open in agy: 1 (before, 0); on a copy: 3 in `history.jsonl` over 1 saved, a corrupt database, a missing one | 1; 3; those of `history.jsonl`; nothing written next to the database | 2026.12.25.2 |
| Reloading by itself | pyte, fake client that saves after 2 s, ASan + UBSan: `n` three times in a row, `N` in another directory, cursor on a session, a filter, stop after the time; focus reports in the list, help, form while typing `ho` + `la`, filter; `q`, starting in this terminal, Ctrl-C, SIGTERM, Ctrl-Z and `fg` | the new ones appear without a key, their directory open, the cursor on the same session; boxes stay open and the text whole; reports always off on leaving. By hand in Konsole: the new session appears by itself (the timed reload); with two lists open, one made from the first shows in the second on giving it the focus. Focus alone, two real Konsole windows in Xvfb, nothing opened from the list: 2 simulated Claude Code session files written from outside, one in a listed directory and one in a new one; unchanged for 12 s without focus, both shown within 1 s of getting it, the cursor on the same row | 2026.12.25.2 |
| Tab while editing in the form | pyte, fake clients, ASan + UBSan: message `hola tú` + Tab, arguments `--x 1` + Tab, Shift-Tab in both, `N` + Shift-Tab, `~/pr` + Tab (2 matches); es, ru, ta | message and arguments: finishes and goes to the next field, or the previous; the directory still completes; the client gets both | 2026.12.25.2 |
| Hidden sessions | real ones: hiding, and resuming a hidden one | resumes as any other | 2026.12.26 |

## Deleting

| Scenario | How | Result | Tested in |
|---|---|---|---|
| Delete a whole directory (Codex, Gemini CLI, agy, opencode) | same sandbox, `d` on the directory holding the 4 | asks "Delete the 4 sessions of …"; all 4 gone from the list; Gemini chat and log removed. Codex fails without credentials in the copy | 2026.12.22 |
| Delete an open session | real Claude Code, idle, and again renamed (by hand, Konsole); directory with 3 sessions, one idle, one busy, one ignoring SIGTERM | closed, then deleted, and the real one does not come back; the ones ignoring SIGTERM are kept, with an error | 2026.12.24.5 |
| Delete a Copilot session, simulated | 70 tables with `session_id` and `sessions`; two sidebar lists, mode 640, one with the id; read-only sidebar directory | all rows of that session gone, the others kept; only that list rewritten, same mode, no temporary left; an unwritable list stays whole | 2026.12.24.7 |
| Delete a directory, some fail | 3 sessions, 2 in a read-only folder; 1 alone read-only; 2 fine | says how many were deleted, how many not and the first error | 2026.12.24.9 |
| Delete a Gemini session with subagents, simulated | two sessions sharing the first 8 digits, each with a UUID subagent and another named `agente-…`, `..jsonl`, `nota.txt`; `tool-outputs/` read-only, and again once writable | nothing left of it, the other whole; on failure the chat stays and it can be retried | 2026.12.24.12 |
| Delete a Gemini session, real | Gemini CLI 0.73.0, one of two in the same project, without subagents (by hand, 2026.12.24.12) | gone, the other one still there; its prompts stay in `logs.json` | 2026.12.25 |
| Delete a Codex session | a real one (a one-message test session); again by hand, the real one, 2026.12.27 | rollout, `session_index.jsonl` line and `state_5.sqlite` row removed | 2026.12.27 |
| Delete an agy conversation | same sandbox; again by hand, the real one, 2026.12.27 | conversation and index entry removed; `brain/<id>/` kept (agy does that) | 2026.12.27 |
| Delete an opencode session | sandbox HOME, credentials removed, opencode with `--standalone`; again by hand, the real one, 2026.12.27 | session and its messages removed | 2026.12.27 |

## Command line

| Scenario | How | Result | Tested in |
|---|---|---|---|
| `--` ends our options | fake `claude`: `-- --help`, `--`, `-- -l`, `--model x` | `[--help]`, nothing, `[-l]`, `[--model][x]`; `--` itself never passed | 2026.12.22 |
| Resume arguments | fake `claude`: from the command line (`--model opus`, `--name "con espacio"`); `a` + Ctrl-U + `--x "hola mundo" 'a b'`; `a` + `c\ d "x'y"`; `a` + Esc; `a` with none given | arrive as separate words, quotes and `\` respected; Esc keeps them; header shows them | 2026.12.22 |
| `-V`, `--version`; license in `--help` | built from git (`6f39e65-dirty`); Russian via a scratch LOCALEDIR | version, copyright and GNU license text; translated | 2026.12.22 |
| `-d`, `--delete` | real Copilot session by the start of its id, `f4`: `n`, `s`, and again once gone (by hand); simulated: whole id, start of it, several (`aaaa`, 2 of 3: `s` `n`, `--yes`), overlapping (`aaaa1 aaaa`), directories (`.`, `./`, `..`, `~`, `./gone`, `x/../w`, a symlink, one without sessions, `. --yes`), unknown, empty; answers `s`, `n`, Enter, end of input; `--yes` with whole and partial id; no ID, `--foo`; without a terminal; two ids, one unknown; open idle and ignoring SIGTERM; renamed session | deletes only after yes or `--yes`; exit 0, 1 or 2 as documented; several are listed with their directory and asked one by one, none deleted with `--yes`; none asked twice; open one closed first, or kept with an error; name forgotten | 2026.12.24.6 |
| Options | `-h -V`, `-V -h`, `-l -h`, `--list=json -V`, `-d ID -h`, `-h x`; `-l json`, `--list json`, `--list=json x`, `-l tsv`, `-l json x`, `-l jsno`, `-l --model opus`, `-l ""`; for the tool: `--model opus -h`, `-- -h`, `-l` after another argument | the first of `-h` and `-V` wins and nothing is deleted; an unknown format exits with 2, options after `-l` are ignored; the tool gets its arguments unchanged | 2026.12.24.7 |
| Long arguments | given: 1103, 8191 and 8192 bytes; typed with `a`: 5000 `ñ` (10000 bytes) | up to 8191 bytes arrive whole; more is refused, never cut | 2026.12.24.9 |
| Help and list formats | `-h`, `--help` (es, ko), `-l`, `--list`, `--list=tsv`, `--list=json` (parsed back: 20 sessions), `--list=xml` | help translated; tsv and json list the same 20; xml: "Unknown format", exit 2 | 2026.12.24.10 |

## Clients

| Scenario | How | Result | Tested in |
|---|---|---|---|
| Copilot CLI | real `~/.copilot` (1.0.129, one session plus two empty ones); delete on a copy without `config.json` | lists the session with title, directory and prompt; empty ones hidden; delete removes the folder, its rows in `sessions`, `turns`, `assistant_usage_events`, `search_index` and its id in the sidebar list; the empty ones stay | 2026.12.23 |
| Detection | the 6 tools, each: default directory, program not in `PATH`, no data, its variable set to a directory with and without data; `-l` on the real data (16 sessions) before and after sharing `tool_detect()` | found only with both data and program; same output | 2026.12.24.7 |
| Example of `adding-a-tool.md` | taken from the document and built with ASan/UBSan: a session with 2 prompts, an empty file, a broken one, a `.txt`; list, resume, new and delete | no warnings; listed, resumed with the arguments, and only that session deleted | 2026.12.24.7 |
| Incomplete tool | a made-up one without each of `title`, `home`, `store`, `scan`, `delete`, `resume`; and without the three optional ones | does not compile without a function; `-V` exits with 1 and names the field; with only the optional ones missing it starts | 2026.12.24.7 |
| Percent-decoding of agy directories | `%41`, `%C3%B1`, ending in `%`, `%a`, and `%zz`, with ASan | the first two decoded, the rest left as they are | 2026.12.24.7 |
| Registering tools | a made-up tool added as a file only; three with order 25, 30 (same as Gemini) and none, objects linked in both orders; static musl build | found with nothing else changed; same order both ways | 2026.12.24.7 |
| Texts that name the tools | help, no sessions and `x` on a Codex session; with the 6 tools and with a made-up seventh that has `find_open` | the seventh appears in all three; `x` names only those with `find_open` | 2026.12.24.7 |

## Build, packages and translations

| Scenario | How | Result | Tested in |
|---|---|---|---|
| Memory | AddressSanitizer + UBSan: `--list` on real data and the UI key run above | no errors; no leaks in `--list` | 2026.12.22 |
| `make TOOLS=…` | all, `gemini claude`, `codex`, one file removed, unknown `cursor`, empty; a change between them without `make clean` | links again with only those; no SQLite without `agy`, `opencode` and `copilot`; unknown or none stops with the list | 2026.12.24.7 |
| Libraries per tool (`src/tools/<id>.mk`) | `sqlite3` with `agy`, `opencode` and `copilot`, one by one; a made-up tool with `zlib`, `.mk` added after a build; `noexiste` | linked only with those tools; the new `.mk` rebuilds; a missing library stops the build and pkg-config names it, `make clean` and the other tools still work | 2026.12.24.8 |
| Messages match translations | `xgettext` (keywords `_`, `ngettext:1,2`, `ncount:1,2`) and `msgcmp` for es, pt, et, ko, hi, si, ta, ru, ja, zh_CN | 97/97 in every language | 2026.12.24.9 |
| Static build, WSL | by hand, x86_64 binary in Ubuntu on Windows 10: list with real Codex sessions, new session, resume, hide | works. Not tried: `x`, delete, which window it opens in, a language other than English | 2026.12.26 |
| macOS build | GitHub Actions `macos-15` (arm64), Homebrew ncurses 6.6, sqlite 3.55, jansson 2.15.1, gettext 1.0: `make`, `-V`, `-h`, `LANG=es_ES.UTF-8 -h`, `make install` into the tarball | builds; help and version shown (the `es` help came out in English: run from the build dir, translations not installed yet, so not verified); tarball artifact `-arm64-macos` produced. Not run on a real Mac with sessions | 2026.12.27 |
| Static build, Linux ARM | aarch64, 2026.12.26 and 2026.12.27 on a GitHub ARM machine: `make check` with ASan/UBSan; `-V`, `-h` in debian:stable-slim. Here under qemu: `-V`, no sessions | pass. Not tried: the list on a real ARM machine | 2026.12.27 |
| Static build (`make static`) | Alpine/musl, 2026.12.22 tarball run in debian:stable-slim, ubuntu:latest, fedora:latest, archlinux:latest: `-l` with a test session, `-h` with `LANG=ko_KR.UTF-8`, UI under `timeout --foreground`. In debian:stable-slim: 2026.12.24 (`-l`, `n`), .1 (F1, `n` form), .2 (deleting an open session, simulated client), .9 (`-l`, `-d --yes` with an odd id next to it, 9000-byte argument), 2026.12.26 (`-l`, `--hide`, `-l hide`, `-d --yes`, UI), 2026.12.27 (`-l`, `-d --yes`), 2026.12.28 (the same, `--hide`, `-l hide`) | lists the session; Korean help from the tarball's `share/locale`; UI runs with no terminal errors | 2026.12.28 |
| Gentoo ebuild | `ebuild … install` as a user: `-9999` from the local repo, `2026.12.22`, `2026.12.24`, `.1`, `.2`, `.3`, `.4`, `.5`, `.6`, `.7`, `.8`, `.9`, `.10`, `.11`, `.12`, `2026.12.26`, `2026.12.27`, `2026.12.28` and `2026.12.29` (also with `FEATURES=test`) from the GitHub tag tarball, `-9999` from GitHub; USE: all, without `tool-agy`, `tool-copilot` and `tool-opencode`, none; a tool added by a user patch (`-9999`) | builds with Portage flags; installs binary, README and the `LINGUAS` translations; `-V` shows each version (`9999-9a8f70e` for the live one); no SQLite without those three; none is refused; the patched-in tool is built | 2026.12.29 |
