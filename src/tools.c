// SPDX-License-Identifier: GPL-3.0-or-later
/* The supported CLIs. Each file in tools/ registers its own, before main() starts. */
#include "llm-sessions.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

const tool **all_tools;
size_t nall_tools;

/* a mistake in the code of the tool; REGISTER_TOOL sees to its name and functions when compiling */
static void check(const tool *t)
{
	const char *missing = !t->title ? "title" : !t->home ? "home" : !t->store ? "store" : NULL;
	if (!missing) return;
	fprintf(stderr, "llm-sessions: tool %s has no .%s\n", t->name, missing);
	exit(1);
}

/* kept by order, then name: link order must not change what the user sees */
void tool_register(const tool *t)
{
	check(t);
	all_tools = xrealloc(all_tools, sizeof *all_tools * (nall_tools + 1));
	size_t i = nall_tools++;
	for (; i && (all_tools[i - 1]->order > t->order || (all_tools[i - 1]->order == t->order && strcmp(all_tools[i - 1]->name, t->name) > 0)); i--)
		all_tools[i] = all_tools[i - 1];
	all_tools[i] = t;
}

/* sub in the data directory of t */
char *tool_path(const tool *t, const char *sub)
{
	char *h = env_path(t->home_var, t->home), *p = path_join(h, sub);
	free(h);
	return p;
}

int tool_detect(const tool *t)
{
	char *p = tool_path(t, t->store);
	int r = access(p, F_OK) == 0 && in_path(t->name);
	free(p);
	return r;
}

/* "Claude Code, Codex…"; with closable, only those that tell which client has a session open */
char *tool_titles(int closable)
{
	char *l = xstrdup("");
	for (size_t i = 0; i < nall_tools; i++) {
		if (closable && !all_tools[i]->find_open) continue;
		char *more = xasprintf("%s%s%s", l, *l ? ", " : "", all_tools[i]->title);
		free(l);
		l = more;
	}
	return l;
}

/* the first number with a dot in what `name --version` prints, or NULL */
static char *client_version(const tool *t)
{
	char *cmd = xasprintf("%s --version 2>/dev/null </dev/null", t->name), *line = NULL, *v = NULL;  /* name is a C identifier */
	size_t cap = 0;
	FILE *f = popen(cmd, "r");
	while (f && getline(&line, &cap, f) > 0)
		for (char *p = line; !v && *p; ) {
			size_t n = strspn(p, "0123456789.");
			if (n && isdigit((unsigned char)*p) && memchr(p, '.', n)) v = strndup(p, n);
			p += n ? n : 1;
		}
	if (f) pclose(f);
	free(cmd); free(line);
	return v;
}

/* by numbers: 1.9 < 1.24, and 1.24 = 1.24.0 */
static int version_cmp(const char *a, const char *b)
{
	while (*a || *b) {
		unsigned long x = strtoul(a, (char **)&a, 10), y = strtoul(b, (char **)&b, 10);
		if (x != y) return x < y ? -1 : 1;
		if (*a) a++;
		if (*b) b++;
	}
	return 0;
}

/* *o: what the installed client does differently when deleting, or when opening; NULL if nothing. -1 if its version can't be told */
int tool_older(const tool *t, int deleting, const older **o)
{
	int asks = 0;
	*o = NULL;
	for (const older *e = t->older; e && e->before; e++) asks |= deleting ? e->no_delete || e->delete : e->resume || e->message;
	if (!asks) return 0;
	char *v = client_version(t);
	if (!v) return -1;
	for (const older *e = t->older; e->before && !*o; e++) if (version_cmp(v, e->before) < 0) *o = e;
	free(v);
	return 0;
}
