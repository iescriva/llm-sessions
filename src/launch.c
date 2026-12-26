// SPDX-License-Identifier: GPL-3.0-or-later
/* Opening a tool in a new window: tmux, screen or a graphical terminal. */
#include "llm-sessions.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* hint: variable the terminal sets in its windows, to prefer the one in use */
static const struct { const char *hint, *prog, *cmd; } terminals[] = {
	{ "KONSOLE_VERSION", "konsole", "konsole --workdir . -e" },  /* a single-process konsole needs the directory */
	{ "KITTY_WINDOW_ID", "kitty", "kitty" },
	{ "ALACRITTY_WINDOW_ID", "alacritty", "alacritty -e" },
	{ "WEZTERM_PANE", "wezterm", "wezterm start --cwd . --" },
	{ "GHOSTTY_RESOURCES_DIR", "ghostty", "ghostty -e" },
	{ "PTYXIS_VERSION", "ptyxis", "ptyxis --new-window --" },
	{ "GNOME_TERMINAL_SCREEN", "gnome-terminal", "gnome-terminal --" },
	{ "XTERM_VERSION", "xterm", "xterm -e" },
	{ NULL, "xdg-terminal-exec", "xdg-terminal-exec" },
	{ NULL, "x-terminal-emulator", "x-terminal-emulator -e" },
	{ NULL, "xfce4-terminal", "xfce4-terminal -x" },
	{ NULL, "foot", "foot" },
};
#define NTERMS (sizeof terminals / sizeof *terminals)

static place found[NTERMS * 2 + 4];
static size_t nfound;

static void add(const char *label, const char *cmd, const char *title, int here)
{
	for (size_t i = 0; i < nfound; i++) if (!strcmp(found[i].label, label)) return;
	found[nfound++] = (place){ label, cmd, title, here };
}

/* where a tool can be opened, the default first */
size_t launch_places(const place **out)
{
	const char *own = getenv("LLM_SESSIONS_TERMINAL");
	int tmux = nz(getenv("TMUX")) && in_path("tmux"), screen = nz(getenv("STY")) && in_path("screen");
	nfound = 0;
	if (own && own[strspn(own, " \t")]) add(own, own, NULL, 0);
	else if (own) add(_("this terminal"), "", NULL, 1);  /* set but empty */
	if (tmux) add("tmux", "tmux new-window", "-n", 0);
	if (screen) add("screen", "screen", "-t", 0);
	/* over SSH a forwarded DISPLAY is not this machine's desktop */
	if ((nz(getenv("WAYLAND_DISPLAY")) || nz(getenv("DISPLAY"))) && !nz(getenv("SSH_CONNECTION")))
		for (int hinted = 1; hinted >= 0; hinted--)
			for (size_t i = 0; i < NTERMS; i++)
				if ((!hinted || (terminals[i].hint && nz(getenv(terminals[i].hint)))) && in_path(terminals[i].prog))
					add(terminals[i].prog, terminals[i].cmd, NULL, 0);
	add(_("this terminal"), "", NULL, 1);
	if (!tmux && !screen) {  /* one inside the other only confuses */
		if (in_path("tmux")) add(_("tmux, in this terminal"), "tmux new-session", "-n", 1);
		if (in_path("screen")) add(_("screen, in this terminal"), "screen", "-t", 1);
	}
	*out = found;
	return nfound;
}

static size_t count(char **v) { size_t n = 0; while (v[n]) n++; return n; }

/* a followed by b; takes over both */
static char **join(char **a, char **b)
{
	size_t na = count(a), nb = count(b);
	a = xrealloc(a, sizeof *a * (na + nb + 1));
	memcpy(a + na, b, sizeof *b * (nb + 1));
	free(b);
	return a;
}

void argv_free(char **v)
{
	for (size_t i = 0; v && v[i]; i++) free(v[i]);
	free(v);
}

/* msg: what to say first, or empty */
char **launch_cmd(const tool *t, const session *s, const char *args, const char *msg)
{
	const older *old;
	tool_older(t, 0, &old);  /* unknown: as the newest */
	const char *opt = old && old->message ? old->message : t->message;
	char **v = join((old && old->resume ? old->resume : t->resume)(s), split_args(args));
	if (!*msg) return v;
	if (!nz(opt)) return join(v, argv_new("--", msg, NULL));  /* -- in case it starts with a dash */
	char *o = xasprintf("%s%s", opt, msg);
	v = join(v, argv_new(o, NULL));
	free(o);
	return v;
}

/* 1 running, 0 ended, -1 can't tell (no /proc, as on macOS) */
int client_alive(const client *c)
{
	if (c->pid <= 1 || !c->start || !is_file("/proc/self/stat")) return -1;
	char path[64], buf[1024];
	snprintf(path, sizeof path, "/proc/%ld/stat", (long)c->pid);
	FILE *f = fopen(path, "r");
	if (!f) return 0;
	size_t n = fread(buf, 1, sizeof buf - 1, f);
	fclose(f);
	buf[n] = 0;
	/* "pid (name) state …", the start time is field 22; the name may hold spaces and parentheses */
	char *p = strrchr(buf, ')'), state;
	unsigned long long start;
	if (!p || sscanf(p + 1, " %c %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %llu", &state, &start) != 2) return 0;
	return start == c->start && state != 'Z';
}

/* ask it to end and wait up to 5 s; 0 once it has */
int client_close(const client *c)
{
	if (client_alive(c) == 1 && kill(c->pid, SIGTERM) && errno != ESRCH) return -1;
	for (int i = 0; i < 100; i++) {
		if (client_alive(c) == 0) return 0;
		nanosleep(&(struct timespec){ 0, 50000000 }, NULL);
	}
	return -1;
}

/* what opens cmd in p, name being its title in tmux and screen; takes over cmd */
char **place_cmd(const place *p, const char *name, char **cmd)
{
	char **v = split_args(p->cmd);
	if (p->title) v = join(v, argv_new(p->title, name, NULL));
	return join(v, cmd);
}

/* script as an argument for sh -c without any $, which Konsole would replace, even between quotes */
static char *hide_dollars(const char *script)
{
	char *o = xmalloc(strlen(script) * 6 + 32), *p = o + sprintf(o, "eval \"`printf %%b '");
	for (; *script; script++) {
		if (strchr("$`\"'\\", *script)) p += sprintf(p, "\\\\0%03o", *script);
		else *p++ = *script;
	}
	strcpy(p, "'`\"");
	return o;
}

/* run cmd in a new window: 1 opened, -1 failed (see err) */
int launch_window(const place *p, const char *name, char **cmd, const char *cwd, char *err, size_t errlen)
{
	/* Keeps the window open on failure, so the error can be read (130 = Ctrl-C, 143 = closed from the list).
	   cmd goes inside the script: as arguments, Qt terminals (Konsole) take some for themselves, as --session. */
	char *msg = _("It ended with an error; press Enter to close"), *m = quote_args(&msg, 1), *c = quote_args(cmd, (int)count(cmd));
	char *sh = xasprintf("%s; s=$?; if [ $s -ne 0 ] && [ $s -ne 130 ] && [ $s -ne 143 ]; then printf '\\n%%s (%%s)' %s $s; read -r _; fi", c, m);
	char *arg = hide_dollars(sh), **v = place_cmd(p, name, argv_new("sh", "-c", arg, NULL));
	free(m); free(c); free(sh); free(arg);

	while (waitpid(-1, NULL, WNOHANG) > 0) ;  /* windows closed since the last one */
	int rc = 1;
	pid_t pid = fork();
	if (pid == 0) {
		setsid();  /* outlives this terminal */
		int dn = open("/dev/null", O_RDWR);
		dup2(dn, 0); dup2(dn, 1); dup2(dn, 2);
		if (dn > 2) close(dn);
		if (chdir(cwd)) _exit(126);
		setenv("PWD", cwd, 1);
		execvp(v[0], v);
		_exit(127);
	}
	if (pid < 0) { snprintf(err, errlen, "%s", strerror(errno)); rc = -1; }
	/* a terminal that can't start ends at once; one still running after 0.3 s is fine */
	for (int i = 0; pid > 0 && i < 15; i++) {
		int st;
		if (waitpid(pid, &st, WNOHANG) == pid) {
			if (st) {
				snprintf(err, errlen, "%s (%d)", v[0], WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st));
				rc = -1;
			}
			break;
		}
		nanosleep(&(struct timespec){ 0, 20000000 }, NULL);
	}
	argv_free(v);
	return rc;
}
