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

/* the only session with that id, or whose id starts so; NULL, said why, if none or several */
static session *by_id(const sessions *ss, const char *id)
{
	session *found = NULL;
	size_t n = 0, exact = 0;
	for (size_t i = 0; i < ss->n; i++) {
		if (strncmp(ss->v[i]->id, id, strlen(id))) continue;
		int same = !strcmp(ss->v[i]->id, id);
		if (same ? !exact++ : !exact) found = ss->v[i];
		n++;
	}
	if (exact == 1 || (n == 1 && *id)) return found;
	char *m = fmt(n ? _("Several sessions have an id starting with {id}") : _("No session with id {id}"), "id", id, NULL);
	fprintf(stderr, "%s\n", m);
	free(m);
	return NULL;
}

/* --delete ID... [--yes]; 0 if all were deleted */
static int delete_sessions(const sessions *ss, char **ids, int n)
{
	int yes = 0, rc = 0, count = 0;
	for (int i = 0; i < n; i++) {
		if (!strcmp(ids[i], "--yes")) yes = 1;
		else if (*ids[i] == '-') { count = 0; break; }
		else count++;
	}
	if (!count) { fprintf(stderr, "llm-sessions --delete ID... [--yes]\n"); return 2; }
	if (!yes && !isatty(0)) { fprintf(stderr, "%s\n", _("Not a terminal: add --yes to delete without asking")); return 2; }
	for (int i = 0; i < n; i++) {
		if (!strcmp(ids[i], "--yes")) continue;
		session *s = by_id(ss, ids[i]);
		if (!s) { rc = 1; continue; }
		if (yes && strcmp(s->id, ids[i])) {
			char *m = fmt(_("--yes needs the whole id: {id}"), "id", s->id, NULL);
			fprintf(stderr, "%s\n", m);
			free(m);
			rc = 1;
			continue;
		}
		if (!yes) {
			char *t = session_about(s, 1);
			client c;
			printf("%s\n", t);
			free(t);
			if (s->tool->find_open && s->tool->find_open(s, &c) == 1) {
				char *m = fmt(_("Open in another window, will be closed: {n}"), "n", "1", NULL);
				printf("%s\n", m);
				free(m);
			}
			wchar_t *y = to_wide(_("yY")), *no = to_wide(_("nN"));
			printf("%s [%lc/%lc] ", _("Delete this session and its data?"), (wint_t)y[0], (wint_t)no[1]);
			free(y); free(no);
			fflush(stdout);
			wchar_t a[64];
			if (!fgetws(a, 64, stdin) || !is_yes(a[0])) { rc = 1; continue; }
		}
		char err[256] = "", ignored[256];
		if (session_close(s)) snprintf(err, sizeof err, "%s", _("It did not close"));
		else if (!s->tool->delete(s, err, sizeof err)) {
			name_set(s, NULL, ignored, sizeof ignored);
			printf("%s\n", s->id);
			continue;
		}
		fprintf(stderr, "%s: %s\n", s->id, err);
		rc = 1;
	}
	return rc;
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
			"       llm-sessions --delete ID... [--yes]\n"
			"\n"
			"Lists the sessions of the LLM command-line clients it finds (Claude Code, Codex,\n"
			"Gemini CLI, Antigravity, opencode, Copilot CLI) by directory, to resume or\n"
			"delete them.\n"
			"\n"
			"  -l, --list         print every session, tab-separated: tool, id, directory,\n"
			"                     messages, size, date, title\n"
			"  --list=json        the same as a JSON array, with first and last prompt\n"
			"  --delete ID...     delete sessions by id, or by its start; asks first\n"
			"  --yes              with --delete, do not ask; needs the whole ids\n"
			"  -h, --help         show this help\n"
			"  -V, --version      show the version and license\n"
			"\n"
			"ARGS are passed to the tool when resuming a session; press a in the list to change them.\n"), stdout);
		fputs(_("In the list, n starts a new session in the directory under the cursor and N in any other.\n"), stdout);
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
	if (!strcmp(opt, "--delete")) {
		sessions ss = {0};
		for (size_t i = 0; i < n; i++) found[i]->scan(&ss);
		names_apply(&ss);
		int rc = delete_sessions(&ss, argv + 2, argc - 2);
		sessions_clear(&ss);
		return rc;
	}
	if (format) {
		int json = !strcmp(format, "json");
		if (!json && strcmp(format, "tsv")) {
			char *m = fmt(_("Unknown format: {f} (tsv or json)"), "f", format, NULL);
			fprintf(stderr, "%s\n", m);
			return 2;
		}
		sessions ss = {0};
		for (size_t i = 0; i < n; i++) found[i]->scan(&ss);
		names_apply(&ss);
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
	char *dir = NULL;
	char **cmd = ui_run(found, n, cwd ? cwd : "", args, sizeof args, &dir);
	free(cwd);
	if (!cmd) return 0;
	if (chdir(dir)) { perror(dir); return 1; }
	int nc = 0;
	while (cmd[nc]) nc++;
	char *shown = quote_args(cmd, nc);
	printf("cd %s && %s\n", dir, shown);
	fflush(stdout);
	execvp(cmd[0], cmd);
	fprintf(stderr, "%s: %s\n", cmd[0], strerror(errno));
	return 127;
}
