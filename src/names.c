// SPDX-License-Identifier: GPL-3.0-or-later
/* Names given with F2: names.json, { tool: { id: name } }. The clients' own data is not touched. */
#include "llm-sessions.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char *names_dir(void)
{
	char *data = env_path("XDG_DATA_HOME", ".local/share"), *d = path_join(data, "llm-sessions");
	free(data);
	return d;
}

/* NULL, with err filled, only if the file is there and cannot be read */
static json_t *load(char *err, size_t errlen)
{
	char *d = names_dir(), *p = path_join(d, "names.json");
	json_error_t e;
	json_t *o = access(p, F_OK) && errno == ENOENT ? json_object() : json_load_file(p, 0, &e);
	if (!o) snprintf(err, errlen, "%s: %s", p, e.text);
	else if (!json_is_object(o)) { snprintf(err, errlen, "%s", p); json_decref(o); o = NULL; }
	free(d); free(p);
	return o;
}

static int save(json_t *o, char *err, size_t errlen)
{
	/* written aside and renamed, so it is never left half done */
	char *d = names_dir(), *p = path_join(d, "names.json"), *tmp = path_join(d, "names.XXXXXX");
	int fd = mkdirs(d) ? -1 : mkstemp(tmp), rc = -1;
	if (fd >= 0) {
		rc = json_dumpfd(o, fd, JSON_INDENT(2) | JSON_SORT_KEYS);
		if (close(fd)) rc = -1;
		if (!rc) rc = rename(tmp, p);
	}
	if (rc) {
		snprintf(err, errlen, "%s: %s", p, strerror(errno));
		if (fd >= 0) unlink(tmp);
	}
	free(d); free(p); free(tmp);
	return rc;
}

void names_apply(sessions *ss)
{
	char err[256];
	json_t *o = load(err, sizeof err);
	for (size_t i = 0; o && i < ss->n; i++) {
		session *s = ss->v[i];
		const char *n = nz(json_str(json_object_get(o, s->tool->name), s->id));
		if (n) { set_str(&s->orig, s->name); set_str(&s->title, n); session_named(s); }
	}
	json_decref(o);
}

/* NULL or "" forgets the name; 0, or -1 with err filled */
int name_set(const session *s, const char *name, char *err, size_t errlen)
{
	json_t *o = load(err, errlen);  /* read again: another llm-sessions may have changed it */
	if (!o) return -1;
	json_t *t = json_object_get(o, s->tool->name);
	if (!nz(name) && !json_object_get(t, s->id)) { json_decref(o); return 0; }
	if (!json_is_object(t)) json_object_set_new(o, s->tool->name, t = json_object());
	if (nz(name)) json_object_set_new(t, s->id, json_string(name));
	else json_object_del(t, s->id);

	int rc = save(o, err, errlen);
	json_decref(o);
	return rc;
}

/* Forget the names of sessions that are gone; ss holds those of every tool. A tool without sessions may have failed
   to read them, and one with its data directory changed has others: their names stay. */
void names_prune(const sessions *ss)
{
	const struct { const char *tool, *var; } moved[] = { { "claude", "CLAUDE_CONFIG_DIR" }, { "codex", "CODEX_HOME" }, { "copilot", "COPILOT_HOME" } };
	char err[256];
	json_t *o = load(err, sizeof err), *t, *v;
	const char *tool, *id;
	void *tmp;
	int changed = 0;
	json_object_foreach(o, tool, t) {
		size_t seen = 0;
		for (size_t i = 0; i < ss->n; i++) seen += !strcmp(ss->v[i]->tool->name, tool);
		for (size_t i = 0; i < sizeof moved / sizeof *moved; i++)
			if (!strcmp(moved[i].tool, tool) && nz(getenv(moved[i].var))) seen = 0;
		if (!seen) continue;
		json_object_foreach_safe(t, tmp, id, v) {
			size_t i = 0;
			while (i < ss->n && (strcmp(ss->v[i]->id, id) || strcmp(ss->v[i]->tool->name, tool))) i++;
			if (i == ss->n) { json_object_del(t, id); changed = 1; }
		}
	}
	if (changed) save(o, err, sizeof err);  /* only tidying: a failure can wait for the next time */
	json_decref(o);
}
