// SPDX-License-Identifier: GPL-3.0-or-later
/* GitHub Copilot CLI: ~/.copilot/session-state/<id>/{workspace.yaml,events.jsonl}, indexed in session-store.db */
#include "../llm-sessions.h"

#include <dirent.h>
#include <sqlite3.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const tool tool_copilot;

/* a YAML string in double quotes: as in JSON, but for \\xHH and some spaces and control characters */
static json_t *json_escapes(const char *s)
{
	char *o = xmalloc(strlen(s) * 3 + 1), *p = o;
	while (*s) {
		if (*s != '\\' || !s[1]) *p++ = *s++;
		else if (s[1] == 'x') { p += sprintf(p, "\\u00"); s += 2; }
		else if (strchr("0aveNLP_ ", s[1])) { *p++ = ' '; s += 2; }
		else { *p++ = *s++; *p++ = *s++; }
	}
	*p = 0;
	json_t *j = json_loads(o, JSON_DECODE_ANY, NULL);
	free(o);
	return j;
}

/* value of a top-level "key: value" of workspace.yaml, in one line even if it takes several (folded, or a ">-" or "|" block) */
static char *yaml_get(const char *path, const char *key)
{
	FILE *f = fopen(path, "r");
	char *line = NULL, *v = NULL;
	size_t cap = 0, kl = strlen(key);
	while (f && !v && getline(&line, &cap, f) > 0)
		if (!strncmp(line, key, kl) && line[kl] == ':' && line[kl + 1] == ' ') {
			int folded = 0;
			char *all = xstrdup(strchr(">|", line[kl + 2]) ? "" : line + kl + 2);
			while (getline(&line, &cap, f) > 0 && (*line == ' ' || *line == '\n' || *line == '\r')) {
				char *more = xasprintf("%s %s", all, line);
				free(all);
				all = more;
				folded = 1;
			}
			v = folded ? oneline(all) : xstrdup(all);  /* a path may have two spaces together */
			free(all);
			size_t n = strlen(v);
			while (n && strchr(" \r\n", v[n - 1])) v[--n] = 0;
			if (n > 1 && *v == '"' && v[n - 1] == '"') {
				json_t *j = json_escapes(v);
				if (json_is_string(j)) set_str(&v, json_string_value(j));
				else { v[n - 1] = 0; memmove(v, v + 1, n - 1); }
				json_decref(j);
			} else if (n > 1 && *v == '\'' && v[n - 1] == '\'') {
				char *o = v;
				v[n - 1] = 0;
				for (char *p = v + 1; *p; p++) { *o++ = *p; if (*p == '\'' && p[1] == '\'') p++; }
				*o = 0;
			}
		}
	if (f) fclose(f);
	free(line);
	return v;
}

static session *read_one(const char *sdir, const char *id)
{
	char *ws = path_join(sdir, "workspace.yaml"), *ev = path_join(sdir, "events.jsonl");
	struct stat st;
	session *s = NULL;
	FILE *f;
	if (!stat(ev, &st) && (f = fopen(ev, "r"))) {  /* no events: opened and left without a prompt */
		char *cwd = yaml_get(ws, "cwd"), *name = yaml_get(ws, "name"), *line = NULL;
		size_t cap = 0;
		s = session_new(&tool_copilot, id, sdir, nz(cwd) ? cwd : "?", st.st_mtim.tv_sec + st.st_mtim.tv_nsec / 1e9, st.st_size);
		set_str(&s->title, nz(name));
		while (getline(&line, &cap, f) > 0) {
			if (!strstr(line, "\"user.message\"")) continue;
			json_t *d = json_loads(line, 0, NULL);
			const char *t = json_str(d, "type"), *text = json_str(json_object_get(d, "data"), "content");
			if (t && !strcmp(t, "user.message") && nz(text) && text[0] != '/') {
				s->msgs++;
				if (!nz(s->first)) set_str(&s->first, text);
				set_str(&s->last, text);
			}
			json_decref(d);
		}
		fclose(f);
		free(line); free(cwd); free(name);
	}
	free(ws); free(ev);
	return s;
}

static void scan(sessions *out)
{
	char *sd = tool_path(&tool_copilot, "session-state");
	DIR *d = opendir(sd);
	struct dirent *e;
	while (d && (e = readdir(d))) {
		if (e->d_name[0] == '.') continue;
		char *p = path_join(sd, e->d_name);
		session *s = is_dir(p) ? read_one(p, e->d_name) : NULL;
		if (s) { session_named(s); sessions_push(out, s); }
		free(p);
	}
	if (d) closedir(d);
	free(sd);
}

/* the CLI has no delete command: drop its rows from session-store.db (every table with a session_id column) */
static int db_forget(const char *id, char *err, size_t errlen)
{
	char *p = tool_path(&tool_copilot, "session-store.db");
	sqlite3 *db = NULL;
	sqlite3_stmt *st = NULL;
	int rc = 0;
	if (!is_file(p)) { free(p); return 0; }
	if (sqlite3_open_v2(p, &db, SQLITE_OPEN_READWRITE, NULL) != SQLITE_OK) goto fail;
	sqlite3_busy_timeout(db, 5000);
	if (sqlite3_exec(db, "begin immediate", NULL, NULL, NULL) != SQLITE_OK) goto fail;
	char **tables = NULL;
	size_t nt = 0;
	if (sqlite3_prepare_v2(db, "select m.name from sqlite_master m, pragma_table_info(m.name) c "
			       "where m.type = 'table' and c.name = 'session_id'", -1, &st, NULL) == SQLITE_OK)
		while (sqlite3_step(st) == SQLITE_ROW) {
			tables = xrealloc(tables, sizeof *tables * (nt + 1));
			tables[nt++] = xstrdup((const char *)sqlite3_column_text(st, 0));
		}
	sqlite3_finalize(st);
	for (size_t i = 0; i <= nt && !rc; i++) {
		char *q = i < nt ? sqlite3_mprintf("delete from \"%w\" where session_id = ?", tables[i])
				 : sqlite3_mprintf("delete from sessions where id = ?");
		rc = sqlite3_prepare_v2(db, q, -1, &st, NULL) != SQLITE_OK;
		if (!rc) { sqlite3_bind_text(st, 1, id, -1, SQLITE_STATIC); rc = sqlite3_step(st) != SQLITE_DONE; }
		sqlite3_finalize(st);
		sqlite3_free(q);
	}
	for (size_t i = 0; i < nt; i++) free(tables[i]);
	free(tables);
	if (rc || sqlite3_exec(db, "commit", NULL, NULL, NULL) != SQLITE_OK) goto fail;
	sqlite3_close(db);
	free(p);
	return 0;
fail:
	snprintf(err, errlen, "%s: %s", p, db ? sqlite3_errmsg(db) : "?");
	sqlite3_exec(db, "rollback", NULL, NULL, NULL);
	sqlite3_close(db);
	free(p);
	return -1;
}

/* drop the id from the per-directory sidebar lists */
static void sidebar_forget(const char *id)
{
	char *sd = tool_path(&tool_copilot, "sidebar-sessions-state");
	DIR *d = opendir(sd);
	struct dirent *e;
	while (d && (e = readdir(d))) {
		size_t n = strlen(e->d_name);
		if (n < 5 || strcmp(e->d_name + n - 5, ".json")) continue;
		char *p = path_join(sd, e->d_name);
		json_t *j = json_load_file(p, 0, NULL), *ids = json_object_get(j, "sessionIds");
		int changed = 0;
		for (size_t i = json_array_size(ids); i-- > 0;) {
			json_t *v = json_array_get(ids, i);
			if (json_is_string(v) && !strcmp(json_string_value(v), id)) { json_array_remove(ids, i); changed = 1; }
		}
		if (changed) json_save(j, p, JSON_INDENT(2) | JSON_PRESERVE_ORDER);
		json_decref(j);
		free(p);
	}
	if (d) closedir(d);
	free(sd);
}

static int delete(const session *s, char *err, size_t errlen)
{
	if (db_forget(s->id, err, errlen)) return -1;
	sidebar_forget(s->id);
	char *name = xasprintf("session-state/.session-operation-locks/%s.lock", s->id), *lock = tool_path(&tool_copilot, name);
	remove(lock);
	free(lock); free(name);
	if (rm_rf(s->path)) { snprintf(err, errlen, "%s: %s", s->path, strerror(errno)); return -1; }
	return 0;
}

static char **resume(const session *s) { return argv_new("copilot", s ? "--resume" : NULL, s ? s->id : NULL, NULL); }

REGISTER_TOOL(copilot, .title = "Copilot CLI", .order = 60,
	.home_var = "COPILOT_HOME", .home = ".copilot", .store = "session-state", .message = "--interactive=")
