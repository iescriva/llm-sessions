// SPDX-License-Identifier: GPL-3.0-or-later
/* The supported CLIs. Each file in tools/ registers its own, before main() starts. */
#include "llm-sessions.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

const tool **all_tools;
size_t nall_tools;

/* a mistake in the code of the tool: better at the first start than when the function is called */
static void check(const tool *t)
{
	const char *missing = !t->name ? "name" : !t->title ? "title" : !t->home ? "home" : !t->store ? "store"
		: !t->scan ? "scan" : !t->delete ? "delete" : !t->resume ? "resume" : NULL;
	if (!missing) return;
	fprintf(stderr, "llm-sessions: tool %s has no .%s\n", t->name ? t->name : "?", missing);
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
