// SPDX-License-Identifier: GPL-3.0-or-later
#include "llm-sessions.h"

#include <errno.h>
#include <fcntl.h>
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
const char version[] = VERSION;

#ifndef LOCALEDIR
#define LOCALEDIR "/usr/share/locale"
#endif

static void license(void)
{
	fputs("Copyright (C) 2026 Iván Vicente Escrivá Aparisi\n", stdout);
	fputs(_("License GPLv3+: GNU GPL version 3 or later <https://gnu.org/licenses/gpl.html>.\n"
		"This is free software: you are free to change and redistribute it.\n"
		"There is NO WARRANTY, to the extent permitted by law.\n"), stdout);
}

/* <dir of the binary>/../share/locale when it exists, so an unpacked tarball finds its translations; else LOCALEDIR (set by the Makefile from PREFIX) */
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

/* prints the ids of those that change; 0 if all went well */
static int hide(session *const *v, size_t n, int on)
{
	char err[256];
	if (hidden_set(v, n, on, err, sizeof err)) { fprintf(stderr, "%s\n", err); return 1; }
	for (size_t i = 0; i < n; i++) if (v[i]->hidden != on) { v[i]->hidden = on; printf("%s\n", v[i]->id); }
	return 0;
}

/* asks unless yes, and may be told to hide it instead; 0 if deleted */
static int delete_one(session *s, int yes)
{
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
		wchar_t *y = to_wide(_("yY")), *no = to_wide(_("nN")), *h = to_wide(_("hH"));
		printf("%s [%lc = %s, %lc = %s", _("Delete this session and its data?"), (wint_t)y[0], _("Yes"), (wint_t)no[1], _("No"));
		if (!s->hidden) printf(", %lc = %s", (wint_t)h[0], _("Hide"));
		printf("] ");
		free(y); free(no); free(h);
		fflush(stdout);
		wchar_t a[64];
		if (!fgetws(a, 64, stdin)) return 1;
		if (!wcschr(a, L'\n')) for (wint_t k; (k = getwchar()) != WEOF && k != L'\n'; ) ;  /* the rest must not answer the next one */
		if (!s->hidden && is_hide(a[0])) { hide(&s, 1, 1); return 1; }
		if (!is_yes(a[0])) return 1;
	}
	char err[256] = "";
	if (!session_close(s, err, sizeof err) && !session_delete(s, err, sizeof err)) {
		names_forget(s);
		printf("%s\n", s->id);
		return 0;
	}
	fprintf(stderr, "%s: %s\n", s->id, err);
	return 1;
}

static void complain(const char *msg, const char *id, const char *end)
{
	char *m = fmt(msg, "id", id, NULL);
	fprintf(stderr, "%s%s\n", m, end);
	free(m);
}

/* the directory meant by in: "~", "." and ".." resolved even if it no longer exists */
static char *dir_arg(const char *in)
{
	const char *pwd = getenv("PWD");
	char *cwd = pwd && *pwd == '/' ? xstrdup(pwd) : getcwd(NULL, 0);
	char *d = in[0] == '~' && (!in[1] || in[1] == '/') ? xasprintf("%s%s", home(), in + 1) : in[0] == '/' ? xstrdup(in) : path_join(cwd ? cwd : "/", in);
	char *out = xmalloc(strlen(d) + 2), *save = NULL, *slash;  /* one more "/" if HOME has none */
	*out = 0;
	for (char *p = strtok_r(d, "/", &save); p; p = strtok_r(NULL, "/", &save)) {
		if (!strcmp(p, ".")) continue;
		if (strcmp(p, "..")) { strcat(out, "/"); strcat(out, p); }
		else if ((slash = strrchr(out, '/'))) *slash = 0;
	}
	if (!*out) strcpy(out, "/");
	free(d); free(cwd);
	return out;
}

static int same_dir(const char *a, const char *b)
{
	if (!strcmp(a, b)) return 1;
	char *ra = realpath(a, NULL), *rb = realpath(b, NULL);
	int same = ra && rb && !strcmp(ra, rb);
	free(ra); free(rb);
	return same;
}

enum { DELETE = -1, SHOW, HIDE };

/* -d ID|DIR... [--yes]; if several match, they are asked one by one. 0 if all were deleted.
   --hide and --show ID|DIR... do not ask: one undoes the other. An id that several start with is refused. */
static int act_on(int what, const sessions *ss, char **ids, int n)
{
	int yes = 0, rc = 0, count = 0;
	for (int i = 0; i < n; i++) {
		if (what == DELETE && !strcmp(ids[i], "--yes")) yes = 1;
		else if (*ids[i] == '-' || !*ids[i]) { count = 0; break; }
		else count++;
	}
	if (!count) { fprintf(stderr, what == DELETE ? "llm-sessions -d | --delete ID|DIR... [--yes]\n" : "llm-sessions --hide | --show ID|DIR...\n"); return 2; }
	if (what == DELETE && !yes && !isatty(0)) { fprintf(stderr, "%s\n", _("Not a terminal: add --yes to delete without asking")); return 2; }
	session **found = xrealloc(NULL, sizeof *found * (ss->n + 1));
	char *seen = xrealloc(NULL, ss->n + 1);  /* already asked: two IDs may match the same one */
	memset(seen, 0, ss->n + 1);
	for (int i = 0; i < n; i++) {
		const char *id = ids[i];
		size_t nf = 0, matches = 0;
		int exact = 0;
		if (!strcmp(id, "--yes")) continue;
		char *dir = strchr(id, '/') || !strcmp(id, ".") || !strcmp(id, "..") || !strcmp(id, "~") ? dir_arg(id) : NULL;
		for (size_t j = 0; j < ss->n; j++) exact |= !strcmp(ss->v[j]->id, id);
		for (size_t j = 0; j < ss->n; j++) {
			if (dir ? !same_dir(ss->v[j]->cwd, dir) : exact ? strcmp(ss->v[j]->id, id) : strncmp(ss->v[j]->id, id, strlen(id))) continue;
			matches++;
			if (!seen[j]) found[nf++] = ss->v[j];
			if (what == DELETE && (!yes || exact)) seen[j] = 1;
		}
		if (!matches) complain(dir ? _("No sessions in {id}") : _("No session with id {id}"), dir ? dir : id, "");
		if (nf > 1 && (what == DELETE || !dir)) {
			complain(dir ? _("Sessions in {id}") : _("Several sessions have an id starting with {id}"), dir ? dir : id, ":");
			for (size_t j = 0; j < nf; j++) {
				char w[32], *name = oneline(found[j]->name), *cwd = clean(found[j]->cwd, 1);
				when(found[j]->mtime, w, sizeof w);
				fprintf(stderr, "  %s  %s  [%s] %s · %s\n", found[j]->id, w, found[j]->tool->name, cwd, name);
				free(name); free(cwd);
			}
		}
		int is_dir_arg = dir != NULL;
		free(dir);
		if (!matches) { rc = 1; continue; }
		if (!nf) continue;
		if (what != DELETE) {
			rc |= nf > 1 && !is_dir_arg ? 1 : hide(found, nf, what == HIDE);
			continue;
		}
		if (yes && is_dir_arg) { fprintf(stderr, "%s\n", _("--yes does not work with a directory: give the ids")); rc = 1; continue; }
		if (yes && nf > 1) { rc = 1; continue; }
		if (yes && !exact) { complain(_("--yes needs the whole id: {id}"), found[0]->id, ""); rc = 1; continue; }
		for (size_t j = 0; j < nf; j++) {
			if (!yes && nf > 1) printf("\n(%zu/%zu)\n", j + 1, nf);
			rc |= delete_one(found[j], yes);
		}
	}
	free(found); free(seen);
	return rc;
}

static int is_opt(const char *a, const char *brief, const char *full) { return !strcmp(a, brief) || !strcmp(a, full); }

/* Our option, or "" if the arguments are for the tool. Only the first can be ours, but then -h or -V after it win, the first of them. */
static const char *our_option(int argc, char **argv)
{
	const char *first = argc > 1 ? argv[1] : "";
	if (!is_opt(first, "-l", "--list") && strncmp(first, "--list=", 7) && !is_opt(first, "-d", "--delete") && strcmp(first, "--hide") && strcmp(first, "--show")
		&& !is_opt(first, "-h", "--help") && !is_opt(first, "-V", "--version")) return "";
	for (int i = 1; i < argc && strcmp(argv[i], "--"); i++)
		if (is_opt(argv[i], "-h", "--help") || is_opt(argv[i], "-V", "--version")) return argv[i];
	return first;
}

int main(int argc, char **argv)
{
	/* with 0, 1 or 2 closed, the next file opened would take its place, and get what is printed */
	for (int fd; (fd = open("/dev/null", O_RDWR)) >= 0;) if (fd > 2) { close(fd); break; }
	setlocale(LC_ALL, "");
	if (MB_CUR_MAX == 1) setlocale(LC_CTYPE, "C.UTF-8");  /* LC_ALL=C: names and our own texts are UTF-8 all the same */
	char *ldir = locale_dir();
	bindtextdomain("llm-sessions", ldir);
	free(ldir);
	textdomain("llm-sessions");

	const char *opt = our_option(argc, argv);
	if (is_opt(opt, "-V", "--version")) {
		printf("llm-sessions %s\n", version);
		license();
		return 0;
	}
	if (is_opt(opt, "-h", "--help")) {
		fputs(_("Usage: llm-sessions [-l | --list [FORMAT]] [-h | --help] [-V | --version] [--] [ARGS...]\n"
			"       llm-sessions -d | --delete ID|DIR... [--yes]\n"
			"       llm-sessions --hide | --show ID|DIR...\n"), stdout);
		char *names = tool_titles(0), *text = fmt(_("Lists the sessions of the LLM command-line clients it finds ({tools}) by directory, to resume or delete them."), "tools", names, NULL), **lines = wrap(text, 80);
		fputc('\n', stdout);
		for (int i = 0; lines[i]; i++) puts(lines[i]);
		fputc('\n', stdout);
		argv_free(lines); free(text); free(names);
		fputs(_("  -l, --list         print every session, tab-separated: tool, id, directory,\n"
			"                     messages, size, date, title\n"
			"  -l json            the same as a JSON array, with first and last prompt\n"
			"  -l hide            only the hidden ones, which are left out otherwise; or hide,json\n"
			"  -l TOOL            only that one: claude; all of these combine: hide,claude,agy,json\n"
			"  -d, --delete ID... delete sessions by id, its start or directory (.); asks first\n"
			"  --yes              with --delete, do not ask; needs the whole ids\n"
			"  --hide ID...       leave sessions out of the list, without deleting anything\n"
			"  --show ID...       show them again\n"
			"  -h, --help         show this help\n"
			"  -V, --version      show the version and license\n"
			"\n"
			"ARGS are passed to the tool when resuming a session; press a in the list to change them.\n"), stdout);
		fputs(_("In the list, n starts a new session in the directory under the cursor and N in any other.\n"), stdout);
		fputc('\n', stdout);
		license();
		return 0;
	}
	/* -l FORMAT, or several with commas; options after it are ignored */
	const char *format = is_opt(opt, "-l", "--list") ? argc > 2 && argv[2][0] != '-' ? argv[2] : "tsv" : !strncmp(opt, "--list=", 7) ? opt + 7 : NULL;
	const tool *found[nall_tools + 1];
	size_t n = 0;
	for (size_t i = 0; i < nall_tools; i++) if (tool_detect(all_tools[i])) found[n++] = all_tools[i];
	if (!n) {
		fprintf(stderr, "%s\n", _("No sessions found. A client is listed if its program is in PATH and it has sessions in:"));
		for (size_t i = 0; i < nall_tools; i++) {
			char *p = tool_path(all_tools[i], all_tools[i]->store);
			fprintf(stderr, "  %s (%s): %s\n", all_tools[i]->title, all_tools[i]->name, p);
			free(p);
		}
		return 1;
	}
	int what = !strcmp(opt, "--hide") ? HIDE : !strcmp(opt, "--show") ? SHOW : DELETE;
	if (what != DELETE || is_opt(opt, "-d", "--delete")) {
		sessions ss = {0};
		for (size_t i = 0; i < n; i++) found[i]->scan(&ss);
		names_apply(&ss);
		int rc = act_on(what, &ss, argv + 2, argc - 2);
		sessions_clear(&ss);
		return rc;
	}
	if (format) {
		int json = 0, hidden = 0, some = 0, wanted[nall_tools + 1];  /* some: only those tools */
		memset(wanted, 0, sizeof wanted);
		for (const char *p = format; p; p = strchr(p, ',') ? strchr(p, ',') + 1 : NULL) {
			char *w = strndup(p, strcspn(p, ","));
			size_t i = 0;
			while (i < nall_tools && strcmp(w, all_tools[i]->name)) i++;
			int known = 1;
			if (i < nall_tools) some = wanted[i] = 1;
			else if (!strcmp(w, "json")) json = 1;
			else if (!strcmp(w, "hide")) hidden = 1;
			else known = !strcmp(w, "tsv");
			free(w);
			if (known) continue;
			char *all = xstrdup("tsv, json, hide");
			for (i = 0; i < nall_tools; i++) { char *more = xasprintf("%s, %s", all, all_tools[i]->name); free(all); all = more; }
			char *m = fmt(_("Unknown format: {f} ({all})"), "f", format, "all", all, NULL);
			fprintf(stderr, "%s\n", m);
			free(m); free(all);
			return 2;
		}
		sessions ss = {0};
		for (size_t i = 0; i < n; i++) {
			size_t j = 0;
			while (all_tools[j] != found[i]) j++;
			if (!some || wanted[j]) found[i]->scan(&ss);
		}
		names_apply(&ss);
		json_t *arr = json ? json_array() : NULL;
		for (size_t i = 0; i < ss.n; i++) {
			session *x = ss.v[i];
			if (x->hidden != hidden) continue;
			if (json) {
				/* json_pack() refuses what is not UTF-8, such as an odd path */
				char *cwd = clean(x->cwd, 0), *title = clean(nz(x->title) ? x->title : "", 0), *first = clean(nz(x->first) ? x->first : "", 0), *last = clean(nz(x->last) ? x->last : "", 0);
				json_array_append_new(arr, json_pack("{s:s, s:s, s:s, s:s?, s:s?, s:s?, s:I, s:I, s:f, s:b}",
					"tool", x->tool->name, "id", x->id, "directory", cwd, "title", nz(title),
					"first", nz(first), "last", nz(last), "messages", (json_int_t)x->msgs,
					"size", (json_int_t)x->size, "modified", x->mtime, "hidden", x->hidden));
				free(cwd); free(title); free(first); free(last);
			} else {
				char *cwd = clean(x->cwd, 1), *nm = oneline(x->name);
				printf("%s\t%s\t%s\t%ld\t%lld\t%.0f\t%s\n", x->tool->name, x->id, cwd, x->msgs, x->size, x->mtime, nm);
				free(cwd); free(nm);
			}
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
	if (!isatty(0) || !isatty(1)) { fprintf(stderr, "%s\n", _("The list needs a terminal: use -l to print the sessions")); return 2; }
	const char *pwd = getenv("PWD");  /* the path as typed, symlinks kept; getcwd() resolves them */
	char *cwd = pwd && *pwd == '/' ? xstrdup(pwd) : getcwd(NULL, 0);
	char args[ARGS_MAX];
	int skip = argc > 1 && !strcmp(argv[1], "--") ? 2 : 1;  /* "--" ends our options: what follows is for the tool */
	char *given = quote_args(argv + skip, argc - skip);
	if (strlen(given) >= sizeof args) {
		char *m = args_too_long();
		fprintf(stderr, "%s\n", m);
		return 2;
	}
	strcpy(args, given);
	free(given);
	char *dir = NULL;
	char **cmd = ui_run(found, n, cwd ? cwd : "", args, sizeof args, &dir);
	free(cwd);
	if (!cmd) return 0;
	if (chdir(dir)) { perror(dir); return 1; }
	setenv("PWD", dir, 1);  /* some clients trust it over getcwd() */
	int nc = 0;
	while (cmd[nc]) nc++;
	char *shown = quote_args(cmd, nc), *quoted = quote_args(&dir, 1), *where = clean(quoted, 1);
	printf("cd %s && %s\n", where, shown);
	fflush(stdout);
	execvp(cmd[0], cmd);
	fprintf(stderr, "%s: %s\n", cmd[0], strerror(errno));
	return 127;
}
