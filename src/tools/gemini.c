// SPDX-License-Identifier: GPL-3.0-or-later
/* Gemini CLI: ~/.gemini/tmp/<project>/chats/session-*.jsonl, the project's directory in tmp/<project>/.project_root */
#include "../llm-sessions.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char *tmpdir(void)
{
	char *h = env_path("GEMINI_CLI_HOME", ""), *g = path_join(h, ".gemini"), *t = path_join(g, "tmp");
	free(h); free(g);
	return t;
}

static int detect(void)
{
	char *t = tmpdir();
	int r = is_dir(t) && in_path("gemini");
	free(t);
	return r;
}

static session *read_one(const char *path, const char *cwd)
{
	struct stat st;
	FILE *f;
	if (stat(path, &st) || !(f = fopen(path, "r"))) return NULL;
	char *line = NULL;
	size_t cap = 0;
	session *s = NULL;
	json_t *meta = getline(&line, &cap, f) > 0 ? json_loads(line, 0, NULL) : NULL;
	const char *id = json_str(meta, "sessionId"), *kind = json_str(meta, "kind");
	if (nz(id) && (!json_object_get(meta, "kind") || (kind && !strcmp(kind, "main")))) {  /* subagent chats resume through their parent */
		s = session_new(&tool_gemini, id, path, cwd, st.st_mtim.tv_sec + st.st_mtim.tv_nsec / 1e9, st.st_size);
		set_str(&s->title, json_str(meta, "summary"));
	}
	json_decref(meta);
	while (s && getline(&line, &cap, f) > 0) {
		if (!strstr(line, "\"summary\"") && !strstr(line, "\"type\":\"user\"")) continue;
		json_t *d = json_loads(line, 0, NULL);
		const char *sum = json_str(json_object_get(d, "$set"), "summary"), *t = json_str(d, "type");
		if (nz(sum)) set_str(&s->title, sum);
		if (t && !strcmp(t, "user")) {
			const char *text = text_of(json_object_get(d, "content"));
			if (!text) text = "";
			if (text[0] != '<' && text[0] != '/') {  /* injected context, slash commands */
				s->msgs++;
				if (!nz(s->first)) set_str(&s->first, text);
				set_str(&s->last, text);
			}
		}
		json_decref(d);
	}
	free(line);
	fclose(f);
	return s;
}

static void scan(sessions *out)
{
	char *tmp = tmpdir();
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
			while (*a && isspace((unsigned char)*a)) a++;
			while (z > a && isspace((unsigned char)z[-1])) *--z = 0;
			cwd = xstrdup(a);
		}
		if (f) fclose(f);
		free(line);
		if (!cwd) cwd = xasprintf("?/%s", pe->d_name);
		DIR *d = is_dir(chats) ? opendir(chats) : NULL;
		while (d && (e = readdir(d))) {
			size_t n = strlen(e->d_name);
			if (strncmp(e->d_name, "session-", 8) || n < 6 || strcmp(e->d_name + n - 6, ".jsonl")) continue;
			char *p = path_join(chats, e->d_name);
			session *s = read_one(p, cwd);
			if (s) { session_named(s); sessions_push(out, s); }
			free(p);
		}
		if (d) closedir(d);
		free(pdir); free(chats); free(rootf); free(cwd);
	}
	if (td) closedir(td);
	free(tmp);
}

/* what `gemini --delete-session` does, without needing to log in: chat file, its log, tool outputs and subagent dir */
static int delete(const session *s, char *err, size_t errlen)
{
	char *chats = xstrdup(s->path);
	*strrchr(chats, '/') = 0;
	char *tmp = xstrdup(chats);
	*strrchr(tmp, '/') = 0;
	char *paths[] = { xstrdup(s->path), xasprintf("%s/logs/session-%s.jsonl", tmp, s->id),
			  xasprintf("%s/tool-outputs/session-%s", tmp, s->id), path_join(tmp, s->id) };
	int rc = 0;
	for (size_t i = 0; i < sizeof paths / sizeof *paths; i++) {
		if (!rc && rm_rf(paths[i])) { snprintf(err, errlen, "%s: %m", paths[i]); rc = -1; }
		free(paths[i]);
	}
	free(chats); free(tmp);
	return rc;
}

static char **resume(const session *s) { return argv_new("gemini", s ? "--resume" : NULL, s ? s->id : NULL, NULL); }

const tool tool_gemini = { "gemini", detect, scan, delete, resume, NULL };
