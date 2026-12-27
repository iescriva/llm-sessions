// SPDX-License-Identifier: GPL-3.0-or-later
/* Gemini CLI: ~/.gemini/tmp/<project>/chats/session-*.jsonl (.json before 0.39), the project's directory in tmp/<project>/.project_root */
#include "../llm-sessions.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const tool tool_gemini;

static session *from_meta(json_t *meta, const char *path, const char *cwd)
{
	struct stat st;
	const char *id = json_str(meta, "sessionId"), *kind = json_str(meta, "kind");
	/* subagent chats resume through their parent */
	if (!nz(id) || (json_object_get(meta, "kind") && !(kind && !strcmp(kind, "main"))) || stat(path, &st)) return NULL;
	session *s = session_new(&tool_gemini, id, path, cwd, st.st_mtim.tv_sec + st.st_mtim.tv_nsec / 1e9, st.st_size);
	set_str(&s->title, json_str(meta, "summary"));
	return s;
}

static void add_message(session *s, json_t *d)
{
	const char *t = json_str(d, "type"), *text = text_of(json_object_get(d, "content"));
	if (!t || strcmp(t, "user")) return;
	if (!text) text = "";
	if (text[0] == '<' || text[0] == '/') return;  /* injected context, slash commands */
	s->msgs++;
	if (!nz(s->first)) set_str(&s->first, text);
	set_str(&s->last, text);
}

/* before 0.39: a single object with everything */
static session *read_old(const char *path, const char *cwd)
{
	json_t *all = json_load_file(path, 0, NULL), *d;
	session *s = from_meta(all, path, cwd);
	size_t i;
	if (s) json_array_foreach(json_object_get(all, "messages"), i, d) add_message(s, d);
	json_decref(all);
	return s;
}

static session *read_one(const char *path, const char *cwd)
{
	FILE *f = fopen(path, "r");
	if (!f) return NULL;
	char *line = NULL;
	size_t cap = 0;
	json_t *meta = getline(&line, &cap, f) > 0 ? json_loads(line, 0, NULL) : NULL;
	session *s = from_meta(meta, path, cwd);
	json_decref(meta);
	while (s && getline(&line, &cap, f) > 0) {
		if (!strstr(line, "\"summary\"") && !strstr(line, "\"type\":\"user\"")) continue;
		json_t *d = json_loads(line, 0, NULL);
		const char *sum = json_str(json_object_get(d, "$set"), "summary");
		if (nz(sum)) set_str(&s->title, sum);
		add_message(s, d);
		json_decref(d);
	}
	free(line);
	fclose(f);
	return s;
}

/* On resuming x.json, Gemini goes on in x.jsonl and leaves the old one. The other of the two, if it is the same session, or NULL. */
static char *twin(const session *s)
{
	size_t n = strlen(s->path);
	int old = s->path[n - 1] == 'n';
	char *p = old ? xasprintf("%sl", s->path) : xstrdup(s->path);
	if (!old) p[n - 1] = 0;
	session *o = !is_file(p) ? NULL : old ? read_one(p, "") : read_old(p, "");
	int same = o && !strcmp(o->id, s->id);
	session_free(o);
	if (!same) { free(p); p = NULL; }
	return p;
}

static void scan(sessions *out)
{
	char *tmp = tool_path(&tool_gemini, tool_gemini.store);
	DIR *td = opendir(tmp);
	struct dirent *pe, *e;
	while (td && (pe = readdir(td))) {
		if (pe->d_name[0] == '.') continue;
		char *pdir = path_join(tmp, pe->d_name), *chats = path_join(pdir, "chats"), *rootf = path_join(pdir, ".project_root");
		char *cwd = NULL, *line = NULL;
		size_t cap = 0;
		FILE *f = fopen(rootf, "r");
		if (f && getline(&line, &cap, f) > 0) {
			char *a = line, *z = line + strlen(line);
			while (*a && is_space(*a)) a++;
			while (z > a && is_space(z[-1])) *--z = 0;
			cwd = xstrdup(a);
		}
		if (f) fclose(f);
		free(line);
		if (!cwd) cwd = xasprintf("?/%s", pe->d_name);
		DIR *d = is_dir(chats) ? opendir(chats) : NULL;
		while (d && (e = readdir(d))) {
			const char *ext = strrchr(e->d_name, '.');
			int old = ext && !strcmp(ext, ".json");
			if (strncmp(e->d_name, "session-", 8) || !ext || (!old && strcmp(ext, ".jsonl"))) continue;
			char *p = path_join(chats, e->d_name), *newer = NULL;
			session *s = old ? read_old(p, cwd) : read_one(p, cwd);
			if (s && old && (newer = twin(s))) session_free(s);
			else if (s) { session_named(s); sessions_push(out, s); }
			free(p); free(newer);
		}
		if (d) closedir(d);
		free(pdir); free(chats); free(rootf); free(cwd);
	}
	if (td) closedir(td);
	free(tmp);
}

static int is_uuid(const char *s) { return strlen(s) == 36 && strspn(s, "0123456789abcdefABCDEF-") == 36; }

static int forget(char *path, char *err, size_t errlen)
{
	int rc = rm_rf(path);
	if (rc) snprintf(err, errlen, "%s: %s", path, strerror(errno));
	free(path);
	return rc;
}

/* log, tool outputs and directory of a session or subagent */
static int forget_id(const char *tmp, const char *id, char *err, size_t errlen)
{
	return forget(xasprintf("%s/logs/session-%s.jsonl", tmp, id), err, errlen)
		|| forget(xasprintf("%s/tool-outputs/session-%s", tmp, id), err, errlen)
		|| (is_uuid(id) && forget(path_join(tmp, id), err, errlen));  /* tmp also has chats/, logs/… */
}

/* What `gemini --delete-session <id>` does, without needing to log in, and never another session: if it does not find
   the id in the current project, it takes its first digits as a position in the list. The chat goes last, to be able to retry. */
static int delete(const session *s, char *err, size_t errlen)
{
	char *chats = xstrdup(s->path);
	*strrchr(chats, '/') = 0;
	char *tmp = xstrdup(chats), *subs = path_join(chats, s->id);
	*strrchr(tmp, '/') = 0;
	int rc = forget_id(tmp, s->id, err, errlen);
	DIR *d = !rc && is_uuid(s->id) ? opendir(subs) : NULL;  /* chats/<id>/<subagent>.jsonl */
	for (struct dirent *e; d && !rc && (e = readdir(d));) {
		char *id = xstrdup(e->d_name), *ext = strrchr(id, '.');
		if (ext && ext != id && *id != '.' && (!strcmp(ext, ".jsonl") || !strcmp(ext, ".json"))) {
			*ext = 0;
			rc = forget_id(tmp, id, err, errlen);
		}
		free(id);
	}
	if (d) {
		closedir(d);
		if (!rc) rc = forget(xstrdup(subs), err, errlen);
	}
	char *other = rc ? NULL : twin(s);
	if (other) rc = forget(other, err, errlen);
	if (!rc) rc = forget(xstrdup(s->path), err, errlen);
	free(chats); free(tmp); free(subs);
	return rc ? -1 : 0;
}

static char **resume(const session *s) { return argv_new("gemini", s ? "--resume" : NULL, s ? s->id : NULL, NULL); }

REGISTER_TOOL(gemini, .title = "Gemini CLI", .order = 30,
	.home_var = "GEMINI_CLI_HOME", .home = "", .store = ".gemini/tmp", .message = "--prompt-interactive=")
