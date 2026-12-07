/* Switch, list or inspect KDE Plasma themes and cached runtime assets. */
#define _DARWIN_C_SOURCE

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/clonefile.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "asset-path.h"
#include "panel/process.h"
#include "theme-switch.h"
#include "util.h"
#include "theme.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))
#define CACHE_TAG "v6.8.4-16b"

extern char **environ;

struct str_buf {
	char *data;
	size_t len, cap;
};

struct ini_kv {
	char *group, *key, *val;
};

struct ini_doc {
	struct ini_kv *kvs;
	size_t n;
};

enum jtype {
	J_NULL,
	J_BOOL,
	J_NUM,
	J_STR,
	J_ARR,
	J_OBJ
};

struct jval {
	enum jtype type;
	int bval;
	double nval;
	char *sval;
	struct jval **elems;
	char **keys;
	size_t n;
};

struct kde_source {
	const char *name, *ver, *url;
};

enum pkg_kind {
	PKG_TAR,
	PKG_ZIP,
	PKG_COLORS
};

enum {
	W_LNF,
	W_PLASMA,
	W_COLOR,
	W_AURORAE,
	W_ICON
};

struct pkg_walk {
	const char *kde_dir, *ext_root, *fallback;
	char *slots[5];
};

enum kde_kind {
	K_PLASMA,
	K_LNF,
	K_COLOR,
	K_ICON,
	K_AURORAE
};

struct kde_item_kind {
	const char *subs[2];
	const char *skip;
	int allow_abs, dirs_only, icon_oxy;
	int (*pred)(const char *path);
};

struct theme_ctx {
	char *root, *self_bin, *data_dir, *kde_dir, *assets_dir, *cache_root;
	char *state_file, *settings_dir, *panel_json, *menubar_json;
	char *dock_state;
	struct vec search_dirs;
	const char *decoration;
	int has_accent;
	char accent_hex[8];
	int accent_rgb[3];
	int verbose, no_reload, rebuild;
};

struct theme_spec {
	char *name, *look_and_feel, *plasma_theme, *color_scheme, *icon_theme;
	char *plasma_dir, *color_file, *dark_color_file, *plasma_colors;
	char *icon_dir, *decoration;
	int scheme_only;
};

static const struct kde_source kde_tarballs[] = {
	{ "oxygen", "v6.8.4",
	  "https://invent.kde.org/plasma/oxygen/-/archive/v6.8.4/"
	  "oxygen-v6.8.4.tar.gz" },
	{ "oxygen-icons", "v6.32.0",
	  "https://invent.kde.org/frameworks/oxygen-icons/-/archive/v6.32.0/"
	  "oxygen-icons-v6.32.0.tar.gz" },
	{ "libplasma", "v6.8.4",
	  "https://invent.kde.org/plasma/libplasma/-/archive/v6.8.4/"
	  "libplasma-v6.8.4.tar.gz" },
	{ "breeze", "v6.8.4",
	  "https://invent.kde.org/plasma/breeze/-/archive/v6.8.4/"
	  "breeze-v6.8.4.tar.gz" },
	{ "breeze-icons", "v6.32.0",
	  "https://invent.kde.org/frameworks/breeze-icons/-/archive/v6.32.0/"
	  "breeze-icons-v6.32.0.tar.gz" },
};

static const struct {
	const char *ext;
	enum pkg_kind kind;
} pkg_exts[] = {
	{ ".tar.gz", PKG_TAR },    { ".tar.xz", PKG_TAR },
	{ ".tar.bz2", PKG_TAR },   { ".tar.zst", PKG_TAR },
	{ ".tgz", PKG_TAR },       { ".txz", PKG_TAR },
	{ ".tbz2", PKG_TAR },      { ".tzst", PKG_TAR },
	{ ".tar", PKG_TAR },       { ".zip", PKG_ZIP },
	{ ".colors", PKG_COLORS },
};

static const char esc_k[] = "\"\\bfnrt/";
static const char esc_v[] = "\"\\\b\f\n\r\t/";
static const char *const cfg_ckeys[4] = { "background", "text", "selection",
                                          "selectionText" };

static int
errf(const char *fmt, ...)
{
	va_list ap;

	fputs("mak4 -t: ", stderr);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	return 1;
}

static void
sb_add(struct str_buf *b, const char *s, size_t n)
{
	if (b->len + n + 1 > b->cap) {
		size_t cap = b->cap ? b->cap : 256;

		while (cap < b->len + n + 1)
			cap *= 2;
		b->data = erealloc(b->data, cap);
		b->cap = cap;
	}
	if (n > 0)
		memcpy(b->data + b->len, s, n);
	b->data[b->len += n] = '\0';
}

static void
sb_adds(struct str_buf *b, const char *s)
{
	sb_add(b, s, strlen(s));
}

static void
sb_addc(struct str_buf *b, char c)
{
	sb_add(b, &c, 1);
}

static int
nonempty(const char *s)
{
	return s && *s;
}

static int
pfmt(char *buf, size_t cap, const char *fmt, ...)
{
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(buf, cap, fmt, ap);
	va_end(ap);
	return n >= 0 && (size_t)n < cap;
}

static int
stat_is(const char *p, int want_dir)
{
	struct stat st;

	return nonempty(p) && stat(p, &st) == 0 &&
	       (want_dir ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode));
}

static int
is_file(const char *p)
{
	return stat_is(p, 0);
}

static int
has_child(const char *dir, const char *rel, int want_dir)
{
	char buf[PATH_MAX];

	return nonempty(dir) && nonempty(rel) &&
	       pfmt(buf, sizeof(buf), "%s/%s", dir, rel) &&
	       stat_is(buf, want_dir);
}

static int
has_suffix(const char *s, const char *sfx, int ci)
{
	size_t slen, flen;

	if (!s || !sfx)
		return 0;
	slen = strlen(s);
	flen = strlen(sfx);
	if (slen < flen)
		return 0;
	return ci ? !strcasecmp(s + slen - flen, sfx) :
	            !strcmp(s + slen - flen, sfx);
}

static int
norm_match(const char *a, const char *b, int prefix)
{
	for (;;) {
		while (*a == '-' || *a == '_' || *a == ' ')
			a++;
		while (*b == '-' || *b == '_' || *b == ' ')
			b++;
		if (!*b)
			return prefix || !*a;
		if (!*a ||
		    tolower((unsigned char)*a) != tolower((unsigned char)*b))
			return 0;
		a++;
		b++;
	}
}

static int
norm_eq(const char *a, const char *b)
{
	return nonempty(a) && nonempty(b) && norm_match(a, b, 0);
}

static int
norm_contains(const char *hay, const char *needle)
{
	if (!nonempty(hay) || !nonempty(needle))
		return 0;
	for (; *hay; hay++)
		if (*hay != '-' && *hay != '_' && *hay != ' ' &&
		    norm_match(hay, needle, 1))
			return 1;
	return 0;
}

static char *
strip_colors_ext(const char *name)
{
	size_t len = strlen(name);

	if (has_suffix(name, ".colors", 1) && len > 7)
		return pathf("%.*s", (int)(len - 7), name);
	return copy_string(name);
}

static char *
url_encode(const char *s)
{
	struct str_buf b = { 0 };
	const unsigned char *p = (const unsigned char *)s;
	char esc[4];

	sb_adds(&b, "");
	for (; p && *p; p++) {
		if (isalnum(*p) || strchr("-_.~", *p)) {
			sb_addc(&b, (char)*p);
		} else {
			snprintf(esc, sizeof(esc), "%%%02X", *p);
			sb_adds(&b, esc);
		}
	}
	return b.data;
}

static void
strip_slashes(char *s)
{
	size_t n = strlen(s);

	while (n > 1 && s[n - 1] == '/')
		s[--n] = '\0';
}

static char *
path_parent(const char *p)
{
	char *copy = copy_string(p), *slash;

	strip_slashes(copy);
	if (!(slash = strrchr(copy, '/'))) {
		free(copy);
		return copy_string(".");
	}
	slash[slash == copy ? 1 : 0] = '\0';
	return copy;
}

static const char *
path_base(const char *p)
{
	const char *s = strrchr(p, '/');

	return s && s[1] ? s + 1 : p;
}

static char *
display_path(const char *path)
{
	const char *home = getenv("HOME");
	size_t hlen = nonempty(home) ? strlen(home) : 0;

	if (!path)
		return copy_string("");
	while (hlen > 1 && home[hlen - 1] == '/')
		hlen--;
	if (hlen && !strncmp(path, home, hlen) &&
	    (path[hlen] == '/' || path[hlen] == '\0'))
		return pathf("~%s", path + hlen);
	return copy_string(path);
}

static void
vec_add_unique(struct vec *v, const char *s)
{
	size_t i;

	if (!nonempty(s))
		return;
	for (i = 0; i < v->n; i++)
		if (!strcmp(v->v[i], s))
			return;
	vpush(v, s);
}

static int
list_entries(const char *dir, int dirs_only, struct vec *out)
{
	DIR *d;
	struct dirent *ent;

	memset(out, 0, sizeof(*out));
	if (!(d = opendir(dir)))
		return -1;
	while ((ent = readdir(d))) {
		if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, ".."))
			continue;
		if (dirs_only && !has_child(dir, ent->d_name, 1))
			continue;
		vpush(out, ent->d_name);
	}
	closedir(d);
	if (out->n > 1)
		qsort(out->v, out->n, sizeof(*out->v), mak4_name_cmp);
	return 0;
}

static int
write_atomic(const char *path, const char *text)
{
	char *dir = path_parent(path);
	char tmp[PATH_MAX];
	int rc = 0;

	mkdir_p(dir);
	free(dir);
	if (!pfmt(tmp, sizeof(tmp), "%s.tmp.%d", path, (int)getpid()))
		return -1;
	if (mak4_write_text(tmp, text) < 0 || rename(tmp, path) < 0) {
		unlink(tmp);
		rc = -1;
	}
	return rc;
}

static int
walk_ignore_entry(const char *name)
{
	static const char *const skip[] = {
		".git",      "__MACOSX",       ".DS_Store",
		"autotests", "CMakeLists.txt", "pax_global_header",
	};
	size_t i;

	for (i = 0; i < LEN(skip); i++)
		if (!strcmp(name, skip[i]))
			return 1;
	return 0;
}

static int
copy_file_overwrite(const char *src, const char *dst)
{
	struct stat st;
	char tmp[PATH_MAX];

	if (lstat(src, &st) < 0)
		return -1;
	if (S_ISLNK(st.st_mode)) {
		char target[PATH_MAX];
		ssize_t n = readlink(src, target, sizeof(target) - 1);

		if (n < 0)
			return -1;
		target[n] = '\0';
		unlink(dst);
		return symlink(target, dst);
	}
	if (!pfmt(tmp, sizeof(tmp), "%s.tmp.%d", dst, (int)getpid()))
		return -1;
	unlink(tmp);
	if ((clonefile(src, tmp, 0) != 0 && mak4_copy_file(src, tmp, 0) < 0) ||
	    rename(tmp, dst) < 0) {
		unlink(tmp);
		return -1;
	}
	return 0;
}

static int
copy_tree_overwrite(const char *src, const char *dst)
{
	DIR *d;
	struct dirent *ent;

	if (!stat_is(src, 1))
		return -1;
	mkdir_p(dst);
	if (!(d = opendir(src)))
		return -1;
	while ((ent = readdir(d))) {
		char sp[PATH_MAX], dp[PATH_MAX];
		struct stat st;
		int rc;

		if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..") ||
		    walk_ignore_entry(ent->d_name))
			continue;
		if (!pfmt(sp, sizeof(sp), "%s/%s", src, ent->d_name) ||
		    !pfmt(dp, sizeof(dp), "%s/%s", dst, ent->d_name) ||
		    lstat(sp, &st) < 0)
			rc = -1;
		else
			rc = S_ISDIR(st.st_mode) ?
			             copy_tree_overwrite(sp, dp) :
			             copy_file_overwrite(sp, dp);
		if (rc < 0) {
			closedir(d);
			return -1;
		}
	}
	closedir(d);
	return 0;
}

static int
find_in_path(const char *name)
{
	const char *path = getenv("PATH"), *p, *end;
	char cand[PATH_MAX];
	size_t n;

	for (p = path ? path : "";; p = end + 1) {
		end = strchr(p, ':');
		n = end ? (size_t)(end - p) : strlen(p);
		if (pfmt(cand, sizeof(cand), "%.*s/%s", (int)(n ? n : 1),
		         n ? p : ".", name) &&
		    access(cand, X_OK) == 0)
			return 1;
		if (!end)
			break;
	}
	return 0;
}

static char *
make_stage_dir(const char *prefix)
{
	const char *tmp = getenv("TMPDIR");
	char *tmpl =
		pathf("%s/%s.XXXXXX", nonempty(tmp) ? tmp : "/tmp", prefix);

	strip_slashes(tmpl);
	if (!mkdtemp(tmpl)) {
		free(tmpl);
		return NULL;
	}
	return tmpl;
}

static char **
build_clean_env(const struct theme_ctx *ctx, struct vec *env)
{
	static const char *const drop[] = {
		"MAK4_LOOK_AND_FEEL=", "MAK4_THEME=", "MAK4_COLOR_SCHEME=",
		"MAK4_ICON_THEME=",    "MAK4_ROOT=",  "MAK4_DATA_DIR=",
		"MAK4_VENDOR_DIR=",
	};
	size_t i, j;

	memset(env, 0, sizeof(*env));
	for (i = 0; environ[i]; i++) {
		int skip = 0;

		for (j = 0; j < LEN(drop) && !skip; j++)
			skip = mak4_starts(environ[i], drop[j]);
		if (!skip)
			vpush(env, environ[i]);
	}
	vpushf(env, "MAK4_ROOT=%s", ctx->root);
	vpushf(env, "MAK4_DATA_DIR=%s", ctx->data_dir);
	vpush(env, "MAK4_VENDOR_DIR=");
	return vargv(env);
}

static int
spawn_cmd(char *const argv[], char *const envp[], const char *log_path,
          int verbose, char **capture_out)
{
	posix_spawn_file_actions_t act;
	posix_spawnattr_t attr;
	int pfd[2] = { -1, -1 };
	int act_ok = 0, attr_ok = 0, err, status, rc = 127;
	int quiet = !capture_out && !verbose && log_path;
	pid_t pid = -1;

	if (capture_out) {
		*capture_out = NULL;
		if (pipe(pfd) < 0)
			return 127;
	}
	if ((err = posix_spawn_file_actions_init(&act)))
		goto fail;
	act_ok = 1;
	if ((err = posix_spawn_file_actions_addopen(&act, STDIN_FILENO,
	                                            "/dev/null", O_RDONLY, 0)))
		goto fail;
	if (quiet)
		err = posix_spawn_file_actions_addopen(
			      &act, STDOUT_FILENO, log_path,
			      O_WRONLY | O_CREAT | O_TRUNC, 0644) ||
		      posix_spawn_file_actions_adddup2(&act, STDOUT_FILENO,
		                                       STDERR_FILENO);
	else
		err = (capture_out ? posix_spawn_file_actions_adddup2(
					     &act, pfd[1], STDOUT_FILENO) :
		                     posix_spawn_file_actions_addinherit_np(
					     &act, STDOUT_FILENO)) ||
		      posix_spawn_file_actions_addinherit_np(&act,
		                                             STDERR_FILENO);
	if (err || (err = posix_spawnattr_init(&attr)))
		goto fail;
	attr_ok = 1;
	if ((err = posix_spawnattr_setflags(&attr,
	                                    POSIX_SPAWN_CLOEXEC_DEFAULT)))
		goto fail;
	err = posix_spawnp(&pid, argv[0], &act, &attr, argv,
	                   envp ? envp : environ);
fail:
	if (act_ok)
		posix_spawn_file_actions_destroy(&act);
	if (attr_ok)
		posix_spawnattr_destroy(&attr);
	if (pfd[1] >= 0)
		close(pfd[1]);
	if (err) {
		if (pfd[0] >= 0)
			close(pfd[0]);
		if (quiet)
			fprintf(stderr, "%s: %s\n", argv[0], strerror(err));
		return 127;
	}
	if (capture_out) {
		*capture_out = read_descriptor(pfd[0], 1);
		close(pfd[0]);
	}
	while (waitpid(pid, &status, 0) < 0)
		if (errno != EINTR)
			goto after_wait;
	rc = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
after_wait:
	if (rc != 0 && quiet) {
		char *out = read_text(log_path);

		if (nonempty(out))
			fprintf(stderr, "%s%s", out,
			        out[strlen(out) - 1] == '\n' ? "" : "\n");
		free(out);
	}
	return rc;
}

static int
spawn_cmd_async(char *const argv[], char *const envp[], const char *log_path,
                int verbose, pid_t *pid_out)
{
	posix_spawn_file_actions_t act;
	posix_spawnattr_t attr;
	int act_ok = 0, attr_ok = 0, err, quiet = !verbose && log_path;

	if ((err = posix_spawn_file_actions_init(&act)))
		goto fail;
	act_ok = 1;
	if ((err = posix_spawn_file_actions_addopen(&act, STDIN_FILENO,
	                                            "/dev/null", O_RDONLY, 0)))
		goto fail;
	if (quiet)
		err = posix_spawn_file_actions_addopen(
			      &act, STDOUT_FILENO, log_path,
			      O_WRONLY | O_CREAT | O_TRUNC, 0644) ||
		      posix_spawn_file_actions_adddup2(&act, STDOUT_FILENO,
		                                       STDERR_FILENO);
	else
		err = posix_spawn_file_actions_addinherit_np(&act,
		                                             STDOUT_FILENO) ||
		      posix_spawn_file_actions_addinherit_np(&act,
		                                             STDERR_FILENO);
	if (err || (err = posix_spawnattr_init(&attr)))
		goto fail;
	attr_ok = 1;
	if ((err = posix_spawnattr_setflags(&attr,
	                                    POSIX_SPAWN_CLOEXEC_DEFAULT)))
		goto fail;
	err = posix_spawnp(pid_out, argv[0], &act, &attr, argv,
	                   envp ? envp : environ);
fail:
	if (act_ok)
		posix_spawn_file_actions_destroy(&act);
	if (attr_ok)
		posix_spawnattr_destroy(&attr);
	if (err) {
		if (quiet)
			fprintf(stderr, "%s: %s\n", argv[0], strerror(err));
		return 127;
	}
	return 0;
}

static int
run_cmd_logged(char *const argv[], char *const envp[], const char *log_path,
               int verbose)
{
	return spawn_cmd(argv, envp, log_path, verbose, NULL);
}

static char *
trim_span(char *s)
{
	size_t n;

	while (*s && isspace((unsigned char)*s))
		s++;
	n = strlen(s);
	while (n > 0 && isspace((unsigned char)s[n - 1]))
		s[--n] = '\0';
	return s;
}

static void
ini_free(struct ini_doc *doc)
{
	size_t i;

	for (i = 0; doc && i < doc->n; i++) {
		free(doc->kvs[i].group);
		free(doc->kvs[i].key);
		free(doc->kvs[i].val);
	}
	if (doc)
		free(doc->kvs);
	free(doc);
}

static struct ini_doc *
ini_read(const char *path)
{
	char *text = read_text(path), *p, *nl, *s, *eq;
	char cur[256] = "";
	struct ini_doc *doc;

	if (!text)
		return NULL;
	doc = ecalloc(1, sizeof(*doc));
	for (p = text; *p; p = nl ? nl + 1 : p + strlen(p)) {
		if ((nl = strchr(p, '\n')))
			*nl = '\0';
		s = trim_span(p);
		if (!*s || *s == '#' || *s == ';')
			continue;
		if (s[0] == '[') {
			char *end = strrchr(s, ']');

			if (end && end > s) {
				*end = '\0';
				snprintf(cur, sizeof(cur), "%s", s + 1);
			}
			continue;
		}
		if (!(eq = strchr(s, '=')))
			continue;
		*eq = '\0';
		doc->kvs =
			erealloc(doc->kvs, (doc->n + 1) * sizeof(*doc->kvs));
		doc->kvs[doc->n].group = copy_string(cur);
		doc->kvs[doc->n].key = copy_string(trim_span(s));
		doc->kvs[doc->n].val = copy_string(trim_span(eq + 1));
		doc->n++;
	}
	free(text);
	return doc;
}

static const char *
ini_get(const struct ini_doc *doc, const char *group, const char *key)
{
	size_t i;

	for (i = doc ? doc->n : 0; i > 0; i--) {
		const struct ini_kv *kv = &doc->kvs[i - 1];

		if (!strcmp(kv->group, group) && !strcmp(kv->key, key))
			return nonempty(kv->val) ? kv->val : NULL;
	}
	return NULL;
}

static struct jval *
jnew(enum jtype t)
{
	struct jval *v = ecalloc(1, sizeof(*v));

	v->type = t;
	return v;
}

static void
jfree(struct jval *v)
{
	size_t i;

	if (!v)
		return;
	free(v->sval);
	for (i = 0; i < v->n; i++) {
		if (v->type == J_OBJ)
			free(v->keys[i]);
		jfree(v->elems[i]);
	}
	free(v->keys);
	free(v->elems);
	free(v);
}

static const char *
jskip(const char *p)
{
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
		p++;
	return p;
}

static void
sb_utf8(struct str_buf *b, unsigned cp)
{
	char u[4];
	size_t n = 0;
	int s;

	if (cp < 0x80) {
		u[n++] = (char)cp;
	} else {
		s = cp < 0x800 ? 6 : cp < 0x10000 ? 12 : 18;
		u[n++] = (char)((s == 6  ? 0xc0 :
		                 s == 12 ? 0xe0 :
		                           0xf0) |
		                (cp >> s));
		while ((s -= 6) >= 0)
			u[n++] = (char)(0x80 | ((cp >> s) & 0x3f));
	}
	sb_add(b, u, n);
}

static int
parse_hex4(const char *p, unsigned *out)
{
	unsigned v = 0;
	int i;

	for (i = 0; i < 4; i++) {
		unsigned char c = (unsigned char)p[i];

		if (!isxdigit(c))
			return 0;
		v = (v << 4) |
		    (unsigned)(c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
	}
	*out = v;
	return 1;
}

static const char *
jparse_str(const char *p, char **out)
{
	struct str_buf b = { 0 };

	if (*p++ != '"')
		return NULL;
	sb_adds(&b, "");
	while (*p && *p != '"') {
		if (*p != '\\') {
			sb_addc(&b, *p++);
			continue;
		}
		p++;
		if (*p == 'u') {
			unsigned cp, lo;

			if (!parse_hex4(p + 1, &cp))
				goto fail;
			p += 5;
			if (cp >= 0xd800 && cp <= 0xdbff && p[0] == '\\' &&
			    p[1] == 'u' && parse_hex4(p + 2, &lo) &&
			    lo >= 0xdc00 && lo <= 0xdfff) {
				cp = 0x10000 + ((cp - 0xd800) << 10) +
				     (lo - 0xdc00);
				p += 6;
			}
			sb_utf8(&b, cp);
		} else {
			const char *m = *p ? strchr(esc_k, *p) : NULL;

			if (!m)
				goto fail;
			sb_addc(&b, esc_v[m - esc_k]);
			p++;
		}
	}
	if (*p != '"')
		goto fail;
	*out = b.data;
	return p + 1;
fail:
	free(b.data);
	return NULL;
}

static void
jobj_put(struct jval *obj, char *owned_key, struct jval *val)
{
	size_t i;

	for (i = 0; i < obj->n; i++)
		if (!strcmp(obj->keys[i], owned_key)) {
			jfree(obj->elems[i]);
			obj->elems[i] = val;
			free(owned_key);
			return;
		}
	obj->keys = erealloc(obj->keys, (obj->n + 1) * sizeof(*obj->keys));
	obj->elems = erealloc(obj->elems, (obj->n + 1) * sizeof(*obj->elems));
	obj->keys[obj->n] = owned_key;
	obj->elems[obj->n++] = val;
}

static const char *jparse_val(const char *p, struct jval **out);

static const char *
jparse_seq(const char *p, char close, struct jval **out)
{
	struct jval *v = jnew(close == ']' ? J_ARR : J_OBJ);

	p = jskip(p + 1);
	if (*p != close)
		for (;;) {
			char *key = NULL;
			struct jval *val = NULL;

			p = jskip(p);
			if (close == '}') {
				if (!(p = jparse_str(p, &key)) ||
				    *(p = jskip(p)) != ':') {
					free(key);
					goto fail;
				}
				p++;
			}
			if (!(p = jparse_val(p, &val))) {
				free(key);
				goto fail;
			}
			if (close == '}') {
				jobj_put(v, key, val);
			} else {
				v->elems = erealloc(v->elems,
				                    (v->n + 1) *
				                            sizeof(*v->elems));
				v->elems[v->n++] = val;
			}
			p = jskip(p);
			if (*p == close)
				break;
			if (*p != ',')
				goto fail;
			p++;
		}
	*out = v;
	return p + 1;
fail:
	jfree(v);
	return NULL;
}

static const char *
jparse_val(const char *p, struct jval **out)
{
	char *s = NULL, *end = NULL;
	struct jval *v;
	double d;

	p = jskip(p);
	if (!*p)
		return NULL;
	if (*p == '"') {
		if (!(p = jparse_str(p, &s)))
			return NULL;
		(*out = jnew(J_STR))->sval = s;
		return p;
	}
	if (*p == '{' || *p == '[')
		return jparse_seq(p, *p == '{' ? '}' : ']', out);
	if (!strncmp(p, "true", 4) || !strncmp(p, "false", 5)) {
		(*out = jnew(J_BOOL))->bval = *p == 't';
		return p + (*p == 't' ? 4 : 5);
	}
	if (!strncmp(p, "null", 4)) {
		*out = jnew(J_NULL);
		return p + 4;
	}
	d = strtod(p, &end);
	if (end == p)
		return NULL;
	v = jnew(J_NUM);
	v->nval = d;
	v->sval = pathf("%.*s", (int)(end - p), p);
	*out = v;
	return end;
}

static struct jval *
json_decode(const char *text)
{
	struct jval *root = NULL;
	const char *p;

	if (text && (p = jparse_val(text, &root)) && *jskip(p) == '\0')
		return root;
	jfree(root);
	return NULL;
}

static const struct jval *
json_get(const struct jval *obj, const char *key)
{
	size_t i;

	if (!obj || obj->type != J_OBJ)
		return NULL;
	for (i = 0; i < obj->n; i++)
		if (!strcmp(obj->keys[i], key))
			return obj->elems[i];
	return NULL;
}

static const char *
jtext(const struct jval *obj, const char *key)
{
	const struct jval *v = json_get(obj, key);

	return (v && (v->type == J_STR || v->type == J_NUM) &&
	        nonempty(v->sval)) ?
	               v->sval :
	               NULL;
}

static struct jval *
json_rgb_array(const double rgb[3])
{
	struct jval *arr = jnew(J_ARR);
	int i;

	arr->n = 3;
	arr->elems = ecalloc(3, sizeof(*arr->elems));
	for (i = 0; i < 3; i++) {
		arr->elems[i] = jnew(J_NUM);
		arr->elems[i]->nval = rgb[i];
	}
	return arr;
}

static void
json_esc_str(struct str_buf *b, const char *s)
{
	const unsigned char *p = (const unsigned char *)s;

	sb_addc(b, '"');
	for (; *p; p++) {
		const char *m = *p != '/' ? strchr(esc_v, (char)*p) : NULL;

		if (m) {
			sb_addc(b, '\\');
			sb_addc(b, esc_k[m - esc_v]);
		} else if (*p < 0x20) {
			char buf[8];

			snprintf(buf, sizeof(buf), "\\u%04x", (unsigned)*p);
			sb_adds(b, buf);
		} else {
			sb_addc(b, (char)*p);
		}
	}
	sb_addc(b, '"');
}

static void
json_write(struct str_buf *b, const struct jval *v, int indent)
{
	char buf[64];
	size_t i;
	int k, simple = 1;

	switch (v ? v->type : J_NULL) {
	case J_NULL:
		sb_adds(b, "null");
		return;
	case J_BOOL:
		sb_adds(b, v->bval ? "true" : "false");
		return;
	case J_NUM:
		if (!v->sval)
			snprintf(buf, sizeof(buf), "%.16g", v->nval);
		sb_adds(b, v->sval ? v->sval : buf);
		return;
	case J_STR:
		json_esc_str(b, v->sval ? v->sval : "");
		return;
	case J_ARR:
	case J_OBJ:
		if (v->n == 0) {
			sb_adds(b, v->type == J_ARR ? "[]" : "{}");
			return;
		}
		for (i = 0; v->type == J_ARR && i < v->n && simple; i++)
			simple = v->elems[i]->type < J_ARR;
		if (v->type == J_ARR && simple && v->n <= 4) {
			sb_addc(b, '[');
			for (i = 0; i < v->n; i++) {
				if (i > 0)
					sb_adds(b, ", ");
				json_write(b, v->elems[i], 0);
			}
			sb_addc(b, ']');
			return;
		}
		sb_adds(b, v->type == J_ARR ? "[\n" : "{\n");
		for (i = 0; i < v->n; i++) {
			for (k = 0; k < indent + 1; k++)
				sb_adds(b, "  ");
			if (v->type == J_OBJ) {
				json_esc_str(b, v->keys[i]);
				sb_adds(b, ": ");
			}
			json_write(b, v->elems[i], indent + 1);
			sb_adds(b, i + 1 < v->n ? ",\n" : "\n");
		}
		for (k = 0; k < indent; k++)
			sb_adds(b, "  ");
		sb_addc(b, v->type == J_ARR ? ']' : '}');
	}
}

static char *
json_encode(const struct jval *v)
{
	struct str_buf b = { 0 };

	json_write(&b, v, 0);
	sb_addc(&b, '\n');
	return b.data;
}

static int
copy_json_color(const struct jval *obj, const char *key, double out[3])
{
	const struct jval *arr = json_get(obj, key);
	size_t i;

	if (!arr || arr->type != J_ARR || arr->n != 3)
		return 0;
	for (i = 0; i < 3; i++) {
		if (arr->elems[i]->type != J_NUM)
			return 0;
		out[i] = arr->elems[i]->nval;
	}
	return 1;
}

static int
parse_csv_u8(const char *s, int max_n, int *out)
{
	const char *p = s;
	int i;

	for (i = 0; p && i < max_n; i++) {
		char *endp;
		long v;

		while (*p && isspace((unsigned char)*p))
			p++;
		if (!isdigit((unsigned char)*p))
			return 0;
		v = strtol(p, &endp, 10);
		if (endp == p || v < 0 || v > 255)
			return 0;
		out[i] = (int)v;
		for (p = endp; *p && isspace((unsigned char)*p); p++)
			;
		if (!*p)
			return i >= 2 ? i + 1 : 0;
		if (i + 1 == max_n || *p++ != ',')
			return 0;
	}
	return 0;
}

static int
parse_accent_spec(const char *raw, int *has_accent, char hex_out[8],
                  int rgb_out[3])
{
	int v[3] = { 0 }, i;

	if (!nonempty(raw) || !strcasecmp(raw, "none")) {
		*has_accent = 0;
		hex_out[0] = '\0';
		memcpy(rgb_out, v, sizeof(v));
		return 0;
	}
	if (raw[0] == '#' && strlen(raw) == 7) {
		unsigned u[3];

		for (i = 1; i < 7; i++)
			if (!isxdigit((unsigned char)raw[i]))
				return -1;
		if (sscanf(raw + 1, "%2x%2x%2x", &u[0], &u[1], &u[2]) != 3)
			return -1;
		for (i = 0; i < 3; i++)
			v[i] = (int)u[i];
	} else if (parse_csv_u8(raw, 3, v) != 3) {
		return -1;
	}
	memcpy(rgb_out, v, sizeof(v));
	snprintf(hex_out, 8, "#%02x%02x%02x", (unsigned)v[0], (unsigned)v[1],
	         (unsigned)v[2]);
	*has_accent = 1;
	return 0;
}

static int
parse_rgb_val(const char *s, double out[3])
{
	int vals[4], n;

	n = parse_csv_u8(s, 4, vals);
	if (n != 3 && n != 4)
		return 0;
	out[0] = (double)vals[0] / 255.0;
	out[1] = (double)vals[1] / 255.0;
	out[2] = (double)vals[2] / 255.0;
	return 1;
}

static int
ini_rgb(struct ini_doc **inis, size_t n, const char *group, const char *key,
        double out[3])
{
	size_t i;

	for (i = 0; i < n; i++)
		if (parse_rgb_val(ini_get(inis[i], group, key), out))
			return 1;
	return 0;
}

static int
is_plasma_theme_dir(const char *dir)
{
	return stat_is(dir, 1) &&
	       (has_child(dir, "widgets", 1) || has_child(dir, "solid", 1) ||
	        has_child(dir, "colors", 0) || has_child(dir, "plasmarc", 0));
}

static int
is_aurorae_dir(const char *dir)
{
	return stat_is(dir, 1) && (has_child(dir, "close.svg", 0) ||
	                           has_child(dir, "close.svgz", 0));
}

static int
is_lnf_dir(const char *dir)
{
	return stat_is(dir, 1) && (has_child(dir, "contents/defaults", 0) ||
	                           has_child(dir, "metadata.json", 0) ||
	                           has_child(dir, "metadata.desktop", 0));
}

static int
is_icon_theme_dir(const char *dir)
{
	return stat_is(dir, 1) && has_child(dir, "index.theme", 0);
}

static const char *
strip_tag_prefix(const char *s)
{
	const char *p = s;

	while (p && *p) {
		while (*p == ' ' || *p == '\t' || *p == '-' || *p == '_')
			p++;
		if (*p == '[' || *p == '(') {
			char close = (*p == '[') ? ']' : ')';
			const char *e = strchr(p + 1, close);

			if (e && e[1]) {
				p = e + 1;
				continue;
			}
		}
		break;
	}
	return p;
}

static int
meta_name_match(const char *cand, const char *name, const char *alt1,
                const char *alt2)
{
	const char *qs[3] = { name, alt1, alt2 };
	const char *sc = strip_tag_prefix(cand);
	int i;

	if (!nonempty(cand))
		return 0;
	for (i = 0; i < 3; i++)
		if (qs[i] && (norm_eq(cand, qs[i]) ||
		              norm_eq(sc, strip_tag_prefix(qs[i]))))
			return 1;
	return 0;
}

static int
kplugin_meta_match(const char *dir, const char *name, const char *alt1,
                   const char *alt2)
{
	static const char *const jk[2] = { "Id", "Name" };
	static const char *const ik[2] = { "Name", "X-KDE-PluginInfo-Name" };
	char path[PATH_MAX], *raw;
	struct jval *root;
	const struct jval *kp;
	struct ini_doc *ini;
	int i, match = 0;

	if (pfmt(path, sizeof(path), "%s/metadata.json", dir) &&
	    (raw = read_text(path))) {
		root = json_decode(raw);
		free(raw);
		if ((kp = json_get(root, "KPlugin")) && kp->type == J_OBJ)
			for (i = 0; i < 2 && !match; i++)
				match = meta_name_match(jtext(kp, jk[i]), name,
				                        alt1, alt2);
		jfree(root);
	}
	if (!match && pfmt(path, sizeof(path), "%s/metadata.desktop", dir) &&
	    (ini = ini_read(path))) {
		for (i = 0; i < 2 && !match; i++)
			match = meta_name_match(
				ini_get(ini, "Desktop Entry", ik[i]), name,
				alt1, alt2);
		ini_free(ini);
	}
	return match;
}

static int
kde_entry_matches(enum kde_kind kind, const char *entry, const char *cand,
                  const char *name)
{
	if (kind == K_COLOR) {
		char *stem;
		int ok;

		if (!has_suffix(entry, ".colors", 1))
			return 0;
		stem = strip_colors_ext(entry);
		ok = norm_eq(stem, name);
		free(stem);
		return ok;
	}
	if (kind == K_ICON)
		return norm_eq(entry, name) ||
		       ((norm_eq(name, "oxygen") ||
		         norm_eq(name, "oxygen-icons")) &&
		        norm_eq(entry, "oxygen"));
	if (kind == K_LNF) {
		char org[256], org_d[256], desk[256];

		pfmt(org, sizeof(org), "org.kde.%s", name);
		pfmt(org_d, sizeof(org_d), "org.kde.%s.desktop", name);
		pfmt(desk, sizeof(desk), "%s.desktop", name);
		return norm_eq(entry, name) || norm_eq(entry, org) ||
		       norm_eq(entry, org_d) || norm_eq(entry, desk) ||
		       kplugin_meta_match(cand, name, org, org_d);
	}
	return meta_name_match(entry, name, NULL, NULL) ||
	       kplugin_meta_match(cand, name, NULL, NULL);
}

static const struct kde_item_kind kde_kinds[] = {
	{ { "plasma/desktoptheme", NULL },
	  NULL,
	  1,
	  1,
	  0,
	  is_plasma_theme_dir },
	{ { "plasma/look-and-feel", NULL }, NULL, 0, 1, 0, is_lnf_dir },
	{ { "color-schemes", NULL }, NULL, 1, 0, 0, is_file },
	{ { "icons", NULL }, NULL, 1, 1, 1, is_icon_theme_dir },
	{ { "aurorae/themes", "aurorae" }, "themes", 1, 1, 0, is_aurorae_dir },
};

static char *
find_kde_item(const struct theme_ctx *ctx, const char *name,
              enum kde_kind kind)
{
	const struct kde_item_kind *k = &kde_kinds[kind];
	char cand[PATH_MAX], dir[PATH_MAX];
	const char *fmt = k->dirs_only ? "%s/%s/%s" : "%s/%s/%s.colors";
	char *target, *hit = NULL;
	int oxy, pass;
	size_t i, j, m;

	if (!nonempty(name))
		return NULL;
	if (k->allow_abs &&
	    (name[0] == '/' ?
	             pfmt(cand, sizeof(cand), "%s", name) :
	             pfmt(cand, sizeof(cand), "%s/%s", ctx->root, name)) &&
	    k->pred(cand))
		return copy_string(cand);
	target = k->dirs_only ? copy_string(name) : strip_colors_ext(name);
	oxy = k->icon_oxy &&
	      (norm_eq(name, "oxygen") || norm_eq(name, "oxygen-icons"));
	for (pass = 0; pass < 2 && !hit; pass++) {
		for (i = 0; i < ctx->search_dirs.n && !hit; i++) {
			for (j = 0; j < 2 && k->subs[j] && !hit; j++) {
				struct vec entries;
				const char *skip = j == 1 ? k->skip : NULL;

				if (pass == 0) {
					const char *nm[2] = { target,
					                      oxy ? "oxygen" :
					                            NULL };
					size_t nmi;

					for (nmi = 0;
					     nmi < 2 && nm[nmi] && !hit; nmi++)
						if (pfmt(cand, sizeof(cand),
						         fmt,
						         ctx->search_dirs.v[i],
						         k->subs[j],
						         nm[nmi]) &&
						    k->pred(cand))
							hit = copy_string(
								cand);
					continue;
				}
				if (!pfmt(dir, sizeof(dir), "%s/%s",
				          ctx->search_dirs.v[i], k->subs[j]) ||
				    !stat_is(dir, 1) ||
				    list_entries(dir, k->dirs_only, &entries) <
				            0)
					continue;
				for (m = 0; m < entries.n && !hit; m++)
					if ((!skip ||
					     strcmp(entries.v[m], skip)) &&
					    pfmt(cand, sizeof(cand), "%s/%s",
					         dir, entries.v[m]) &&
					    k->pred(cand) &&
					    kde_entry_matches(kind,
					                      entries.v[m],
					                      cand, target))
						hit = copy_string(cand);
				vfree(&entries);
			}
		}
	}
	free(target);
	return hit;
}

static int
has_kde(const struct theme_ctx *ctx, const char *name, enum kde_kind kind)
{
	char *p = find_kde_item(ctx, name, kind);
	int ok = p != NULL;

	free(p);
	return ok;
}

static const struct kde_source *
find_tarball(const char *name)
{
	size_t i;

	for (i = 0; i < LEN(kde_tarballs); i++)
		if (!strcmp(kde_tarballs[i].name, name))
			return &kde_tarballs[i];
	return NULL;
}

static int
stage_breeze_icons(const char *src_icons, const char *src_dark,
                   const char *copy_src, const char *kde_dir)
{
	static const char *const lic_names[] = { "COPYING.LIB", "COPYING",
	                                         "COPYING-ICONS", "LICENSE" };
	static const char *const in_names[2] = { "breeze.theme.in",
	                                         "breeze-dark.theme.in" };
	char dirs[2][PATH_MAX], cpath[PATH_MAX], src[PATH_MAX], dst[PATH_MAX];
	const char *bases[2], *fbs[2];
	char *common, *head, *body;
	struct vec entries;
	size_t i, j, k;
	int ok = 1;

	if (!pfmt(dirs[0], sizeof(dirs[0]), "%s/icons/breeze", kde_dir) ||
	    !pfmt(dirs[1], sizeof(dirs[1]), "%s/icons/breeze-dark", kde_dir))
		return 0;
	mkdir_p(dirs[0]);
	mkdir_p(dirs[1]);
	common = pfmt(cpath, sizeof(cpath), "%s/commonthemeinfo.theme.in",
	              src_icons) ?
	                 read_text(cpath) :
	                 NULL;
	fbs[0] = src_icons;
	fbs[1] = src_dark;
	for (j = 0; j < 2 && ok; j++) {
		if (!pfmt(dst, sizeof(dst), "%s/index.theme", dirs[j])) {
			ok = 0;
			break;
		}
		if (pfmt(src, sizeof(src), "%s/%s", src_icons, in_names[j]) &&
		    (head = read_text(src))) {
			body = pathf("%s\n%s", head, common ? common : "");
			ok = write_atomic(dst, body) == 0;
			free(body);
			free(head);
		} else if (fbs[j] &&
		           pfmt(src, sizeof(src), "%s/index.theme", fbs[j]) &&
		           is_file(src)) {
			ok = copy_file_overwrite(src, dst) == 0;
		}
	}
	free(common);
	if (list_entries(src_icons, 1, &entries) == 0) {
		for (i = 0; i < entries.n && ok; i++)
			if (!walk_ignore_entry(entries.v[i]))
				ok = pfmt(src, sizeof(src), "%s/%s", src_icons,
				          entries.v[i]) &&
				     pfmt(dst, sizeof(dst), "%s/%s", dirs[0],
				          entries.v[i]) &&
				     copy_tree_overwrite(src, dst) == 0;
		vfree(&entries);
	}
	if (ok && src_dark && stat_is(src_dark, 1) &&
	    copy_tree_overwrite(src_dark, dirs[1]) < 0)
		ok = 0;
	bases[0] = copy_src;
	bases[1] = src_icons;
	for (i = 0; i < LEN(lic_names); i++)
		for (j = 0; j < 2; j++) {
			if (!bases[j] ||
			    !pfmt(src, sizeof(src), "%s/%s", bases[j],
			          lic_names[i]) ||
			    !is_file(src))
				continue;
			for (k = 0; k < 2; k++)
				if (pfmt(dst, sizeof(dst), "%s/%s", dirs[k],
				         lic_names[i]))
					copy_file_overwrite(src, dst);
		}
	return ok;
}

static int
curl_download(const char *url, const char *dst)
{
	int tty = isatty(STDOUT_FILENO);
	char *curl_tty[7] = {
		"curl",      "-fSL", "--progress-bar", "-o", (char *)dst,
		(char *)url, NULL,
	};
	char *curl_quiet[6] = {
		"curl", "-fsSL", "-o", (char *)dst, (char *)url, NULL,
	};

	return run_cmd_logged(tty ? curl_tty : curl_quiet, NULL, NULL, 1);
}

static void
sanitize_slug(const char *s, char *out, size_t cap)
{
	size_t i = 0;

	if (!nonempty(s) || cap == 0) {
		if (cap)
			out[0] = '\0';
		return;
	}
	while (*s == '.' || *s == '/')
		s++;
	for (; *s && i + 1 < cap; s++) {
		unsigned char c = (unsigned char)*s;

		out[i++] = (isalnum(c) || c == '-' || c == '_' || c == '.') ?
		                   (char)c :
		                   '-';
	}
	out[i] = '\0';
	if (i == 0)
		snprintf(out, cap, "theme");
}

static int
find_pkg_ext(const char *s, enum pkg_kind *kind_out)
{
	size_t i;

	for (i = 0; nonempty(s) && i < LEN(pkg_exts); i++)
		if (has_suffix(s, pkg_exts[i].ext, 1)) {
			if (kind_out)
				*kind_out = pkg_exts[i].kind;
			return (int)i;
		}
	return -1;
}

static char *
strip_archive_ext(const char *name)
{
	const char *base = nonempty(name) ? path_base(name) : "theme";
	size_t blen = strlen(base), elen;
	int idx = find_pkg_ext(base, NULL);

	if (idx >= 0 && blen > (elen = strlen(pkg_exts[idx].ext)))
		return pathf("%.*s", (int)(blen - elen), base);
	return copy_string(base);
}

static enum pkg_kind
detect_pkg_kind(const char *path, const char *filename)
{
	enum pkg_kind kind;
	unsigned char hdr[512];
	int fd;
	ssize_t n;

	if (find_pkg_ext(filename, &kind) >= 0 ||
	    find_pkg_ext(path, &kind) >= 0)
		return kind;
	if ((fd = open(path, O_RDONLY)) >= 0) {
		n = read(fd, hdr, sizeof(hdr) - 1);
		close(fd);
		if (n >= 4 && hdr[0] == 'P' && hdr[1] == 'K' &&
		    (hdr[2] == 3 || hdr[2] == 5))
			return PKG_ZIP;
		if (n > 0) {
			hdr[n] = '\0';
			if (strstr((const char *)hdr, "[Colors:") ||
			    strstr((const char *)hdr, "[ColorEffects:"))
				return PKG_COLORS;
		}
	}
	return PKG_TAR;
}

static void
url_filename(const char *url, const char *dl_name, const char *item_name,
             char *out, size_t cap)
{
	char *copy = copy_string(url ? url : ""), *q;
	const char *base;

	if ((q = strpbrk(copy, "?#")))
		*q = '\0';
	base = path_base(copy);
	if (nonempty(base) && find_pkg_ext(base, NULL) >= 0)
		sanitize_slug(base, out, cap);
	else if (nonempty(dl_name))
		sanitize_slug(path_base(dl_name), out, cap);
	else if (nonempty(base) && strcmp(base, "/") != 0)
		sanitize_slug(base, out, cap);
	else
		sanitize_slug(item_name, out, cap);
	free(copy);
}

static void
walk_kde_pkg(const char *dir, int depth, int in_dt, struct pkg_walk *w)
{
	const char *dirname =
		!strcmp(dir, w->ext_root) ? w->fallback : path_base(dir);
	const char *sub = NULL, *name_use = dirname;
	char lname[256];
	int has_meta = 0, is_bin = 0, slot = -1;
	struct vec entries;
	size_t i;

	if (list_entries(dir, 0, &entries) != 0)
		return;
	for (i = 0; i < entries.n && !has_meta; i++)
		has_meta = mak4_starts(entries.v[i], "metadata.") &&
		           has_child(dir, entries.v[i], 0);
	if (has_child(dir, "contents/defaults", 0)) {
		if (mak4_starts(dirname, "org.kde.breeze") &&
		    !has_suffix(dirname, ".desktop", 0)) {
			pfmt(lname, sizeof(lname), "%s.desktop", dirname);
			name_use = lname;
		}
		sub = "plasma/look-and-feel";
		slot = W_LNF;
	} else if (!has_child(dir, "index.theme", 0) &&
	           (has_child(dir, "widgets", 1) ||
	            has_child(dir, "solid", 1) ||
	            (has_child(dir, "colors", 0) &&
	             (has_meta || has_child(dir, "plasmarc", 0) || in_dt)))) {
		sub = "plasma/desktoptheme";
		slot = W_PLASMA;
	} else if (is_aurorae_dir(dir)) {
		sub = "aurorae/themes";
		slot = W_AURORAE;
	} else if (has_child(dir, "index.theme", 0)) {
		sub = "icons";
		slot = W_ICON;
	} else {
		is_bin = has_child(dir, "breeze.theme.in", 0);
	}
	if (slot != W_ICON && !is_bin) {
		char croot[PATH_MAX], sp[PATH_MAX], dp[PATH_MAX];

		if (pfmt(croot, sizeof(croot), "%s/color-schemes", w->kde_dir))
			for (i = 0; i < entries.n; i++) {
				if (!has_suffix(entries.v[i], ".colors", 1) ||
				    !pfmt(sp, sizeof(sp), "%s/%s", dir,
				          entries.v[i]) ||
				    !is_file(sp) ||
				    !pfmt(dp, sizeof(dp), "%s/%s", croot,
				          entries.v[i]))
					continue;
				mkdir_p(croot);
				if (copy_file_overwrite(sp, dp) == 0 &&
				    !w->slots[W_COLOR])
					w->slots[W_COLOR] =
						strip_colors_ext(entries.v[i]);
			}
	}
	if (sub) {
		char dst_dir[PATH_MAX], dst[PATH_MAX];

		if (pfmt(dst_dir, sizeof(dst_dir), "%s/%s", w->kde_dir, sub) &&
		    pfmt(dst, sizeof(dst), "%s/%s", dst_dir, name_use)) {
			mkdir_p(dst_dir);
			mak4_remove_tree(dst, 0);
			if (copy_tree_overwrite(dir, dst) == 0 &&
			    !w->slots[slot])
				w->slots[slot] = copy_string(name_use);
		}
	} else if (is_bin) {
		char *parent = path_parent(dir);
		char dsrc[PATH_MAX];
		int has_dark =
			pfmt(dsrc, sizeof(dsrc), "%s/icons-dark", parent) &&
			stat_is(dsrc, 1);

		if (stage_breeze_icons(dir, has_dark ? dsrc : NULL, parent,
		                       w->kde_dir) &&
		    !w->slots[W_ICON])
			w->slots[W_ICON] = copy_string("breeze");
		free(parent);
	} else if (depth < 3) {
		int child_dt = !strcmp(path_base(dir), "desktoptheme");

		for (i = 0; i < entries.n; i++) {
			char subp[PATH_MAX];

			if (!walk_ignore_entry(entries.v[i]) &&
			    pfmt(subp, sizeof(subp), "%s/%s", dir,
			         entries.v[i]) &&
			    stat_is(subp, 1))
				walk_kde_pkg(subp, depth + 1, child_dt, w);
		}
	}
	vfree(&entries);
}

static int
install_generic_package(const char *path, const char *filename,
                        const char *kde_dir, char **installed_name_out)
{
	const char *base =
		nonempty(filename) ? path_base(filename) : path_base(path);
	enum pkg_kind kind;
	char start[PATH_MAX], *ext, *fallback;
	struct pkg_walk w;
	struct vec entries;
	size_t i, nreal = 0;
	int rc = -1, use_zip;

	if (installed_name_out)
		*installed_name_out = NULL;
	if (!nonempty(path) || !nonempty(kde_dir))
		return -1;
	kind = detect_pkg_kind(path, base);
	if (kind == PKG_COLORS) {
		char croot[PATH_MAX], dst[PATH_MAX], fname[PATH_MAX];

		if (pfmt(fname, sizeof(fname),
		         has_suffix(base, ".colors", 1) ? "%s" : "%s.colors",
		         base) &&
		    pfmt(croot, sizeof(croot), "%s/color-schemes", kde_dir) &&
		    pfmt(dst, sizeof(dst), "%s/%s", croot, fname)) {
			mkdir_p(croot);
			if (copy_file_overwrite(path, dst) == 0) {
				if (installed_name_out)
					*installed_name_out =
						strip_colors_ext(fname);
				return 0;
			}
		}
		return -1;
	}
	if (!(ext = make_stage_dir("mak4-pkg")))
		return -1;
	use_zip = kind == PKG_ZIP && find_in_path("unzip");
	rc = run_cmd_logged((char *[]){ use_zip ? "unzip" : "tar",
	                                use_zip ? "-q" : "-xf", (char *)path,
	                                use_zip ? "-d" : "-C", ext, NULL },
	                    NULL, NULL, 0);
	if (rc != 0) {
		mak4_remove_tree(ext, 0);
		free(ext);
		return -1;
	}
	pfmt(start, sizeof(start), "%s", ext);
	if (list_entries(ext, 0, &entries) == 0) {
		const char *only = NULL;

		for (i = 0; i < entries.n; i++)
			if (!walk_ignore_entry(entries.v[i])) {
				only = entries.v[i];
				nreal++;
			}
		if (nreal == 1 && only &&
		    pfmt(start, sizeof(start), "%s/%s", ext, only) &&
		    !stat_is(start, 1))
			pfmt(start, sizeof(start), "%s", ext);
		vfree(&entries);
	}
	fallback = strip_archive_ext(base);
	memset(&w, 0, sizeof(w));
	w.kde_dir = kde_dir;
	w.ext_root = start;
	w.fallback = nonempty(fallback) ? fallback : "theme";
	walk_kde_pkg(start, 0, 0, &w);
	rc = -1;
	for (i = 0; i < LEN(w.slots); i++) {
		if (rc < 0 && w.slots[i]) {
			if (installed_name_out)
				*installed_name_out = copy_string(w.slots[i]);
			rc = 0;
		}
		free(w.slots[i]);
	}
	free(fallback);
	mak4_remove_tree(ext, 0);
	free(ext);
	return rc;
}

static int
fetch_kde_source(const struct theme_ctx *ctx, const char *name)
{
	const struct kde_source *src = find_tarball(name);
	char *stage, *tgz;
	int rc;

	if (!src)
		return errf("no download source for %s", name);
	if (!ctx->kde_dir)
		return errf("cannot locate data directory");
	if (!find_in_path("curl"))
		return errf("curl is required to download KDE theme %s", name);
	if (!(stage = make_stage_dir("mak4-dl")))
		return errf("cannot create download staging directory");
	tgz = pathf("%s/archive.tar.gz", stage);
	printf("Downloading %s %s from invent.kde.org...\n", src->name,
	       src->ver);
	fflush(stdout);
	if (curl_download(src->url, tgz) != 0) {
		errf("failed to download %s", src->url);
		rc = 1;
	} else if (install_generic_package(tgz,
	                                   !strcmp(name, "oxygen-icons") ?
	                                           "oxygen.tar.gz" :
	                                           name,
	                                   ctx->kde_dir, NULL) != 0) {
		errf("unexpected archive layout for %s", name);
		rc = 1;
	} else {
		rc = 0;
	}
	mak4_remove_tree(stage, 0);
	free(tgz);
	free(stage);
	return rc;
}

static int
fetch_missing_tarballs(const struct theme_ctx *ctx, const char *const *pkgs,
                       size_t n, int *downloaded_out)
{
	char *disp;
	size_t i;

	if (n == 0)
		return 0;
	disp = display_path(ctx->kde_dir ? ctx->kde_dir : "");
	printf("Checking KDE sources in %s...\n", disp);
	fflush(stdout);
	free(disp);
	for (i = 0; i < n; i++)
		if (fetch_kde_source(ctx, pkgs[i]) != 0)
			return -1;
	if (downloaded_out)
		*downloaded_out = 1;
	return 0;
}

static int
ocs_query(const char *categories, const char *search, struct jval **root_out)
{
	const char *base = getenv("MAK4_KDE_STORE_URL");
	char *enc, *url, *raw = NULL;
	char *argv[4] = { "curl", "-fsSL", NULL, NULL };
	struct jval *root;
	int rc;

	*root_out = NULL;
	if (!find_in_path("curl"))
		return -errf("curl is required to query KDE Store");
	if (!nonempty(base))
		base = "https://api.kde-look.org/ocs/v1/content/data";
	enc = url_encode(search);
	url = pathf("%s?categories=%s&search=%s&sortmode=high"
	            "&pagesize=20&format=json",
	            base, categories, enc);
	free(enc);
	argv[2] = url;
	rc = spawn_cmd(argv, NULL, NULL, 0, &raw);
	free(url);
	if (rc != 0 || !raw) {
		free(raw);
		return -errf("failed to query KDE Store");
	}
	root = json_decode(raw);
	free(raw);
	if (!root || root->type != J_OBJ) {
		jfree(root);
		return -errf("invalid response from KDE Store");
	}
	*root_out = root;
	return 0;
}

static int
fetch_upstream_kde(const struct theme_ctx *ctx, const char *name,
                   const char *cats, int *downloaded_out,
                   char **installed_name_out)
{
	const char *needed[3], *out_name;
	size_t n = 0;
	int c_i = !strcmp(cats, "132"), c_c = !strcmp(cats, "112"),
	    c_p = !strcmp(cats, "104"), all = !c_i && !c_c && !c_p;

	if (norm_eq(name, "oxygen") || norm_eq(name, "org.kde.oxygen") ||
	    norm_eq(name, "oxygendark")) {
		if ((c_p || all) && (!has_kde(ctx, "oxygen", K_PLASMA) ||
		                     !has_kde(ctx, "org.kde.oxygen", K_LNF) ||
		                     !has_kde(ctx, "OxygenDark", K_COLOR) ||
		                     !has_kde(ctx, "Oxygen", K_COLOR)))
			needed[n++] = "oxygen";
		else if (c_c && !has_kde(ctx, name, K_COLOR))
			needed[n++] = "oxygen";
		if ((c_i || all) && !has_kde(ctx, "oxygen", K_ICON))
			needed[n++] = "oxygen-icons";
		if ((c_p || all) && !has_kde(ctx, "breeze", K_PLASMA))
			needed[n++] = "libplasma";
		out_name = "oxygen";
	} else if (!strncasecmp(name, "breeze", 6) ||
	           !strncasecmp(name, "org.kde.breeze", 14)) {
		int dark = norm_contains(name, "dark");
		const char *p_var = dark ? "breeze-dark" :
		                    norm_contains(name, "light") ?
		                           "breeze-light" :
		                           "breeze";

		if ((c_p || all) &&
		    (!has_kde(ctx, "breeze", K_PLASMA) ||
		     (!has_kde(ctx, name, K_PLASMA) &&
		      !(all && has_kde(ctx, p_var, K_PLASMA)))))
			needed[n++] = "libplasma";
		if ((c_c || all) && !has_kde(ctx, name, K_COLOR) &&
		    !(all && has_kde(ctx, dark ? "BreezeDark" : "BreezeLight",
		                     K_COLOR)))
			needed[n++] = "breeze";
		if ((c_i || all) && !has_kde(ctx, name, K_ICON) &&
		    !(all &&
		      has_kde(ctx, dark ? "breeze-dark" : "breeze", K_ICON)))
			needed[n++] = "breeze-icons";
		out_name = p_var;
	} else {
		return 1;
	}
	if (fetch_missing_tarballs(ctx, needed, n, downloaded_out) != 0)
		return -1;
	if (installed_name_out)
		*installed_name_out = copy_string(out_name);
	return 0;
}

static int
fetch_theme_from_kde(const struct theme_ctx *ctx, const char *name,
                     const char *categories, int strict, int *downloaded_out,
                     char **installed_name_out)
{
	const char *cats = nonempty(categories) ? categories : "722x104x112";
	struct jval *root = NULL;
	const struct jval *data, *best = NULL;
	const char *link, *iname, *dl_name;
	char *stage = NULL, *pkg_path = NULL, fname[256];
	size_t i, ndown = 0;
	int best_score = 0, exact = 0, rc = -1;

	if (installed_name_out)
		*installed_name_out = NULL;
	if (!nonempty(name))
		return 1;
	if (strcmp(cats, "717x114") &&
	    (rc = fetch_upstream_kde(ctx, name, cats, downloaded_out,
	                             installed_name_out)) <= 0)
		return rc;
	rc = -1;
	if (!ctx->kde_dir)
		return -errf("cannot locate data directory");
	if (ocs_query(cats, name, &root) != 0)
		return -1;
	if (!(data = json_get(root, "data")))
		data = json_get(json_get(root, "ocs"), "data");
	if (!data || data->type != J_ARR)
		data = NULL;
	for (i = 0; data && i < data->n; i++) {
		const struct jval *it = data->elems[i];
		const char *cand_name;
		int score;

		if (!it || it->type != J_OBJ || !jtext(it, "downloadlink1"))
			continue;
		ndown++;
		cand_name = jtext(it, "name");
		if (cand_name && norm_eq(cand_name, name)) {
			best = it;
			exact = 1;
			break;
		}
		score = (cand_name && norm_contains(cand_name, name)) ? 2 : 1;
		if (score > best_score) {
			best = it;
			best_score = score;
		}
	}
	if (ndown == 0) {
		rc = 1;
		goto cleanup;
	}
	if (strict && !exact && ndown > 1) {
		printf("No exact match for '%s'; similar themes:\n", name);
		for (i = 0; i < data->n; i++) {
			const struct jval *it = data->elems[i];
			const char *nm = jtext(it, "name"), *tp, *ver, *dl;
			char qnm[160];

			if (!it || it->type != J_OBJ ||
			    !jtext(it, "downloadlink1"))
				continue;
			snprintf(qnm, sizeof(qnm),
			         (nm && strpbrk(nm, " \t[]")) ? "'%s'" : "%s",
			         nm ? nm : "");
			printf("  %-30s  %-24s  %-10s  %s downloads\n", qnm,
			       (tp = jtext(it, "typename")) ? tp : "",
			       (ver = jtext(it, "version")) ? ver : "-",
			       (dl = jtext(it, "downloads")) ? dl : "0");
		}
		rc = -2;
		goto cleanup;
	}
	link = jtext(best, "downloadlink1");
	iname = jtext(best, "name");
	dl_name = jtext(best, "downloadname1");
	if (!(stage = make_stage_dir("mak4-dl"))) {
		errf("cannot create download staging directory");
		goto cleanup;
	}
	url_filename(link, dl_name, iname ? iname : name, fname,
	             sizeof(fname));
	pkg_path = pathf("%s/%s", stage, fname);
	printf("Downloading %s from KDE Store...\n", iname ? iname : name);
	fflush(stdout);
	if (curl_download(link, pkg_path) != 0)
		errf("failed to download %s", link);
	else if (install_generic_package(pkg_path, fname, ctx->kde_dir,
	                                 installed_name_out) != 0)
		errf("failed to install KDE theme package %s", name);
	else {
		if (downloaded_out)
			*downloaded_out = 1;
		rc = 0;
	}
cleanup:
	if (stage)
		mak4_remove_tree(stage, 0);
	free(pkg_path);
	free(stage);
	jfree(root);
	return rc;
}

static void
spec_free(struct theme_spec *spec)
{
	if (!spec)
		return;
	free(spec->name);
	free(spec->look_and_feel);
	free(spec->plasma_theme);
	free(spec->color_scheme);
	free(spec->icon_theme);
	free(spec->plasma_dir);
	free(spec->color_file);
	free(spec->dark_color_file);
	free(spec->plasma_colors);
	free(spec->icon_dir);
	free(spec->decoration);
	free(spec);
}

static int
resolve_local_spec(const char *name, const struct theme_ctx *ctx,
                   struct theme_spec **out)
{
	struct theme_spec *spec = ecalloc(1, sizeof(*spec));
	char *lnf_dir, *pdir, *cf, *id = NULL;

	*out = NULL;
	spec->name = copy_string(name);
	if ((lnf_dir = find_kde_item(ctx, name, K_LNF))) {
		static const struct {
			const char *grp, *key;
		} lk[4] = {
			{ "plasmarc][Theme", "name" },
			{ "kdeglobals][General", "ColorScheme" },
			{ "kdeglobals][Icons", "Theme" },
			{ "kwinrc][org.kde.kdecoration2", "theme" },
		};
		char def[PATH_MAX];
		struct ini_doc *lnf = NULL;
		const char *v[4], *lnf_base = path_base(lnf_dir);
		int k;

		if (pfmt(def, sizeof(def), "%s/contents/defaults", lnf_dir))
			lnf = ini_read(def);
		for (k = 0; k < 4; k++)
			v[k] = ini_get(lnf, lk[k].grp, lk[k].key);
		spec->look_and_feel = copy_string(lnf_base);
		if (v[0] && !strcmp(v[0], "default") &&
		    mak4_starts(lnf_base, "org.kde.breeze") &&
		    !has_kde(ctx, "default", K_PLASMA))
			v[0] = "breeze";
		spec->plasma_theme = copy_string(v[0] ? v[0] : name);
		spec->color_scheme = v[1] ? copy_string(v[1]) : NULL;
		spec->icon_theme = v[2] ? copy_string(v[2]) : NULL;
		spec->plasma_dir =
			find_kde_item(ctx, spec->plasma_theme, K_PLASMA);
		spec->color_file =
			find_kde_item(ctx, spec->color_scheme, K_COLOR);
		spec->icon_dir = find_kde_item(ctx, spec->icon_theme, K_ICON);
		if (v[3] &&
		    !(spec->decoration =
		              find_kde_item(ctx, v[3], K_AURORAE)) &&
		    mak4_starts(v[3], "__aurorae__svg__"))
			spec->decoration =
				find_kde_item(ctx, v[3] + 16, K_AURORAE);
		ini_free(lnf);
		free(lnf_dir);
		*out = spec;
		return 0;
	}
	if ((pdir = find_kde_item(ctx, name, K_PLASMA))) {
		spec->plasma_theme = copy_string(path_base(pdir));
		spec->plasma_dir = pdir;
		if (!(spec->color_file = find_kde_item(ctx, name, K_COLOR)))
			spec->color_file = find_kde_item(
				ctx, spec->plasma_theme, K_COLOR);
		if (spec->color_file)
			spec->color_scheme =
				strip_colors_ext(path_base(spec->color_file));
		if (!(id = find_kde_item(ctx, name, K_ICON)))
			id = find_kde_item(ctx, spec->plasma_theme, K_ICON);
		spec->decoration = find_kde_item(ctx, name, K_AURORAE);
	} else if ((cf = find_kde_item(ctx, name, K_COLOR))) {
		struct ini_doc *cur = ini_read(ctx->state_file);
		const char *pt = ini_get(cur, "Theme", "plasma_theme");
		const char *it = ini_get(cur, "Theme", "icon_theme");

		spec->scheme_only = 1;
		spec->color_scheme = strip_colors_ext(path_base(cf));
		spec->color_file = cf;
		spec->plasma_theme = copy_string(pt ? pt : "oxygen");
		spec->plasma_dir =
			find_kde_item(ctx, spec->plasma_theme, K_PLASMA);
		if (it)
			id = find_kde_item(ctx, it, K_ICON);
		ini_free(cur);
	} else {
		spec_free(spec);
		return 1;
	}
	{
		static const char *const fb[3] = { "oxygen", "breeze",
		                                   "breeze-dark" };
		int i;

		for (i = 0; i < 3 && !id; i++)
			id = find_kde_item(ctx, fb[i], K_ICON);
	}
	if (id) {
		spec->icon_theme = copy_string(path_base(id));
		spec->icon_dir = id;
	}
	*out = spec;
	return 0;
}

static int
ensure_component(const struct theme_ctx *ctx, const char *name,
                 const char *cat, enum kde_kind kind, char **out_path,
                 int *downloaded_out)
{
	char *inst = NULL;
	int frc;

	if (!nonempty(name) || *out_path)
		return 0;
	frc = fetch_theme_from_kde(ctx, name, cat, 0, downloaded_out, &inst);
	if (frc < 0) {
		free(inst);
		return -1;
	}
	if (frc == 0) {
		*out_path = find_kde_item(ctx, name, kind);
		if (!*out_path && nonempty(inst))
			*out_path = find_kde_item(ctx, inst, kind);
	}
	free(inst);
	return 0;
}

static int
resolve_theme_spec(const char *name, const struct theme_ctx *ctx,
                   int allow_fetch, int *downloaded_out,
                   struct theme_spec **out)
{
	struct theme_spec *spec = NULL;
	int downloaded = 0, rc;

	*out = NULL;
	if (downloaded_out)
		*downloaded_out = 0;
	if ((rc = resolve_local_spec(name, ctx, &spec)) != 0) {
		char *inst = NULL;
		int frc;

		if (!allow_fetch)
			return 1;
		frc = fetch_theme_from_kde(ctx, name, "722x104x112", 1,
		                           &downloaded, &inst);
		if (frc != 0) {
			free(inst);
			return frc < 0 ? frc : 1;
		}
		if ((rc = resolve_local_spec(name, ctx, &spec)) != 0 &&
		    nonempty(inst))
			rc = resolve_local_spec(inst, ctx, &spec);
		free(inst);
		if (rc != 0)
			return 1;
		free(spec->name);
		spec->name = copy_string(name);
	}
	if (allow_fetch) {
		struct {
			const char *name, *cat;
			enum kde_kind kind;
			char **out;
		} comps[3] = {
			{ spec->plasma_theme, "104", K_PLASMA,
			  &spec->plasma_dir },
			{ spec->color_scheme, "112", K_COLOR,
			  &spec->color_file },
			{ spec->icon_theme, "132", K_ICON, &spec->icon_dir },
		};
		const char *lp = "libplasma";
		size_t i;

		for (i = 0; i < 3; i++)
			if (ensure_component(ctx, comps[i].name, comps[i].cat,
			                     comps[i].kind, comps[i].out,
			                     &downloaded) < 0)
				goto fail;
		if (spec->plasma_dir && !has_kde(ctx, "breeze", K_PLASMA) &&
		    fetch_missing_tarballs(ctx, &lp, 1, &downloaded) != 0)
			goto fail;
	}
	if (!spec->dark_color_file && nonempty(spec->color_scheme) &&
	    nonempty(spec->color_file) &&
	    has_suffix(spec->color_scheme, "dark", 1) &&
	    strlen(spec->color_scheme) > 4) {
		size_t bl = strlen(spec->color_scheme) - 4;
		char base_name[256], *sib;

		snprintf(base_name, sizeof(base_name), "%.*s", (int)bl,
		         spec->color_scheme);
		if ((sib = find_kde_item(ctx, base_name, K_COLOR)) &&
		    strcmp(sib, spec->color_file) != 0) {
			spec->dark_color_file = spec->color_file;
			spec->color_file = sib;
		} else
			free(sib);
	}
	if (ctx->decoration) {
		char *dec = find_kde_item(ctx, ctx->decoration, K_AURORAE);

		if (!dec && allow_fetch &&
		    ensure_component(ctx, ctx->decoration, "717x114",
		                     K_AURORAE, &dec, &downloaded) < 0)
			goto fail;
		if (!dec) {
			errf("aurorae decoration not found: %s",
			     ctx->decoration);
			goto fail;
		}
		free(spec->decoration);
		spec->decoration = dec;
	} else if (!spec->decoration && spec->plasma_theme) {
		spec->decoration =
			find_kde_item(ctx, spec->plasma_theme, K_AURORAE);
	}
	if (spec->plasma_dir && has_child(spec->plasma_dir, "colors", 0))
		spec->plasma_colors = pathf("%s/colors", spec->plasma_dir);
	if (downloaded_out)
		*downloaded_out = downloaded;
	if (allow_fetch && !downloaded) {
		char *disp = display_path(ctx->kde_dir ? ctx->kde_dir : "");

		printf("Loading %s sources from %s...\n", name, disp);
		fflush(stdout);
		free(disp);
	}
	*out = spec;
	return 0;
fail:
	spec_free(spec);
	return -1;
}

static char *
resolve_icon_table(const struct theme_ctx *ctx, const struct theme_spec *spec)
{
	char *cand = mak4_resolve_icon_table(
		ctx->root, spec->icon_theme,
		(const char *const *)ctx->search_dirs.v, ctx->search_dirs.n);

	if (cand && !is_file(cand)) {
		free(cand);
		return NULL;
	}
	return cand;
}

static int
copy_plasmarc(const struct theme_ctx *ctx, const struct theme_spec *spec,
              const char *dst_dir)
{
	char dst[PATH_MAX], c[PATH_MAX];
	size_t i;

	if (!pfmt(dst, sizeof(dst), "%s/plasmarc", dst_dir))
		return -1;
	if (spec->plasma_dir &&
	    pfmt(c, sizeof(c), "%s/plasmarc", spec->plasma_dir) && is_file(c))
		return copy_file_overwrite(c, dst);
	for (i = 0; i < ctx->search_dirs.n; i++)
		if (pfmt(c, sizeof(c),
		         "%s/plasma/desktoptheme/breeze/plasmarc",
		         ctx->search_dirs.v[i]) &&
		    is_file(c))
			return copy_file_overwrite(c, dst);
	return write_atomic(dst, "[BlurBehindEffect]\nenabled=true\n");
}

static void
push_color_flags(struct vec *a, const struct theme_ctx *ctx,
                 const char *plasma_colors, const char *scheme_colors)
{
	if (nonempty(plasma_colors)) {
		vpush(a, "--colors");
		vpush(a, plasma_colors);
	}
	if (nonempty(scheme_colors)) {
		vpush(a, "--scheme-colors");
		vpush(a, scheme_colors);
	}
	if (ctx->has_accent) {
		vpush(a, "--accent");
		vpush(a, ctx->accent_hex);
	}
}

static char *
theme_cache_dir(const struct theme_ctx *ctx, const char *name)
{
	char slug[128], dslug[128];
	const char *acc = ctx->has_accent ? ctx->accent_hex + 1 : "default";

	if (!ctx->cache_root)
		return NULL;
	sanitize_slug(name, slug, sizeof(slug));
	if (nonempty(ctx->decoration)) {
		sanitize_slug(path_base(ctx->decoration), dslug,
		              sizeof(dslug));
		return pathf("%s/%s-%s-deco-%s-%s", ctx->cache_root, slug, acc,
		             dslug, CACHE_TAG);
	}
	return pathf("%s/%s-%s-%s", ctx->cache_root, slug, acc, CACHE_TAG);
}

static int
cache_is_valid(const char *dir)
{
	return stat_is(dir, 1) && has_child(dir, "panel/pieces.tsv", 0) &&
	       has_child(dir, "tasks/pieces.tsv", 0) &&
	       has_child(dir, "buttons/close_active@2x.png", 0) &&
	       has_child(dir, "theme.meta", 0);
}

static int
bundled_oxygen_ready(const struct theme_ctx *ctx)
{
	return has_child(ctx->root, "assets/panel/pieces.tsv", 0) &&
	       has_child(ctx->root, "assets/tasks/pieces.tsv", 0) &&
	       has_child(ctx->root, "assets/icons", 1);
}

static int
swap_assets_dir(const struct theme_ctx *ctx, const char *src_dir)
{
	char stage[PATH_MAX], old[PATH_MAX];
	int rc = 0;

	if (!pfmt(stage, sizeof(stage), "%s/.assets-stage.%d", ctx->data_dir,
	          (int)getpid()) ||
	    !pfmt(old, sizeof(old), "%s.old.%d", ctx->assets_dir,
	          (int)getpid()))
		return -1;
	mkdir_p(ctx->data_dir);
	mak4_remove_tree(stage, 0);
	mak4_remove_tree(old, 0);
	if (copy_tree_overwrite(src_dir, stage) < 0 ||
	    (stat_is(ctx->assets_dir, 1) &&
	     rename(ctx->assets_dir, old) < 0)) {
		mak4_remove_tree(stage, 0);
		return -1;
	}
	if (rename(stage, ctx->assets_dir) < 0) {
		if (stat_is(old, 1))
			rename(old, ctx->assets_dir);
		mak4_remove_tree(stage, 0);
		rc = -1;
	}
	mak4_remove_tree(old, 0);
	return rc;
}

struct exp_job {
	pid_t pid;
	char log_path[PATH_MAX];
	const char *label, *target;
	int rc;
};

struct exp_env {
	const struct theme_ctx *ctx;
	const struct theme_spec *spec;
	const char *plasma_in, *pcol, *scol, *stage;
	char *const *envp;
	struct exp_job jobs[6];
	size_t njobs;
};

static void
push_pair_fallbacks(struct vec *a, const char *flag, const char *primary,
                    char *const fb[2])
{
	int i;

	for (i = 0; i < 2; i++)
		if (fb[i] && (!primary || strcmp(fb[i], primary) != 0) &&
		    (i == 0 || !fb[0] || strcmp(fb[1], fb[0]) != 0)) {
			vpush(a, flag);
			vpush(a, fb[i]);
		}
}

static int
start_exporter(struct exp_env *ex, struct vec *a, const char *log_name,
               const char *label, const char *target)
{
	struct exp_job *job = &ex->jobs[ex->njobs];
	int err;

	memset(job, 0, sizeof(*job));
	job->label = label;
	job->target = target;
	if (!pfmt(job->log_path, sizeof(job->log_path), "%s/%s", ex->stage,
	          log_name)) {
		vfree(a);
		return -1;
	}
	err = spawn_cmd_async(vargv(a), ex->envp, job->log_path,
	                      ex->ctx->verbose, &job->pid);
	vfree(a);
	if (err) {
		job->pid = 0;
		job->rc = err;
		return -errf("%s failed for %s", label, target);
	}
	ex->njobs++;
	return 0;
}

static int
wait_exporters(struct exp_env *ex)
{
	size_t i;
	int failed = 0;

	for (i = 0; i < ex->njobs; i++) {
		struct exp_job *job = &ex->jobs[i];
		int status = 0;
		char *out;

		if (job->pid <= 0)
			continue;
		while (waitpid(job->pid, &status, 0) < 0)
			if (errno != EINTR) {
				job->rc = 1;
				break;
			}
		job->pid = 0;
		if (!job->rc)
			job->rc = WIFEXITED(status) ? WEXITSTATUS(status) :
			                              128 + WTERMSIG(status);
		if (job->rc != 0) {
			if (!ex->ctx->verbose &&
			    (out = read_text(job->log_path))) {
				if (nonempty(out))
					fprintf(stderr, "%s%s", out,
					        out[strlen(out) - 1] == '\n' ?
					                "" :
					                "\n");
				if (strstr(out, "Library not loaded") ||
				    strstr(out, "librsvg") ||
				    strstr(out, "libcairo") ||
				    strstr(out, "image not found"))
					fputs("Install librsvg via Homebrew "
					      "(`brew install librsvg`) to "
					      "export custom or non-default "
					      "KDE SVG themes.\n",
					      stderr);
				free(out);
			}
			errf("%s failed for %s", job->label, job->target);
			failed = 1;
		}
		unlink(job->log_path);
	}
	return failed ? -1 : 0;
}

static int
start_frame_export(struct exp_env *ex, const char *bin, int solid,
                   const char *out_path, const char *log_name,
                   const char *label)
{
	struct vec a = { 0 };

	vpush(&a, bin);
	if (solid)
		vpush(&a, "--solid");
	vpush(&a, "--data-dir");
	vpush(&a, ex->ctx->data_dir);
	push_color_flags(&a, ex->ctx, ex->pcol, ex->scol);
	vpush(&a, ex->plasma_in);
	vpush(&a, out_path);
	return start_exporter(ex, &a, log_name, label, ex->spec->name);
}

static int
start_export_icons(struct exp_env *ex, const char *bin, const char *out_tray,
                   const char *out_icons)
{
	char *table = resolve_icon_table(ex->ctx, ex->spec), *fb[4];
	int m, p, i, rc = 0;

	fb[0] = find_kde_item(ex->ctx, "breeze", K_PLASMA);
	fb[1] = find_kde_item(ex->ctx, "oxygen", K_PLASMA);
	fb[2] = find_kde_item(ex->ctx, "breeze", K_ICON);
	fb[3] = find_kde_item(ex->ctx, "oxygen", K_ICON);
	for (m = 0; m < 2 && rc == 0; m++) {
		struct vec a = { 0 };

		vpush(&a, bin);
		vpush(&a, m ? "icons" : "tray");
		for (p = 0; p < 2; p++)
			if ((p ^ m) == 0) {
				vpush(&a, "--plasma");
				vpush(&a, ex->plasma_in);
				if (!m)
					push_pair_fallbacks(
						&a, "--fallback-plasma",
						ex->plasma_in, fb);
			} else {
				vpush(&a, "--icons");
				vpush(&a, ex->spec->icon_dir);
				push_pair_fallbacks(&a, "--fallback-icons",
				                    ex->spec->icon_dir,
				                    fb + 2);
			}
		push_color_flags(&a, ex->ctx, ex->pcol, ex->scol);
		if (m && table) {
			vpush(&a, "--table");
			vpush(&a, table);
		}
		vpush(&a, "--out");
		vpush(&a, m ? out_icons : out_tray);
		rc = start_exporter(ex, &a, m ? ".icons.log" : ".tray.log",
		                    m ? "icon-export icons" :
		                        "icon-export tray",
		                    ex->spec->name);
	}
	free(table);
	for (i = 0; i < 4; i++)
		free(fb[i]);
	return rc;
}

static void
step_msg(const char *msg)
{
	puts(msg);
	fflush(stdout);
}

static int
export_assets(const struct theme_ctx *ctx, const struct theme_spec *spec,
              const char *cache_dir)
{
	static const char *const out_subs[] = {
		"panel", "panel/solid", "dock",        "tasks",     "buttons",
		"tray",  "icons",       ".export.log", "theme.meta"
	};
	static const char *const exp_bins[4] = {
		"panel-export", "tasks-export", "buttons-export", "icon-export"
	};
	char bins[4][PATH_MAX], out[9][PATH_MAX], stage[PATH_MAX];
	struct exp_env ex;
	struct vec env = { 0 }, a = { 0 };
	const char *final_dir = stage, *cf_or_pc;
	char *body;
	size_t i;
	int rc = -1;

	if (!ctx->assets_dir)
		return -errf("cannot locate data directory");
	for (i = 0; i < 4; i++) {
		const char *bn = (i == 2 && spec->decoration) ?
		                         "aurorae-export" :
		                         exp_bins[i];

		if (!pfmt(bins[i], sizeof(bins[i]), "%s/build/%s", ctx->root,
		          bn) ||
		    ((i < 3 || spec->icon_dir) && access(bins[i], X_OK) != 0))
			return -errf("missing shipped exporter binary under "
			             "%s/build",
			             ctx->root);
	}
	memset(&ex, 0, sizeof(ex));
	ex.ctx = ctx;
	ex.spec = spec;
	ex.plasma_in =
		spec->plasma_dir ? spec->plasma_dir : spec->plasma_theme;
	if (!nonempty(ex.plasma_in))
		return -errf("no Plasma desktop theme resolved for %s",
		             spec->name);
	cf_or_pc = spec->color_file ? spec->color_file : spec->plasma_colors;
	ex.pcol = (!spec->scheme_only && spec->plasma_colors) ?
	                  spec->plasma_colors :
	                  cf_or_pc;
	ex.scol = spec->dark_color_file ? spec->dark_color_file : cf_or_pc;
	if (!pfmt(stage, sizeof(stage), "%s/.stage.%d", ctx->data_dir,
	          (int)getpid()))
		return -1;
	for (i = 0; i < LEN(out_subs); i++)
		if (!pfmt(out[i], sizeof(out[i]), "%s/%s", stage, out_subs[i]))
			return -1;
	ex.stage = stage;
	ex.envp = build_clean_env(ctx, &env);
	mkdir_p(ctx->data_dir);
	mak4_remove_tree(stage, 0);
	mkdir_p(stage);

	step_msg("[1/5] Exporting panel frames...");
	if (start_frame_export(&ex, bins[0], 0, out[0], ".panel.log",
	                       "panel-export") < 0 ||
	    start_frame_export(&ex, bins[0], 1, out[1], ".panel-solid.log",
	                       "panel-export solid") < 0)
		goto fail;
	step_msg("[2/5] Exporting task frames...");
	if (start_frame_export(&ex, bins[1], 0, out[3], ".tasks.log",
	                       "tasks-export") < 0)
		goto fail;
	step_msg("[3/5] Exporting window buttons...");
	vpush(&a, bins[2]);
	if (spec->decoration) {
		push_color_flags(&a, ctx, ex.pcol, ex.scol);
		vpush(&a, spec->decoration);
	}
	vpush(&a, out[4]);
	if (!spec->decoration && nonempty(cf_or_pc)) {
		vpush(&a, cf_or_pc);
		if (nonempty(spec->dark_color_file))
			vpush(&a, spec->dark_color_file);
	}
	if (start_exporter(
		    &ex, &a, ".buttons.log",
		    spec->decoration ? "aurorae-export" : "buttons-export",
		    spec->decoration ? spec->decoration : spec->name) < 0)
		goto fail;
	step_msg("[4/5] Exporting tray and app icons...");
	if (spec->icon_dir &&
	    start_export_icons(&ex, bins[3], out[5], out[6]) < 0)
		goto fail;
	if (wait_exporters(&ex) < 0)
		goto fail;
	if (copy_plasmarc(ctx, spec, out[0]) < 0 ||
	    copy_tree_overwrite(out[0], out[2]) < 0) {
		errf("failed staging dock panel assets");
		goto fail;
	}

	body = pathf("name=%s\naccent=%s\ndecoration=%s\nversion=%s\n",
	             spec->name, ctx->has_accent ? ctx->accent_hex : "",
	             spec->decoration ? spec->decoration : "", CACHE_TAG);
	if (write_atomic(out[8], body) < 0) {
		free(body);
		errf("failed writing cache metadata");
		goto fail;
	}
	free(body);
	if (cache_dir) {
		mkdir_p(ctx->cache_root);
		mak4_remove_tree(cache_dir, 0);
		if (rename(stage, cache_dir) == 0)
			final_dir = cache_dir;
	}
	if ((rc = swap_assets_dir(ctx, final_dir)) < 0)
		errf("cannot install %s assets",
		     final_dir == stage ? "staged" : "cached");
fail:
	if (rc < 0)
		wait_exporters(&ex);
	mak4_remove_tree(stage, 0);
	vfree(&env);
	return rc;
}

static int
update_one_json(const struct theme_ctx *ctx, const char *dst_path,
                const char *fallback_tpl, const struct theme_spec *spec,
                int allow_tpl_seed)
{
	const char *src_path = is_file(dst_path) ? dst_path : fallback_tpl;
	char *raw, *encoded;
	struct jval *cfg;
	struct ini_doc *inis[2] = { NULL, NULL };
	size_t ninis = 0, i;
	const char *srcs[2];
	double cols[4][3];
	int have[4] = { 0 }, rc;

	if (!nonempty(dst_path) || (!is_file(dst_path) && !allow_tpl_seed))
		return 0;
	if (!(raw = read_text(src_path)))
		return errf("missing panel config: %s", src_path);
	cfg = json_decode(raw);
	free(raw);
	if (!cfg || cfg->type != J_OBJ) {
		jfree(cfg);
		return errf("invalid JSON in %s", src_path);
	}
	srcs[0] = spec->scheme_only ?
	                  (spec->dark_color_file ? spec->dark_color_file :
	                                           spec->color_file) :
	                  spec->plasma_colors;
	srcs[1] = spec->scheme_only ? spec->plasma_colors : spec->color_file;
	for (i = 0; i < 2; i++)
		if (nonempty(srcs[i]) &&
		    (i == 0 || !srcs[0] || strcmp(srcs[1], srcs[0])) &&
		    (inis[ninis] = ini_read(srcs[i])))
			ninis++;
	if (ninis > 0) {
		static const struct {
			int idx;
			const char *g, *k;
		} map[10] = {
			{ 0, "Colors:Window", "BackgroundNormal" },
			{ 0, "Colors:View", "BackgroundNormal" },
			{ 1, "Colors:Window", "ForegroundNormal" },
			{ 1, "Colors:View", "ForegroundNormal" },
			{ 2, "Colors:Selection", "BackgroundNormal" },
			{ 2, "Colors:Selection", "BackgroundAlternate" },
			{ 2, "Colors:Window", "DecorationFocus" },
			{ 2, "WM", "activeBackground" },
			{ 2, "Colors:Window", "ForegroundLink" },
			{ 3, "Colors:Selection", "ForegroundNormal" },
		};

		for (i = 0; i < LEN(map); i++)
			if (!have[map[i].idx])
				have[map[i].idx] =
					ini_rgb(inis, ninis, map[i].g,
					        map[i].k, cols[map[i].idx]);
		if (!have[3] && have[1]) {
			memcpy(cols[3], cols[1], sizeof(cols[1]));
			have[3] = 1;
		}
	} else if ((norm_eq(spec->name, "oxygen") ||
	            norm_eq(spec->name, "org.kde.oxygen")) &&
	           is_file(fallback_tpl)) {
		char *traw = read_text(fallback_tpl);
		struct jval *tcfg = traw ? json_decode(traw) : NULL;

		free(traw);
		if (tcfg && tcfg->type == J_OBJ)
			for (i = 0; i < 4; i++)
				have[i] = copy_json_color(tcfg, cfg_ckeys[i],
				                          cols[i]);
		jfree(tcfg);
	}
	for (i = 0; i < ninis; i++)
		ini_free(inis[i]);
	if (ctx->has_accent) {
		static const double dk[3] = { 35.0 / 255.0, 38.0 / 255.0,
		                              41.0 / 255.0 };
		double lum;

		for (i = 0; i < 3; i++)
			cols[2][i] = (double)ctx->accent_rgb[i] / 255.0;
		lum = 0.2126 * cols[2][0] + 0.7152 * cols[2][1] +
		      0.0722 * cols[2][2];
		for (i = 0; i < 3; i++)
			cols[3][i] = lum > 0.5 ? dk[i] : 1.0;
		have[2] = have[3] = 1;
	}
	for (i = 0; i < 4; i++)
		if (have[i])
			jobj_put(cfg, copy_string(cfg_ckeys[i]),
			         json_rgb_array(cols[i]));
	encoded = json_encode(cfg);
	jfree(cfg);
	rc = write_atomic(dst_path, encoded);
	free(encoded);
	return rc < 0 ? errf("cannot write %s", dst_path) : 0;
}

static int
update_configs(const struct theme_ctx *ctx, const struct theme_spec *spec)
{
	char p_tpl[PATH_MAX], m_tpl[PATH_MAX];
	int rc;

	if (!nonempty(ctx->panel_json))
		return errf("cannot locate panel.json");
	if (!pfmt(p_tpl, sizeof(p_tpl), "%s/config/panel.json", ctx->root) ||
	    !pfmt(m_tpl, sizeof(m_tpl), "%s/config/menubar.json", ctx->root))
		return -1;
	rc = update_one_json(ctx, ctx->panel_json, p_tpl, spec, 1);
	if (rc == 0 && nonempty(ctx->menubar_json) &&
	    is_file(ctx->menubar_json))
		rc = update_one_json(ctx, ctx->menubar_json, m_tpl, spec, 0);
	return rc;
}

static int
write_theme_state(const struct theme_ctx *ctx, const struct theme_spec *spec)
{
	const char *cf =
		spec->color_file ?
			spec->color_file :
			(spec->plasma_colors ? spec->plasma_colors : "");
	char *body = pathf("[Theme]\nname=%s\nlook_and_feel=%s\n"
	                   "plasma_theme=%s\ncolor_scheme=%s\ncolor_file=%s\n"
	                   "icon_theme=%s\ndecoration=%s\naccent=%s\n",
	                   spec->name ? spec->name : "",
	                   spec->look_and_feel ? spec->look_and_feel : "",
	                   spec->plasma_theme ? spec->plasma_theme : "",
	                   spec->color_scheme ? spec->color_scheme : "", cf,
	                   spec->icon_theme ? spec->icon_theme : "",
	                   spec->decoration ? spec->decoration : "",
	                   ctx->has_accent ? ctx->accent_hex : "");
	int rc = write_atomic(ctx->state_file, body);

	free(body);
	return rc < 0 ? errf("cannot write %s", ctx->state_file) : 0;
}

static int
bar_dir_active(const char *dir)
{
	char p2[PATH_MAX], p3[PATH_MAX];

	if (has_child(dir, "restore.pending", 0))
		return 1;
	return (pfmt(p2, sizeof(p2), "%s/host.pid", dir) &&
	        mak4_panel_alive(p2) > 0) ||
	       (pfmt(p3, sizeof(p3), "%s/menus.pid", dir) &&
	        mak4_panel_alive(p3) > 0);
}

static int
reload_active_modules(const struct theme_ctx *ctx, int *reloaded_out)
{
	static const struct {
		const char *mark, *a, *b;
	} mods[] = {
		{ "on/dock-background", "-d", "background" },
		{ "on/dock-finder-icon", "-d", "finder-icon" },
		{ "on/dock-trash-icon", "-d", "trash-icon" },
		{ "on/finder-folder-previews", "-f", "folder-previews" },
	};
	static const char *const verbs[2] = { "0", "1" };
	struct {
		const char *a, *b;
	} active[7];
	char p[PATH_MAX], log_path[PATH_MAX];
	size_t n = 0, i, v;
	const char *tmp;

	*reloaded_out = 0;
	memset(active, 0, sizeof(active));
	if (pfmt(p, sizeof(p), "%s/panel", ctx->dock_state) &&
	    bar_dir_active(p))
		active[n++].a = "-p";
	else if (pfmt(p, sizeof(p), "%s/menu-bar-host", ctx->dock_state) &&
	         bar_dir_active(p))
		active[n++].a = "-m";
	for (i = 0; i < LEN(mods); i++)
		if (has_child(ctx->dock_state, mods[i].mark, 0)) {
			active[n].a = mods[i].a;
			active[n++].b = mods[i].b;
		}
	if (has_child(ctx->dock_state, "on/window-buttons", 0) ||
	    (pfmt(p, sizeof(p), "%s/window-buttons.pid", ctx->dock_state) &&
	     mak4_panel_alive(p) > 0))
		active[n++].a = "-b";
	if (n == 0)
		return 0;
	step_msg("[5/5] Reloading active modules...");
	tmp = getenv("TMPDIR");
	pfmt(log_path, sizeof(log_path), "%s/mak4-theme-reload-%d.log",
	     nonempty(tmp) ? tmp : "/tmp", (int)getpid());
	for (v = 0; v < 2; v++)
		for (i = 0; i < n; i++) {
			char *argv[5] = {
				ctx->self_bin, (char *)active[i].a,
				(char *)(active[i].b ? active[i].b : verbs[v]),
				active[i].b ? (char *)verbs[v] : NULL, NULL
			};

			if (run_cmd_logged(argv, NULL, log_path,
			                   ctx->verbose) != 0) {
				unlink(log_path);
				return errf("reload failed during %s %s",
				            active[i].a, verbs[v]);
			}
		}
	unlink(log_path);
	*reloaded_out = 1;
	return 0;
}

static const char *
pick_setting(const char *env_name, const struct ini_doc *st,
             const char *st_key, const char *lnf_val, const char *def)
{
	const char *v = env_name ? getenv(env_name) : NULL;

	if (nonempty(v))
		return v;
	if (nonempty(v = ini_get(st, "Theme", st_key)))
		return v;
	return nonempty(lnf_val) ? lnf_val : def;
}

static int
cmd_status(const struct theme_ctx *ctx)
{
	static const char *const roles[6] = { "panel",   "dock", "tasks",
	                                      "buttons", "tray", "icons" };
	struct ini_doc *st = ini_read(ctx->state_file), *lnf_ini = NULL;
	const char *name = ini_get(st, "Theme", "name"), *lnf, *plasma,
		   *scheme, *icons, *deco = ini_get(st, "Theme", "decoration"),
		   *accent = ini_get(st, "Theme", "accent");
	char *lnf_dir;
	int has_u[6], any_user = 0, all_user = 1;
	size_t i;

	lnf = pick_setting("MAK4_LOOK_AND_FEEL", st, "look_and_feel", NULL,
	                   "org.kde.oxygen");
	if ((lnf_dir = find_kde_item(ctx, lnf, K_LNF))) {
		char def[PATH_MAX];

		if (pfmt(def, sizeof(def), "%s/contents/defaults", lnf_dir))
			lnf_ini = ini_read(def);
		free(lnf_dir);
	}
	plasma = pick_setting("MAK4_THEME", st, "plasma_theme",
	                      ini_get(lnf_ini, "plasmarc][Theme", "name"),
	                      "oxygen");
	scheme = pick_setting(
		"MAK4_COLOR_SCHEME", st, "color_scheme",
		ini_get(lnf_ini, "kdeglobals][General", "ColorScheme"),
		"OxygenDark");
	icons = pick_setting("MAK4_ICON_THEME", st, "icon_theme",
	                     ini_get(lnf_ini, "kdeglobals][Icons", "Theme"),
	                     "oxygen");

	for (i = 0; i < 6; i++) {
		has_u[i] = has_child(ctx->assets_dir, roles[i], 1);
		any_user |= has_u[i];
		all_user &= has_u[i];
	}
	printf("Theme: %s\nLook-and-Feel: %s\nPlasma theme: %s\n"
	       "Color scheme: %s\nIcon theme: %s\n",
	       nonempty(name) ? name : plasma, lnf, plasma, scheme, icons);
	if (nonempty(deco))
		printf("Decoration: %s\n", deco);
	if (nonempty(accent))
		printf("Accent: %s\n", accent);
	if (any_user)
		printf("Assets: %s (%s)\n", ctx->assets_dir,
		       all_user ? "user" : "user, mixed");
	else
		printf("Assets: %s/assets (bundled)\n", ctx->root);

	if (ctx->verbose) {
		char def_cfg[PATH_MAX];
		const char *cfg_p;
		char *raw;
		struct jval *cfg;

		pfmt(def_cfg, sizeof(def_cfg), "%s/config/panel.json",
		     ctx->root);
		cfg_p = is_file(ctx->panel_json) ? ctx->panel_json : def_cfg;
		raw = read_text(cfg_p);
		cfg = raw ? json_decode(raw) : NULL;
		for (i = 0; i < 6; i++)
			printf("  %s: %s%s/%s (%s)\n", roles[i],
			       has_u[i] ? ctx->assets_dir : ctx->root,
			       has_u[i] ? "" : "/assets", roles[i],
			       has_u[i] ? "user" : "bundled");
		printf("Panel config: %s\n", cfg_p);
		for (i = 0; i < 4; i++) {
			double c[3];

			printf("  %s: ", cfg_ckeys[i]);
			if (copy_json_color(cfg, cfg_ckeys[i], c))
				printf("[%.4g, %.4g, %.4g]\n", c[0], c[1],
				       c[2]);
			else
				puts("unset");
		}
		jfree(cfg);
		free(raw);
	}
	ini_free(lnf_ini);
	ini_free(st);
	return 0;
}

static int
cmd_list(const struct theme_ctx *ctx)
{
	static const char *const titles[5] = { "Look-and-Feel",
	                                       "Desktop themes",
	                                       "Color schemes", "Icon themes",
	                                       "Aurorae decorations" };
	static const struct {
		const char *sub, *skip;
		int idx, dirs_only;
		int (*pred)(const char *);
	} dirs[6] = {
		{ "plasma/look-and-feel", NULL, 0, 1, is_lnf_dir },
		{ "plasma/desktoptheme", NULL, 1, 1, is_plasma_theme_dir },
		{ "color-schemes", NULL, 2, 0, is_file },
		{ "icons", NULL, 3, 1, is_icon_theme_dir },
		{ "aurorae/themes", NULL, 4, 1, is_aurorae_dir },
		{ "aurorae", "themes", 4, 1, is_aurorae_dir },
	};
	struct vec lists[5] = { { 0 } };
	size_t i, j, k;

	for (i = 0; i < ctx->search_dirs.n; i++) {
		const char *d = ctx->search_dirs.v[i];
		char sub[PATH_MAX], full[PATH_MAX];
		struct vec ents;

		for (k = 0; k < LEN(dirs); k++) {
			if (!pfmt(sub, sizeof(sub), "%s/%s", d, dirs[k].sub) ||
			    !stat_is(sub, 1) ||
			    list_entries(sub, dirs[k].dirs_only, &ents) < 0)
				continue;
			for (j = 0; j < ents.n; j++) {
				if ((dirs[k].skip &&
				     !strcmp(ents.v[j], dirs[k].skip)) ||
				    !pfmt(full, sizeof(full), "%s/%s", sub,
				          ents.v[j]) ||
				    !dirs[k].pred(full))
					continue;
				if (dirs[k].idx == 2) {
					char *stem;

					if (!has_suffix(ents.v[j], ".colors",
					                1))
						continue;
					stem = strip_colors_ext(ents.v[j]);
					vec_add_unique(&lists[2], stem);
					free(stem);
				} else {
					vec_add_unique(&lists[dirs[k].idx],
					               ents.v[j]);
				}
			}
			vfree(&ents);
		}
	}
	puts(ctx->verbose ? "Default:\n  oxygen (bundled)" :
	                    "Default: oxygen (bundled)");
	for (i = 0; i < 5; i++) {
		if (lists[i].n > 1)
			qsort(lists[i].v, lists[i].n, sizeof(*lists[i].v),
			      mak4_name_cmp);
		if (ctx->verbose || lists[i].n > 0)
			printf(ctx->verbose ? "%s:\n" : "%s: ", titles[i]);
		if (ctx->verbose && lists[i].n == 0)
			puts("  (none)");
		for (j = 0; j < lists[i].n; j++)
			printf(ctx->verbose ? "  %s\n" : (j ? ", %s" : "%s"),
			       lists[i].v[j]);
		if (!ctx->verbose && lists[i].n > 0)
			putchar('\n');
		vfree(&lists[i]);
	}
	return 0;
}

static int
cmd_switch(const char *name, const struct theme_ctx *ctx)
{
	struct timespec start, now;
	struct theme_spec *spec = NULL;
	char *cache_dir = theme_cache_dir(ctx, name);
	double secs = 0.0;
	int is_oxy, cache_hit, bundled_hit, downloaded = 0, reloaded = 0, rrc;
	int rc = 1;

	clock_gettime(CLOCK_MONOTONIC, &start);
	is_oxy = norm_eq(name, "oxygen") || norm_eq(name, "org.kde.oxygen");
	cache_hit = !ctx->rebuild && cache_dir && cache_is_valid(cache_dir);
	bundled_hit = !ctx->rebuild && !cache_hit && is_oxy &&
	              !ctx->has_accent && !nonempty(ctx->decoration) &&
	              bundled_oxygen_ready(ctx);

	if (cache_hit || bundled_hit) {
		if (cache_hit) {
			char *disp = display_path(ctx->data_dir);

			printf("Loading theme %s from %s...\n", name, disp);
			fflush(stdout);
			free(disp);
			if (swap_assets_dir(ctx, cache_dir) < 0) {
				errf("cannot load cached assets");
				goto out;
			}
		} else {
			puts("Loading theme oxygen from bundled assets...");
			fflush(stdout);
			if (ctx->assets_dir)
				mak4_remove_tree(ctx->assets_dir, 0);
		}
		if (resolve_theme_spec(name, ctx, 0, &downloaded, &spec) !=
		    0) {
			spec = ecalloc(1, sizeof(*spec));
			spec->name =
				copy_string(bundled_hit ? "oxygen" : name);
			if (is_oxy) {
				spec->look_and_feel =
					copy_string("org.kde.oxygen");
				spec->plasma_theme = copy_string("oxygen");
				spec->color_scheme = copy_string("OxygenDark");
				spec->icon_theme = copy_string("oxygen");
			}
		}
	} else {
		rrc = resolve_theme_spec(name, ctx, 1, &downloaded, &spec);
		if (rrc > 0) {
			errf("unknown theme: %s", name);
			goto out;
		}
		if (rrc < 0 || export_assets(ctx, spec, cache_dir) < 0)
			goto out;
	}
	step_msg("[5/5] Applying theme...");
	if (update_configs(ctx, spec) != 0 ||
	    write_theme_state(ctx, spec) != 0 ||
	    (!ctx->no_reload && reload_active_modules(ctx, &reloaded) != 0))
		goto out;
	if (clock_gettime(CLOCK_MONOTONIC, &now) == 0)
		secs = (double)(now.tv_sec - start.tv_sec) +
		       (double)(now.tv_nsec - start.tv_nsec) / 1e9;
	printf("Theme: %s", spec->name);
	if (ctx->has_accent)
		printf(" (accent %s)", ctx->accent_hex);
	if (reloaded)
		fputs(" (reloaded)", stdout);
	printf(" (%.2fs)\n", secs);
	fflush(stdout);
	rc = 0;
out:
	spec_free(spec);
	free(cache_dir);
	return rc;
}

static void
build_search_dirs(struct theme_ctx *ctx)
{
	char dir[1024], p[PATH_MAX];
	size_t idx;
	int rc;

	if (nonempty(ctx->data_dir)) {
		if (pfmt(p, sizeof(p), "%s/kde", ctx->data_dir))
			vec_add_unique(&ctx->search_dirs, p);
		vec_add_unique(&ctx->search_dirs, ctx->data_dir);
	}
	for (idx = 0; (rc = mak4_kde_search_dir(idx, dir, sizeof(dir))) >= 0;
	     idx++)
		if (rc)
			vec_add_unique(&ctx->search_dirs, dir);
	if (pfmt(p, sizeof(p), "%s/../../share/mak4", ctx->root) &&
	    stat_is(p, 1))
		vec_add_unique(&ctx->search_dirs, p);
}

static void
ctx_init(struct theme_ctx *ctx, const char *root, const char *self,
         const char *settings)
{
	const char *env, *sb, *home = getenv("HOME"), *tmp = getenv("TMPDIR");
	char dd[PATH_MAX], c1[PATH_MAX];

	env = nonempty(root) ? root : getenv("MAK4_ROOT");
	ctx->root = copy_string(nonempty(env) ? env : ".");
	sb = nonempty(self) ? self : getenv("MAK4_SELF");
	if (!nonempty(sb)) {
		if (pfmt(c1, sizeof(c1), "%s/mak4", ctx->root) &&
		    access(c1, X_OK) == 0)
			sb = c1;
		else if (pfmt(c1, sizeof(c1), "%s/build/mak4", ctx->root) &&
		         access(c1, X_OK) == 0)
			sb = c1;
	}
	ctx->self_bin = copy_string(nonempty(sb) ? sb : "mak4");
	if (mak4_kde_data_dir(dd, sizeof(dd))) {
		ctx->data_dir = copy_string(dd);
		ctx->kde_dir = pathf("%s/kde", dd);
		ctx->assets_dir = pathf("%s/assets", dd);
		ctx->cache_root = pathf("%s/cache", dd);
		ctx->state_file = pathf("%s/theme", dd);
	}
	env = nonempty(settings) ? settings : getenv("MAK4_CONFIG_DIR");
	if (nonempty(env))
		ctx->settings_dir = copy_string(env);
	else if (nonempty(home))
		ctx->settings_dir =
			pathf("%s/Library/Application Support/mak4", home);
	if (nonempty(env = getenv("MAK4_MENU_CONFIG")))
		ctx->panel_json = copy_string(env);
	if (ctx->settings_dir) {
		if (!ctx->panel_json)
			ctx->panel_json =
				pathf("%s/panel.json", ctx->settings_dir);
		ctx->menubar_json =
			pathf("%s/menubar.json", ctx->settings_dir);
	}
	ctx->dock_state = pathf("%s/mak4", nonempty(tmp) ? tmp : "/tmp");
	build_search_dirs(ctx);
}

static void
ctx_free(struct theme_ctx *ctx)
{
	free(ctx->root);
	free(ctx->self_bin);
	free(ctx->data_dir);
	free(ctx->kde_dir);
	free(ctx->assets_dir);
	free(ctx->cache_root);
	free(ctx->state_file);
	free(ctx->settings_dir);
	free(ctx->panel_json);
	free(ctx->menubar_json);
	free(ctx->dock_state);
	vfree(&ctx->search_dirs);
}

static void
print_usage(FILE *out)
{
	fputs("usage: mak4 -t [-v] [-s | --list | <name>]\n"
	      "               [--accent <#RRGGBB|R,G,B|none>] "
	      "[--decoration <name>]\n"
	      "               [--no-reload] [--rebuild]\n"
	      "   or: mak4 -t --icons [1 | 0 | -s] [NAME...]\n"
	      "   or: mak4 -t --folder [set | restore | -s] [<args>]\n"
	      "\n"
	      "Oxygen is the bundled default; unknown names search KDE "
	      "sources and install an exact or unique match.\n"
	      "\n"
	      "   -s                   Show active theme and asset source\n"
	      "   --list               List installed KDE themes\n"
	      "   <name>               Switch theme, export assets and "
	      "reload active modules\n"
	      "   --accent <spec>      Override accent color (#RRGGBB, "
	      "R,G,B, or none)\n"
	      "   --decoration <name>  Use an Aurorae decoration for window "
	      "buttons\n"
	      "   --no-reload          Skip reloading active modules\n"
	      "   --rebuild            Bypass asset cache and re-export\n"
	      "   --icons              KDE application and folder icon cache "
	      "theme\n"
	      "   --folder             Set or restore folder, drive or type "
	      "icons\n"
	      "   -v                   Show full asset roles, colors and "
	      "exporter logs\n",
	      out);
}

int
mak4_theme_switch(const char *root, const char *self, const char *settings,
                  int argc, char **argv)
{
	struct theme_ctx ctx;
	struct str_buf name = { 0 };
	const char *accent_raw = NULL, *env_nr, *env_v;
	int mode = 0, end_opts = 0, i, rc = 2;

	memset(&ctx, 0, sizeof(ctx));
	env_nr = getenv("MAK4_THEME_NO_RELOAD");
	env_v = getenv("MAK4_VERBOSE");
	ctx.no_reload = nonempty(env_nr) && strcmp(env_nr, "0") != 0;
	ctx.verbose = nonempty(env_v) && strcmp(env_v, "0") != 0;

	for (i = 0; i < argc; i++) {
		const char *a = argv[i];

		if (!end_opts && !strcmp(a, "--")) {
			end_opts = 1;
		} else if (!end_opts && !strcmp(a, "-h")) {
			free(name.data);
			print_usage(stdout);
			return 0;
		} else if (!end_opts && !strcmp(a, "-v")) {
			ctx.verbose = 1;
		} else if (!end_opts && !strcmp(a, "--no-reload")) {
			ctx.no_reload = 1;
		} else if (!end_opts && !strcmp(a, "--rebuild")) {
			ctx.rebuild = 1;
		} else if (!end_opts && (!strcmp(a, "--decoration") ||
		                         !strcmp(a, "--accent"))) {
			if (i + 1 >= argc) {
				errf("missing value for '%s'", a);
				goto out;
			}
			*(a[2] == 'd' ? &ctx.decoration : &accent_raw) =
				argv[++i];
		} else if (!end_opts && mak4_starts(a, "--accent=")) {
			accent_raw = a + 9;
		} else if (!end_opts && mak4_starts(a, "--decoration=")) {
			ctx.decoration = a + 13;
		} else if (!end_opts &&
		           (!strcmp(a, "-s") || !strcmp(a, "--list"))) {
			if (mode || name.len > 0) {
				errf("unexpected argument '%s'", a);
				goto out;
			}
			mode = a[1] == 's' ? 1 : 2;
		} else if (!end_opts && a[0] == '-' && a[1] != '\0') {
			errf("unknown option '%s'", a);
			goto out;
		} else if (mode) {
			errf("unexpected argument '%s'", a);
			goto out;
		} else {
			if (name.len > 0)
				sb_addc(&name, ' ');
			sb_adds(&name, a);
		}
	}
	if (accent_raw &&
	    parse_accent_spec(accent_raw, &ctx.has_accent, ctx.accent_hex,
	                      ctx.accent_rgb) < 0) {
		errf("invalid --accent '%s' (expected #RRGGBB, R,G,B, "
		     "or none)",
		     accent_raw);
		goto out;
	}
	ctx_init(&ctx, root, self, settings);
	if (mode == 1 || (mode == 0 && name.len == 0))
		rc = cmd_status(&ctx);
	else if (mode == 2)
		rc = cmd_list(&ctx);
	else
		rc = cmd_switch(name.data, &ctx);
	ctx_free(&ctx);
out:
	free(name.data);
	return rc;
}
