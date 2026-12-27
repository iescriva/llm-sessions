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
#include <stdio.h>
#include <stddef.h>
#include <sys/types.h>
#include <wchar.h>

#define _(s) gettext(s)

struct tool;

typedef struct session {
	const struct tool *tool;
	char *id, *path, *cwd, *title, *first, *last;
	char *proj;          /* only the Claude Code reader uses it: its project folder, to clean up after deleting */
	char *orig;          /* the client's name for it, when ours replaces it */
	const char *name;    /* what to show: title, first or last prompt */
	int hidden;          /* left out of the list, see names.c */
	long msgs;
	double mtime;
	long long size;
} session;

typedef struct sessions {
	session **v;
	size_t n, cap;
} sessions;

/* a running client; its start time tells it from a later process with the same pid */
typedef struct client {
	pid_t pid;
	unsigned long long start;
	int busy;
} client;

/* somewhere to open a tool */
typedef struct place {
	const char *label, *cmd;
	const char *title;  /* option that names the window, or NULL */
	int here;           /* takes over this terminal instead of opening a window */
} place;

/* What a tool did differently before a version of its client; NULL or 0, the same. Only for commands: scan must
   read every format, as the sessions of older versions are still there after an update. */
typedef struct older {
	const char *before;
	int no_delete;                /* it could not delete by itself yet */
	int (*delete)(const struct session *s, char *err, size_t errlen);
	char **(*resume)(const struct session *s);
	const char *message;          /* "" if it went last, on its own */
} older;

/* One per CLI, in its own file in tools/, which ends in REGISTER_TOOL. It is used if its store exists and its program, called as name, is in PATH.
   Only order, home_var, message, own_delete, older and find_open may be left out.
   delete returns 0 or fills err; resume returns a malloc'd NULL-terminated argv, for a new session if s is NULL. */
typedef struct tool {
	const char *name, *title;     /* its program, and what people call it */
	int order;                    /* place among the others in menus */
	const char *home_var, *home;  /* its data directory: $home_var (may be NULL) if set, else ~/home */
	const char *store;            /* where its sessions are, in that directory */
	const char *message;          /* option for the first message of a chat, as "--prompt="; NULL if it goes last, on its own */
	int own_delete;               /* 1 if delete runs a command of the client: d starts on Delete, not on Hide, until told otherwise */
	const older *older;           /* oldest first, ending in {0}; the client is only asked its version if there are any */
	void (*scan)(sessions *out);
	int (*delete)(const session *s, char *err, size_t errlen);
	char **(*resume)(const session *s);
	int (*find_open)(const session *s, client *c);  /* 1 open in c, 2 open but not ours to close, 0 not open, -1 unknown; NULL if the CLI does not tell */
} tool;

/* tools.c */
extern const tool **all_tools;
extern size_t nall_tools;
void tool_register(const tool *t);
char *tool_path(const tool *t, const char *sub);
int tool_detect(const tool *t);
char *tool_titles(int closable);
int tool_older(const tool *t, int deleting, const older **o);
/* defines tool_<id>; its file must have scan, delete and resume, or it does not compile. The rest are fields: .title = "…", …
   Written out in docs/adding-a-tool.md */
#define REGISTER_TOOL(id, ...) \
	static const tool tool_##id = { .name = #id, .scan = scan, .delete = delete, .resume = resume, __VA_ARGS__ }; \
	__attribute__((constructor)) static void register_tool_##id(void) { tool_register(&tool_##id); }

/* util.c */
void *xmalloc(size_t n);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xasprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
char *db_uri(const char *path, const char *options);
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
int plain_path(const char *p);
int rm_rf(const char *path);
int mkdirs(const char *path);
int json_save(json_t *o, const char *path, size_t flags);
FILE *capture(char *const argv[], const char *cwd, const char *envset, int with_errors, int *rc);
int run(char *const argv[], const char *cwd, const char *envset, char *err, size_t errlen);
char **argv_new(const char *first, ...);
int is_space(char c);
char *oneline(const char *s);
char *clean(const char *s, int control);
void human(long long n, char *buf, size_t len);
char *fmt(const char *tmpl, ...);
wchar_t *to_wide(const char *s);
int cells(const char *s);
wchar_t *fit(const char *s, int width);
char **wrap(const char *s, int width);
int contains_ci(const char *hay, const char *needle);
char *args_too_long(void);
char *quote_args(char **argv, int argc);
char **split_args(const char *s);

session *session_new(const tool *t, const char *id, const char *path, const char *cwd, double mtime, long long size);
void session_named(session *s);
void session_free(session *s);
int session_delete(const session *s, char *err, size_t errlen);
void sessions_push(sessions *ss, session *s);
void sessions_clear(sessions *ss);

/* names.c */
void names_apply(sessions *ss);
void names_prune(const sessions *ss);
int name_set(const session *s, const char *name, char *err, size_t errlen);
int hidden_set(session *const *v, size_t n, int on, char *err, size_t errlen);
int hidden_any(void);
void names_forget(session *s);
int delete_first(const tool *t);
int delete_first_set(session *const *v, size_t n, int on, char *err, size_t errlen);

/* launch.c */
void argv_free(char **v);
char **launch_cmd(const tool *t, const session *s, const char *args, const char *msg);
int client_alive(const client *c);
int client_close(const client *c);
size_t launch_places(const place **out);
char **place_cmd(const place *p, const char *name, char **cmd);
int launch_window(const place *p, const char *name, char **cmd, const char *cwd, char *err, size_t errlen);

/* ui.c */
int is_yes(wint_t c);
int is_hide(wint_t c);
void when(double t, char *buf, size_t len);
char *session_about(const session *s, int more);
int session_close(const session *s, char *err, size_t errlen);
/* returns the command to run in this terminal and its directory, or NULL to just quit */
extern const char version[];
#define ARGS_MAX 8192  /* bytes of the arguments for the tool, and of a line being edited */
char **ui_run(const tool **tools, size_t ntools, const char *start, char *args, size_t argslen, char **cwd);

#endif
