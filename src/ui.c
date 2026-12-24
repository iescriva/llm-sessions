// SPDX-License-Identifier: GPL-3.0-or-later
/* The foldable directory list: directories with their sessions, newest first. */
#include "llm-sessions.h"

#include <curses.h>
#include <errno.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define ACTIVE_SECS 120  /* modified this recently = probably open in another terminal */
#define KEY_ESC 27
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
static int sort_az;              /* directories by name instead of by latest activity */
static char query[1024];
static size_t pos, top;
static char msg[512];
static char *args;   /* passed to the tool when resuming; edited with a */
static size_t args_len;
static const char *start_dir;
static struct { char *id; time_t t; } *launched;  /* sessions opened in a window from here */
static size_t nlaunched;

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
	for (size_t i = 0; i < ntools; i++)
		if (!tool_filter || !strcmp(tool_filter, tools[i]->name)) tools[i]->scan(&all);
	if (all.n) qsort(all.v, all.n, sizeof *all.v, by_mtime);
	for (size_t i = 0; i < all.n; i++) {
		session *s = all.v[i];
		size_t g;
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

static void when(double t, char *buf, size_t len)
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

static void draw(void)
{
	erase();
	int body = LINES - 3;
	if (body < 1) body = 1;
	if (pos < top) top = pos;
	else if (pos >= top + body) top = pos - body + 1;

	char *a = ncount("{n} session", "{n} sessions", all.n), *b = ncount("{n} directory", "{n} directories", ngroups);
	char *head = xasprintf(" llm-sessions · %s · %s", a, b);
	free(a); free(b);
	if (tool_filter) { char *t = fmt(_("tool: {t}"), "t", tool_filter, NULL), *h = xasprintf("%s · %s", head, t); free(t); free(head); head = h; }
	{ char *h = xasprintf("%s · %s", head, sort_az ? _("order: A–Z") : _("order: activity")); free(head); head = h; }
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
			char *left = xasprintf("%s %s", query[0] || is_open(g->cwd) ? "▾" : "▸", g->cwd);
			int sp = COLS - 1 - cells(left) - cells(right);
			char *line = xasprintf("%s%*s%s", left, sp > 2 ? sp : 2, "", right);
			put(i + 1, 0, line, A_BOLD | rev, 1);
			free(n); free(right); free(left); free(line);
			continue;
		}
		session *s = r->s;
		int active = now - s->mtime < ACTIVE_SECS;
		char size[16], *nm = oneline(s->name), *msgs = pad_right(_("msgs"), 4);
		char *tag = ntools > 1 ? xasprintf("[%s] ", s->tool->name) : xstrdup("");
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
	put(LINES - 1, 0, msg[0] ? msg : _(" ↑↓ move · →/Enter open · ← close · Enter on session resume · n/N new · d delete · / filter · t tool · s sort · a args · r reload · q quit"),
	    A_REVERSE, 0);
	msg[0] = 0;
	refresh();
}

static wint_t prompt(const char *text)
{
	put(LINES - 1, 0, text, A_BOLD, 4);
	refresh();
	wint_t c;
	return get_wch(&c) == ERR ? 0 : c;
}

/* one-line editor on the bottom row, starting from what out holds; Enter returns 1, Esc 0 (out untouched) */
static int read_line(const char *label, char *out, size_t outlen)
{
	wchar_t buf[1024];
	size_t n = mbstowcs(buf, out, 1023);
	if (n == (size_t)-1) n = 0;
	buf[n] = 0;
	int ok = 0;
	curs_set(1);
	for (;;) {
		char line[4500];
		int l = snprintf(line, sizeof line, "%s", label);
		/* a line wider than the screen shows its end */
		for (wchar_t *from = buf;; from++) {
			memset(line + l, 0, sizeof line - l);
			wcstombs(line + l, from, sizeof line - l - 1);
			if (!*from || cells(line) < COLS - 1) break;
		}
		put(LINES - 1, 0, line, 0, 0);
		move(LINES - 1, cells(line) < COLS - 1 ? cells(line) : COLS - 1);
		refresh();
		wint_t c;
		int r = get_wch(&c);
		if (r == ERR) continue;
		if ((r == OK && (c == L'\n' || c == L'\r')) || (r == KEY_CODE_YES && c == KEY_ENTER)) { ok = 1; break; }
		if (r == OK && c == KEY_ESC) break;
		if ((r == KEY_CODE_YES && c == KEY_BACKSPACE) || (r == OK && (c == 127 || c == 8))) { if (n) buf[--n] = 0; continue; }
		if (r == OK && c == 21) { n = 0; buf[0] = 0; continue; }  /* Ctrl-U clears */
		if (r == OK && c >= 32 && n < 1023) { buf[n++] = c; buf[n] = 0; }
	}
	curs_set(0);
	if (!ok) return 0;
	char tmp[1024];
	if (wcstombs(tmp, buf, sizeof tmp - 1) == (size_t)-1) tmp[0] = 0;
	tmp[sizeof tmp - 1] = 0;
	char *a = tmp, *z = tmp + strlen(tmp);
	while (*a == ' ') a++;
	while (z > a && z[-1] == ' ') *--z = 0;
	snprintf(out, outlen, "%s", a);
	return 1;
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

static int confirm(const char *q)
{
	wint_t c = prompt(q);
	char *y = xasprintf("yY%s", _("yY"));
	wchar_t *yes = to_wide(y);
	int ok = c && wcschr(yes, c);
	free(y); free(yes);
	return ok;
}

static void ask_delete(void)
{
	if (pos >= nrows) return;
	row *r = &rows[pos];
	double now = time(NULL);
	session **ss;
	size_t n = 0;
	char *what;
	if (r->dir) {
		group *g = &groups[r->g];
		ss = xmalloc(sizeof *ss * g->n);
		size_t act = 0;
		for (size_t i = 0; i < g->n; i++)
			if (matches(g->v[i])) { ss[n++] = g->v[i]; act += now - g->v[i]->mtime < ACTIVE_SECS; }
		char nb[32], *warn = act ? ncount(", {n} ACTIVE", ", {n} ACTIVE", act) : xstrdup("");
		snprintf(nb, sizeof nb, "%zu", n);
		what = fmt(query[0] ? ngettext("the {n} filtered session of {d}{w}", "the {n} filtered sessions of {d}{w}", n)
				     : ngettext("the {n} session of {d}{w}", "the {n} sessions of {d}{w}", n),
			   "n", nb, "d", g->cwd, "w", warn, NULL);
		free(warn);
	} else {
		ss = xmalloc(sizeof *ss);
		ss[n++] = r->s;
		char *nm = oneline(r->s->name);
		wchar_t *w = to_wide(nm);
		if (wcslen(w) > 50) w[50] = 0;
		what = xasprintf("«%ls»%s", w, now - r->s->mtime < ACTIVE_SECS ? _(" (ACTIVE <2 min ago)") : "");
		free(nm); free(w);
	}
	/* TRANSLATORS: keep {what}; the letters in brackets must match "yY" below */
	char *q = fmt(_(" Delete {what} and its data? [y/N]"), "what", what, NULL);
	int ok = confirm(q);
	free(q); free(what);
	if (!ok) { free(ss); return; }
	size_t done = 0;
	for (size_t i = 0; i < n; i++) {
		char err[256] = "";
		if (ss[i]->tool->delete(ss[i], err, sizeof err) == 0) { done++; continue; }
		char *m = fmt(_(" Error in {id}: {e}"), "id", ss[i]->id, "e", err, NULL);
		snprintf(msg, sizeof msg, "%s", m);
		free(m);
	}
	free(ss);
	if (!msg[0]) { char *m = ncount(" Deleted {n}", " Deleted {n}", done); snprintf(msg, sizeof msg, "%s", m); free(m); }
	reload();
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
	while ((open = s->tool->find_open ? s->tool->find_open(s, &c) : -1) == 1) {
		/* TRANSLATORS: the letters in brackets must match "yY" below */
		if (!confirm(c.busy ? _(" It is WORKING and would be cut off. Close it and bring it here? [y/N]")
				    /* TRANSLATORS: the letters in brackets must match "yY" below */
				    : _(" This session is already open. Close it and bring it here? [y/N]"))) return 0;
		put(LINES - 1, 0, _(" Closing the other one…"), A_BOLD, 4);
		refresh();
		if (client_close(&c)) { say(_("It did not close, so nothing was opened"), NULL, NULL); return 0; }
		closed = 1;
	}
	time_t now = time(NULL), last = launched_at(s);
	if (closed || (open == 0 && now - last >= STARTUP_SECS)) return 1;
	if (open < 0 && !last && now - s->mtime >= ACTIVE_SECS) return 1;
	/* TRANSLATORS: the letters in brackets must match "yY" below */
	return confirm(_(" This session seems to be open already. Open it again? [y/N]"));
}

/* open s, or a new session if NULL, in its own window; without one, returns the command to run here */
static char **launch(const tool *t, const session *s, const char *cwd)
{
	if (!is_dir(cwd)) { say(_("The session's directory no longer exists: {d}"), cwd, NULL); return NULL; }
	if (s && !may_open(s)) return NULL;
	char err[256] = "", **cmd = launch_cmd(t, s, args);
	int r = launch_window(t->name, cmd, cwd, err, sizeof err);
	if (!r) return cmd;
	argv_free(cmd);
	if (r < 0) say(_("Could not open a window: {e}"), NULL, err);
	else {
		say(_("Opened in a new window: {d}"), cwd, NULL);
		if (s) set_launched(s);
	}
	return NULL;
}

/* the tool for a new session: the filtered one, the only one, the one of the session under the cursor, or ask */
static const tool *pick_tool(void)
{
	for (size_t i = 0; i < ntools; i++)
		if (ntools == 1 || (tool_filter && !strcmp(tools[i]->name, tool_filter))) return tools[i];
	if (pos < nrows && !rows[pos].dir) return rows[pos].s->tool;
	char *q = xasprintf(" %s", _("New session with:"));
	for (size_t i = 0; i < ntools; i++) {
		char *more = xasprintf("%s%s %zu %s", q, i ? " ·" : "", i + 1, tools[i]->name);
		free(q);
		q = more;
	}
	wint_t c = prompt(q);
	free(q);
	return c >= '1' && c < '1' + ntools ? tools[c - '1'] : NULL;
}

/* asks for a directory, creating it if needed; NULL if cancelled */
static char *ask_dir(void)
{
	char in[4096];
	snprintf(in, sizeof in, "%s", start_dir);
	if (!read_line(_("Directory: "), in, sizeof in) || !in[0]) return NULL;
	char *d = in[0] == '~' && (!in[1] || in[1] == '/') ? xasprintf("%s%s", home(), in + 1)
		: in[0] == '/' ? xstrdup(in) : path_join(start_dir, in);
	for (size_t l = strlen(d); l > 1 && d[l - 1] == '/'; ) d[--l] = 0;
	if (is_dir(d)) return d;
	/* TRANSLATORS: the letters in brackets must match "yY" below */
	char *q = fmt(_(" {d} does not exist. Create it? [y/N]"), "d", d, NULL);
	int ok = confirm(q);
	free(q);
	if (ok && !mkdirs(d)) return d;
	if (ok) say("{d}: {e}", d, strerror(errno));
	free(d);
	return NULL;
}

/* n: in the directory under the cursor; N, or an empty list: in one to be typed */
static char **new_session(int ask, char **cwd)
{
	char *d = ask || pos >= nrows ? ask_dir() : xstrdup(groups[rows[pos].g].cwd);
	const tool *t = d ? pick_tool() : NULL;
	char **cmd = t ? launch(t, NULL, d) : NULL;
	if (cmd) *cwd = d;
	else free(d);
	return cmd;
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
	build((rowkey){ 1, first ? xstrdup(first) : NULL });

	if (!getenv("ESCDELAY")) setenv("ESCDELAY", "25", 1);
#ifdef STATIC_BUILD
	/* the static build carries Alpine's terminfo path; look where other distributions keep it too */
	if (!getenv("TERMINFO_DIRS")) setenv("TERMINFO_DIRS", "/etc/terminfo:/lib/terminfo:/usr/share/terminfo:/usr/lib/terminfo", 1);
#endif
	initscr();
	cbreak(); noecho(); keypad(stdscr, TRUE); curs_set(0);
	if (has_colors()) {
		start_color();
		use_default_colors();
		init_pair(1, COLOR_CYAN, -1); init_pair(2, COLOR_YELLOW, -1);
		init_pair(3, COLOR_GREEN, -1); init_pair(4, COLOR_RED, -1);
	}
	char **cmd = NULL;
	while (!cmd) {
		draw();
		wint_t k;
		int r = get_wch(&k);
		if (r == ERR) continue;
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
		else if (!fn && k == 't' && ntools > 1) {  /* cycle: all → each tool → all */
			size_t i = 0;
			if (tool_filter) while (i < ntools && strcmp(tools[i]->name, tool_filter)) i++;
			tool_filter = !tool_filter ? tools[0]->name : i + 1 < ntools ? tools[i + 1]->name : NULL;
			reload();
		}
		else if (!fn && (k == 'n' || k == 'N')) cmd = new_session(k == 'N', cwd);
		else if (!cur) ;
		else if (((fn && k == KEY_RIGHT) || (!fn && (k == 'l' || k == ' '))) && cur->dir) toggle(cur->g, !fn && k == ' ' ? -1 : 1);
		else if ((fn && k == KEY_ENTER) || (!fn && (k == '\n' || k == '\r'))) {
			if (cur->dir) toggle(cur->g, -1);
			else if ((cmd = launch(cur->s->tool, cur->s, cur->s->cwd))) *cwd = xstrdup(cur->s->cwd);
		}
		else if ((fn && k == KEY_LEFT) || (!fn && k == 'h')) {
			if (cur->dir) toggle(cur->g, 0);
			else while (pos && !rows[pos].dir) pos--;
		}
		else if (!fn && k == 'd') ask_delete();
	}
	endwin();
	return cmd;
}
