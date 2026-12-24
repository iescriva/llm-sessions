// SPDX-License-Identifier: GPL-3.0-or-later
/* opencode: everything in one SQLite (session_v2, session_message) */
#include "../llm-sessions.h"

#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char *db_path(void)
{
	char *data = env_path("XDG_DATA_HOME", ".local/share"), *p = path_join(data, "opencode/opencode.db");
	free(data);
	return p;
}

/* opencode (Bun) loads native libs from $TMPDIR, which fails when /tmp is noexec */
static char *tmpdir(void)
{
	char *cache = env_path("XDG_CACHE_HOME", ".cache"), *oc = path_join(cache, "opencode"), *t = path_join(oc, "tmp");
	mkdir(cache, 0700); mkdir(oc, 0700); mkdir(t, 0700);
	free(cache); free(oc);
	return t;
}

static int detect(void)
{
	char *p = db_path();
	int r = is_file(p) && in_path("opencode");
	free(p);
	return r;
}

static session *find(sessions *out, size_t from, const char *id)
{
	for (size_t i = from; i < out->n; i++)
		if (!strcmp(out->v[i]->id, id)) return out->v[i];
	return NULL;
}

static void scan(sessions *out)
{
	char *p = db_path(), *uri = xasprintf("file:%s?mode=ro", p);
	sqlite3 *db = NULL;
	sqlite3_stmt *st = NULL;
	size_t from = out->n;
	if (sqlite3_open_v2(uri, &db, SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, NULL) != SQLITE_OK) goto done;
	sqlite3_busy_timeout(db, 2000);
	if (sqlite3_prepare_v2(db, "select id, directory, title, time_updated from session_v2 "
			       "where parent_id is null and time_archived is null", -1, &st, NULL) == SQLITE_OK)
		while (sqlite3_step(st) == SQLITE_ROW) {
			const char *id = (const char *)sqlite3_column_text(st, 0), *cwd = (const char *)sqlite3_column_text(st, 1);
			if (!nz(id)) continue;
			session *s = session_new(&tool_opencode, id, p, nz(cwd) ? cwd : "?", sqlite3_column_int64(st, 3) / 1000.0, 0);
			set_str(&s->title, nz((const char *)sqlite3_column_text(st, 2)) ? (const char *)sqlite3_column_text(st, 2) : NULL);
			sessions_push(out, s);
		}
	sqlite3_finalize(st);
	st = NULL;
	if (sqlite3_prepare_v2(db, "select session_id, json_extract(data, '$.text') from session_message "
			       "where type = 'user' order by seq", -1, &st, NULL) == SQLITE_OK)
		while (sqlite3_step(st) == SQLITE_ROW) {
			session *s = find(out, from, (const char *)sqlite3_column_text(st, 0));
			if (!s) continue;
			const char *text = (const char *)sqlite3_column_text(st, 1);
			s->msgs++;
			if (!s->first) set_str(&s->first, text ? text : "");
			set_str(&s->last, text ? text : "");
		}
	sqlite3_finalize(st);
	st = NULL;
	if (sqlite3_prepare_v2(db, "select session_id, sum(length(data)) from session_message group by session_id", -1, &st, NULL) == SQLITE_OK)
		while (sqlite3_step(st) == SQLITE_ROW) {
			session *s = find(out, from, (const char *)sqlite3_column_text(st, 0));
			if (s) s->size = sqlite3_column_int64(st, 1);
		}
	sqlite3_finalize(st);
done:
	sqlite3_close(db);
	for (size_t i = from; i < out->n; i++) session_named(out->v[i]);
	free(p); free(uri);
}

/* also deletes its child (subagent) sessions */
static int delete(const session *s, char *err, size_t errlen)
{
	char *t = tmpdir(), *env = xasprintf("TMPDIR=%s", t);
	char *argv[] = { "opencode", "session", "delete", s->id, NULL };
	int rc = run(argv, NULL, env, err, errlen);
	free(t); free(env);
	return rc;
}

static char **resume(const session *s)
{
	char *t = tmpdir(), *env = xasprintf("TMPDIR=%s", t);
	char **v = argv_new("env", env, "opencode", s ? "--session" : NULL, s ? s->id : NULL, NULL);
	free(t); free(env);
	return v;
}

const tool tool_opencode = { "opencode", detect, scan, delete, resume, NULL };
