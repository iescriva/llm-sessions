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
	free(keep); free(tree); free(sub); free(link); free(up); free(dot);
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

/* reads what the terminal shows until ms pass without anything new; 0 if it ended */
static int settle(int fd, int ms)
{
	char buf[4096];
	struct pollfd p = { fd, POLLIN, 0 };
	for (;;) {
		int r = poll(&p, 1, ms);
		if (r == 0) return 1;
		if (r < 0 && errno == EINTR) continue;
		if (r < 0 || read(fd, buf, sizeof buf) <= 0) return 0;
	}
}

/* runs prog in a terminal of its own and types each of keys once it is quiet; returns what it exits with */
static int type(char *prog, char **keys)
{
	struct winsize ws = { .ws_row = 24, .ws_col = 80 };
	int fd, st, alive = 1;
	pid_t pid = forkpty(&fd, NULL, NULL, &ws);
	if (pid < 0) { perror("forkpty"); return 2; }
	if (!pid) { execl(prog, prog, (char *)NULL); _exit(127); }
	for (; *keys && (alive = settle(fd, 500)); keys++)
		for (const char *k = *keys; *k; k += strnlen(k, 256)) {  /* in pieces: a terminal's input buffer is small */
			if (write(fd, k, strnlen(k, 256)) < 0) break;
			settle(fd, 20);
		}
	for (int i = 0; alive && i < 10; i++) alive = settle(fd, 500);
	if (alive) kill(pid, SIGKILL);
	waitpid(pid, &st, 0);
	return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}

int main(int argc, char **argv)
{
	if (argc > 3 && !strcmp(argv[1], "--type")) return type(argv[2], argv + 3);  /* for check.sh */
	if (argc != 2) return 2;  /* an empty directory */
	paths(argv[1]);
	ids();
	quoting();
	window(argv[1]);
	printf("unit: %d checks, %d failed\n", done, failed);
	return failed != 0;
}
