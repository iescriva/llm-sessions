// SPDX-License-Identifier: GPL-3.0-or-later
/* The foldable directory list: directories with their sessions, newest first. */
#include "llm-sessions.h"
#include <limits.h>

#include <curses.h>
#include <dirent.h>
#include <errno.h>
#include <locale.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define ACTIVE_SECS 120  /* modified this recently = probably open in another terminal */
#define KEY_ESC 27
#define REFRESH_SECS 5    /* after opening a window the list is read again this often… */
#define REFRESH_FOR 60    /* …for this long; later, when this window gets the focus back */
#define STARTUP_SECS 10   /* a client just launched may not have registered its session yet */

typedef struct { char *cwd; session **v; size_t n; } group;
typedef struct { int dir; size_t g; session *s; size_t nmatch; } row;

static const tool **tools;
static size_t ntools;
static sessions all;
static group *groups;
static size_t ngroups;
static row *rows;
static size_t nrows;
static char **opened;
static size_t nopened;
static const char *tool_filter;  /* NULL = every tool */
static size_t *nvisible, nhidden; /* sessions of each tool, and hidden ones */
static int show_hidden;          /* only the hidden ones, of every tool */
static size_t nshown;
static int tool_width;           /* of the longest name in the list, to align the titles */
static int sort_az;              /* directories by name instead of by latest activity */
static char query[ARGS_MAX];  /* as long as read_line() says */
static size_t pos, top;
static char msg[512];
static char *args;   /* passed to the tool when resuming; edited with a */
static size_t args_len;
static const char *start_dir;
static struct { char *id; time_t t; } *launched;  /* sessions opened in a window from here */
static size_t nlaunched;
static time_t refresh_until;
static int stale;         /* got the focus: something may have changed meanwhile */

static int by_mtime(const void *a, const void *b)
{
	double x = (*(session *const *)a)->mtime, y = (*(session *const *)b)->mtime;
	return (x < y) - (x > y);
}

static int by_cwd(const void *a, const void *b) { return strcoll(((const group *)a)->cwd, ((const group *)b)->cwd); }

static void free_groups(void)
{
	for (size_t i = 0; i < ngroups; i++) free(groups[i].v);
	free(groups);
	groups = NULL;
	ngroups = 0;
	sessions_clear(&all);
}

/* every tool's sessions grouped by directory; sessions sorted newest first, so groups come out that way too */
static void scan_all(void)
{
	free_groups();
	for (size_t i = 0; i < ntools; i++) tools[i]->scan(&all);
	names_apply(&all);
	nshown = nhidden = 0;
	nvisible = xrealloc(nvisible, sizeof *nvisible * (ntools + 1));
	memset(nvisible, 0, sizeof *nvisible * (ntools + 1));
	tool_width = 0;
	if (all.n) qsort(all.v, all.n, sizeof *all.v, by_mtime);
	for (size_t i = 0; i < all.n; i++) {
		session *s = all.v[i];
		size_t g;
		if (s->hidden) nhidden++;
		else for (size_t t = 0; t < ntools; t++) nvisible[t] += tools[t] == s->tool;
		if (s->hidden != show_hidden || (tool_filter && strcmp(tool_filter, s->tool->name))) continue;
		nshown++;
		if ((int)strlen(s->tool->name) > tool_width) tool_width = strlen(s->tool->name);
		for (g = 0; g < ngroups && strcmp(groups[g].cwd, s->cwd); g++) ;
		if (g == ngroups) {
			groups = xrealloc(groups, sizeof *groups * (ngroups + 1));
			groups[ngroups++] = (group){ s->cwd, NULL, 0 };
		}
		groups[g].v = xrealloc(groups[g].v, sizeof *groups[g].v * (groups[g].n + 1));
		groups[g].v[groups[g].n++] = s;
	}
	if (sort_az && ngroups) qsort(groups, ngroups, sizeof *groups, by_cwd);
}

static int is_open(const char *cwd)
{
	for (size_t i = 0; i < nopened; i++)
		if (!strcmp(opened[i], cwd)) return 1;
	return 0;
}

static void set_open(const char *cwd, int want)
{
	for (size_t i = 0; i < nopened; i++)
		if (!strcmp(opened[i], cwd)) {
			if (!want) { free(opened[i]); opened[i] = opened[--nopened]; }
			return;
		}
	if (want) {
		opened = xrealloc(opened, sizeof *opened * (nopened + 1));
		opened[nopened++] = xstrdup(cwd);
	}
}

static int matches(const session *s)
{
	if (!query[0]) return 1;
	char *hay = xasprintf("%s %s %s %s %s", s->cwd, s->tool->name, s->name, nz(s->last) ? s->last : "", s->id);
	int r = contains_ci(hay, query);
	free(hay);
	return r;
}

/* the row's identity, to keep the cursor on it across rebuilds */
typedef struct { int dir; char *key; } rowkey;

static rowkey key_of(size_t i)
{
	if (i >= nrows) return (rowkey){ -1, NULL };
	row *r = &rows[i];
	return (rowkey){ r->dir, xstrdup(r->dir ? groups[r->g].cwd : r->s->id) };
}

static void build(rowkey keep)
{
	free(rows);
	rows = NULL;
	nrows = 0;
	for (size_t g = 0; g < ngroups; g++) {
		size_t n = 0;
		for (size_t i = 0; i < groups[g].n; i++) n += matches(groups[g].v[i]);
		if (!n) continue;
		rows = xrealloc(rows, sizeof *rows * (nrows + 1 + groups[g].n));
		rows[nrows++] = (row){ 1, g, NULL, n };
		if (query[0] || is_open(groups[g].cwd))  /* a filter opens every directory with matches */
			for (size_t i = 0; i < groups[g].n; i++)
				if (matches(groups[g].v[i])) rows[nrows++] = (row){ 0, g, groups[g].v[i], 0 };
	}
	int found = 0;
	for (size_t i = 0; keep.key && i < nrows && !found; i++)
		if (rows[i].dir == keep.dir && !strcmp(keep.key, rows[i].dir ? groups[rows[i].g].cwd : rows[i].s->id)) { pos = i; found = 1; }
	if (!found) pos = nrows ? (pos < nrows ? pos : nrows - 1) : 0;
	free(keep.key);
}

/* Terminals tell when they get or lose the focus, if asked to (mode 1004; the others ignore it).
   It has to be off when leaving, or the shell would get those reports as typed text. */
enum { K_FOCUS_IN = 5000, K_FOCUS_OUT };
static const int focus_signals[] = { SIGINT, SIGTERM, SIGTSTP };
static struct sigaction ncurses_action[3];

static void focus_reports(int on)
{
	ssize_t r = write(STDOUT_FILENO, on ? "\033[?1004h" : "\033[?1004l", 8);
	(void)r;
}

/* ncurses restores the terminal on these: do our part around it */
static void on_signal(int sig)
{
	int e = errno;
	focus_reports(0);
	for (int i = 0; i < 3; i++) if (focus_signals[i] == sig) ncurses_action[i].sa_handler(sig);
	focus_reports(1);  /* back from Ctrl-Z; the others do not return */
	errno = e;
}

static void focus_start(void)
{
	define_key("\033[I", K_FOCUS_IN);
	define_key("\033[O", K_FOCUS_OUT);
	for (int i = 0; i < 3; i++) {
		sigaction(focus_signals[i], NULL, &ncurses_action[i]);
		struct sigaction a = ncurses_action[i];
		if ((a.sa_flags & SA_SIGINFO) || a.sa_handler == SIG_DFL || a.sa_handler == SIG_IGN) continue;
		a.sa_handler = on_signal;
		sigaction(focus_signals[i], &a, NULL);
	}
	focus_reports(1);
}

/* get_wch(), with a change of focus as ERR. Ends if the terminal is gone: it would be ERR for ever */
static int get_key(wint_t *k)
{
	int r = get_wch(k);
	struct pollfd in = { 0, POLLIN, 0 };
	if (r == ERR && poll(&in, 1, 0) > 0 && (in.revents & (POLLHUP | POLLERR))) { endwin(); exit(1); }
	if (r != KEY_CODE_YES || (*k != K_FOCUS_IN && *k != K_FOCUS_OUT)) return r;
	if (*k == K_FOCUS_IN) stale = 1;
	return ERR;
}

static void rebuild(void) { build(key_of(pos)); }

static void reload(void)
{
	rowkey k = key_of(pos);  /* copies the key before the sessions it points into are freed */
	scan_all();
	build(k);
}

static void put(int y, int x, const char *t, attr_t attr, short pair)
{
	int w = COLS - 1 - x;
	if (w <= 0 || y >= LINES) return;
	wchar_t *f = fit(t, w);
	attr_set(attr, pair, NULL);
	mvaddwstr(y, x, f);
	attr_set(A_NORMAL, 0, NULL);
	free(f);
}

static char *ncount(const char *one, const char *many, unsigned long n)
{
	char buf[32];
	snprintf(buf, sizeof buf, "%lu", n);
	return fmt(ngettext(one, many, n), "n", buf, NULL);
}

void when(double t, char *buf, size_t len)
{
	time_t tt = (time_t)t;
	strftime(buf, len, "%Y-%m-%d %H:%M", localtime(&tt));
}

/* pad s on the right to width cells */
static char *pad_right(const char *s, int width)
{
	int n = cells(s);
	return xasprintf("%s%*s", s, n < width ? width - n : 0, "");
}

/* every key, separated by " · " */
static const char *all_keys(void)
{
	return _("↑↓ move · →/Enter open · ← close · Enter on session resume · n/N new · F2/e rename · i info · d delete · x close session · / filter · t/T tool · s sort · a args · r reload · Esc close box · q quit");
}

/* the keys that fit in width, and how to see the rest */
static char *key_line(int width)
{
	char *line = xasprintf(" %s", all_keys());
	if (cells(line) <= width) return line;
	char *more = xasprintf(" · %s", _("?/F1 keys"));
	for (char *cut; cells(line) + cells(more) > width && (cut = strrchr(line, '\xc2')); ) cut[-1] = 0;  /* "·" is C2 B7 */
	char *r = strstr(line, " · ") || cells(line) + cells(more) <= width ? xasprintf("%s%s", line, more) : xasprintf(" %s", _("?/F1 keys"));
	free(line); free(more);
	return r;
}

static int span(const wchar_t *w, size_t n)
{
	int c = 0;
	for (size_t i = 0; i < n; i++) if (wcwidth(w[i]) > 0) c += wcwidth(w[i]);
	return c;
}

/* the path as shown in the list: ~ for the home directory, and cut with "…" to fit in width */
static char *short_path(const char *p, int width)
{
	size_t h = strlen(home());
	char *s = h > 1 && !strncmp(p, home(), h) && (!p[h] || p[h] == '/') ? xasprintf("~%s", p + h) : xstrdup(p);
	if (cells(s) <= width) return s;
	wchar_t *w = to_wide(s);
	size_t n = 0;
	for (int c = 0; w[n] && (c += span(w + n, 1)) < width; ) n++;
	w[n] = 0;
	free(s);
	s = xasprintf("%ls…", w);
	free(w);
	return s;
}

/* the list, not shown until refresh() */
static void draw_list(void)
{
	erase();
	int body = LINES - 3;
	if (body < 1) body = 1;
	if (pos < top) top = pos;
	else if (pos >= top + body) top = pos - body + 1;

	char *a = ncount("{n} session", "{n} sessions", nshown), *b = ncount("{n} directory", "{n} directories", ngroups);
	char *head = xasprintf(" llm-sessions · %s · %s", a, b);
	free(a); free(b);
	{ char *h = xasprintf("%s · %s", head, sort_az ? _("order: A–Z") : _("order: activity")); free(head); head = h; }
	if (tool_filter || show_hidden) { char *t = fmt(_("tool: {t}"), "t", show_hidden ? _("hidden") : tool_filter, NULL), *h = xasprintf("%s · %s", head, t); free(t); free(head); head = h; }
	if (args[0]) { char *t = fmt(_("args: {a}"), "a", args, NULL), *h = xasprintf("%s · %s", head, t); free(t); free(head); head = h; }
	if (query[0]) { char *t = fmt(_("filter: {f}"), "f", query, NULL), *h = xasprintf("%s · %s", head, t); free(t); free(head); head = h; }
	put(0, 0, head, A_REVERSE, 0);
	free(head);

	double now = time(NULL);
	for (int i = 0; i < body && top + i < nrows; i++) {
		row *r = &rows[top + i];
		attr_t rev = top + i == pos ? A_REVERSE : 0;
		char w[32];
		if (r->dir) {
			group *g = &groups[r->g];
			session *newest = NULL;
			for (size_t j = 0; j < g->n && !newest; j++) if (matches(g->v[j])) newest = g->v[j];
			when(newest ? newest->mtime : 0, w, sizeof w);
			char *n = ncount("{n} session", "{n} sessions", r->nmatch), *right = xasprintf("%s · %s", n, w);
			int room = COLS - 1 - cells(right) - 4;  /* the arrow and the gap */
			char *path = short_path(g->cwd, room >= 20 ? room : INT_MAX);  /* too narrow for both: the path */
			char *left = xasprintf("%s %s", query[0] || is_open(g->cwd) ? "▾" : "▸", path);
			free(path);
			int sp = COLS - 1 - cells(left) - cells(right);
			char *line = xasprintf("%s%*s%s", left, sp > 2 ? sp : 2, "", right);
			put(i + 1, 0, line, A_BOLD | rev, 1);
			free(n); free(right); free(left); free(line);
			continue;
		}
		session *s = r->s;
		int active = now - s->mtime < ACTIVE_SECS;
		char size[16], *nm = oneline(s->name), *msgs = pad_right(ngettext("msg", "msgs", s->msgs), 4);
		char *tag = ntools > 1 ? xasprintf("[%s]%*s ", s->tool->name, tool_width - (int)strlen(s->tool->name), "") : xstrdup("");
		when(s->mtime, w, sizeof w);
		human(s->size, size, sizeof size);
		char *line = xasprintf("    %s %s  %4ld %s %5s  %s%s", active ? "●" : " ", w, s->msgs, msgs, size, tag, nm);
		put(i + 1, 0, line, rev, active ? 3 : 0);
		free(nm); free(msgs); free(tag); free(line);
	}
	if (pos < nrows && !rows[pos].dir) {
		session *s = rows[pos].s;
		char *last = oneline(nz(s->last) ? s->last : "-"), *line = xasprintf(" %s  · %s: %s", s->id, _("last"), last);
		put(LINES - 2, 0, line, 0, 2);
		free(last); free(line);
	}
	char *keys = msg[0] ? xstrdup(msg) : key_line(COLS - 1);
	put(LINES - 1, 0, keys, A_REVERSE, 0);
	free(keys);
}

static void draw(void) { draw_list(); refresh(); }

static void put_in(int y, int x, int width, const char *t, attr_t attr, short pair)
{
	wchar_t *f = fit(t, width);
	attr_set(attr, pair, NULL);
	mvaddwstr(y, x, f);
	attr_set(A_NORMAL, 0, NULL);
	free(f);
}

/* a line of text being edited */
#define EDIT_MAX (ARGS_MAX - 1)
typedef struct { wchar_t b[EDIT_MAX + 1]; size_t n, cur; } edit;

static void edit_set(edit *e, const char *s)
{
	wchar_t *w = to_wide(s);
	e->n = wcslen(w) < EDIT_MAX ? wcslen(w) : EDIT_MAX;
	wmemcpy(e->b, w, e->n);
	e->b[e->n] = 0;
	e->cur = e->n;
	free(w);
}

/* its text without the spaces around */
static char *edit_text(const edit *e)
{
	size_t a = 0, z = e->n;
	while (a < z && e->b[a] == L' ') a++;
	while (z > a && e->b[z - 1] == L' ') z--;
	wchar_t w[EDIT_MAX + 1];
	wmemcpy(w, e->b + a, z - a);
	w[z - a] = 0;
	return xasprintf("%ls", w);
}

static void edit_insert(edit *e, const wchar_t *w)
{
	size_t l = wcslen(w);
	if (e->n + l > EDIT_MAX) return;
	wmemmove(e->b + e->cur + l, e->b + e->cur, e->n - e->cur + 1);
	wmemcpy(e->b + e->cur, w, l);
	e->n += l;
	e->cur += l;
}

static void edit_delete(edit *e, size_t from, size_t to)
{
	wmemmove(e->b + from, e->b + to, e->n - to + 1);
	e->n -= to - from;
	e->cur = from;
}

static void edit_key(edit *e, int fn, wint_t k)
{
	if (fn) {
		if (k == KEY_LEFT && e->cur) e->cur--;
		else if (k == KEY_RIGHT && e->cur < e->n) e->cur++;
		else if (k == KEY_HOME) e->cur = 0;
		else if (k == KEY_END) e->cur = e->n;
		else if (k == KEY_BACKSPACE && e->cur) edit_delete(e, e->cur - 1, e->cur);
		else if (k == KEY_DC && e->cur < e->n) edit_delete(e, e->cur, e->cur + 1);
	}
	else if ((k == 127 || k == 8) && e->cur) edit_delete(e, e->cur - 1, e->cur);
	else if (k == 1) e->cur = 0;       /* Ctrl-A, E, U, W as in the shell */
	else if (k == 5) e->cur = e->n;
	else if (k == 21) edit_delete(e, 0, e->cur);
	else if (k == 23) {
		size_t i = e->cur;
		while (i && e->b[i - 1] == L' ') i--;
		while (i && e->b[i - 1] != L' ') i--;
		edit_delete(e, i, e->cur);
	}
	else if (k >= 32 && k != 127) edit_insert(e, (wchar_t[]){ k, 0 });
}

/* scrolled so the cursor is in sight; returns its column */
static int put_edit(int y, int x, int width, const edit *e, attr_t attr)
{
	size_t from = e->cur;
	for (int c = 0; from && (c += span(e->b + from - 1, 1)) < width; ) from--;
	char *t = xasprintf("%ls", e->b + from);
	put_in(y, x, width, t, attr, 0);
	free(t);
	return x + span(e->b + from, e->cur - from);
}

/* one-line editor on the bottom row, starting from what out holds; Enter returns 1, Esc 0 (out untouched) */
static int read_line(const char *label, char *out, size_t outlen)
{
	edit e;
	edit_set(&e, out);
	int ok = -1;
	curs_set(1);
	while (ok < 0) {
		int l = cells(label) < COLS - 8 ? cells(label) : 0;
		put(LINES - 1, 0, label, 0, 0);
		move(LINES - 1, put_edit(LINES - 1, l, COLS - 1 - l, &e, 0));
		refresh();
		wint_t k;
		int r = get_key(&k), fn = r == KEY_CODE_YES;
		if (r == ERR) continue;
		if (fn ? k == KEY_ENTER : k == L'\n' || k == L'\r') ok = 1;
		else if (!fn && k == KEY_ESC) ok = 0;
		else edit_key(&e, fn, k);
	}
	curs_set(0);
	if (ok) {
		char *t = edit_text(&e);
		if (strlen(t) < outlen) strcpy(out, t);
		else {  /* never cut: kept as it was */
			char *m = args_too_long();
			snprintf(msg, sizeof msg, " %s", m);
			free(m);
		}
		free(t);
	}
	return ok;
}

static void ask_filter(void)
{
	if (!read_line("/", query, sizeof query)) query[0] = 0;  /* Esc: no filter */
	pos = 0;
	build((rowkey){ -1, NULL });
}

static void ask_args(void)
{
	read_line(_("Arguments for the tool: "), args, args_len);
}

/* an empty box in the middle of the screen for w × h cells of content, at *y, *x; 0 if it does not fit */
static int draw_box(const char *title, int w, int h, int *y, int *x)
{
	if (w + 4 > COLS || h + 2 > LINES || cells(title) + 2 > w) return 0;
	int left = (COLS - w - 4) / 2, top_row = (LINES - h - 2) / 2;
	for (int i = 0; i < h + 2; i++) {
		int first = i == 0, edge = first || i == h + 1;
		for (int j = 0; j < w + 4; j++)
			put_in(top_row + i, left + j, 1, j == 0 ? (first ? "┌" : edge ? "└" : "│")
				: j == w + 3 ? (first ? "┐" : edge ? "┘" : "│") : edge ? "─" : " ", A_BOLD, 2);
	}
	char *t = xasprintf(" %s ", title);
	put_in(top_row, left + 2, cells(t), t, A_BOLD, 2);
	free(t);
	*y = top_row + 1;
	*x = left + 2;
	return 1;
}

static int max(int a, int b) { return a > b ? a : b; }

/* a text and nopts buttons, sel being the chosen one, with hint (or NULL; one or two lines, the first a checkbox) under them; without room, only what is before a blank line, or on the bottom row */
static void draw_message(const char *title, const char *text, const char *const *opts, int nopts, int sel, const char *hint)
{
	int buttons = nopts ? 3 * (nopts - 1) : 0;
	for (int i = 0; i < nopts; i++) buttons += cells(opts[i]) + 4;
	const char *second = hint ? strchr(hint, '\n') : NULL;
	char *first = hint ? strndup(hint, second ? (size_t)(second - hint) : strlen(hint)) : NULL;
	int below = nopts ? hint ? second ? 5 : 4 : 2 : 0;
	int limit = COLS - 4 < 64 ? COLS - 4 : 64, w = max(max(cells(title) + 2, buttons), max(first ? cells(first) : 0, second ? cells(second + 1) : 0)), y, x, n = 0;
	char *t = xstrdup(text), *rest = strstr(t, "\n\n");
	draw_list();
	char **lines = limit >= max(12, w) ? wrap(t, limit) : NULL;
	while (lines && lines[n]) n++;
	if (rest && (!lines || n + below + 2 > LINES)) {
		*rest = 0;
		argv_free(lines);
		lines = lines ? wrap(t, limit) : NULL;
	}
	n = 0;
	for (; lines && lines[n]; n++) w = max(w, cells(lines[n]));
	if (lines && draw_box(title, w, n + below, &y, &x)) {
		for (int i = 0; i < n; i++) put_in(y + i, x, w, lines[i], 0, 0);
		if (first) put_in(y + n + 3, x, w, first, 0, 0);
		if (second) put_in(y + n + 4, x, w, second + 1, 0, 0);
		x += (w - buttons) / 2;
		for (int i = 0; i < nopts; i++) {
			char *o = xasprintf("[ %s ]", opts[i]);
			put_in(y + n + 1, x, cells(o), o, i == sel ? A_REVERSE | A_BOLD : 0, 0);
			x += cells(o) + 3;
			free(o);
		}
	} else {
		char *b = second ? xasprintf(" %.3s", first) : xstrdup("");  /* "[x]" */
		for (int i = 0; i < nopts; i++) {
			char *more = xasprintf(i == sel ? "%s [%s]" : "%s  %s ", b, opts[i]);
			free(b);
			b = more;
		}
		int l = COLS - 1 - cells(b);
		for (char *p = t; *p; p++) if (*p == '\n') *p = ' ';
		put(LINES - 1, 0, t, A_BOLD, 4);
		if (l > 0) put(LINES - 1, l, b, A_BOLD, 4);
		free(b);
	}
	argv_free(lines);
	free(t); free(first);
	refresh();
}

static int one_of(const char *base, const char *local, wint_t c)
{
	char *s = xasprintf("%s%s", base, local);
	wchar_t *w = to_wide(s);
	int r = c && wcschr(w, c) != NULL;
	free(s); free(w);
	return r;
}

/* TRANSLATORS: the keys for yes, both cases */
int is_yes(wint_t c) { return one_of("yY", _("yY"), c); }

/* TRANSLATORS: the keys to hide a session instead of deleting it, both cases; not those for yes or no */
int is_hide(wint_t c) { return one_of("", _("hH"), c); }

/* The option chosen, starting on sel, or cancel for n and Esc; y is the first one. If box is not NULL, space (un)marks it. */
static int choose(const char *title, const char *text, const char *const *opts, int n, int sel, int cancel, const char *hint, const char *box, int *marked)
{
	for (;;) {
		char *h = box ? xasprintf("[%c] %s\n%s", *marked ? 'x' : ' ', box, hint) : NULL;
		draw_message(title, text, opts, n, sel, h ? h : hint);
		free(h);
		wint_t k;
		int r = get_key(&k), fn = r == KEY_CODE_YES;
		if (r == ERR) continue;
		if (fn ? k == KEY_ENTER : k == L'\n' || k == L'\r') return sel;
		if (fn ? k == KEY_RIGHT || k == KEY_DOWN : k == L'\t') sel = (sel + 1) % n;
		if (fn && (k == KEY_LEFT || k == KEY_UP || k == KEY_BTAB)) sel = (sel + n - 1) % n;
		if (fn) continue;
		if (box && k == L' ') *marked = !*marked;
		if (is_yes(k)) return 0;
		/* TRANSLATORS: the keys for no, both cases */
		if (k == KEY_ESC || k == L'q' || one_of("nN", _("nN"), k)) return cancel;
	}
}

/* starts on No, so a stray Enter does nothing */
static int confirm(const char *title, const char *text)
{
	return choose(title, text, (const char *[]){ _("Yes"), _("No") }, 2, 1, 1, NULL, NULL, NULL) == 0;
}

static int find_open(const session *s, client *c) { return s->tool->find_open ? s->tool->find_open(s, c) : -1; }

/* cut with "…" to at most width cells */
static char *shorten(const char *s, int width)
{
	char *one = oneline(s);
	wchar_t *w = to_wide(one);
	size_t n = wcslen(w);
	if (span(w, n) > width) {
		while (n && span(w, n) > width - 1) n--;
		w[n] = 0;
		char *r = xasprintf("%ls…", w);
		free(one);
		one = r;
	}
	free(w);
	return one;
}

/* lines of "label value", aligned; frees the values, and skips those that are NULL */
static char *table(const char **labels, char **values, int n)
{
	int lw = 0;
	for (int i = 0; i < n; i++) if (values[i]) lw = max(lw, cells(labels[i]) + 1);
	char *t = xstrdup("");
	for (int i = 0; i < n; i++) {
		if (!values[i]) continue;
		char *l = pad_right(labels[i], lw), *more = xasprintf("%s%s%s%s", t, *t ? "\n" : "", l, values[i]);
		free(l); free(t); free(values[i]);
		t = more;
	}
	return t;
}

/* what s is; with more, also its state and prompts */
char *session_about(const session *s, int more)
{
	char w[32], size[16], *state = NULL;
	client c;
	int open = more ? find_open(s, &c) : -1;
	if (open >= 0) state = xstrdup(!open ? _("not open") : c.busy ? _("open, working") : _("open"));
	when(s->mtime, w, sizeof w);
	human(s->size, size, sizeof size);
	const char *labels[] = { _("Name:"), _("Original:"), _("Client:"), _("Directory:"), _("Id:"), _("Activity:"), _("State:"), _("First:"), _("Last:") };
	char *values[] = { shorten(s->name, 100), more && s->orig ? shorten(s->orig, 100) : NULL, xstrdup(s->tool->name), clean(s->cwd, 1), xstrdup(s->id),
		xasprintf("%s · %ld %s · %s%s", w, s->msgs, ngettext("msg", "msgs", s->msgs), size, time(NULL) - s->mtime < ACTIVE_SECS ? _(" (ACTIVE <2 min ago)") : ""),
		state, more && nz(s->first) ? shorten(s->first, 100) : NULL, more && nz(s->last) ? shorten(s->last, 100) : NULL };
	return table(labels, values, sizeof labels / sizeof *labels);
}

static char *about_dir(const group *g)
{
	char *by = xstrdup(""), from[32], to[32], size[16];
	long long bytes = 0;
	size_t nopen = 0;
	int known = 0;
	double first = g->v[0]->mtime, last = first;
	for (size_t i = 0; i < ntools; i++) {
		size_t n = 0;
		for (size_t j = 0; j < g->n; j++) n += g->v[j]->tool == tools[i];
		if (!n) continue;
		char *more = xasprintf("%s%s%s %zu", by, *by ? ", " : "", tools[i]->name, n);
		free(by);
		by = more;
	}
	for (size_t j = 0; j < g->n; j++) {
		client c;
		int open = find_open(g->v[j], &c);
		known |= open >= 0;
		nopen += open >= 1;
		bytes += g->v[j]->size;
		if (g->v[j]->mtime < first) first = g->v[j]->mtime;
		if (g->v[j]->mtime > last) last = g->v[j]->mtime;
	}
	when(first, from, sizeof from);
	when(last, to, sizeof to);
	human(bytes, size, sizeof size);
	const char *labels[] = { _("Directory:"), _("Sessions:"), _("Open:"), _("Size:"), _("Activity:") };
	char *values[] = { xasprintf("%s%s", g->cwd, is_dir(g->cwd) ? "" : _(" (no longer exists)")), xasprintf("%zu (%s)", g->n, by),
		known ? xasprintf("%zu", nopen) : NULL, xstrdup(size), g->n > 1 ? xasprintf("%s – %s", from, to) : xstrdup(to) };
	free(by);
	return table(labels, values, sizeof labels / sizeof *labels);
}

static int confirm_session(const char *title, const char *question, const session *s)
{
	char *what = session_about(s, 0), *t = xasprintf("%s\n\n%s", question, what);
	int r = confirm(title, t);
	free(t); free(what);
	return r;
}

/* 0 once no known client has s open, or -1 and why; a live one would write it back after deleting it */
int session_close(const session *s, char *err, size_t errlen)
{
	client c;
	int open;
	while ((open = find_open(s, &c)) == 1 && !client_close(&c)) ;
	if (open <= 0) return 0;
	snprintf(err, errlen, "%s", open == 2 ? _("Open in the background: end it there first") : _("It did not close"));
	return -1;
}

/* hide n sessions, or show them again */
static void hide(session *const *v, size_t n, int on)
{
	char err[256] = "", nb[32];
	snprintf(nb, sizeof nb, "%zu", n);
	char *m = hidden_set(v, n, on, err, sizeof err) ? xstrdup(err) : fmt(on ? _("Hidden: {n} (press T to see them)") : _("Shown again: {n}"), "n", nb, NULL);
	snprintf(msg, sizeof msg, " %s", m);
	free(m);
}

/* what is left after deleting, hiding or showing */
static void after(void)
{
	reload();
	if ((show_hidden || tool_filter) && !nshown) { show_hidden = 0; tool_filter = NULL; reload(); }
}

/* t, or T backwards: all → each tool with sessions, if several → hidden, if any → all */
static void next_tool(int back)
{
	size_t at = show_hidden ? ntools + 1 : 0, several = 0;
	for (size_t i = 0; i < ntools; i++) {
		several += nvisible[i] > 0;
		if (tool_filter && !strcmp(tools[i]->name, tool_filter)) at = i + 1;
	}
	do at = (at + (back ? ntools + 1 : 1)) % (ntools + 2);
	while (at && !(at > ntools ? nhidden : several > 1 && nvisible[at - 1]));
	show_hidden = at > ntools;
	tool_filter = at && !show_hidden ? tools[at - 1]->name : NULL;
	reload();
}

/* d: delete, or only hide; among the hidden, delete or show again */
static void ask_delete(void)
{
	if (pos >= nrows) return;
	row *r = &rows[pos];
	double now = time(NULL);
	session **ss;
	size_t n = 0;
	char *q;
	if (r->dir) {
		group *g = &groups[r->g];
		ss = xmalloc(sizeof *ss * g->n);
		size_t act = 0;
		for (size_t i = 0; i < g->n; i++)
			if (matches(g->v[i])) { ss[n++] = g->v[i]; act += now - g->v[i]->mtime < ACTIVE_SECS; }
		char nb[32], *warn = act ? ncount(", {n} ACTIVE", ", {n} ACTIVE", act) : xstrdup("");
		snprintf(nb, sizeof nb, "%zu", n);
		char *what = fmt(query[0] ? ngettext("the {n} filtered session of {d}{w}", "the {n} filtered sessions of {d}{w}", n)
				     : ngettext("the {n} session of {d}{w}", "the {n} sessions of {d}{w}", n),
			   "n", nb, "d", g->cwd, "w", warn, NULL);
		q = fmt(_("Delete {what} and its data?"), "what", what, NULL);
		free(warn); free(what);
	} else {
		ss = xmalloc(sizeof *ss);
		ss[n++] = r->s;
		q = xstrdup(_("Delete this session and its data?"));
	}
	size_t nopen = 0, busy = 0;
	int own = !show_hidden;
	for (size_t i = 0; i < n; i++) {
		client c;
		own = own && delete_first(ss[i]->tool);
		if (find_open(ss[i], &c) == 1) { nopen++; busy += c.busy; }
	}
	for (int i = 0; i < 2; i++) {
		size_t count = i ? busy : nopen;
		if (!count) continue;
		char nb[32];
		snprintf(nb, sizeof nb, "%zu", count);
		char *t = fmt(i ? _("WORKING, will be cut off: {n}") : _("Open in another window, will be closed: {n}"), "n", nb, NULL);
		char *more = xasprintf("%s\n%s", q, t);
		free(t); free(q);
		q = more;
	}
	if (!r->dir) {
		char *what = session_about(r->s, 0), *more = xasprintf("%s\n\n%s", q, what);
		free(what); free(q);
		q = more;
	}
	/* starts on what can be undone, unless their clients do the deleting or it was chosen so */
	char *names = xstrdup(""), prefs_err[256] = "";
	for (size_t i = 0; i < ntools; i++) {
		size_t j = 0;
		while (j < n && ss[j]->tool != tools[i]) j++;
		if (j == n) continue;
		char *more = xasprintf("%s%s%s", names, *names ? ", " : "", tools[i]->title);
		free(names);
		names = more;
	}
	char *text = fmt(_("Space: remember the choice for {tools}"), "tools", names, NULL), *box = shorten(text, COLS - 8 < 60 ? COLS - 8 : 60);
	int marked = 0;
	int c = choose(_("Delete"), q, (const char *[]){ _("Delete"), show_hidden ? _("Show") : _("Hide") }, 2, !own, -1, _("←→ change · Enter accept · Esc cancel"),
		show_hidden ? NULL : box, &marked);
	free(q); free(names); free(text); free(box);
	if (c >= 0 && marked) delete_first_set(ss, n, c == 0, prefs_err, sizeof prefs_err);
	if (c) {
		if (c > 0) { hide(ss, n, !show_hidden); after(); }
		if (prefs_err[0]) snprintf(msg, sizeof msg, " %s", prefs_err);
		free(ss);
		return;
	}
	if (nopen) draw_message(_("Delete"), _("Closing it…"), NULL, 0, 0, NULL);
	size_t done = 0;
	char *error = NULL;  /* the first one */
	for (size_t i = 0; i < n; i++) {
		char err[256] = "";
		if (!session_close(ss[i], err, sizeof err) && !session_delete(ss[i], err, sizeof err)) {
			names_forget(ss[i]);
			done++;
			continue;
		}
		if (!error) error = fmt(_(" Error in {id}: {e}"), "id", ss[i]->id, "e", err, NULL);
	}
	free(ss);
	char *m = ncount(" Deleted {n}", " Deleted {n}", done), nb[32];
	snprintf(nb, sizeof nb, "%zu", n - done);
	char *bad = fmt(_("Not deleted: {n}"), "n", nb, NULL);
	if (!error) snprintf(msg, sizeof msg, "%s", m);
	else if (n == 1) snprintf(msg, sizeof msg, "%s", error);
	else snprintf(msg, sizeof msg, "%s · %s ·%s", m, bad, error);
	free(m); free(bad); free(error);
	if (prefs_err[0]) snprintf(msg, sizeof msg, " %s", prefs_err);
	after();
}

/* shows tmpl in the bottom row until the next key */
static void say(const char *tmpl, const char *d, const char *e)
{
	char *m = fmt(tmpl, "d", d, "e", e, NULL);
	snprintf(msg, sizeof msg, " %s", m);
	free(m);
}

/* when s was last opened from here, 0 if never */
static time_t launched_at(const session *s)
{
	for (size_t i = 0; i < nlaunched; i++)
		if (!strcmp(launched[i].id, s->id)) return launched[i].t;
	return 0;
}

static void set_launched(const session *s)
{
	size_t i = 0;
	while (i < nlaunched && strcmp(launched[i].id, s->id)) i++;
	if (i == nlaunched) {
		launched = xrealloc(launched, sizeof *launched * ++nlaunched);
		launched[i].id = xstrdup(s->id);
	}
	launched[i].t = time(NULL);
}

/* two clients on one session would write to the same history: close the other one, or at least ask; 1 to go on */
static int may_open(const session *s)
{
	client c;
	int open, closed = 0;
	while ((open = find_open(s, &c)) == 1) {
		if (!confirm_session(_("Session already open"), c.busy ? _("It is WORKING and would be cut off. Close it and bring it here?")
							       : _("This session is already open. Close it and bring it here?"), s)) return 0;
		draw_message(_("Session already open"), _("Closing the other one…"), NULL, 0, 0, NULL);
		if (client_close(&c)) { say(_("It did not close, so nothing was opened"), NULL, NULL); return 0; }
		closed = 1;
	}
	time_t now = time(NULL), last = launched_at(s);
	if (closed || (open == 0 && now - last >= STARTUP_SECS)) return 1;
	if (open < 0 && !last && now - s->mtime >= ACTIVE_SECS) return 1;
	return confirm_session(_("Session already open"), _("This session seems to be open already. Open it again?"), s);
}

/* open s, or a new session if NULL, in p (NULL: the default place); returns the command if it is to run in this terminal */
static char **launch(const tool *t, const session *s, const char *cwd, const char *with, const char *msg, const place *p)
{
	if (!is_dir(cwd)) { say(_("The session's directory no longer exists: {d}"), cwd, NULL); return NULL; }
	if (s && !may_open(s)) return NULL;
	char err[256] = "", **cmd = launch_cmd(t, s, with, msg);
	if (!p) launch_places(&p);
	if (p->here) return place_cmd(p, t->name, cmd);
	int r = launch_window(p, t->name, cmd, cwd, err, sizeof err);
	argv_free(cmd);
	if (r < 0) say(_("Could not open a window: {e}"), NULL, err);
	else {
		say(_("Opened in a new window: {d}"), cwd, NULL);
		if (s) set_launched(s);
		else set_open(cwd, 1);  /* so that it is seen when it appears */
		refresh_until = time(NULL) + REFRESH_FOR;
	}
	return NULL;
}

/* x: end the client that has the session under the cursor open */
static void close_session(const session *s)
{
	client c;
	int open = find_open(s, &c);
	if (open < 0) {
		char *names = tool_titles(1), *m = *names ? fmt(_("Only sessions of {tools}, and on Linux, can be closed from here"), "tools", names, NULL)
			: xstrdup(_("This client does not tell whether a session is open"));
		say("{d}", m, NULL);
		free(names); free(m);
	}
	else if (!open) say(_("This session is not open"), NULL, NULL);
	else if (open == 2) say(_("Open in the background: end it there first"), NULL, NULL);
	else if (confirm_session(_("Close session"), c.busy ? _("It is WORKING and would be cut off. Close it?") : _("Close this session, open in another window?"), s)) {
		draw_message(_("Close session"), _("Closing it…"), NULL, 0, 0, NULL);
		say(client_close(&c) ? _("It did not close") : _("Session closed"), NULL, NULL);
	}
}

/* F2: our own name for the session; empty goes back to the client's */
static void rename_session(const session *s)
{
	edit e;
	char *shown = oneline(s->name), *new = NULL;
	edit_set(&e, shown);
	char *old = edit_text(&e);  /* as it fits, to see if it changes */
	free(shown);
	while (!new) {
		int w = COLS - 4 < 76 ? COLS - 4 : 76, y, x, l = 0;
		draw_list();
		if (w >= 16 && draw_box(_("Rename session"), w, 3, &y, &x)) put_in(y + 2, x, w, _("Enter done · Esc undo"), 0, 2);
		else {
			y = LINES - 1; x = 0; w = COLS - 1;
			put(y, 0, _("Name:"), A_BOLD, 0);
			l = cells(_("Name:")) + 1 < w - 4 ? cells(_("Name:")) + 1 : 0;
		}
		move(y, put_edit(y, x + l, w - l, &e, A_UNDERLINE));
		curs_set(1);
		refresh();
		wint_t k;
		int r = get_key(&k), fn = r == KEY_CODE_YES;
		if (r == ERR) continue;
		if (fn ? k == KEY_ENTER : k == L'\n' || k == L'\r') new = edit_text(&e);
		else if (!fn && k == KEY_ESC) break;
		else edit_key(&e, fn, k);
	}
	curs_set(0);
	if (new && strcmp(new, old)) {
		char err[256] = "";
		if (name_set(s, new, err, sizeof err)) say(_("Could not save the name: {e}"), NULL, err);
		else reload();
	}
	free(old); free(new);
}

static void any_key(void)
{
	wint_t k;
	while (get_key(&k) == ERR) ;
}

/* The keys by use, as positions in all_keys(); -1 is a blank line.
   Left: move, look for. Right: sessions, quit. In one column if two do not fit in room. */
static char *key_list(int room)
{
	static const int left[] = { 0, 1, 2, 14, -1, 9, 10, 11, 13 }, right[] = { 3, 4, 12, 5, 6, 8, 7, -1, 15 };
	enum { NL = sizeof left / sizeof *left, NR = sizeof right / sizeof *right, NKEYS = 16 };
	char *t = xstrdup(all_keys()), *k[NKEYS], *list = xstrdup("");
	int n = 0, wl = 0, wr = 0;
	for (char *p = t, *e; p; p = e) {
		if ((e = strstr(p, " · "))) { *e = 0; e += strlen(" · "); }
		if (n < NKEYS) k[n] = p;
		n++;
	}
	for (int i = 0; n == NKEYS && i < NR; i++) {
		if (i < NL && left[i] >= 0) wl = max(wl, cells(k[left[i]]));
		if (right[i] >= 0) wr = max(wr, cells(k[right[i]]));
	}
	int two = wl + 4 + wr <= room, rows = two ? max(NL, NR) : NL + 1 + NR;
	for (int i = 0; n == NKEYS && i < rows; i++) {
		int a = i < NL ? left[i] : two || i == NL ? -1 : right[i - NL - 1], b = two && i < NR ? right[i] : -1;
		const char *l = a < 0 ? "" : k[a], *r = b < 0 ? "" : k[b];
		char *more = xasprintf("%s%s%s%*s%s", list, i ? "\n" : "", l, *r ? wl + 4 - cells(l) : 0, "", r);
		free(list);
		list = more;
	}
	free(t);
	if (n == NKEYS && rows + 2 <= LINES) return list;
	free(list);
	return xstrdup(all_keys());
}

static void show_keys(void)
{
	int room = COLS - 4 < 64 ? COLS - 4 : 64;
	char *list = key_list(room), *title = xasprintf("%s · llm-sessions %s", _("Keys"), version);
	draw_message(cells(title) + 2 <= room ? title : _("Keys"), list, NULL, 0, 0, NULL);
	free(list); free(title);
	any_key();
}

/* i: what the session or the directory under the cursor is */
static void show_info(const row *r)
{
	char *t = r->dir ? about_dir(&groups[r->g]) : session_about(r->s, 1);
	/* the last lines go until the rest fits */
	for (char *cut; COLS >= 16 && LINES > 4 && (cut = strrchr(t, '\n')); *cut = 0) {
		char **l = wrap(t, COLS - 4 < 64 ? COLS - 4 : 64);
		int n = 0;
		while (l[n]) n++;
		argv_free(l);
		if (n + 2 <= LINES) break;
	}
	draw_message(_("Information"), t, NULL, 0, 0, NULL);
	free(t);
	any_key();
}

/* ~ and paths relative to the starting directory */
static char *full_path(const char *in)
{
	char *d = in[0] == '~' && (!in[1] || in[1] == '/') ? xasprintf("%s%s", home(), in + 1)
		: in[0] == '/' ? xstrdup(in) : path_join(start_dir, in);
	for (size_t l = strlen(d); l > 1 && d[l - 1] == '/'; ) d[--l] = 0;
	return d;
}

static int by_name(const void *a, const void *b) { return strcoll(*(char *const *)a, *(char *const *)b); }

/* complete the directory before the cursor as the shell does; several matches are left in note */
static void complete(edit *e, char *note, size_t len)
{
	wchar_t w[EDIT_MAX + 1];
	wmemcpy(w, e->b, e->cur);
	w[e->cur] = 0;
	char *in = xasprintf("%ls", w), *slash = strrchr(in, '/'), **v = NULL;
	if (!strcmp(in, "~")) { edit_insert(e, L"/"); free(in); return; }
	char *base = xstrdup(slash ? slash + 1 : in);
	if (slash) slash[1] = 0;
	else in[0] = 0;
	char *dir = full_path(in);
	size_t n = 0, bl = strlen(base), common = 0;
	DIR *h = opendir(dir);
	for (struct dirent *d; h && (d = readdir(h));) {
		if (strncmp(d->d_name, base, bl) || !strcmp(d->d_name, ".") || !strcmp(d->d_name, "..") || (d->d_name[0] == '.' && !bl)) continue;
		char *p = path_join(dir, d->d_name);
		if (is_dir(p)) { v = xrealloc(v, sizeof *v * (n + 1)); v[n++] = xstrdup(d->d_name); }
		free(p);
	}
	if (h) closedir(h);
	if (n) {
		qsort(v, n, sizeof *v, by_name);
		common = strlen(v[0]);
		for (size_t i = 1; i < n; i++) {
			size_t j = 0;
			while (j < common && v[i][j] == v[0][j]) j++;
			common = j;
		}
		while (common > bl && (v[0][common] & 0xC0) == 0x80) common--;  /* whole UTF-8 characters */
		char *more = xasprintf("%.*s%s", (int)(common - bl), v[0] + bl, n == 1 ? "/" : "");
		wchar_t *mw = to_wide(more);
		edit_insert(e, mw);
		free(more); free(mw);
	}
	if (n != 1) snprintf(note, len, "%s", n ? "" : _("no such directory"));
	for (size_t i = 0; i < n; i++) {
		size_t l = strlen(note);
		if (n > 1) snprintf(note + l, len - l, "%s%s/", i ? "  " : "", v[i]);
		free(v[i]);
	}
	free(v); free(in); free(base); free(dir);
}

/* the form for a new session */
enum { F_DIR, F_TOOL, F_MSG, F_ARGS, F_PLACE, F_COUNT };
typedef struct {
	edit dir, msg, args;
	const place *places;
	int nplaces, place, tool, field, editing;
	char note[1024];  /* shown instead of the keys, until the next one */
} form;

static edit *form_text(form *f)  /* what is typed in the current field, NULL if nothing is */
{
	return f->field == F_DIR ? &f->dir : f->field == F_MSG ? &f->msg : f->field == F_ARGS ? &f->args : NULL;
}

static void draw_form(form *f)
{
	const char *labels[F_COUNT] = { _("Directory:"), _("Client:"), _("Message:"), _("Arguments:"), _("Open in:") };
	const char *keys = f->note[0] ? f->note
		: f->editing ? (f->field == F_DIR ? _("Tab complete · Enter done · Esc undo") : _("Tab next · Enter done · Esc undo"))
		: form_text(f) ? _("↑↓ Tab move · Enter edit · Esc cancel")
		: _("↑↓ Tab move · ←→ change · Enter open · Esc cancel");
	int w = COLS - 4 < 76 ? COLS - 4 : 76, lw = 0, y, x, cy = 0, cx = 0;
	draw_list();
	for (int i = 0; i < F_COUNT; i++) lw = max(lw, cells(labels[i]) + 1);
	int boxed = w >= lw + 16 && draw_box(_("New session"), w, F_COUNT + 2, &y, &x);
	if (!boxed) { w = COLS - 1; x = 0; }
	for (int i = 0; i < F_COUNT; i++) {
		if (!boxed && i != f->field) continue;  /* no room: only the current field, on the bottom row */
		int row = boxed ? y + i : LINES - 1, l = boxed ? lw : cells(labels[i]) + 1, vx = x + l, vw = w - l;
		attr_t a = i == f->field ? A_REVERSE : 0;
		put_in(row, x, w, labels[i], i == f->field ? A_BOLD : 0, 0);
		if (vw < 2) continue;
		if (i == F_DIR || i == F_MSG || i == F_ARGS) {
			int c = put_edit(row, vx, vw, i == F_DIR ? &f->dir : i == F_MSG ? &f->msg : &f->args, i == f->field && f->editing ? A_UNDERLINE : a);
			if (i == f->field) { cy = row; cx = c; }
			continue;
		}
		int all_w = 0;
		for (size_t t = 0; t < ntools; t++) all_w += (int)strlen(tools[t]->name) + 5;
		if (i == F_TOOL && all_w - 2 <= vw) {  /* no room needed for the spaces after the last one */
			for (size_t t = 0; t < ntools; t++) {
				int sel = (int)t == f->tool;
				char *o = xasprintf("%s%zu %s ", sel ? "▸" : " ", t + 1, tools[t]->name);
				put_in(row, vx, cells(o), o, sel ? a | A_BOLD : 0, 0);
				vx += cells(o) + 1;
				free(o);
			}
			continue;
		}
		const char *v = i == F_TOOL ? tools[f->tool]->name : f->places[f->place].label;
		char *o = xasprintf((i == F_TOOL ? (int)ntools : f->nplaces) > 1 ? "← %s →" : "%s", v);
		put_in(row, vx, cells(o) < vw ? cells(o) : vw, o, a, 0);
		free(o);
	}
	if (boxed) put_in(y + F_COUNT + 1, x, w, keys, 0, 2);
	curs_set(f->editing);
	if (f->editing) move(cy, cx);
	refresh();
}

/* the directory of the form, created if needed; NULL if there is none */
static char *form_dir(form *f)
{
	char *in = edit_text(&f->dir), *d = in[0] ? full_path(in) : NULL;
	free(in);
	if (d && is_dir(d)) return d;
	f->field = F_DIR;
	if (!d) { snprintf(f->note, sizeof f->note, "%s", _("no such directory")); return NULL; }
	char *q = fmt(_("{d} does not exist. Create it?"), "d", d, NULL);
	int ok = confirm(_("New directory"), q);
	free(q);
	if (ok && !mkdirs(d)) return d;
	if (ok) snprintf(f->note, sizeof f->note, "%s", strerror(errno));
	free(d);
	return NULL;
}

/* n: in the directory under the cursor; N, or an empty list: starts by typing one */
static char **new_session(int ask, char **cwd)
{
	static char *last;  /* place chosen the last time */
	form f = { .field = F_TOOL };
	edit before;
	f.nplaces = (int)launch_places(&f.places);
	for (int i = 0; last && i < f.nplaces; i++) if (!strcmp(last, f.places[i].label)) f.place = i;
	const char *want = tool_filter ? tool_filter : pos < nrows && !rows[pos].dir ? rows[pos].s->tool->name : "";
	for (size_t i = 0; i < ntools; i++) if (!strcmp(want, tools[i]->name)) f.tool = (int)i;
	if (pos >= nrows) ask = 1;
	edit_set(&f.dir, ask ? start_dir : groups[rows[pos].g].cwd);
	edit_set(&f.msg, "");
	edit_set(&f.args, args);
	if (ask) { f.field = F_DIR; f.editing = 1; before = f.dir; }
	for (;;) {
		draw_form(&f);
		wint_t k;
		int r = get_key(&k), fn = r == KEY_CODE_YES, go = 0;
		if (r == ERR) continue;
		f.note[0] = 0;
		int enter = fn ? k == KEY_ENTER : k == L'\n' || k == L'\r';
		edit *e = form_text(&f);
		if (f.editing) {
			if (enter) { f.editing = 0; f.field = f.field == F_MSG ? F_PLACE : f.field + 1; }  /* from there Enter opens */
			else if (!fn && k == KEY_ESC) { *e = before; f.editing = 0; }
			else if (!fn && k == L'\t') { if (f.field == F_DIR) complete(e, f.note, sizeof f.note); else { f.editing = 0; f.field++; } }
			else if (fn && k == KEY_BTAB) { f.editing = 0; f.field = (f.field + F_COUNT - 1) % F_COUNT; }
			else edit_key(e, fn, k);
			continue;
		}
		int side = (fn && k == KEY_RIGHT) || (!fn && k == L'l') ? 1 : (fn && k == KEY_LEFT) || (!fn && k == L'h') ? -1 : 0;
		if (!fn && (k == KEY_ESC || k == L'q')) { curs_set(0); return NULL; }
		if (enter && e) { f.editing = 1; before = *e; }
		else if (enter) go = 1;
		else if (!fn && k >= L'1' && k < (wint_t)(L'1' + ntools)) { f.tool = k - L'1'; go = 1; }
		else if (fn ? k == KEY_DOWN : k == L'\t' || k == L'j') f.field = (f.field + 1) % F_COUNT;
		else if (fn ? k == KEY_UP || k == KEY_BTAB : k == L'k') f.field = (f.field + F_COUNT - 1) % F_COUNT;
		else if (side && f.field == F_TOOL) f.tool = (f.tool + side + (int)ntools) % (int)ntools;
		else if (side && f.field == F_PLACE) f.place = (f.place + side + f.nplaces) % f.nplaces;
		char *d = go ? form_dir(&f) : NULL;
		if (!d) continue;
		curs_set(0);
		const place *p = &f.places[f.place];
		set_str(&last, p->label);
		char *with = edit_text(&f.args), *msg = edit_text(&f.msg), **cmd = launch(tools[f.tool], NULL, d, with, msg, p);
		free(with); free(msg);
		if (cmd) *cwd = d;
		else free(d);
		return cmd;
	}
}

static void toggle(size_t g, int want)  /* want: 1 open, 0 close, -1 flip */
{
	const char *cwd = groups[g].cwd;
	set_open(cwd, want < 0 ? !is_open(cwd) : want);
	build((rowkey){ 1, xstrdup(cwd) });
}

char **ui_run(const tool **t, size_t n, const char *start, char *a, size_t alen, char **cwd)
{
	start_dir = start;
	args = a;
	args_len = alen;
	tools = t;
	ntools = n;
	scan_all();
	names_prune(&all);
	const char *first = NULL;
	/* compare real paths: either side may have been reached through a symlink */
	char *rs = realpath(start, NULL);
	for (size_t g = 0; g < ngroups && !first; g++) {
		char *rg = realpath(groups[g].cwd, NULL);
		if (!strcmp(groups[g].cwd, start) || (rs && rg && !strcmp(rs, rg))) first = groups[g].cwd;
		free(rg);
	}
	free(rs);
	if (!first && ngroups) first = groups[0].cwd;
	if (first) set_open(first, 1);
	set_open(start, 1);  /* it may only have hidden ones */
	build((rowkey){ 1, first ? xstrdup(first) : NULL });

	if (!getenv("ESCDELAY")) setenv("ESCDELAY", "25", 1);
#ifdef STATIC_BUILD
	/* the static build carries Alpine's terminfo path; look where other distributions keep it too */
	if (!getenv("TERMINFO_DIRS")) setenv("TERMINFO_DIRS", "/etc/terminfo:/lib/terminfo:/usr/share/terminfo:/usr/lib/terminfo", 1);
#endif
	initscr();
	cbreak(); noecho(); keypad(stdscr, TRUE); curs_set(0);
	focus_start();
	if (has_colors()) {
		start_color();
		use_default_colors();
		init_pair(1, COLOR_CYAN, -1); init_pair(2, COLOR_YELLOW, -1);
		init_pair(3, COLOR_GREEN, -1); init_pair(4, COLOR_RED, -1);
	}
	char **cmd = NULL;
	while (!cmd) {
		if (stale) { reload(); stale = 0; }
		draw();
		wint_t k;
		int live = time(NULL) < refresh_until;
		timeout(live ? REFRESH_SECS * 1000 : -1);
		int r = get_key(&k);
		timeout(-1);
		if (r == ERR) { stale |= live; continue; }
		msg[0] = 0;
		int fn = r == KEY_CODE_YES;
		row *cur = pos < nrows ? &rows[pos] : NULL;
		size_t last = nrows ? nrows - 1 : 0, page = LINES > 4 ? LINES - 4 : 1;
		if (!fn && (k == 'q' || k == 'Q')) break;
		if ((fn && k == KEY_DOWN) || (!fn && k == 'j')) pos = pos < last ? pos + 1 : last;
		else if ((fn && k == KEY_UP) || (!fn && k == 'k')) pos = pos ? pos - 1 : 0;
		else if (fn && k == KEY_NPAGE) pos = pos + page < last ? pos + page : last;
		else if (fn && k == KEY_PPAGE) pos = pos > page ? pos - page : 0;
		else if (fn && k == KEY_HOME) pos = 0;
		else if (fn && k == KEY_END) pos = last;
		else if (fn && k == KEY_RESIZE) ;
		else if (!fn && k == '/') ask_filter();
		else if (!fn && k == KEY_ESC) { if (query[0]) { query[0] = 0; rebuild(); } }
		else if (!fn && k == 'r') reload();
		else if (!fn && k == 's') { sort_az = !sort_az; reload(); }
		else if (!fn && k == 'a') ask_args();
		else if (!fn && (k == 't' || k == 'T')) next_tool(k == 'T');
		else if ((!fn && k == '?') || (fn && k == KEY_F(1))) show_keys();
		else if (!fn && (k == 'n' || k == 'N')) cmd = new_session(k == 'N', cwd);
		else if (!cur) ;
		else if (((fn && k == KEY_RIGHT) || (!fn && (k == 'l' || k == ' '))) && cur->dir) toggle(cur->g, !fn && k == ' ' ? -1 : 1);
		else if ((fn && k == KEY_ENTER) || (!fn && (k == '\n' || k == '\r'))) {
			if (cur->dir) toggle(cur->g, -1);
			else if ((cmd = launch(cur->s->tool, cur->s, cur->s->cwd, args, "", NULL))) *cwd = xstrdup(cur->s->cwd);
		}
		else if ((fn && k == KEY_LEFT) || (!fn && k == 'h')) {
			if (cur->dir) toggle(cur->g, 0);
			else while (pos && !rows[pos].dir) pos--;
		}
		else if (!fn && k == 'd') ask_delete();
		else if (!fn && k == 'i') show_info(cur);
		else if (((fn && k == KEY_F(2)) || (!fn && k == 'e')) && !cur->dir) rename_session(cur->s);
		else if (!fn && k == 'x' && !cur->dir) close_session(cur->s);
	}
	focus_reports(0);
	endwin();
	return cmd;
}
