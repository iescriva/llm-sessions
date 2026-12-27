// SPDX-License-Identifier: GPL-3.0-or-later
#include "llm-sessions.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <wctype.h>

void *xmalloc(size_t n)
{
	void *p = malloc(n ? n : 1);
	if (!p) { perror("malloc"); exit(1); }
	return p;
}

void *xrealloc(void *p, size_t n)
{
	p = realloc(p, n ? n : 1);
	if (!p) { perror("realloc"); exit(1); }
	return p;
}

char *xstrdup(const char *s)
{
	return s ? strcpy(xmalloc(strlen(s) + 1), s) : NULL;
}

char *xasprintf(const char *f, ...)
{
	va_list ap;
	char *s;
	va_start(ap, f);
	if (vasprintf(&s, f, ap) < 0) { perror("vasprintf"); exit(1); }
	va_end(ap);
	return s;
}

/* URI to open a SQLite file with options; "#" and "?" in the path would cut it, and "%" is an escape */
char *db_uri(const char *path, const char *options)
{
	char *o = xmalloc(strlen(path) * 3 + strlen(options) + 9), *p = o + sprintf(o, *path == '/' ? "file://" : "file:");  /* "file:" and a path starting with "//" would be a server */
	for (; *path; path++) p += sprintf(p, strchr("%#?", *path) ? "%%%02X" : "%c", *path);
	sprintf(p, "?%s", options);
	return o;
}

char *path_join(const char *a, const char *b) { return xasprintf("%s/%s", a, b); }

const char *home(void)
{
	const char *h = getenv("HOME");
	return h && *h ? h : "/";
}

/* $var if set, else ~/rel_home */
char *env_path(const char *var, const char *rel_home)
{
	const char *v = var ? getenv(var) : NULL;
	return v && *v ? xstrdup(v) : *rel_home ? path_join(home(), rel_home) : xstrdup(home());
}

int is_dir(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }
int is_file(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISREG(st.st_mode); }

int in_path(const char *prog)
{
	const char *path = getenv("PATH");
	if (!path) return 0;
	char *copy = xstrdup(path), *save = NULL;
	int found = 0;
	for (char *d = strtok_r(copy, ":", &save); d && !found; d = strtok_r(NULL, ":", &save)) {
		char *f = path_join(*d ? d : ".", prog);
		found = is_file(f) && access(f, X_OK) == 0;
		free(f);
	}
	free(copy);
	return found;
}

/* NULL for NULL or "", so empty strings count as missing */
const char *nz(const char *s) { return s && *s ? s : NULL; }

void set_str(char **dst, const char *src)
{
	char *n = xstrdup(src);
	free(*dst);
	*dst = n;
}

const char *json_str(json_t *o, const char *key)
{
	json_t *v = json_is_object(o) ? json_object_get(o, key) : NULL;
	return json_is_string(v) ? json_string_value(v) : NULL;
}

/* message content: a string, or a list of blocks whose first text block wins (no "type" counts as text) */
const char *text_of(json_t *c)
{
	if (json_is_string(c)) return json_string_value(c);
	if (!json_is_array(c)) return NULL;
	size_t i;
	json_t *b;
	json_array_foreach(c, i, b) {
		if (!json_is_object(b) || !json_object_get(b, "text")) continue;
		const char *t = json_str(b, "type");
		if (!json_object_get(b, "type") || (t && !strcmp(t, "text"))) return json_str(b, "text");
	}
	return NULL;
}

static int rm_cb(const char *p, const struct stat *sb, int flag, struct FTW *f)
{
	(void)sb; (void)flag; (void)f;
	return remove(p);
}

/* no "." or ".." in it, nor "/" at the end: it could be more than what was meant */
int plain_path(const char *p)
{
	for (const char *c = p; c; c = strchr(c, '/')) {
		if (*c == '/') c++;
		size_t l = strcspn(c, "/");
		if (!*c || (l == 1 && *c == '.') || (l == 2 && !strncmp(c, "..", 2))) return 0;
	}
	return 1;
}

/* remove a file or a whole tree; a missing path is fine */
int rm_rf(const char *p)
{
	struct stat st;
	if (!plain_path(p)) { errno = EINVAL; return -1; }
	if (lstat(p, &st) != 0) return errno == ENOENT ? 0 : -1;
	if (S_ISDIR(st.st_mode)) return nftw(p, rm_cb, 16, FTW_DEPTH | FTW_PHYS);
	return unlink(p);
}

/* mkdir, fine if it is already there; errno is that of mkdir */
static int make_dir(const char *p)
{
	if (!mkdir(p, 0777)) return 0;
	int e = errno;
	if (is_dir(p)) return 0;
	errno = e;
	return -1;
}

/* mkdir -p; stops at the first that fails, for errno to tell why */
int mkdirs(const char *path)
{
	char *p = xstrdup(path);
	int r = 0;
	for (char *c = p + 1; !r && *p && *c; c++)
		if (*c == '/') { *c = 0; r = make_dir(p); *c = '/'; }
	if (!r) r = make_dir(p);
	int e = errno;
	free(p);
	errno = e;
	return r;
}

/* Run argv with stdin from /dev/null; what it prints, to be closed, and in *rc how it ended. NULL if it could not start.
   To a file: a pipe would stay open for as long as anything left in the background. */
FILE *capture(char *const argv[], const char *cwd, const char *envset, int with_errors, int *rc)
{
	FILE *out = tmpfile();
	pid_t pid = out ? fork() : -1;
	if (pid < 0) {
		int e = errno;
		if (out) fclose(out);
		errno = e;
		return NULL;
	}
	if (pid == 0) {
		int dn = open("/dev/null", O_RDWR), fd = fileno(out);
		dup2(dn, 0); dup2(fd, 1); dup2(with_errors ? fd : dn, 2);
		close(dn); close(fd);
		if (cwd && chdir(cwd)) { dprintf(2, "%s: %s\n", cwd, strerror(errno)); _exit(126); }
		if (envset) putenv((char *)envset);
		execvp(argv[0], argv);
		dprintf(2, "%s: %s\n", argv[0], strerror(errno));
		_exit(127);
	}
	int st;
	while (waitpid(pid, &st, 0) < 0 && errno == EINTR) ;
	*rc = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
	rewind(out);
	return out;
}

/* run argv; on failure, err gets the last line it printed */
int run(char *const argv[], const char *cwd, const char *envset, char *err, size_t errlen)
{
	int rc;
	FILE *out = capture(argv, cwd, envset, 1, &rc);
	if (!out) { snprintf(err, errlen, "%s", strerror(errno)); return -1; }
	int fd = fileno(out);
	if (rc) {
		char buf[4096];
		struct stat sb;
		off_t from = !fstat(fd, &sb) && sb.st_size > (off_t)sizeof buf - 1 ? sb.st_size - (off_t)sizeof buf + 1 : 0;
		ssize_t len = pread(fd, buf, sizeof buf - 1, from);
		if (len < 0) len = 0;
		buf[len] = 0;
		while (len && is_space(buf[len - 1])) buf[--len] = 0;
		char *line = strrchr(buf, '\n');
		if (len) snprintf(err, errlen, "%s", line ? line + 1 : buf);
		else snprintf(err, errlen, "%s failed (%d)", argv[0], rc);
	}
	fclose(out);
	return rc;
}

char **argv_new(const char *first, ...)
{
	va_list ap;
	size_t n = 0;
	char **v = xmalloc(sizeof *v * 16);
	va_start(ap, first);
	for (const char *a = first; a && n < 15; a = va_arg(ap, const char *)) v[n++] = xstrdup(a);
	va_end(ap);
	v[n] = NULL;
	return v;
}

/* isspace() takes bytes of UTF-8 letters for spaces on macOS */
int is_space(char c) { return c && strchr(" \t\n\v\f\r", c); }

/* a control character, also in UTF-8 those of U+0080 to U+009F: a terminal would obey it */
static int is_control(const char *s)
{
	unsigned char c = *s, d = c ? s[1] : 0;
	return (c && c < 0x20) || c == 0x7f || (c == 0xc2 && d >= 0x80 && d < 0xa0);
}

/* copy with what is not UTF-8, and if asked the control characters, as U+FFFD */
char *clean(const char *s, int control)
{
	char *o = xmalloc(strlen(s) * 3 + 1), *p = o;
	while (*s) {
		unsigned char c = *s;
		size_t l = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
		json_t *j = strnlen(s, l) == l ? json_stringn(s, l) : NULL;  /* NULL if it is not UTF-8 */
		if (!j) l = 1;
		if (j && !(control && is_control(s))) { memcpy(p, s, l); p += l; }
		else { memcpy(p, "\xef\xbf\xbd", 3); p += 3; }
		json_decref(j);
		s += l;
	}
	*p = 0;
	return o;
}

/* whitespace runs become one space, and control characters are left out */
char *oneline(const char *s)
{
	char *o = xmalloc(strlen(s ? s : "") + 1), *p = o;
	int sp = 0;
	for (; s && *s; s++) {
		if (is_space(*s)) { sp = p != o; continue; }
		if (is_control(s)) { s += (unsigned char)*s == 0xc2; continue; }
		if ((unsigned char)*s == 0xc2 && ((unsigned char)s[1] & 0xc0) != 0x80) continue;  /* cut: it could make one with what comes later */
		if (sp) *p++ = ' ';
		sp = 0;
		*p++ = *s;
	}
	*p = 0;
	return o;
}

void human(long long n, char *buf, size_t len)
{
	const char *u = "BKMG";
	double v = n;
	for (int i = 0; i < 4; i++, v /= 1024)
		if (v < 1024) { snprintf(buf, len, "%.0f%c", v, u[i]); return; }
	snprintf(buf, len, "%.0fT", v);
}

/* "{n} sessions" style templates, shared with the .po files: fmt(tmpl, "n", "3", ..., NULL) */
char *fmt(const char *tmpl, ...)
{
	const char *keys[8], *vals[8];
	size_t nk = 0;
	va_list ap;
	va_start(ap, tmpl);
	for (const char *k; nk < 8 && (k = va_arg(ap, const char *)); nk++) {
		keys[nk] = k;
		vals[nk] = va_arg(ap, const char *);
	}
	va_end(ap);
	size_t cap = strlen(tmpl) + 64, len = 0;
	char *o = xmalloc(cap);
	for (const char *p = tmpl; *p;) {
		const char *add = p;
		size_t alen = 1, skip = 1;
		if (*p == '{') {
			const char *e = strchr(p, '}');
			size_t i = nk;
			if (e)
				for (i = 0; i < nk; i++)
					if (strlen(keys[i]) == (size_t)(e - p - 1) && !strncmp(p + 1, keys[i], e - p - 1)) break;
			if (i < nk) {
				add = vals[i] ? vals[i] : "";
				alen = strlen(add);
				skip = e - p + 1;
			}
		}
		if (len + alen + 1 > cap) o = xrealloc(o, cap = (len + alen + 1) * 2);
		memcpy(o + len, add, alen);
		len += alen;
		p += skip;
	}
	o[len] = 0;
	return o;
}

/* UTF-8 to wide; invalid bytes become U+FFFD */
wchar_t *to_wide(const char *s)
{
	size_t n = strlen(s ? s : ""), i = 0;
	wchar_t *w = xmalloc(sizeof *w * (n + 1));
	mbstate_t st = {0};
	while (s && *s) {
		size_t r = mbrtowc(&w[i], s, n, &st);
		if (r == (size_t)-1 || r == (size_t)-2) { w[i] = 0xFFFD; r = 1; memset(&st, 0, sizeof st); }
		else if (r == 0) break;
		i++; s += r; n -= r;
	}
	w[i] = 0;
	return w;
}

/* curses shows a control character as two cells, "^[", and a line break would lose the rest of the line */
static wchar_t shown(wchar_t c) { return iswcntrl(c) ? 0xFFFD : c; }

static int wcell(wchar_t c) { int w = wcwidth(c); return w > 0 ? w : 0; }

int cells(const char *s)
{
	wchar_t *w = to_wide(s);
	int n = 0;
	for (wchar_t *p = w; *p; p++) n += wcell(shown(*p));
	free(w);
	return n;
}

/* cut or pad to exactly width screen cells */
wchar_t *fit(const char *s, int width)
{
	wchar_t *w = to_wide(s);
	size_t len = wcslen(w);
	wchar_t *o = xmalloc(sizeof *o * (len + (width > 0 ? width : 0) + 1));
	int n = 0;
	size_t j = 0;
	for (size_t i = 0; i < len; i++) {
		wchar_t k = shown(w[i]);
		int c = wcell(k);
		if (n + c > width) break;
		o[j++] = k;
		n += c;
	}
	while (n++ < width) o[j++] = L' ';
	o[j] = 0;
	free(w);
	return o;
}

/* lines of at most width cells, cut at newlines and at spaces when there are; NULL-terminated */
char **wrap(const char *s, int width)
{
	wchar_t *w = to_wide(s), *p = w;
	char **v = NULL;
	size_t n = 0;
	do {
		wchar_t *e = p, *sp = NULL;
		for (int c = 0; *e && *e != L'\n' && c + wcell(*e) <= width; c += wcell(*e++)) if (*e == L' ') sp = e;
		if (*e == L' ') sp = e;
		wchar_t *cut = *e && *e != L'\n' && sp && sp > p ? sp : e;
		if (cut == p && *p && *p != L'\n') cut++;
		v = xrealloc(v, sizeof *v * (n + 2));
		size_t len = cut - p;
		wchar_t *line = xmalloc(sizeof *line * (len + 1));
		wmemcpy(line, p, len);
		line[len] = 0;
		v[n++] = xasprintf("%ls", line);
		free(line);
		for (p = cut; *p == L' ';) p++;
		if (*p == L'\n') p++;
	} while (*p);
	v[n] = NULL;
	free(w);
	return v;
}

/* written aside and renamed, so the file is never left half done; keeps its mode. 0, or -1 with errno */
int json_save(json_t *o, const char *path, size_t flags)
{
	char *tmp = xasprintf("%s.XXXXXX", path);
	struct stat st;
	int fd = mkstemp(tmp), rc = fd < 0 ? -1 : 0, e;
	if (!rc && !stat(path, &st)) rc = fchmod(fd, st.st_mode & 07777);
	if (!rc) rc = json_dumpfd(o, fd, flags);
	if (!rc && fsync(fd) && errno != EINVAL) rc = -1;  /* or a power cut could leave it empty */
	e = errno;
	if (fd >= 0 && close(fd) && !rc) { rc = -1; e = errno; }
	if (!rc && (rc = rename(tmp, path))) e = errno;
	if (rc && fd >= 0) unlink(tmp);
	free(tmp);
	errno = e;
	return rc;
}

int contains_ci(const char *hay, const char *needle)
{
	wchar_t *h = to_wide(hay), *n = to_wide(needle);
	for (wchar_t *p = h; *p; p++) *p = towlower(*p);
	for (wchar_t *p = n; *p; p++) *p = towlower(*p);
	int r = wcsstr(h, n) != NULL;
	free(h); free(n);
	return r;
}

session *session_new(const tool *t, const char *id, const char *path, const char *cwd, double mtime, long long size)
{
	session *s = calloc(1, sizeof *s);
	if (!s) { perror("calloc"); exit(1); }
	s->tool = t;
	s->id = xstrdup(id);
	s->path = xstrdup(path);
	s->cwd = xstrdup(cwd);
	s->mtime = mtime;
	s->size = size;
	return s;
}

void session_named(session *s)
{
	s->name = nz(s->title) ? s->title : nz(s->first) ? s->first : nz(s->last) ? s->last
		: s->msgs ? _("(untitled)") : _("(empty)");
}

void session_free(session *s)
{
	if (!s) return;
	free(s->id); free(s->path); free(s->cwd); free(s->title); free(s->first); free(s->last); free(s->proj); free(s->orig);
	free(s);
}

/* ids come from files and end up in paths to delete and in command lines: no "/", nor "." or "-" at the start */
static int safe_id(const char *id)
{
	return nz(id) && *id != '.' && *id != '-' && !id[strspn(id, "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._-")];
}

/* the only way to delete one: its id is checked again here */
int session_delete(const session *s, char *err, size_t errlen)
{
	const older *o;
	char *m;
	if (!safe_id(s->id)) m = xstrdup(strerror(EINVAL));
	else if (tool_older(s->tool, 1, &o)) m = fmt(_("Can't tell the version of {tool}"), "tool", s->tool->title, NULL);
	else if (o && o->no_delete) m = fmt(_("Deleting needs {tool} {v} or later"), "tool", s->tool->title, "v", o->before, NULL);
	else return (o && o->delete ? o->delete : s->tool->delete)(s, err, errlen);
	snprintf(err, errlen, "%s", m);
	free(m);
	return -1;
}

/* a session with an odd id is left out */
void sessions_push(sessions *ss, session *s)
{
	if (!safe_id(s->id)) { session_free(s); return; }
	if (ss->n == ss->cap) {
		ss->cap = ss->cap ? ss->cap * 2 : 64;
		ss->v = xrealloc(ss->v, sizeof *ss->v * ss->cap);
	}
	ss->v[ss->n++] = s;
}

void sessions_clear(sessions *ss)
{
	for (size_t i = 0; i < ss->n; i++) session_free(ss->v[i]);
	free(ss->v);
	ss->v = NULL;
	ss->n = ss->cap = 0;
}

char *args_too_long(void)
{
	char n[16];
	snprintf(n, sizeof n, "%d", ARGS_MAX - 1);
	return fmt(_("Arguments too long: at most {n} bytes"), "n", n, NULL);
}

/* argv as one shell-like line: words with spaces or quotes go in single quotes */
char *quote_args(char **argv, int argc)
{
	size_t cap = 1;
	for (int i = 0; i < argc; i++) cap += strlen(argv[i]) * 4 + 3;
	char *o = xmalloc(cap), *p = o;
	for (int i = 0; i < argc; i++) {
		const char *a = argv[i];
		int q = !*a || strpbrk(a, " \t\r\n'\"\\$`|&;<>()[]{}*?!#~^");
		if (i) *p++ = ' ';
		if (q) *p++ = '\'';
		for (; *a; a++) {
			if (q && *a == '\'') { memcpy(p, "'\\''", 4); p += 4; }
			else *p++ = *a;
		}
		if (q) *p++ = '\'';
	}
	*p = 0;
	return o;
}

/* split like the shell does for words: spaces separate, '…' and "…" group, \ escapes (within "…", only $ ` " and \) */
char **split_args(const char *s)
{
	size_t n = 0, cap = 8;
	char **v = xmalloc(sizeof *v * cap);
	char *w = xmalloc(strlen(s) + 1);
	while (*s) {
		while (*s == ' ' || *s == '\t') s++;
		if (!*s) break;
		size_t l = 0;
		char q = 0;
		for (; *s && (q || (*s != ' ' && *s != '\t')); s++) {
			if (q == '\'') { if (*s == '\'') q = 0; else w[l++] = *s; }
			else if (*s == '\\' && s[1] && (!q || strchr("$`\"\\", s[1]))) w[l++] = *++s;
			else if (q == '"') { if (*s == '"') q = 0; else w[l++] = *s; }
			else if (*s == '\'' || *s == '"') q = *s;
			else w[l++] = *s;
		}
		w[l] = 0;
		if (n + 2 > cap) v = xrealloc(v, sizeof *v * (cap *= 2));
		v[n++] = xstrdup(w);
	}
	free(w);
	v[n] = NULL;
	return v;
}
