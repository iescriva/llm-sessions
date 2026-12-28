// SPDX-License-Identifier: GPL-3.0-or-later
/* Checks of the functions that guard deletes and pass commands on. Run by make check. */
#include "../src/llm-sessions.h"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif

const char version[] = "test";

static int failed, done;
#define OK(cond, ...) do { done++; if (!(cond)) { failed++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); putchar('\n'); } } while (0)

static int deletes;
static int fake_delete(const session *s, char *err, size_t errlen) { (void)s; (void)err; (void)errlen; deletes++; return 0; }

static const char *const odd[] = {
	"", " ", "a b", "--", "-x", "--session", "it's", "\"q\"", "\\", "a\\", "$HOME", "${HOME}", "$(id)", "`id`", ";", "a;b", "&&", "|", ">x",
	"*", "?", "~", "#", "!", "%s", "%b", "\\0101", "\n", "a\nb\n", "\t", "ñ 日本語 👍", "'\\''", "a'$HOME'b",
};
#define NODD (sizeof odd / sizeof *odd)

static void paths(const char *dir)
{
	static const char *const good[] = { "/a", "/a/b", "a", "/a/..b", "/a/.b", "/a/b..", "/a/...", "/a//b" };
	static const char *const bad[] = { "", "/", ".", "..", "/a/", "/a/.", "/a/..", "/a/../b", "/a/./b", "../a" };
	for (size_t i = 0; i < sizeof good / sizeof *good; i++) OK(plain_path(good[i]), "refused %s", good[i]);
	for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) OK(!plain_path(bad[i]), "accepted '%s'", bad[i]);

	/* rm_rf: removes a tree, does not follow links, refuses to go up */
	char *keep = path_join(dir, "keep"), *tree = path_join(dir, "tree"), *sub = path_join(tree, "sub"), *link = path_join(sub, "link");
	char *up = path_join(tree, "../keep"), *dot = path_join(keep, ".");
	OK(!mkdirs(keep) && !mkdirs(sub) && !symlink(keep, link), "can't prepare %s", dir);
	OK(rm_rf(up) && is_dir(keep), "deleted through ..");
	OK(rm_rf(dot) && is_dir(keep), "deleted through .");
	OK(!rm_rf(tree) && !is_dir(tree), "tree not deleted");
	OK(is_dir(keep), "followed a link");
	OK(!rm_rf(tree), "deleting what is gone is an error");
	/* mkdirs: why it failed, also if it was not the last one */
	char *closed = path_join(dir, "closed"), *deep = path_join(closed, "a/b"), *file = path_join(dir, "file"), *under = path_join(file, "a/b");
	OK(!mkdirs(closed) && !mkdirs(closed) && !chmod(closed, 0555), "can't prepare %s", closed);
	if (getuid()) OK(mkdirs(deep) && errno == EACCES, "%s: %s", deep, strerror(errno));
	FILE *f = fopen(file, "w");
	if (f) fclose(f);
	OK(mkdirs(file) && errno == EEXIST, "%s: %s", file, strerror(errno));
	OK(mkdirs(under) && errno == EEXIST, "%s: %s", under, strerror(errno));
	free(closed); free(deep); free(file); free(under);
	free(keep); free(tree); free(sub); free(link); free(up); free(dot);
}

static void texts(void)
{
	static const struct { const char *in, *all, *line; } t[] = {
		{ "a\033[31mb", "a\ufffd[31mb", "a[31mb" }, { "\033]0;x\007y", "\ufffd]0;x\ufffdy", "]0;xy" }, { "\302\2332J", "\ufffd2J", "2J" },
		{ "a\tb\n c", "a\ufffdb\ufffd c", "a b c" }, { "\177", "\ufffd", "" }, { "ñ 日本 👍 ©", "ñ 日本 👍 ©", "ñ 日本 👍 ©" }, { "", "", "" },
	};
	for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
		char *a = clean(t[i].in, 1), *b = clean(t[i].in, 0), *c = oneline(t[i].in);
		OK(!strcmp(a, t[i].all) && !strcmp(b, t[i].in) && !strcmp(c, t[i].line), "text %zu", i);
		free(a); free(b); free(c);
	}
	char *cut = oneline("a\302\033\2332J \302 \302");  /* what is left must not make U+009B */
	OK(!strstr(cut, "\302"), "a control character made of the rest");
	free(cut);
	static const char *const bad[] = { "a\377b", "a\303", "a\355\240\200b", "a\300\200", "\360\237\221" };
	for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
		char *a = clean(bad[i], 0);
		json_t *j = json_string(a);
		OK(j && strstr(a, "\ufffd"), "not UTF-8 %zu", i);
		json_decref(j); free(a);
	}
}

static void ids(void)
{
	static const char *const good[] = { "abc", "0f-1", "ses_d53a35", "a.b", "a..b" };
	static const char *const bad[] = { "", ".", "..", "../x", "../../../victim", "a/b", "/a", "-rf", ".a", "a b", "a\nb", "a*", "$HOME", "ñ" };
	static const tool t = { .name = "fake", .delete = fake_delete };
	char err[256];
	for (int g = 0; g < 2; g++) {
		size_t n = g ? sizeof good / sizeof *good : sizeof bad / sizeof *bad;
		for (size_t i = 0; i < n; i++) {
			const char *id = g ? good[i] : bad[i];
			session *s = session_new(&t, id, "/x", "/", 0, 0);
			deletes = 0;
			int rc = session_delete(s, err, sizeof err);
			OK(g ? !rc && deletes == 1 : rc && !deletes, "id '%s': returned %d, %d deletes", id, rc, deletes);
			session_free(s);
		}
	}
}

static void quoting(void)
{
	char *q = quote_args((char **)odd, NODD), **v = split_args(q);
	size_t n = 0;
	while (v[n]) n++;
	OK(n == NODD, "%zu arguments became %zu", NODD, n);
	for (size_t i = 0; i < n && i < NODD; i++) OK(!strcmp(v[i], odd[i]), "'%s' became '%s'", odd[i], v[i]);
	argv_free(v); free(q);
}

/* typed by hand: as the shell splits it */
static void splitting(void)
{
	static const struct { const char *in, *out; } t[] = {
		{ "\"a\\nb\"", "a\\nb" }, { "\"C:\\dir\"", "C:\\dir" }, { "\"\\\"\\\\\\$\\`\"", "\"\\$`" }, { "a\\ b\\n", "a bn" }, { "'a\\nb'", "a\\nb" }, { "\"a\\", "a\\" },
	};
	for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
		char **v = split_args(t[i].in);
		OK(v[0] && !v[1] && !strcmp(v[0], t[i].out), "<%s> became <%s>", t[i].in, v[0] ? v[0] : "");
		argv_free(v);
	}
}

static void running(void)
{
	char err[64] = "";
	struct timespec a, b;
	clock_gettime(CLOCK_MONOTONIC, &a);
	int rc = run((char *[]){ "sh", "-c", "sleep 4 & echo one; echo two >&2; exit 3", NULL }, NULL, NULL, err, sizeof err);
	clock_gettime(CLOCK_MONOTONIC, &b);
	OK(rc == 3 && !strcmp(err, "two"), "returned %d, '%s'", rc, err);
	OK(b.tv_sec - a.tv_sec < 3, "waited for the background");
	rc = run((char *[]){ "sh", "-c", "i=0; while [ $i -lt 2000 ]; do echo line $i; i=$((i+1)); done; exit 1", NULL }, NULL, NULL, err, sizeof err);
	OK(rc == 1 && !strcmp(err, "line 1999"), "returned %d, '%s'", rc, err);
	OK(run((char *[]){ "false", NULL }, NULL, NULL, err, sizeof err) == 1 && !strcmp(err, "false failed (1)"), "'%s'", err);
	OK(run((char *[]){ "/nonexistent", NULL }, NULL, NULL, err, sizeof err) == 127 && strstr(err, "No such"), "'%s'", err);
}

/* the arguments must reach the program as they are through sh, and no $ may be in sight of the terminal */
static void window(const char *dir)
{
	char *big = xmalloc(8001), *term = path_join(dir, "term"), *prog = path_join(dir, "prog"), *out = path_join(dir, "out"), err[256] = "";
	memset(big, 'x', 8000); big[8000] = 0;
	FILE *f = fopen(term, "w");
	fprintf(f, "#!/bin/sh\ncase \"$*\" in *'$'*) echo dollar > '%s/dollar';; esac\nexec \"$@\"\n", dir);
	fclose(f);
	f = fopen(prog, "w");
	fprintf(f, "#!/bin/sh\nprintf '%%s\\036' \"$PWD\" \"$@\" > '%s.tmp' && mv '%s.tmp' '%s'\n", out, out, out);
	fclose(f);
	chmod(term, 0755); chmod(prog, 0755);

	char **cmd = xmalloc(sizeof *cmd * (NODD + 3));
	size_t n = 0;
	cmd[n++] = prog;
	for (size_t i = 0; i < NODD; i++) cmd[n++] = (char *)odd[i];
	cmd[n++] = big;
	cmd[n] = NULL;
	place p = { "fake", term, NULL, 0 };
	OK(launch_window(&p, "name", cmd, dir, err, sizeof err) == 1, "window not opened: %s", err);
	for (int i = 0; i < 100 && !is_file(out); i++) nanosleep(&(struct timespec){ 0, 50000000 }, NULL);

	char *want = NULL, *got = NULL;
	size_t wl = 0, gl = 0;
	FILE *w = open_memstream(&want, &wl);
	fprintf(w, "%s\036", dir);
	for (size_t i = 1; i < n; i++) fprintf(w, "%s\036", cmd[i]);
	fclose(w);
	w = open_memstream(&got, &gl);
	if ((f = fopen(out, "r"))) { for (int c; (c = getc(f)) != EOF;) putc(c, w); fclose(f); }
	fclose(w);
	OK(gl == wl && !memcmp(got, want, wl), "arguments changed on the way (%zu bytes, not %zu)", gl, wl);
	char *dollar = path_join(dir, "dollar");
	OK(!is_file(dollar), "the terminal sees a $");
	free(dollar); free(want); free(got); free(cmd); free(big); free(term); free(prog); free(out);
}

static int old_delete(const session *s, char *err, size_t errlen) { (void)s; (void)err; (void)errlen; return 0; }
static char **resume_new(const session *s) { (void)s; return argv_new("fakecli", "--new", NULL); }
static char **resume_old(const session *s) { (void)s; return argv_new("fakecli", "--old", NULL); }

/* before 1.24 it could not delete; before 1.46 commands were others */
static void versions(const char *dir)
{
	static const struct { const char *says, *opens; int deletes; } v[] = {  /* deletes: 0 refused, 1 old way, 2 new way */
		{ "1.9", "--old|--msg=hi", 0 }, { "v1.23.9", "--old|--msg=hi", 0 }, { "fakecli 1.24", "--old|hi", 1 }, { "1.24.0 (x)", "--old|hi", 1 },
		{ "Fake CLI 1.40.2.", "--old|hi", 1 }, { "fakecli-cli 1.45.99-beta.3", "--old|hi", 1 }, { "1.46", "--new|--prompt=hi", 2 },
		{ "1.46.0", "--new|--prompt=hi", 2 }, { "warning: 2 things\nfakecli 1.50", "--new|--prompt=hi", 2 }, { "2.0", "--new|--prompt=hi", 2 },
		{ "", "--new|--prompt=hi", 0 }, { "no idea", "--new|--prompt=hi", 0 },
	};
	const tool t = { .name = "fakecli", .title = "Fake", .delete = fake_delete, .resume = resume_new, .message = "--prompt=", .older = (const older[]){
		{ "1.24", .no_delete = 1, .resume = resume_old, .message = "--msg=" }, { "1.46", .delete = old_delete, .resume = resume_old, .message = "" }, {0} } };
	char *path = xasprintf("%s:%s", dir, getenv("PATH")), *prog = path_join(dir, "fakecli"), err[256];
	setenv("PATH", path, 1);
	session *s = session_new(&t, "abc", "/x", "/", 0, 0);
	for (size_t i = 0; i < sizeof v / sizeof *v; i++) {
		FILE *f = fopen(prog, "w");
		fprintf(f, "#!/bin/sh\n[ \"$1\" = --version ] && printf '%%s\\n' '%s'\n", v[i].says);
		fclose(f);
		chmod(prog, 0755);
		char **c = launch_cmd(&t, s, "", "hi");
		size_t n = 0;
		while (c[n]) n++;
		char *got = xasprintf("%s|%s", c[1], c[n - 1]);
		OK(!strcmp(got, v[i].opens), "version '%s' opens with %s", v[i].says, got);
		free(got); argv_free(c);
		deletes = 0;
		int rc = session_delete(s, err, sizeof err);
		OK((rc ? 0 : deletes ? 2 : 1) == v[i].deletes, "version '%s': deleting returned %d, %d by the newest", v[i].says, rc, deletes);
	}
	/* something it leaves in the background is not waited for */
	FILE *f = fopen(prog, "w");
	fprintf(f, "#!/bin/sh\nsleep 4 &\necho 2.0\n");
	fclose(f);
	time_t start = time(NULL);
	deletes = 0;
	OK(!session_delete(s, err, sizeof err) && deletes == 1 && time(NULL) - start < 3, "version: waited for the background");
	session_free(s);
	free(path); free(prog);
}

static char shown[1 << 16];  /* since the last key */
static size_t nshown;

/* reads what the terminal shows until ms pass without anything new; 0 if it ended */
static int settle(int fd, int ms)
{
	char buf[4096];
	struct pollfd p = { fd, POLLIN, 0 };
	for (;;) {
		int r = poll(&p, 1, ms);
		if (r == 0) return 1;
		if (r < 0 && errno == EINTR) continue;
		ssize_t n = r < 0 ? -1 : read(fd, buf, sizeof buf);
		if (n <= 0) return 0;
		fwrite(buf, 1, n, stdout);
		for (ssize_t i = 0; i < n && nshown < sizeof shown - 1; i++) if (buf[i]) shown[nshown++] = buf[i];
		shown[nshown] = 0;
	}
}

/* runs prog in a terminal of its own, types each of keys once it is quiet and prints what it shows; returns what it exits with */
static int type(char *prog, char **keys)
{
	struct winsize ws = { .ws_row = 24, .ws_col = 80 };
	int fd, st, alive = 1;
	pid_t pid = forkpty(&fd, NULL, NULL, &ws);
	if (pid < 0) { perror("forkpty"); return 2; }
	if (!pid) { execl(prog, prog, (char *)NULL); _exit(127); }
	for (; *keys && (alive = settle(fd, 250)); keys++) {
		if (!strcmp(*keys, "HANGUP")) {  /* the terminal goes away; it has 2 s to notice */
			close(fd);
			for (int i = 0; i < 20 && !(alive = waitpid(pid, &st, WNOHANG)); i++) usleep(100000);
			if (alive) return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
			kill(pid, SIGKILL);
			waitpid(pid, &st, 0);
			return 99;
		}
		if (!strncmp(*keys, "SH:", 3)) { if (system(*keys + 3)) return 97; continue; }  /* something happens meanwhile */
		if (!strncmp(*keys, "SEE:", 4)) {  /* up to 20 s for it to show up */
			for (time_t end = time(NULL) + 20; !strstr(shown, *keys + 4);)
				if (time(NULL) > end || !settle(fd, 250)) { kill(pid, SIGKILL); waitpid(pid, &st, 0); return 98; }
			continue;
		}
		nshown = 0; shown[0] = 0;
		for (const char *k = *keys; *k; k += strnlen(k, 256)) {  /* in pieces: a terminal's input buffer is small */
			if (write(fd, k, strnlen(k, 256)) < 0) break;
			settle(fd, 20);
		}
	}
	int unseen = !alive && *keys && !strncmp(*keys, "SEE:", 4);  /* it ended before that */
	for (int i = 0; alive && i < 20; i++) alive = settle(fd, 250);
	if (alive) kill(pid, SIGKILL);
	waitpid(pid, &st, 0);
	return unseen ? 98 : WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}

int main(int argc, char **argv)
{
	if (argc > 3 && !strcmp(argv[1], "--type")) return type(argv[2], argv + 3);  /* for check.sh */
	if (argc != 2) return 2;  /* an empty directory */
	paths(argv[1]);
	ids();
	texts();
	quoting();
	splitting();
	running();
	window(argv[1]);
	versions(argv[1]);
	printf("unit: %d checks, %d failed\n", done, failed);
	return failed != 0;
}
