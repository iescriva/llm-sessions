// SPDX-License-Identifier: GPL-3.0-or-later
/* Claude Code: ~/.claude/projects/<project>/<id>.jsonl */
#include "../llm-sessions.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const tool tool_claude;

/* what the person typed, "" if it has no text, or NULL if nobody did. Old versions do not say who wrote each message: leave out the known rest */
static const char *typed(json_t *d)
{
	const char *kind = json_str(json_object_get(d, "origin"), "kind"), *text = text_of(json_object_get(json_object_get(d, "message"), "content"));
	if (!text) text = "";
	if (json_is_true(json_object_get(d, "isSidechain"))) return NULL;  /* a subagent */
	if (kind) return strcmp(kind, "human") ? NULL : text;
	if (json_is_true(json_object_get(d, "isMeta")) || json_is_true(json_object_get(d, "isCompactSummary"))) return NULL;
	return *text != '<' && strncmp(text, "[Request interrupted", 20) ? text : NULL;
}

/* the last of the summaries about a message of f: old versions also kept there those of other sessions */
static char *own_summary(json_t *all, FILE *f)
{
	char *line = NULL;
	size_t cap = 0, i, best = 0;
	json_t *o;
	rewind(f);
	while (json_array_size(all) && getline(&line, &cap, f) > 0) {
		const char *leaf;
		int named = 0;  /* parse only the lines that name one of them: the file may be large */
		json_array_foreach(all, i, o) if ((leaf = json_str(o, "leafUuid")) && strstr(line, leaf)) { named = 1; break; }
		if (!named) continue;
		json_t *d = json_loads(line, 0, NULL);
		const char *id = json_str(d, "uuid");
		json_array_foreach(all, i, o)
			if (id && i >= best && (leaf = json_str(o, "leafUuid")) && !strcmp(leaf, id)) best = i + 1;
		json_decref(d);
	}
	free(line);
	return best ? xstrdup(json_str(json_array_get(all, best - 1), "summary")) : NULL;
}

static session *read_one(const char *path, const char *proj)
{
	struct stat st;
	FILE *f;
	if (stat(path, &st) || !(f = fopen(path, "r"))) return NULL;
	const char *base = strrchr(path, '/') + 1;
	char *id = strndup(base, strlen(base) - 6);
	session *s = session_new(&tool_claude, id, path, NULL, st.st_mtim.tv_sec + st.st_mtim.tv_nsec / 1e9, st.st_size);
	free(id);
	s->proj = xstrdup(proj);
	char *ai = NULL, *line = NULL;
	json_t *sums = json_array();
	size_t cap = 0;
	while (getline(&line, &cap, f) > 0) {
		/* cheap prefilter: only parse the few record types we use */
		if (strstr(line, "\"type\":\"user\"")) {
			/* tool results are "user" records too, and the longest */
			if (nz(s->cwd) && strstr(line, "\"type\":\"tool_result\"")) continue;
		} else if (!strstr(line, "\"custom-title\"") && !strstr(line, "\"ai-title\"") && !strstr(line, "\"last-prompt\"") && !strstr(line, "\"type\":\"summary\"")) {
			continue;
		}
		json_t *d = json_loads(line, 0, NULL);
		const char *t = json_str(d, "type"), *v;
		if (!t) { json_decref(d); continue; }
		if (!strcmp(t, "user")) {
			if (!nz(s->cwd)) set_str(&s->cwd, json_str(d, "cwd"));
			if (!strstr(line, "\"type\":\"tool_result\"") && (v = typed(d))) {
				s->msgs++;
				if (!nz(s->first)) set_str(&s->first, v);
			}
		} else if (!strcmp(t, "custom-title") && nz(v = json_str(d, "customTitle"))) {
			set_str(&s->title, v);
		} else if (!strcmp(t, "ai-title") && nz(v = json_str(d, "aiTitle"))) {
			set_str(&ai, v);
		} else if (!strcmp(t, "summary") && nz(v = json_str(d, "summary"))) {  /* the title in old versions */
			json_array_append(sums, d);
		} else if (!strcmp(t, "last-prompt") && nz(v = json_str(d, "lastPrompt"))) {
			set_str(&s->last, v);
		}
		json_decref(d);
	}
	free(line);
	if (!nz(s->title)) { free(s->title); s->title = ai ? ai : own_summary(sums, f); ai = NULL; }
	fclose(f);
	json_decref(sums);
	free(ai);
	if (!nz(s->cwd)) { free(s->cwd); s->cwd = xasprintf("?/%s", proj); }
	session_named(s);
	return s;
}

/* old versions kept subagents next to the sessions */
static int is_agent(const char *name) { return !strncmp(name, "agent-", 6); }

/* whether the subagent in path is of the session id */
static int agent_of(const char *path, const char *id)
{
	FILE *f = fopen(path, "r");
	char *line = NULL;
	size_t cap = 0;
	json_t *d = f && getline(&line, &cap, f) > 0 ? json_loads(line, 0, NULL) : NULL;
	const char *of = json_str(d, "sessionId");
	int r = of && !strcmp(of, id);
	json_decref(d);
	free(line);
	if (f) fclose(f);
	return r;
}

static void scan(sessions *out)
{
	char *projects = tool_path(&tool_claude, "projects");
	DIR *pd = opendir(projects);
	struct dirent *pe, *e;
	while (pd && (pe = readdir(pd))) {
		if (pe->d_name[0] == '.') continue;
		char *pdir = path_join(projects, pe->d_name);
		DIR *d = is_dir(pdir) ? opendir(pdir) : NULL;
		while (d && (e = readdir(d))) {
			size_t n = strlen(e->d_name);
			if (n <= 6 || strcmp(e->d_name + n - 6, ".jsonl") || is_agent(e->d_name)) continue;
			char *p = path_join(pdir, e->d_name);
			session *s = read_one(p, pe->d_name);
			if (s) sessions_push(out, s);
			free(p);
		}
		if (d) closedir(d);
		free(pdir);
	}
	if (pd) closedir(pd);
	free(projects);
}

/* what the session leaves behind (subagents, file history, env, todos), then the .jsonl: if anything fails it is still listed, to retry */
static int delete(const session *s, char *err, size_t errlen)
{
	char *projects = tool_path(&tool_claude, "projects"), *pdir = path_join(projects, s->proj);
	char *fh = tool_path(&tool_claude, "file-history"), *se = tool_path(&tool_claude, "session-env"), *todos = tool_path(&tool_claude, "todos");
	char *paths[] = { path_join(pdir, s->id), path_join(fh, s->id), path_join(se, s->id) };
	int rc = 0;
	for (size_t i = 0; i < sizeof paths / sizeof *paths; i++) {
		if (!rc && rm_rf(paths[i])) { snprintf(err, errlen, "%s: %s", paths[i], strerror(errno)); rc = -1; }
		free(paths[i]);
	}
	DIR *d = opendir(todos);
	struct dirent *e;
	while (!rc && d && (e = readdir(d))) {
		size_t l = strlen(s->id);
		if (strncmp(e->d_name, s->id, l) || (e->d_name[l] && !strchr("-.", e->d_name[l]))) continue;
		char *p = path_join(todos, e->d_name);
		if (rm_rf(p)) { snprintf(err, errlen, "%s: %s", p, strerror(errno)); rc = -1; }
		free(p);
	}
	if (d) closedir(d);
	d = opendir(pdir);
	while (!rc && d && (e = readdir(d))) {
		if (!is_agent(e->d_name)) continue;
		char *p = path_join(pdir, e->d_name);
		if (agent_of(p, s->id) && rm_rf(p)) { snprintf(err, errlen, "%s: %s", p, strerror(errno)); rc = -1; }
		free(p);
	}
	if (d) closedir(d);
	if (!rc && rm_rf(s->path)) { snprintf(err, errlen, "%s: %s", s->path, strerror(errno)); rc = -1; }
	if (!rc) rmdir(pdir);  /* only if it was its last session */
	free(projects); free(pdir); free(fh); free(se); free(todos);
	return rc;
}

static char **resume(const session *s) { return argv_new("claude", s ? "--resume" : NULL, s ? s->id : NULL, NULL); }

/* every running Claude Code keeps sessions/<pid>.json, with its session and start time (internal format: anything odd is "unknown") */
static int find_open(const session *s, client *c)
{
	char *d = tool_path(&tool_claude, "sessions");
	DIR *h = opendir(d);
	int r = h ? 0 : -1;
	for (struct dirent *e; h && r != 2 && (e = readdir(h));) {
		size_t l = strlen(e->d_name);
		if (l < 6 || strcmp(e->d_name + l - 5, ".json")) continue;
		char *p = path_join(d, e->d_name);
		json_t *o = json_load_file(p, 0, NULL);
		free(p);
		const char *id = json_str(o, "sessionId"), *start = json_str(o, "procStart"), *status = json_str(o, "status"), *kind = json_str(o, "kind");
		if (!id) r = r ? r : -1;
		else if (!strcmp(id, s->id)) {
			client k = { (pid_t)json_integer_value(json_object_get(o, "pid")), start ? strtoull(start, NULL, 10) : 0, !status || strcmp(status, "idle") };
			int alive = client_alive(&k);
			if (alive < 0) r = r ? r : -1;
			else if (alive) { r = kind && !strcmp(kind, "interactive") ? 1 : 2; *c = k; }  /* only a window is ours to close */
		}
		json_decref(o);
	}
	if (h) closedir(h);
	free(d);
	return r;
}

REGISTER_TOOL(claude, .title = "Claude Code", .order = 10,
	.home_var = "CLAUDE_CONFIG_DIR", .home = ".claude", .store = "projects", .find_open = find_open)
