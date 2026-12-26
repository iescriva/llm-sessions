// SPDX-License-Identifier: GPL-3.0-or-later
/* What only we know of the sessions: names given with F2 (names.json, { tool: { id: name } }) and the hidden ones
   (hidden.json, { tool: { id: true } }). Also what d starts on, if chosen (prefs.json, { tool: { "delete_first": bool } }). The clients' own data is not touched. */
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
static json_t *load(const char *file, char *err, size_t errlen)
{
	char *d = names_dir(), *p = path_join(d, file);
	json_error_t e;
	json_t *o = access(p, F_OK) && errno == ENOENT ? json_object() : json_load_file(p, 0, &e);
	if (!o) snprintf(err, errlen, "%s: %s", p, e.text);
	else if (!json_is_object(o)) { snprintf(err, errlen, "%s", p); json_decref(o); o = NULL; }
	free(d); free(p);
	return o;
}

static int save(const char *file, json_t *o, char *err, size_t errlen)
{
	char *d = names_dir(), *p = path_join(d, file);
	int rc = mkdirs(d) || json_save(o, p, JSON_INDENT(2) | JSON_SORT_KEYS) ? -1 : 0;
	if (rc) snprintf(err, errlen, "%s: %s", p, strerror(errno));
	free(d); free(p);
	return rc;
}

static const char names[] = "names.json", hidden[] = "hidden.json", prefs[] = "prefs.json";

void names_apply(sessions *ss)
{
	char err[256];
	json_t *o = load(names, err, sizeof err), *h = load(hidden, err, sizeof err);
	for (size_t i = 0; i < ss->n; i++) {
		session *s = ss->v[i];
		const char *n = nz(json_str(json_object_get(o, s->tool->name), s->id));
		if (n) { set_str(&s->orig, s->name); set_str(&s->title, n); session_named(s); }
		s->hidden = json_is_true(json_object_get(json_object_get(h, s->tool->name), s->id));
	}
	json_decref(o); json_decref(h);
}

/* value (taken over) for each of v, or forget them if NULL; 0, or -1 with err filled */
static int set(const char *file, session *const *v, size_t n, json_t *value, char *err, size_t errlen)
{
	json_t *o = load(file, err, errlen);  /* read again: another llm-sessions may have changed it */
	int rc = o ? 0 : -1, changed = 0;
	for (size_t i = 0; o && i < n; i++) {
		const char *tool = v[i]->tool->name, *id = v[i]->id;
		json_t *t = json_object_get(o, tool);
		if (!value && !json_object_get(t, id)) continue;
		if (!json_is_object(t)) json_object_set_new(o, tool, t = json_object());
		if (value) json_object_set(t, id, value);
		else json_object_del(t, id);
		changed = 1;
	}
	if (changed) rc = save(file, o, err, errlen);
	json_decref(o); json_decref(value);
	return rc;
}

/* NULL or "" forgets the name */
int name_set(const session *s, const char *name, char *err, size_t errlen)
{
	return set(names, (session *const *)&s, 1, nz(name) ? json_string(name) : NULL, err, errlen);
}

int hidden_set(session *const *v, size_t n, int on, char *err, size_t errlen)
{
	return set(hidden, v, n, on ? json_true() : NULL, err, errlen);
}

int hidden_any(void)
{
	char err[256];
	const char *tool;
	json_t *o = load(hidden, err, sizeof err), *t;
	int any = 0;
	json_object_foreach(o, tool, t) any |= json_object_size(t) > 0;
	json_decref(o);
	return any;
}

/* s was deleted; what fails goes with names_prune */
void names_forget(session *s)
{
	char err[256];
	name_set(s, NULL, err, sizeof err);
	hidden_set(&s, 1, 0, err, sizeof err);
}

static void prune(const char *file, const sessions *ss)
{
	char err[256];
	json_t *o = load(file, err, sizeof err), *t, *v;
	const char *tool, *id;
	void *tmp;
	int changed = 0;
	json_object_foreach(o, tool, t) {
		size_t seen = 0;
		for (size_t i = 0; i < ss->n; i++) seen += !strcmp(ss->v[i]->tool->name, tool);
		for (size_t i = 0; i < nall_tools; i++)
			if (!strcmp(all_tools[i]->name, tool) && all_tools[i]->home_var && nz(getenv(all_tools[i]->home_var))) seen = 0;
		if (!seen) continue;
		json_object_foreach_safe(t, tmp, id, v) {
			size_t i = 0;
			while (i < ss->n && (strcmp(ss->v[i]->id, id) || strcmp(ss->v[i]->tool->name, tool))) i++;
			if (i == ss->n) { json_object_del(t, id); changed = 1; }
		}
	}
	if (changed) save(file, o, err, sizeof err);  /* only tidying: a failure can wait for the next time */
	json_decref(o);
}

/* Forget the sessions that are gone; ss holds those of every tool. A tool without sessions may have failed to read
   them, and one with its data directory changed has others: theirs stay. */
void names_prune(const sessions *ss)
{
	prune(names, ss);
	prune(hidden, ss);
}

int delete_first(const tool *t)
{
	char err[256];
	json_t *o = load(prefs, err, sizeof err), *v = json_object_get(json_object_get(o, t->name), "delete_first");
	int r = json_is_boolean(v) ? json_is_true(v) : t->own_delete;
	json_decref(o);
	return r;
}

/* for the tools of the n sessions in v */
int delete_first_set(session *const *v, size_t n, int on, char *err, size_t errlen)
{
	json_t *o = load(prefs, err, errlen);
	for (size_t i = 0; o && i < n; i++) {
		json_t *t = json_object_get(o, v[i]->tool->name);
		if (!json_is_object(t)) json_object_set_new(o, v[i]->tool->name, t = json_object());
		json_object_set_new(t, "delete_first", json_boolean(on));
	}
	int rc = o ? save(prefs, o, err, errlen) : -1;
	json_decref(o);
	return rc;
}
