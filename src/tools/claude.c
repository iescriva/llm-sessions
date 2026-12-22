// SPDX-License-Identifier: GPL-3.0-or-later
/* Claude Code: ~/.claude/projects/<project>/<id>.jsonl */
#include "../llm-sessions.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char *dir(const char *sub)
{
	char *h = env_path("CLAUDE_CONFIG_DIR", ".claude"), *d = sub ? path_join(h, sub) : xstrdup(h);
	free(h);
	return d;
}

static int detect(void)
{
	char *p = dir("projects");
	int r = is_dir(p);
	free(p);
	return r;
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
	size_t cap = 0;
	while (getline(&line, &cap, f) > 0) {
		/* cheap prefilter: only parse the few record types we use */
		if (strstr(line, "\"type\":\"user\"")) {
			s->msgs++;
			if (nz(s->cwd) && nz(s->first)) continue;
		} else if (!strstr(line, "\"custom-title\"") && !strstr(line, "\"ai-title\"") && !strstr(line, "\"last-prompt\"")) {
			continue;
		}
		json_t *d = json_loads(line, 0, NULL);
		const char *t = json_str(d, "type"), *v;
		if (!t) { json_decref(d); continue; }
		if (!strcmp(t, "user")) {
			if (!nz(s->cwd)) set_str(&s->cwd, json_str(d, "cwd"));
			json_t *origin = json_object_get(d, "origin");
			const char *kind = json_str(origin, "kind");
			if (!nz(s->first) && kind && !strcmp(kind, "human"))
				set_str(&s->first, text_of(json_object_get(json_object_get(d, "message"), "content")));
		} else if (!strcmp(t, "custom-title") && nz(v = json_str(d, "customTitle"))) {
			set_str(&s->title, v);
		} else if (!strcmp(t, "ai-title") && nz(v = json_str(d, "aiTitle"))) {
			set_str(&ai, v);
		} else if (!strcmp(t, "last-prompt") && nz(v = json_str(d, "lastPrompt"))) {
			set_str(&s->last, v);
		}
		json_decref(d);
	}
	free(line);
	fclose(f);
	if (!nz(s->title)) { free(s->title); s->title = ai; ai = NULL; }
	free(ai);
	if (!nz(s->cwd)) { free(s->cwd); s->cwd = xasprintf("?/%s", proj); }
	session_named(s);
	return s;
}

static void scan(sessions *out)
{
	char *projects = dir("projects");
	DIR *pd = opendir(projects);
	struct dirent *pe, *e;
	while (pd && (pe = readdir(pd))) {
		if (pe->d_name[0] == '.') continue;
		char *pdir = path_join(projects, pe->d_name);
		DIR *d = is_dir(pdir) ? opendir(pdir) : NULL;
		while (d && (e = readdir(d))) {
			size_t n = strlen(e->d_name);
			if (n <= 6 || strcmp(e->d_name + n - 6, ".jsonl")) continue;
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

/* the .jsonl plus what the session leaves behind: subagents, file history, env, todos */
static int delete(const session *s, char *err, size_t errlen)
{
	char *projects = dir("projects"), *pdir = path_join(projects, s->proj);
	char *fh = dir("file-history"), *se = dir("session-env"), *todos = dir("todos");
	char *paths[] = { xstrdup(s->path), path_join(pdir, s->id), path_join(fh, s->id), path_join(se, s->id) };
	int rc = 0;
	for (size_t i = 0; i < sizeof paths / sizeof *paths; i++) {
		if (!rc && rm_rf(paths[i])) { snprintf(err, errlen, "%s: %m", paths[i]); rc = -1; }
		free(paths[i]);
	}
	DIR *d = opendir(todos);
	struct dirent *e;
	while (!rc && d && (e = readdir(d))) {
		if (strncmp(e->d_name, s->id, strlen(s->id))) continue;
		char *p = path_join(todos, e->d_name);
		if (rm_rf(p)) { snprintf(err, errlen, "%s: %m", p); rc = -1; }
		free(p);
	}
	if (d) closedir(d);
	if (!rc) rmdir(pdir);  /* only if it was its last session */
	free(projects); free(pdir); free(fh); free(se); free(todos);
	return rc;
}

static char **resume(const session *s) { return argv_new("claude", "--resume", s->id, NULL); }

const tool tool_claude = { "claude", detect, scan, delete, resume };
