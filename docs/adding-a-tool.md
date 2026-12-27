# Adding a tool

A tool is one file, `src/tools/<id>.c`. It registers itself: there is no list to update, and `make` picks the file up. To remove one, delete its file; to build only some, `make TOOLS="claude codex"`.

## Before writing it

Find out from the CLI itself, with a throwaway session:

- where it keeps its sessions, and what else mentions the id (`grep -r <id>` in its data directory);
- the directory, title, prompts and date of each session;
- how it resumes one by id, and whether it has a command to delete one.

## Template

A CLI with one `<id>.jsonl` per session in `~/.example/sessions`:

```c
// SPDX-License-Identifier: GPL-3.0-or-later
/* Example: ~/.example/sessions/<id>.jsonl */
#include "../llm-sessions.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const tool tool_example;

static session *read_one(const char *path, const char *id)
{
	struct stat st;
	FILE *f;
	if (stat(path, &st) || !(f = fopen(path, "r"))) return NULL;
	session *s = session_new(&tool_example, id, path, "?", st.st_mtim.tv_sec + st.st_mtim.tv_nsec / 1e9, st.st_size);
	char *line = NULL;
	size_t cap = 0;
	while (getline(&line, &cap, f) > 0) {
		json_t *d = json_loads(line, 0, NULL);
		const char *cwd = json_str(d, "cwd"), *title = json_str(d, "title"), *prompt = json_str(d, "prompt");
		if (nz(cwd)) set_str(&s->cwd, cwd);
		if (nz(title)) set_str(&s->title, title);
		if (nz(prompt)) {
			s->msgs++;
			if (!s->first) set_str(&s->first, prompt);
			set_str(&s->last, prompt);
		}
		json_decref(d);
	}
	free(line);
	fclose(f);
	session_named(s);
	return s;
}

static void scan(sessions *out)
{
	char *dir = tool_path(&tool_example, tool_example.store);
	DIR *d = opendir(dir);
	for (struct dirent *e; d && (e = readdir(d));) {
		size_t n = strlen(e->d_name);
		if (n <= 6 || strcmp(e->d_name + n - 6, ".jsonl")) continue;
		char *path = path_join(dir, e->d_name), *id = xasprintf("%.*s", (int)(n - 6), e->d_name);
		session *s = read_one(path, id);
		if (s) sessions_push(out, s);
		free(path); free(id);
	}
	if (d) closedir(d);
	free(dir);
}

static int delete(const session *s, char *err, size_t errlen)
{
	if (rm_rf(s->path)) { snprintf(err, errlen, "%s: %s", s->path, strerror(errno)); return -1; }
	return 0;
}

static char **resume(const session *s) { return argv_new("example", s ? "--resume" : NULL, s ? s->id : NULL, NULL); }

REGISTER_TOOL(example, .title = "Example", .order = 70,
	.home_var = "EXAMPLE_HOME", .home = ".example", .store = "sessions")
```

## What `REGISTER_TOOL` does

The compiler turns the one above into this:

```c
static const tool tool_example = {
	.name = "example",
	.scan = scan, .delete = delete, .resume = resume,
	.title = "Example", .order = 70,
	.home_var = "EXAMPLE_HOME", .home = ".example", .store = "sessions"
};

__attribute__((constructor))
static void register_tool_example(void)
{
	tool_register(&tool_example);
}
```

- `#id` makes a string of the name, and `##` joins: `tool_##id` is `tool_example`.
- `...` and `__VA_ARGS__`: whatever follows the id is copied as is.
- `constructor` runs the function before `main()`, so the tool is in the list when the program starts. It is a gcc and clang extension.

## Fields

| Field | What | If missing |
|---|---|---|
| id (first argument) | the program's name, as typed; also `tool_<id>`, so it must be a valid C name (no `-`) | does not compile |
| `.title` | what people call it, for the help and messages | does not start |
| `.home` | its data directory, relative to `~` | does not start |
| `.store` | file or directory with its sessions, relative to `.home`; the tool is only used if it exists | does not start |
| `.order` | place in menus: 10, 20… 60 are taken | 0, before all the others |
| `.home_var` | variable that replaces `~/<home>` | none |
| `.message` | option that takes the first message and stays in the chat, with its `=`: `"--prompt="` | the message goes last, after `--` |
| `.own_delete` | 1 if `delete` runs a command of the client: `d` starts on Delete | `d` starts on Hide |
| `.older` | what changed between versions, below | the same for every version |
| `.find_open` | see below | `x` and closing before deleting are not offered |

## Versions

If a client changes a command, keep the new one in the usual place and the old one in `.older`, oldest first:

```c
	.older = (const older[]){
		{ "1.24", .no_delete = 1, .resume = resume_123 },  /* before 1.24 */
		{ "1.46", .resume = resume_145 },                  /* 1.24 to 1.45 */
		{0} },
```

With 1.40 installed the second one is used, and with 1.50 none. Each entry stands alone; what it leaves out is as in the newest. `scan` has to read every format, telling them apart by the file: old sessions are still there after an update.

## Functions

All `static`, with these names. The first three are required: if the CLI cannot do something, write the function anyway and return an error.

- **`scan(out)`**: add every session with `session_new()` and `sessions_push()`. Read only: never write, lock or create anything. Skip what cannot be read or understood, without messages. Call `session_named()` last, when title and prompts are set. The directory is `"?"` if unknown. A session whose id has anything but letters, digits, `.`, `_` and `-`, or starts with `.` or `-`, is left out: ids end up in paths to delete. `rm_rf()` also refuses a path with `.` or `..`, or ending in `/`. It runs at every start and reload, so check for a string before parsing each JSON line if files are large.
- **`delete(s, err, errlen)`**: 0, or -1 with the reason in `err`. Use the CLI's own command if it works without a login (`run()`); otherwise remove the session and everything else with its id, and nothing shared with other sessions. The template only has one file to remove; for a client that leaves more, see `claude.c`.
- **`resume(s)`**: the command, from `argv_new()`. With `s` NULL, the one for a new session. It runs in the session's directory; the user's arguments and first message are added after it.
- **`find_open(s, c)`**, optional: 1 and the client in `c` if one has `s` open, 0 if none, 2 if it is open but should not be closed from here (then it is not deleted either), -1 if unknown. With 1 that process will be sent SIGTERM, so when in doubt return -1. Fill `c->start` and check it with `client_alive()`, as the pid may have been reused.

## Easy to get wrong

- Open SQLite with `db_uri()` and `mode=ro`, as in `opencode.c`: a `#` or `?` in the path cuts it.
- Count only what the person typed, not tool results nor the context the client adds.
- No `strtod()` for dates: with a decimal comma it stops at the point. No `isspace()` on UTF-8: `is_space()`.
- Delete last the file that makes the session be listed: if something fails before, it can be retried.
- What is printed goes through `oneline()` or `clean()`; the common code already does it with titles and directories.

Add to `tests/check.sh` a made-up session next to another: it is listed, with its count and title, and deleting it leaves the other untouched.

Helpers for strings, JSON and files are in `src/llm-sessions.h`. Several files per session: `copilot.c`.

If it needs a library, name its pkg-config module in `src/tools/<id>.mk`. It is only used when the tool is built:

```make
PKGS += sqlite3
```

Portage does not read it: add the dependency to the ebuild too, or install the library first.

## Checking it

1. `make` without warnings, and `./llm-sessions -l | grep ^<id>`.
2. With `HOME` set to a copy, never your real sessions: resume, new session, and delete; then `grep -r <id>` finds nothing left.
3. An empty file, a broken one and a session without prompts do not break the list.
4. A build with `CFLAGS='-g -fsanitize=address,undefined' LDFLAGS='-fsanitize=address,undefined'` is clean, `make check` included.
5. Add it to `docs/design.md` and `docs/test-coverage.md`, and to the README. The Gentoo ebuild needs a `tool-<id>` USE flag for it; until then it is always built.
