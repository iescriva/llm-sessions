// SPDX-License-Identifier: GPL-3.0-or-later
#include "llm-sessions.h"

#include <errno.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <stdint.h>
#endif

#ifndef VERSION
#define VERSION "unknown"
#endif

#ifndef LOCALEDIR
#define LOCALEDIR "/usr/share/locale"
#endif

/* <dir of the binary>/../share/locale when it exists, so an unpacked tarball finds its translations; else LOCALEDIR (set by the Makefile from PREFIX) */
static void license(void)
{
	fputs("Copyright (C) 2026 Iván Vicente Escrivá Aparisi\n", stdout);
	fputs(_("License GPLv3+: GNU GPL version 3 or later <https://gnu.org/licenses/gpl.html>.\n"
		"This is free software: you are free to change and redistribute it.\n"
		"There is NO WARRANTY, to the extent permitted by law.\n"), stdout);
}

static char *locale_dir(void)
{
	char exe[4096];
#ifdef __APPLE__
	uint32_t sz = sizeof exe;
	ssize_t n = _NSGetExecutablePath(exe, &sz) ? -1 : (ssize_t)strlen(exe);
#else
	ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
#endif
	if (n > 0) {
		exe[n] = 0;
		char *slash = strrchr(exe, '/');
		if (slash) {
			*slash = 0;
			char *d = xasprintf("%s/../share/locale", exe);
			if (is_dir(d)) return d;
			free(d);
		}
	}
	return xstrdup(LOCALEDIR);
}

int main(int argc, char **argv)
{
	setlocale(LC_ALL, "");
	char *ldir = locale_dir();
	bindtextdomain("llm-sessions", ldir);
	free(ldir);
	textdomain("llm-sessions");

	const char *opt = argc > 1 ? argv[1] : "";
	if (!strcmp(opt, "-V") || !strcmp(opt, "--version")) {
		printf("llm-sessions %s\n", VERSION);
		license();
		return 0;
	}
	if (!strcmp(opt, "-h") || !strcmp(opt, "--help")) {
		fputs(_("Usage: llm-sessions [-l | --list[=FORMAT]] [-h | --help] [-V | --version] [--] [ARGS...]\n"
			"\n"
			"Lists the sessions of the LLM command-line clients it finds (Claude Code, Codex,\n"
			"Gemini CLI, Antigravity, opencode, Copilot CLI) by directory, to resume or\n"
			"delete them.\n"
			"\n"
			"  -l, --list         print every session, tab-separated: tool, id, directory,\n"
			"                     messages, size, date, title\n"
			"  --list=json        the same as a JSON array, with first and last prompt\n"
			"  -h, --help         show this help\n"
			"  -V, --version      show the version and license\n"
			"\n"
			"ARGS are passed to the tool when resuming a session; press a in the list to change them.\n"), stdout);
		fputc('\n', stdout);
		license();
		return 0;
	}
	const tool *all[] = { &tool_claude, &tool_codex, &tool_gemini, &tool_agy, &tool_opencode, &tool_copilot };
	const tool *found[sizeof all / sizeof *all];
	size_t n = 0;
	for (size_t i = 0; i < sizeof all / sizeof *all; i++) if (all[i]->detect()) found[n++] = all[i];
	if (!n) {
		fprintf(stderr, "%s\n", _("No sessions found (Claude Code: ~/.claude, Codex: ~/.codex, Gemini CLI and Antigravity: ~/.gemini, Copilot CLI: ~/.copilot)"));
		return 1;
	}
	const char *format = !strcmp(opt, "-l") || !strcmp(opt, "--list") ? "tsv" : !strncmp(opt, "--list=", 7) ? opt + 7 : NULL;
	if (format) {
		int json = !strcmp(format, "json");
		if (!json && strcmp(format, "tsv")) {
			char *m = fmt(_("Unknown format: {f} (tsv or json)"), "f", format, NULL);
			fprintf(stderr, "%s\n", m);
			return 2;
		}
		sessions ss = {0};
		for (size_t i = 0; i < n; i++) found[i]->scan(&ss);
		json_t *arr = json ? json_array() : NULL;
		for (size_t i = 0; i < ss.n; i++) {
			session *x = ss.v[i];
			char *nm = oneline(x->name);
			if (json)
				json_array_append_new(arr, json_pack("{s:s, s:s, s:s, s:s?, s:s?, s:s?, s:I, s:I, s:f}",
					"tool", x->tool->name, "id", x->id, "directory", x->cwd, "title", nz(x->title),
					"first", nz(x->first), "last", nz(x->last), "messages", (json_int_t)x->msgs,
					"size", (json_int_t)x->size, "modified", x->mtime));
			else
				printf("%s\t%s\t%s\t%ld\t%lld\t%.0f\t%s\n", x->tool->name, x->id, x->cwd, x->msgs, x->size, x->mtime, nm);
			free(nm);
		}
		if (json) {
			char *out = json_dumps(arr, JSON_INDENT(2) | JSON_PRESERVE_ORDER);
			puts(out ? out : "[]");
			free(out);
			json_decref(arr);
		}
		sessions_clear(&ss);
		return 0;
	}
	const char *pwd = getenv("PWD");  /* the path as typed, symlinks kept; getcwd() resolves them */
	char *cwd = pwd && *pwd == '/' ? xstrdup(pwd) : getcwd(NULL, 0);
	char args[1024];
	int skip = argc > 1 && !strcmp(argv[1], "--") ? 2 : 1;  /* "--" ends our options: what follows is for the tool */
	char *given = quote_args(argv + skip, argc - skip);
	snprintf(args, sizeof args, "%s", given);
	free(given);
	const session *s = ui_run(found, n, cwd ? cwd : "", args, sizeof args);
	free(cwd);
	if (!s) return 0;
	if (!is_dir(s->cwd)) {
		char *m = fmt(_("The session's directory no longer exists: {d}"), "d", s->cwd, NULL);
		fprintf(stderr, "%s\n", m);
		return 1;
	}
	if (chdir(s->cwd)) { perror(s->cwd); return 1; }
	char **r = s->tool->resume(s);
	size_t nr = 0;
	while (r[nr]) nr++;
	char **extra = split_args(args);
	size_t ne = 0;
	while (extra[ne]) ne++;
	char **cmd = xmalloc(sizeof *cmd * (nr + ne + 1));
	memcpy(cmd, r, sizeof *cmd * nr);
	for (size_t i = 0; i < ne; i++) cmd[nr++] = extra[i];
	cmd[nr] = NULL;
	printf("cd %s &&", s->cwd);
	char *shown = quote_args(cmd, (int)nr);
	printf(" %s", shown);
	printf("\n");
	fflush(stdout);
	execvp(cmd[0], cmd);
	fprintf(stderr, "%s: %s\n", cmd[0], strerror(errno));
	return 127;
}
