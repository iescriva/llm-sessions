// SPDX-License-Identifier: GPL-3.0-or-later
/* Antigravity's terminal client (agy): one SQLite per conversation, titles in conversation_summaries.db, prompts in history.jsonl */
#include "../llm-sessions.h"

#include <ctype.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static const tool tool_agy;

/* percent-decoding for file:// URIs */
static char *unquote(const char *s)
{
	char *o = xmalloc(strlen(s) + 1), *p = o;
	for (; *s; s++) {
		unsigned v;
		if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2]) && sscanf(s + 1, "%2x", &v) == 1) { *p++ = (char)v; s += 2; }
		else *p++ = *s;
	}
	*p = 0;
	return o;
}

/* "2026-12-22 17:59:28.834506195+00:00" */
static double parse_time(const char *t)
{
	struct tm tm = {0};
	const char *r = t ? strptime(t, "%Y-%m-%d %H:%M:%S", &tm) : NULL;
	if (!r) return 0;
	double frac = 0;
	if (*r == '.') for (double f = 0.1; isdigit((unsigned char)*++r); f /= 10) frac += (*r - '0') * f;  /* strtod() wants a comma in some languages */
	int sign = 0, hh = 0, mm = 0;
	if ((*r == '+' || *r == '-') && sscanf(r + 1, "%d:%d", &hh, &mm) == 2) sign = *r == '-' ? -1 : 1;
	return (double)timegm(&tm) + frac - sign * (hh * 3600 + mm * 60);
}

/* add the typed prompts (slash commands left out) to every session of ours they belong to */
static void prompts(sessions *out, size_t from)
{
	char *p = tool_path(&tool_agy, "history.jsonl"), *line = NULL;
	FILE *f = fopen(p, "r");
	size_t cap = 0;
	while (f && getline(&line, &cap, f) > 0) {
		json_t *d = json_loads(line, 0, NULL);
		const char *cid = json_str(d, "conversationId"), *type = json_str(d, "type"), *disp = json_str(d, "display");
		if (nz(cid) && nz(disp) && !(type && !strcmp(type, "slash_command")))
			for (size_t i = from; i < out->n; i++) {
				session *s = out->v[i];
				if (strcmp(s->id, cid)) continue;
				s->msgs++;
				if (!s->first) set_str(&s->first, disp);
				set_str(&s->last, disp);
				break;
			}
		json_decref(d);
	}
	if (f) fclose(f);
	free(line); free(p);
}

/* the message agy was started with is not in history.jsonl: count what the user said in the conversation itself.
   immutable leaves no -shm or -wal behind; what a running agy has not saved yet is missed, hence the larger of both */
static void count_steps(session *s)
{
	char *uri = db_uri(s->path, "immutable=1");
	sqlite3 *db = NULL;
	sqlite3_stmt *st = NULL;
	if (sqlite3_open_v2(uri, &db, SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, NULL) == SQLITE_OK
	    && sqlite3_prepare_v2(db, "select count(*) from steps where step_type = 14", -1, &st, NULL) == SQLITE_OK
	    && sqlite3_step(st) == SQLITE_ROW && sqlite3_column_int(st, 0) > s->msgs)
		s->msgs = sqlite3_column_int(st, 0);
	sqlite3_finalize(st);
	sqlite3_close(db);
	free(uri);
}

static void scan(sessions *out)
{
	char *idx = tool_path(&tool_agy, "conversation_summaries.db"), *uri = db_uri(idx, "mode=ro"), *convs = tool_path(&tool_agy, "conversations");
	sqlite3 *db = NULL;
	sqlite3_stmt *st = NULL;
	size_t from = out->n;
	if (sqlite3_open_v2(uri, &db, SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, NULL) == SQLITE_OK) {
		sqlite3_busy_timeout(db, 2000);
		if (sqlite3_prepare_v2(db, "select conversation_id, title, preview, workspace_uris, last_modified_time "
				       "from conversation_summaries where nesting_depth = 0", -1, &st, NULL) == SQLITE_OK)
			while (sqlite3_step(st) == SQLITE_ROW) {
				const char *cid = (const char *)sqlite3_column_text(st, 0);
				if (!nz(cid)) continue;
				json_t *uris = json_loads(nz((const char *)sqlite3_column_text(st, 3)) ? (const char *)sqlite3_column_text(st, 3) : "[]", 0, NULL);
				json_t *u0 = json_array_get(uris, 0);
				const char *u = json_is_string(u0) ? json_string_value(u0) : "?";
				char *cwd;
				if (!strncmp(u, "file://", 7)) {
					const char *path = strchr(u + 7, '/');
					cwd = unquote(path ? path : "/");
				} else {
					cwd = xstrdup(u);
				}
				char *name = xasprintf("%s.db", cid), *p = path_join(convs, name);
				struct stat sb;
				double mt = 0;
				long long size = 0;
				if (!stat(p, &sb)) { mt = sb.st_mtim.tv_sec + sb.st_mtim.tv_nsec / 1e9; size = sb.st_size; }
				double t = parse_time((const char *)sqlite3_column_text(st, 4));
				session *s = session_new(&tool_agy, cid, p, cwd, t ? t : mt, size);
				const char *title = (const char *)sqlite3_column_text(st, 1), *prev = (const char *)sqlite3_column_text(st, 2);
				set_str(&s->title, nz(title) ? title : nz(prev) ? prev : NULL);
				sessions_push(out, s);
				json_decref(uris);
				free(cwd); free(name); free(p);
			}
		sqlite3_finalize(st);
	}
	sqlite3_close(db);
	prompts(out, from);
	for (size_t i = from; i < out->n; i++) { count_steps(out->v[i]); session_named(out->v[i]); }
	free(idx); free(uri); free(convs);
}

static int delete(const session *s, char *err, size_t errlen)
{
	char *argv[] = { "agy", "conversations", "clean", "--yes", s->id, NULL };
	return run(argv, NULL, NULL, err, errlen);
}

static char **resume(const session *s) { return argv_new("agy", s ? "--conversation" : NULL, s ? s->id : NULL, NULL); }

REGISTER_TOOL(agy, .title = "Antigravity", .order = 40, .own_delete = 1, .older = (const older[]){ { "1.5.19", .no_delete = 1 }, {0} },
	.home = ".gemini/antigravity-cli", .store = "conversation_summaries.db", .message = "--prompt-interactive=")
