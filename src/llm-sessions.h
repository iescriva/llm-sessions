// SPDX-License-Identifier: GPL-3.0-or-later
/* llm-sessions: list the sessions of the LLM CLIs it recognises, by directory; resume or delete them. */
#ifndef LLM_SESSIONS_H
#define LLM_SESSIONS_H

#define _GNU_SOURCE
#define _XOPEN_SOURCE_EXTENDED 1
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#define st_mtim st_mtimespec  /* macOS name of the same field */
#endif

#include <jansson.h>
#include <libintl.h>
#include <stddef.h>
#include <wchar.h>

#define _(s) gettext(s)

struct tool;

typedef struct session {
	const struct tool *tool;
	char *id, *path, *cwd, *title, *first, *last;
	char *proj;          /* only the Claude Code reader uses it: its project folder, to clean up after deleting */
	const char *name;    /* what to show: title, first or last prompt */
	long msgs;
	double mtime;
	long long size;
} session;

typedef struct sessions {
	session **v;
	size_t n, cap;
} sessions;

/* One per CLI. delete returns 0 or fills err; resume returns a malloc'd NULL-terminated argv. */
typedef struct tool {
	const char *name;
	int (*detect)(void);
	void (*scan)(sessions *out);
	int (*delete)(const session *s, char *err, size_t errlen);
	char **(*resume)(const session *s);
} tool;

extern const tool tool_claude, tool_codex, tool_gemini, tool_agy, tool_opencode, tool_copilot;

/* util.c */
void *xmalloc(size_t n);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xasprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
char *path_join(const char *a, const char *b);
const char *home(void);
char *env_path(const char *var, const char *rel_home);
int is_dir(const char *p);
int is_file(const char *p);
int in_path(const char *prog);
const char *nz(const char *s);
void set_str(char **dst, const char *src);
const char *json_str(json_t *o, const char *key);
const char *text_of(json_t *content);
int rm_rf(const char *path);
int run(char *const argv[], const char *cwd, const char *envset, char *err, size_t errlen);
char **argv_new(const char *first, ...);
char *oneline(const char *s);
void human(long long n, char *buf, size_t len);
char *fmt(const char *tmpl, ...);
wchar_t *to_wide(const char *s);
int cells(const char *s);
wchar_t *fit(const char *s, int width);
int contains_ci(const char *hay, const char *needle);
char *quote_args(char **argv, int argc);
char **split_args(const char *s);

session *session_new(const tool *t, const char *id, const char *path, const char *cwd, double mtime, long long size);
void session_named(session *s);
void session_free(session *s);
void sessions_push(sessions *ss, session *s);
void sessions_clear(sessions *ss);

/* ui.c */
const session *ui_run(const tool **tools, size_t ntools, const char *start, char *args, size_t argslen);

#endif
