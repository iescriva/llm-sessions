// SPDX-License-Identifier: GPL-3.0-or-later
/* Codex: ~/.codex/sessions/YYYY/MM/DD/rollout-*.jsonl, titles in session_index.jsonl */
#include "../llm-sessions.h"

#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const tool tool_codex;

typedef struct { char **id, **name; size_t n, cap; } titles;

static void titles_load(titles *t)
{
	char *p = tool_path(&tool_codex, "session_index.jsonl"), *line = NULL;
	FILE *f = fopen(p, "r");
	size_t cap = 0;
	while (f && getline(&line, &cap, f) > 0) {
		json_t *d = json_loads(line, 0, NULL);
		const char *id = json_str(d, "id"), *name = json_str(d, "thread_name");
		if (nz(id) && nz(name)) {
			size_t i;
			for (i = 0; i < t->n && strcmp(t->id[i], id); i++) ;
			if (i == t->n) {  /* later lines win (renames) */
				if (t->n == t->cap) {
					t->cap = t->cap ? t->cap * 2 : 32;
					t->id = xrealloc(t->id, sizeof *t->id * t->cap);
					t->name = xrealloc(t->name, sizeof *t->name * t->cap);
				}
				t->id[t->n] = xstrdup(id);
				t->name[t->n++] = NULL;
			}
			set_str(&t->name[i], name);
		}
		json_decref(d);
	}
	if (f) fclose(f);
	free(line); free(p);
}

static session *read_one(const char *path)
{
	struct stat st;
	FILE *f;
	if (stat(path, &st) || !(f = fopen(path, "r"))) return NULL;
	char *line = NULL;
	size_t cap = 0;
	session *s = NULL;
	json_t *meta = getline(&line, &cap, f) > 0 ? json_loads(line, 0, NULL) : NULL;
	const char *type = json_str(meta, "type");
	if (type && !strcmp(type, "session_meta")) {
		json_t *p = json_object_get(meta, "payload");
		const char *id = nz(json_str(p, "id")) ? json_str(p, "id") : json_str(p, "session_id");
		const char *cwd = nz(json_str(p, "cwd")) ? json_str(p, "cwd") : "?";
		if (id) s = session_new(&tool_codex, id, path, cwd, st.st_mtim.tv_sec + st.st_mtim.tv_nsec / 1e9, st.st_size);
	}
	json_decref(meta);
	while (s && getline(&line, &cap, f) > 0) {
		if (!strstr(line, "\"role\":\"user\"")) continue;
		json_t *d = json_loads(line, 0, NULL), *p = json_object_get(d, "payload"), *c;
		const char *t = json_str(p, "type"), *text = "";
		if (!t || strcmp(t, "message")) { json_decref(d); continue; }
		size_t i;
		json_array_foreach(json_object_get(p, "content"), i, c) {
			const char *ct = json_str(c, "type");
			if (ct && !strcmp(ct, "input_text")) { text = json_str(c, "text") ? json_str(c, "text") : ""; break; }
		}
		/* '<…>' and AGENTS.md are context Codex injects, not typed by the person */
		if (text[0] != '<' && !(!strncmp(text, "# AGENTS.md instructions", 24) && strstr(text, "<INSTRUCTIONS>"))) {
			s->msgs++;
			if (!nz(s->first)) set_str(&s->first, text);
			set_str(&s->last, text);
		}
		json_decref(d);
	}
	free(line);
	fclose(f);
	if (s && !nz(s->id)) { session_free(s); s = NULL; }
	return s;
}

static sessions *walk_out;
static titles walk_titles;

static int walk(const char *p, const struct stat *sb, int flag, struct FTW *w)
{
	(void)sb;
	const char *b = p + w->base;
	size_t n = strlen(b);
	if (flag != FTW_F || strncmp(b, "rollout-", 8) || n < 6 || strcmp(b + n - 6, ".jsonl")) return 0;
	session *s = read_one(p);
	if (!s) return 0;
	for (size_t i = 0; i < walk_titles.n; i++)
		if (!strcmp(walk_titles.id[i], s->id)) { set_str(&s->title, walk_titles.name[i]); break; }
	session_named(s);
	sessions_push(walk_out, s);
	return 0;
}

static void scan(sessions *out)
{
	char *p = tool_path(&tool_codex, "sessions");
	titles t = {0};
	titles_load(&t);
	walk_out = out;
	walk_titles = t;
	nftw(p, walk, 16, FTW_PHYS);
	for (size_t i = 0; i < t.n; i++) { free(t.id[i]); free(t.name[i]); }
	free(t.id); free(t.name); free(p);
}

/* codex cleans its own indexes and databases too; --force because we already asked (it won't without a tty) */
static int delete(const session *s, char *err, size_t errlen)
{
	char *argv[] = { "codex", "delete", "--force", s->id, NULL };
	return run(argv, NULL, NULL, err, errlen);
}

static char **resume(const session *s) { return argv_new("codex", s ? "resume" : NULL, s ? s->id : NULL, NULL); }

REGISTER_TOOL(codex, .title = "Codex", .order = 20, .own_delete = 1, .older = (const older[]){ { "0.140.0", .no_delete = 1 }, {0} },
	.home_var = "CODEX_HOME", .home = ".codex", .store = "sessions")
