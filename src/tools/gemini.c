// SPDX-License-Identifier: GPL-3.0-or-later
/* Gemini CLI: ~/.gemini/tmp/<project>/chats/session-*.jsonl, the project's directory in tmp/<project>/.project_root */
#include "../llm-sessions.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const tool tool_gemini;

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

static int is_uuid(const char *s) { return strlen(s) == 36 && strspn(s, "0123456789abcdefABCDEF-") == 36; }

static int forget(char *path, char *err, size_t errlen)
{
	int rc = rm_rf(path);
	if (rc) snprintf(err, errlen, "%s: %m", path);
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
	if (!rc) rc = forget(xstrdup(s->path), err, errlen);
	free(chats); free(tmp); free(subs);
	return rc ? -1 : 0;
}

static char **resume(const session *s) { return argv_new("gemini", s ? "--resume" : NULL, s ? s->id : NULL, NULL); }

REGISTER_TOOL(gemini, .title = "Gemini CLI", .order = 30,
	.home_var = "GEMINI_CLI_HOME", .home = "", .store = ".gemini/tmp", .message = "--prompt-interactive=")
