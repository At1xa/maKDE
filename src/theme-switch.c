/* Switch, list or inspect KDE Plasma themes and cached runtime assets. */
#define _DARWIN_C_SOURCE

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/clonefile.h>
#include <sys/proc.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "asset-path.h"
#include "theme-switch.h"
#include "util.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))
#define CACHE_TAG "v6.8.4"

extern char **environ;

struct str_buf {
	char *data;
	size_t len, cap;
};

struct ini_kv {
	char *key, *val;
};

struct ini_group {
	char *name;
	struct ini_kv *kvs;
	size_t n;
};

struct ini_doc {
	struct ini_group *groups;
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

struct theme_preset {
	const char *name, *lnf, *plasma, *scheme, *light_scheme, *icons;
};

struct theme_opts {
	const char *root, *self, *settings, *data_dir;
	const char *decoration, *accent_raw;
	int verbose, no_reload, rebuild;
};

struct theme_ctx {
	char *root, *self_bin, *data_dir, *kde_dir, *assets_dir, *cache_root;
	char *state_file, *settings_dir, *panel_json, *menubar_json,
		*dock_state;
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

static const struct theme_preset presets[] = {
	{ "oxygen", "org.kde.oxygen", "oxygen", "OxygenDark", "Oxygen",
	  "oxygen" },
	{ "breeze", "org.kde.breeze.desktop", "breeze-light", "BreezeLight",
	  NULL, "breeze" },
	{ "breeze-light", "org.kde.breeze.desktop", "breeze-light",
	  "BreezeLight", NULL, "breeze" },
	{ "breeze-dark", "org.kde.breezedark.desktop", "breeze-dark",
	  "BreezeDark", NULL, "breeze-dark" },
};

static int
errf(const char *fmt, ...)
{
	va_list ap;

	fputs("mak4 theme: ", stderr);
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
is_file(const char *p)
{
	struct stat st;

	return nonempty(p) && stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static int
is_dir(const char *p)
{
	struct stat st;

	return nonempty(p) && stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static int
is_exec(const char *p)
{
	return nonempty(p) && access(p, X_OK) == 0;
}

static int
has_suffix(const char *s, const char *sfx)
{
	size_t slen, flen;

	if (!s || !sfx)
		return 0;
	slen = strlen(s);
	flen = strlen(sfx);
	return slen >= flen && !strcmp(s + slen - flen, sfx);
}

static char *
path_parent(const char *p)
{
	char *copy = copy_string(p);
	size_t n = strlen(copy);
	char *slash;

	while (n > 1 && copy[n - 1] == '/')
		copy[--n] = '\0';
	slash = strrchr(copy, '/');
	if (!slash) {
		free(copy);
		return copy_string(".");
	}
	if (slash == copy)
		slash[1] = '\0';
	else
		*slash = '\0';
	return copy;
}

static const char *
path_base(const char *p)
{
	const char *s = strrchr(p, '/');

	return s && s[1] ? s + 1 : p;
}

static char *
abs_under(const char *root, const char *p)
{
	if (!nonempty(p))
		return NULL;
	return p[0] == '/' ? copy_string(p) : pathf("%s/%s", root, p);
}

static char *
display_path(const char *path)
{
	const char *home = getenv("HOME");
	size_t hlen;

	if (!path)
		return copy_string("");
	if (home && *home) {
		hlen = strlen(home);
		while (hlen > 1 && home[hlen - 1] == '/')
			hlen--;
		if (!strncmp(path, home, hlen) &&
		    (path[hlen] == '/' || path[hlen] == '\0'))
			return pathf("~%s", path + hlen);
	}
	return copy_string(path);
}

static int
vec_has(const struct vec *v, const char *s)
{
	size_t i;

	for (i = 0; i < v->n; i++)
		if (!strcmp(v->v[i], s))
			return 1;
	return 0;
}

static void
vec_add_unique(struct vec *v, const char *s)
{
	if (nonempty(s) && !vec_has(v, s))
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
		if (dirs_only) {
			char *full = pathf("%s/%s", dir, ent->d_name);
			int ok = is_dir(full);

			free(full);
			if (!ok)
				continue;
		}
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
	char *tmp = pathf("%s.tmp.%d", path, (int)getpid());
	int rc = 0;

	mkdir_p(dir);
	free(dir);
	if (mak4_write_text(tmp, text) < 0 || rename(tmp, path) < 0) {
		unlink(tmp);
		rc = -1;
	}
	free(tmp);
	return rc;
}

static int
copy_file_overwrite(const char *src, const char *dst)
{
	struct stat st;
	char *tmp;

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
	tmp = pathf("%s.tmp.%d", dst, (int)getpid());
	unlink(tmp);
	if (clonefile(src, tmp, 0) != 0 && mak4_copy_file(src, tmp, 0) < 0) {
		unlink(tmp);
		free(tmp);
		return -1;
	}
	if (rename(tmp, dst) < 0) {
		unlink(tmp);
		free(tmp);
		return -1;
	}
	free(tmp);
	return 0;
}

static int
copy_tree_overwrite(const char *src, const char *dst)
{
	DIR *d;
	struct dirent *ent;

	if (!is_dir(src))
		return -1;
	mkdir_p(dst);
	if (!(d = opendir(src)))
		return -1;
	while ((ent = readdir(d))) {
		char *sp, *dp;
		struct stat st;
		int rc = 0;

		if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..") ||
		    !strcmp(ent->d_name, ".DS_Store"))
			continue;
		sp = pathf("%s/%s", src, ent->d_name);
		dp = pathf("%s/%s", dst, ent->d_name);
		if (lstat(sp, &st) < 0)
			rc = -1;
		else if (S_ISDIR(st.st_mode))
			rc = copy_tree_overwrite(sp, dp);
		else
			rc = copy_file_overwrite(sp, dp);
		free(sp);
		free(dp);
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
		snprintf(cand, sizeof(cand), "%.*s/%s", (int)(n ? n : 1),
		         n ? p : ".", name);
		if (access(cand, X_OK) == 0)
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
	char *tmpl;
	size_t n;

	if (!tmp || !*tmp)
		tmp = "/tmp";
	tmpl = pathf("%s/%s.XXXXXX", tmp, prefix);
	n = strlen(tmpl);
	while (n > 1 && tmpl[n - 1] == '/')
		tmpl[--n] = '\0';
	if (!mkdtemp(tmpl)) {
		free(tmpl);
		return NULL;
	}
	return tmpl;
}

static int
wait_child(pid_t pid)
{
	int status;

	while (waitpid(pid, &status, 0) < 0)
		if (errno != EINTR)
			return 127;
	return WIFEXITED(status) ? WEXITSTATUS(status) :
	                           128 + WTERMSIG(status);
}

static char **
build_clean_env(const struct theme_ctx *ctx)
{
	static const char *const drop[] = {
		"MAK4_LOOK_AND_FEEL=", "MAK4_THEME=",
		"MAK4_COLOR_SCHEME=",  "MAK4_ICON_THEME=",
		"MAK4_BUILT=",         "MAK4_ROOT=",
		"MAK4_DATA_DIR=",      "MAK4_VENDOR_DIR=",
	};
	struct vec env = { 0 };
	size_t i, j;

	for (i = 0; environ[i]; i++) {
		int skip = 0;

		for (j = 0; j < LEN(drop); j++)
			if (mak4_starts(environ[i], drop[j])) {
				skip = 1;
				break;
			}
		if (!skip)
			vpush(&env, environ[i]);
	}
	vpush(&env, "MAK4_BUILT=1");
	vpushf(&env, "MAK4_ROOT=%s", ctx->root);
	vpushf(&env, "MAK4_DATA_DIR=%s", ctx->data_dir);
	vpush(&env, "MAK4_VENDOR_DIR=");
	return vargv(&env);
}

static void
free_env(char **envp)
{
	size_t i;

	if (!envp)
		return;
	for (i = 0; envp[i]; i++)
		free(envp[i]);
	free(envp);
}

static int
run_cmd_logged(char *const argv[], char *const envp[], const char *log_path,
               int verbose)
{
	posix_spawn_file_actions_t act;
	posix_spawnattr_t attr;
	int act_ok = 0, attr_ok = 0, err;
	pid_t pid = -1;
	int rc;

	if ((err = posix_spawn_file_actions_init(&act)))
		goto fail;
	act_ok = 1;
	if ((err = posix_spawn_file_actions_addopen(&act, STDIN_FILENO,
	                                            "/dev/null", O_RDONLY, 0)))
		goto fail;
	if (verbose || !log_path) {
		if ((err = posix_spawn_file_actions_addinherit_np(
			     &act, STDOUT_FILENO)) ||
		    (err = posix_spawn_file_actions_addinherit_np(
			     &act, STDERR_FILENO)))
			goto fail;
	} else {
		if ((err = posix_spawn_file_actions_addopen(
			     &act, STDOUT_FILENO, log_path,
			     O_WRONLY | O_CREAT | O_TRUNC, 0644)) ||
		    (err = posix_spawn_file_actions_adddup2(
			     &act, STDOUT_FILENO, STDERR_FILENO)))
			goto fail;
	}
	if ((err = posix_spawnattr_init(&attr)))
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
	if (err) {
		if (!verbose && log_path)
			fprintf(stderr, "%s: %s\n", argv[0], strerror(err));
		return 127;
	}
	rc = wait_child(pid);
	if (rc != 0 && !verbose && log_path) {
		char *out = read_text(log_path);

		if (nonempty(out)) {
			fputs(out, stderr);
			if (out[strlen(out) - 1] != '\n')
				fputc('\n', stderr);
		}
		free(out);
	}
	return rc;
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
	size_t i, j;

	if (!doc)
		return;
	for (i = 0; i < doc->n; i++) {
		free(doc->groups[i].name);
		for (j = 0; j < doc->groups[i].n; j++) {
			free(doc->groups[i].kvs[j].key);
			free(doc->groups[i].kvs[j].val);
		}
		free(doc->groups[i].kvs);
	}
	free(doc->groups);
	free(doc);
}

static void
ini_set(struct ini_doc *doc, const char *gname, const char *key,
        const char *val)
{
	struct ini_group *grp = NULL;
	size_t i;

	for (i = 0; i < doc->n; i++)
		if (!strcmp(doc->groups[i].name, gname)) {
			grp = &doc->groups[i];
			break;
		}
	if (!grp) {
		doc->groups = erealloc(doc->groups,
		                       (doc->n + 1) * sizeof(*doc->groups));
		grp = &doc->groups[doc->n++];
		grp->name = copy_string(gname);
		grp->kvs = NULL;
		grp->n = 0;
	}
	for (i = 0; i < grp->n; i++)
		if (!strcmp(grp->kvs[i].key, key)) {
			free(grp->kvs[i].val);
			grp->kvs[i].val = copy_string(val);
			return;
		}
	grp->kvs = erealloc(grp->kvs, (grp->n + 1) * sizeof(*grp->kvs));
	grp->kvs[grp->n].key = copy_string(key);
	grp->kvs[grp->n].val = copy_string(val);
	grp->n++;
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
		ini_set(doc, cur, trim_span(s), trim_span(eq + 1));
	}
	free(text);
	return doc;
}

static const char *
ini_get(const struct ini_doc *doc, const char *group, const char *key)
{
	size_t i, j;

	if (!doc)
		return NULL;
	for (i = 0; i < doc->n; i++) {
		if (strcmp(doc->groups[i].name, group))
			continue;
		for (j = 0; j < doc->groups[i].n; j++)
			if (!strcmp(doc->groups[i].kvs[j].key, key))
				return nonempty(doc->groups[i].kvs[j].val) ?
				               doc->groups[i].kvs[j].val :
				               NULL;
	}
	return NULL;
}

static void
jfree(struct jval *v)
{
	size_t i;

	if (!v)
		return;
	free(v->sval);
	if (v->type == J_OBJ)
		for (i = 0; i < v->n; i++) {
			free(v->keys[i]);
			jfree(v->elems[i]);
		}
	else if (v->type == J_ARR)
		for (i = 0; i < v->n; i++)
			jfree(v->elems[i]);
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
	char c;

	if (cp < 0x80) {
		c = (char)cp;
		sb_add(b, &c, 1);
	} else if (cp < 0x800) {
		c = (char)(0xc0 | (cp >> 6));
		sb_add(b, &c, 1);
		c = (char)(0x80 | (cp & 0x3f));
		sb_add(b, &c, 1);
	} else if (cp < 0x10000) {
		c = (char)(0xe0 | (cp >> 12));
		sb_add(b, &c, 1);
		c = (char)(0x80 | ((cp >> 6) & 0x3f));
		sb_add(b, &c, 1);
		c = (char)(0x80 | (cp & 0x3f));
		sb_add(b, &c, 1);
	} else {
		c = (char)(0xf0 | (cp >> 18));
		sb_add(b, &c, 1);
		c = (char)(0x80 | ((cp >> 12) & 0x3f));
		sb_add(b, &c, 1);
		c = (char)(0x80 | ((cp >> 6) & 0x3f));
		sb_add(b, &c, 1);
		c = (char)(0x80 | (cp & 0x3f));
		sb_add(b, &c, 1);
	}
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
		v <<= 4;
		if (c >= '0' && c <= '9')
			v += (unsigned)(c - '0');
		else if (c >= 'a' && c <= 'f')
			v += (unsigned)(c - 'a' + 10);
		else
			v += (unsigned)(c - 'A' + 10);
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
		if (*p == '\\') {
			p++;
			if (*p == '"' || *p == '\\' || *p == '/')
				sb_addc(&b, *p++);
			else if (*p == 'b') {
				sb_addc(&b, '\b');
				p++;
			} else if (*p == 'f') {
				sb_addc(&b, '\f');
				p++;
			} else if (*p == 'n') {
				sb_addc(&b, '\n');
				p++;
			} else if (*p == 'r') {
				sb_addc(&b, '\r');
				p++;
			} else if (*p == 't') {
				sb_addc(&b, '\t');
				p++;
			} else if (*p == 'u') {
				unsigned cp, lo;

				if (!parse_hex4(p + 1, &cp)) {
					free(b.data);
					return NULL;
				}
				p += 5;
				if (cp >= 0xd800 && cp <= 0xdbff &&
				    p[0] == '\\' && p[1] == 'u' &&
				    parse_hex4(p + 2, &lo) && lo >= 0xdc00 &&
				    lo <= 0xdfff) {
					cp = 0x10000 + ((cp - 0xd800) << 10) +
					     (lo - 0xdc00);
					p += 6;
				}
				sb_utf8(&b, cp);
			} else {
				free(b.data);
				return NULL;
			}
		} else {
			sb_addc(&b, *p++);
		}
	}
	if (*p != '"') {
		free(b.data);
		return NULL;
	}
	*out = b.data;
	return p + 1;
}

static const char *jparse_val(const char *p, struct jval **out);

static const char *
jparse_arr(const char *p, struct jval **out)
{
	struct jval *v = ecalloc(1, sizeof(*v));

	v->type = J_ARR;
	p = jskip(p + 1);
	if (*p == ']') {
		*out = v;
		return p + 1;
	}
	for (;;) {
		struct jval *elem = NULL;

		if (!(p = jparse_val(p, &elem))) {
			jfree(v);
			return NULL;
		}
		v->elems = erealloc(v->elems, (v->n + 1) * sizeof(*v->elems));
		v->elems[v->n++] = elem;
		p = jskip(p);
		if (*p == ']') {
			*out = v;
			return p + 1;
		}
		if (*p != ',') {
			jfree(v);
			return NULL;
		}
		p = jskip(p + 1);
	}
}

static const char *
jparse_obj(const char *p, struct jval **out)
{
	struct jval *v = ecalloc(1, sizeof(*v));

	v->type = J_OBJ;
	p = jskip(p + 1);
	if (*p == '}') {
		*out = v;
		return p + 1;
	}
	for (;;) {
		char *key = NULL;
		struct jval *val = NULL;
		size_t i;
		int replaced = 0;

		p = jskip(p);
		if (!(p = jparse_str(p, &key))) {
			jfree(v);
			return NULL;
		}
		p = jskip(p);
		if (*p != ':') {
			free(key);
			jfree(v);
			return NULL;
		}
		if (!(p = jparse_val(p + 1, &val))) {
			free(key);
			jfree(v);
			return NULL;
		}
		for (i = 0; i < v->n; i++)
			if (!strcmp(v->keys[i], key)) {
				jfree(v->elems[i]);
				v->elems[i] = val;
				free(key);
				replaced = 1;
				break;
			}
		if (!replaced) {
			v->keys = erealloc(v->keys,
			                   (v->n + 1) * sizeof(*v->keys));
			v->elems = erealloc(v->elems,
			                    (v->n + 1) * sizeof(*v->elems));
			v->keys[v->n] = key;
			v->elems[v->n] = val;
			v->n++;
		}
		p = jskip(p);
		if (*p == '}') {
			*out = v;
			return p + 1;
		}
		if (*p != ',') {
			jfree(v);
			return NULL;
		}
		p++;
	}
}

static const char *
jparse_val(const char *p, struct jval **out)
{
	p = jskip(p);
	if (!*p)
		return NULL;
	if (*p == '"') {
		char *s = NULL;
		struct jval *v;

		if (!(p = jparse_str(p, &s)))
			return NULL;
		v = ecalloc(1, sizeof(*v));
		v->type = J_STR;
		v->sval = s;
		*out = v;
		return p;
	}
	if (*p == '{')
		return jparse_obj(p, out);
	if (*p == '[')
		return jparse_arr(p, out);
	if (!strncmp(p, "true", 4)) {
		struct jval *v = ecalloc(1, sizeof(*v));

		v->type = J_BOOL;
		v->bval = 1;
		*out = v;
		return p + 4;
	}
	if (!strncmp(p, "false", 5)) {
		struct jval *v = ecalloc(1, sizeof(*v));

		v->type = J_BOOL;
		v->bval = 0;
		*out = v;
		return p + 5;
	}
	if (!strncmp(p, "null", 4)) {
		struct jval *v = ecalloc(1, sizeof(*v));

		v->type = J_NULL;
		*out = v;
		return p + 4;
	}
	{
		char *end = NULL;
		double d = strtod(p, &end);
		struct jval *v;

		if (end == p)
			return NULL;
		v = ecalloc(1, sizeof(*v));
		v->type = J_NUM;
		v->nval = d;
		v->sval = emalloc((size_t)(end - p) + 1);
		memcpy(v->sval, p, (size_t)(end - p));
		v->sval[end - p] = '\0';
		*out = v;
		return end;
	}
}

static struct jval *
json_decode(const char *text)
{
	struct jval *root = NULL;
	const char *p;

	if (!text)
		return NULL;
	if (!(p = jparse_val(text, &root)))
		return NULL;
	p = jskip(p);
	if (*p != '\0') {
		jfree(root);
		return NULL;
	}
	return root;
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

static void
json_set(struct jval *obj, const char *key, struct jval *val)
{
	size_t i;

	for (i = 0; i < obj->n; i++)
		if (!strcmp(obj->keys[i], key)) {
			jfree(obj->elems[i]);
			obj->elems[i] = val;
			return;
		}
	obj->keys = erealloc(obj->keys, (obj->n + 1) * sizeof(*obj->keys));
	obj->elems = erealloc(obj->elems, (obj->n + 1) * sizeof(*obj->elems));
	obj->keys[obj->n] = copy_string(key);
	obj->elems[obj->n] = val;
	obj->n++;
}

static struct jval *
json_rgb_array(const double rgb[3])
{
	struct jval *arr = ecalloc(1, sizeof(*arr));
	int i;

	arr->type = J_ARR;
	arr->n = 3;
	arr->elems = ecalloc(3, sizeof(*arr->elems));
	for (i = 0; i < 3; i++) {
		struct jval *n = ecalloc(1, sizeof(*n));

		n->type = J_NUM;
		n->nval = rgb[i];
		arr->elems[i] = n;
	}
	return arr;
}

static void
json_esc_str(struct str_buf *b, const char *s)
{
	const unsigned char *p = (const unsigned char *)s;

	sb_addc(b, '"');
	for (; *p; p++) {
		if (*p == '\\')
			sb_adds(b, "\\\\");
		else if (*p == '"')
			sb_adds(b, "\\\"");
		else if (*p == '\b')
			sb_adds(b, "\\b");
		else if (*p == '\f')
			sb_adds(b, "\\f");
		else if (*p == '\n')
			sb_adds(b, "\\n");
		else if (*p == '\r')
			sb_adds(b, "\\r");
		else if (*p == '\t')
			sb_adds(b, "\\t");
		else if (*p < 0x20) {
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
sb_indent(struct str_buf *b, int level)
{
	int i;

	for (i = 0; i < level; i++)
		sb_adds(b, "  ");
}

static void
json_write(struct str_buf *b, const struct jval *v, int indent)
{
	size_t i;

	if (!v || v->type == J_NULL) {
		sb_adds(b, "null");
		return;
	}
	if (v->type == J_BOOL) {
		sb_adds(b, v->bval ? "true" : "false");
		return;
	}
	if (v->type == J_NUM) {
		if (v->sval) {
			sb_adds(b, v->sval);
		} else {
			char buf[64];

			snprintf(buf, sizeof(buf), "%.16g", v->nval);
			sb_adds(b, buf);
		}
		return;
	}
	if (v->type == J_STR) {
		json_esc_str(b, v->sval ? v->sval : "");
		return;
	}
	if (v->type == J_ARR) {
		int simple = 1;

		if (v->n == 0) {
			sb_adds(b, "[]");
			return;
		}
		for (i = 0; i < v->n; i++)
			if (v->elems[i]->type == J_ARR ||
			    v->elems[i]->type == J_OBJ) {
				simple = 0;
				break;
			}
		if (simple && v->n <= 4) {
			sb_addc(b, '[');
			for (i = 0; i < v->n; i++) {
				if (i > 0)
					sb_adds(b, ", ");
				json_write(b, v->elems[i], 0);
			}
			sb_addc(b, ']');
			return;
		}
		sb_adds(b, "[\n");
		for (i = 0; i < v->n; i++) {
			sb_indent(b, indent + 1);
			json_write(b, v->elems[i], indent + 1);
			if (i + 1 < v->n)
				sb_addc(b, ',');
			sb_addc(b, '\n');
		}
		sb_indent(b, indent);
		sb_addc(b, ']');
		return;
	}
	if (v->n == 0) {
		sb_adds(b, "{}");
		return;
	}
	sb_adds(b, "{\n");
	for (i = 0; i < v->n; i++) {
		sb_indent(b, indent + 1);
		json_esc_str(b, v->keys[i]);
		sb_adds(b, ": ");
		json_write(b, v->elems[i], indent + 1);
		if (i + 1 < v->n)
			sb_addc(b, ',');
		sb_addc(b, '\n');
	}
	sb_indent(b, indent);
	sb_addc(b, '}');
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
parse_accent_spec(const char *raw, int *has_accent, char hex_out[8],
                  int rgb_out[3])
{
	if (!raw || !*raw || !strcasecmp(raw, "none")) {
		*has_accent = 0;
		hex_out[0] = '\0';
		rgb_out[0] = rgb_out[1] = rgb_out[2] = 0;
		return 0;
	}
	if (raw[0] == '#' && strlen(raw) == 7) {
		unsigned r, g, b;
		int i;

		for (i = 1; i < 7; i++)
			if (!isxdigit((unsigned char)raw[i]))
				return -1;
		if (sscanf(raw + 1, "%2x%2x%2x", &r, &g, &b) != 3)
			return -1;
		rgb_out[0] = (int)r;
		rgb_out[1] = (int)g;
		rgb_out[2] = (int)b;
		snprintf(hex_out, 8, "#%02x%02x%02x", r, g, b);
		*has_accent = 1;
		return 0;
	}
	{
		int r, g, b;
		char tail = '\0';

		if (sscanf(raw, " %d , %d , %d %c", &r, &g, &b, &tail) == 3 &&
		    r >= 0 && r <= 255 && g >= 0 && g <= 255 && b >= 0 &&
		    b <= 255) {
			rgb_out[0] = r;
			rgb_out[1] = g;
			rgb_out[2] = b;
			snprintf(hex_out, 8, "#%02x%02x%02x", (unsigned)r,
			         (unsigned)g, (unsigned)b);
			*has_accent = 1;
			return 0;
		}
	}
	return -1;
}

static int
parse_rgb_val(const char *s, double out[3])
{
	int r, g, b;
	char tail = '\0';

	if (!s || sscanf(s, " %d , %d , %d %c", &r, &g, &b, &tail) != 3)
		return 0;
	if (r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255)
		return 0;
	out[0] = (double)r / 255.0;
	out[1] = (double)g / 255.0;
	out[2] = (double)b / 255.0;
	return 1;
}

static int
ini_rgb(struct ini_doc **inis, size_t n, const char *group, const char *key,
        double out[3])
{
	size_t i;

	for (i = 0; i < n; i++) {
		const char *val = ini_get(inis[i], group, key);

		if (parse_rgb_val(val, out))
			return 1;
	}
	return 0;
}

static int
is_plasma_theme_dir(const char *dir)
{
	char *p1, *p2, *p3, *p4;
	int ok;

	if (!is_dir(dir))
		return 0;
	p1 = pathf("%s/widgets", dir);
	p2 = pathf("%s/solid", dir);
	p3 = pathf("%s/colors", dir);
	p4 = pathf("%s/plasmarc", dir);
	ok = is_dir(p1) || is_dir(p2) || is_file(p3) || is_file(p4);
	free(p1);
	free(p2);
	free(p3);
	free(p4);
	return ok;
}

static int
is_aurorae_dir(const char *dir)
{
	char *p1, *p2;
	int ok;

	if (!is_dir(dir))
		return 0;
	p1 = pathf("%s/close.svg", dir);
	p2 = pathf("%s/close.svgz", dir);
	ok = is_file(p1) || is_file(p2);
	free(p1);
	free(p2);
	return ok;
}

static int
is_lnf_dir(const char *dir)
{
	char *p1, *p2, *p3;
	int ok;

	if (!is_dir(dir))
		return 0;
	p1 = pathf("%s/contents/defaults", dir);
	p2 = pathf("%s/metadata.json", dir);
	p3 = pathf("%s/metadata.desktop", dir);
	ok = is_file(p1) || is_file(p2) || is_file(p3);
	free(p1);
	free(p2);
	free(p3);
	return ok;
}

static char *
find_plasma_dir(const struct theme_ctx *ctx, const char *name)
{
	char *p;
	size_t i;

	if (!nonempty(name))
		return NULL;
	p = abs_under(ctx->root, name);
	if (p && is_plasma_theme_dir(p))
		return p;
	free(p);
	for (i = 0; i < ctx->search_dirs.n; i++) {
		char *cand = pathf("%s/plasma/desktoptheme/%s",
		                   ctx->search_dirs.v[i], name);

		if (is_plasma_theme_dir(cand))
			return cand;
		free(cand);
	}
	return NULL;
}

static char *
find_lnf_dir(const struct theme_ctx *ctx, const char *name)
{
	size_t i;

	if (!nonempty(name))
		return NULL;
	for (i = 0; i < ctx->search_dirs.n; i++) {
		char *cand = pathf("%s/plasma/look-and-feel/%s",
		                   ctx->search_dirs.v[i], name);
		char *def = pathf("%s/contents/defaults", cand);
		int ok = is_file(def);

		free(def);
		if (ok)
			return cand;
		free(cand);
	}
	return NULL;
}

static char *
find_color_file(const struct theme_ctx *ctx, const char *name)
{
	char *p;
	size_t i;

	if (!nonempty(name))
		return NULL;
	p = abs_under(ctx->root, name);
	if (p && is_file(p))
		return p;
	free(p);
	for (i = 0; i < ctx->search_dirs.n; i++) {
		char *cand = pathf("%s/color-schemes/%s.colors",
		                   ctx->search_dirs.v[i], name);

		if (is_file(cand))
			return cand;
		free(cand);
	}
	return NULL;
}

static char *
find_icon_dir(const struct theme_ctx *ctx, const char *name)
{
	char *p, *idx;
	int oxy;
	size_t i;

	if (!nonempty(name))
		return NULL;
	p = abs_under(ctx->root, name);
	if (p) {
		idx = pathf("%s/index.theme", p);
		if (is_file(idx)) {
			free(idx);
			return p;
		}
		free(idx);
		free(p);
	}
	oxy = !strcmp(name, "oxygen") || !strcmp(name, "oxygen-icons");
	for (i = 0; i < ctx->search_dirs.n; i++) {
		char *cand = pathf("%s/icons/%s", ctx->search_dirs.v[i], name);

		idx = pathf("%s/index.theme", cand);
		if (is_file(idx)) {
			free(idx);
			return cand;
		}
		free(idx);
		free(cand);
		if (oxy) {
			cand = pathf("%s/icons/oxygen", ctx->search_dirs.v[i]);
			idx = pathf("%s/index.theme", cand);
			if (is_file(idx)) {
				free(idx);
				return cand;
			}
			free(idx);
			free(cand);
		}
	}
	return NULL;
}

static char *
find_aurorae_dir(const struct theme_ctx *ctx, const char *name)
{
	static const char *const subs[2] = { "aurorae/themes", "aurorae" };
	char *p;
	size_t i, j;

	if (!nonempty(name))
		return NULL;
	p = abs_under(ctx->root, name);
	if (p && is_aurorae_dir(p))
		return p;
	free(p);
	for (i = 0; i < ctx->search_dirs.n; i++)
		for (j = 0; j < 2; j++) {
			char *cand = pathf("%s/%s/%s", ctx->search_dirs.v[i],
			                   subs[j], name);

			if (is_aurorae_dir(cand))
				return cand;
			free(cand);
		}
	return NULL;
}

static const struct theme_preset *
find_preset(const char *name)
{
	size_t i;

	for (i = 0; i < LEN(presets); i++)
		if (!strcmp(presets[i].name, name))
			return &presets[i];
	return NULL;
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
	char *bdir = pathf("%s/icons/breeze", kde_dir);
	char *ddir = pathf("%s/icons/breeze-dark", kde_dir);
	char *p_common, *p_bhead, *p_dhead, *common, *bhead, *dhead;
	struct vec entries;
	size_t i, j;
	int ok = 1;

	mkdir_p(bdir);
	mkdir_p(ddir);
	p_common = pathf("%s/commonthemeinfo.theme.in", src_icons);
	p_bhead = pathf("%s/breeze.theme.in", src_icons);
	p_dhead = pathf("%s/breeze-dark.theme.in", src_icons);
	common = read_text(p_common);
	bhead = read_text(p_bhead);
	dhead = read_text(p_dhead);
	if (bhead) {
		char *idx = pathf("%s/index.theme", bdir);
		char *body = pathf("%s\n%s", bhead, common ? common : "");

		if (write_atomic(idx, body) < 0)
			ok = 0;
		free(body);
		free(idx);
	} else {
		char *sidx = pathf("%s/index.theme", src_icons);
		char *didx = pathf("%s/index.theme", bdir);

		if (is_file(sidx) && copy_file_overwrite(sidx, didx) < 0)
			ok = 0;
		free(sidx);
		free(didx);
	}
	if (dhead) {
		char *idx = pathf("%s/index.theme", ddir);
		char *body = pathf("%s\n%s", dhead, common ? common : "");

		if (write_atomic(idx, body) < 0)
			ok = 0;
		free(body);
		free(idx);
	} else if (src_dark) {
		char *sidx = pathf("%s/index.theme", src_dark);
		char *didx = pathf("%s/index.theme", ddir);

		if (is_file(sidx) && copy_file_overwrite(sidx, didx) < 0)
			ok = 0;
		free(sidx);
		free(didx);
	}
	free(p_common);
	free(p_bhead);
	free(p_dhead);
	free(common);
	free(bhead);
	free(dhead);
	if (list_entries(src_icons, 1, &entries) == 0) {
		for (i = 0; i < entries.n && ok; i++) {
			char *sp = pathf("%s/%s", src_icons, entries.v[i]);
			char *dp = pathf("%s/%s", bdir, entries.v[i]);

			if (copy_tree_overwrite(sp, dp) < 0)
				ok = 0;
			free(sp);
			free(dp);
		}
		vfree(&entries);
	}
	if (ok && src_dark && is_dir(src_dark) &&
	    copy_tree_overwrite(src_dark, ddir) < 0)
		ok = 0;
	for (i = 0; i < LEN(lic_names); i++) {
		const char *bases[2];

		bases[0] = copy_src;
		bases[1] = src_icons;
		for (j = 0; j < 2; j++) {
			char *src = bases[j] ? pathf("%s/%s", bases[j],
			                             lic_names[i]) :
			                       NULL;

			if (src && is_file(src)) {
				char *db = pathf("%s/%s", bdir, lic_names[i]);
				char *dd = pathf("%s/%s", ddir, lic_names[i]);

				copy_file_overwrite(src, db);
				copy_file_overwrite(src, dd);
				free(db);
				free(dd);
			}
			free(src);
		}
	}
	free(bdir);
	free(ddir);
	return ok;
}

static int
install_desktopthemes(const char *src_dir, const char *kde_dir)
{
	char *dst_root;
	struct vec entries;
	size_t i;
	int ok = 1;

	if (!is_dir(src_dir))
		return 0;
	dst_root = pathf("%s/plasma/desktoptheme", kde_dir);
	mkdir_p(dst_root);
	if (list_entries(src_dir, 1, &entries) == 0) {
		for (i = 0; i < entries.n && ok; i++) {
			char *full = pathf("%s/%s", src_dir, entries.v[i]);

			if (is_plasma_theme_dir(full)) {
				char *dst =
					pathf("%s/%s", dst_root, entries.v[i]);

				mak4_remove_tree(dst, 0);
				if (copy_tree_overwrite(full, dst) < 0)
					ok = 0;
				free(dst);
			}
			free(full);
		}
		vfree(&entries);
	}
	free(dst_root);
	return ok;
}

static void
install_color_schemes(const char *src_dir, const char *kde_dir)
{
	char *dst_root;
	struct vec entries;
	size_t i;

	if (!is_dir(src_dir))
		return;
	dst_root = pathf("%s/color-schemes", kde_dir);
	mkdir_p(dst_root);
	if (list_entries(src_dir, 0, &entries) == 0) {
		for (i = 0; i < entries.n; i++) {
			if (!has_suffix(entries.v[i], ".colors"))
				continue;
			{
				char *sp =
					pathf("%s/%s", src_dir, entries.v[i]);
				char *dp =
					pathf("%s/%s", dst_root, entries.v[i]);

				copy_file_overwrite(sp, dp);
				free(sp);
				free(dp);
			}
		}
		vfree(&entries);
	}
	free(dst_root);
}

static void
install_lookandfeel(const char *src_dir, const char *kde_dir,
                    int ensure_desktop)
{
	char *dst_root;
	struct vec entries;
	size_t i;

	if (!is_dir(src_dir))
		return;
	dst_root = pathf("%s/plasma/look-and-feel", kde_dir);
	mkdir_p(dst_root);
	if (list_entries(src_dir, 1, &entries) == 0) {
		for (i = 0; i < entries.n; i++) {
			char *full = pathf("%s/%s", src_dir, entries.v[i]);
			char *dst;

			if (ensure_desktop &&
			    !has_suffix(entries.v[i], ".desktop"))
				dst = pathf("%s/%s.desktop", dst_root,
				            entries.v[i]);
			else
				dst = pathf("%s/%s", dst_root, entries.v[i]);
			mak4_remove_tree(dst, 0);
			copy_tree_overwrite(full, dst);
			free(dst);
			free(full);
		}
		vfree(&entries);
	}
	free(dst_root);
}

static int
install_extracted_source(const char *name, const char *top,
                         const char *kde_dir)
{
	if (!strcmp(name, "libplasma")) {
		char *p1 = pathf("%s/src/desktoptheme", top);
		char *p2 = pathf("%s/desktoptheme", top);
		int ok = install_desktopthemes(is_dir(p1) ? p1 : p2, kde_dir);

		free(p1);
		free(p2);
		return ok;
	}
	if (!strcmp(name, "breeze")) {
		char *cdir = pathf("%s/colors", top);
		char *ldir = pathf("%s/lookandfeel", top);
		char *ddir = pathf("%s/desktoptheme", top);

		install_color_schemes(cdir, kde_dir);
		install_lookandfeel(ldir, kde_dir, 1);
		install_desktopthemes(ddir, kde_dir);
		free(cdir);
		free(ldir);
		free(ddir);
		return 1;
	}
	if (!strcmp(name, "breeze-icons")) {
		char *p1 = pathf("%s/icons", top);
		const char *src = is_dir(p1) ? p1 : top;
		char *tin = pathf("%s/breeze.theme.in", src);
		char *idx = pathf("%s/index.theme", src);
		char *dsrc = pathf("%s/icons-dark", top);
		int ok = 0;

		if (is_file(tin) || is_file(idx))
			ok = stage_breeze_icons(
				src, is_dir(dsrc) ? dsrc : NULL, top, kde_dir);
		free(p1);
		free(tin);
		free(idx);
		free(dsrc);
		return ok;
	}
	if (!strcmp(name, "oxygen")) {
		char *ddir = pathf("%s/desktoptheme", top);
		char *ldir = pathf("%s/lookandfeel", top);
		char *cdir = pathf("%s/color-schemes", top);

		install_desktopthemes(ddir, kde_dir);
		install_lookandfeel(ldir, kde_dir, 0);
		install_color_schemes(cdir, kde_dir);
		free(ddir);
		free(ldir);
		free(cdir);
		return 1;
	}
	if (!strcmp(name, "oxygen-icons")) {
		char *dst_root = pathf("%s/icons/oxygen", kde_dir);
		struct vec entries;
		size_t i;
		int ok = 1;

		mkdir_p(dst_root);
		if (list_entries(top, 0, &entries) == 0) {
			for (i = 0; i < entries.n && ok; i++) {
				char *sp, *dp;
				struct stat st;

				if (!strcmp(entries.v[i], ".git") ||
				    !strcmp(entries.v[i], "autotests") ||
				    !strcmp(entries.v[i], "CMakeLists.txt"))
					continue;
				sp = pathf("%s/%s", top, entries.v[i]);
				dp = pathf("%s/%s", dst_root, entries.v[i]);
				if (lstat(sp, &st) == 0) {
					if (S_ISDIR(st.st_mode))
						ok = copy_tree_overwrite(
							     sp, dp) == 0;
					else
						ok = copy_file_overwrite(
							     sp, dp) == 0;
				}
				free(sp);
				free(dp);
			}
			vfree(&entries);
		}
		free(dst_root);
		return ok;
	}
	return 0;
}

static int
fetch_kde_source(const struct theme_ctx *ctx, const char *name)
{
	const struct kde_source *src = find_tarball(name);
	char *stage, *tgz, *ext, *top = NULL;
	struct vec entries;
	int tty, rc;

	if (!src)
		return errf("no download source for %s", name);
	if (!ctx->kde_dir)
		return errf("cannot locate data directory");
	if (!find_in_path("curl"))
		return errf("curl is required to download KDE theme %s", name);
	if (!(stage = make_stage_dir("mak4-dl")))
		return errf("cannot create download staging directory");
	tgz = pathf("%s/archive.tar.gz", stage);
	ext = pathf("%s/extract", stage);
	mkdir_p(ext);
	printf("Downloading %s %s from invent.kde.org...\n", src->name,
	       src->ver);
	fflush(stdout);
	tty = isatty(STDOUT_FILENO);
	{
		char *curl_tty[7] = {
			"curl",           "-fSL", "--progress-bar", "-o", tgz,
			(char *)src->url, NULL,
		};
		char *curl_quiet[6] = {
			"curl", "-fsSL", "-o", tgz, (char *)src->url, NULL,
		};

		rc = run_cmd_logged(tty ? curl_tty : curl_quiet, NULL, NULL,
		                    1);
	}
	if (rc != 0) {
		mak4_remove_tree(stage, 0);
		free(tgz);
		free(ext);
		free(stage);
		return errf("failed to download %s", src->url);
	}
	{
		char *tar_argv[6] = { "tar", "-xzf", tgz, "-C", ext, NULL };

		rc = run_cmd_logged(tar_argv, NULL, NULL, ctx->verbose);
	}
	if (rc != 0) {
		mak4_remove_tree(stage, 0);
		free(tgz);
		free(ext);
		free(stage);
		return errf("failed to extract %s archive", name);
	}
	if (list_entries(ext, 0, &entries) == 0) {
		if (entries.n == 1) {
			char *cand = pathf("%s/%s", ext, entries.v[0]);

			if (is_dir(cand))
				top = cand;
			else
				free(cand);
		}
		vfree(&entries);
	}
	if (!top)
		top = copy_string(ext);
	rc = install_extracted_source(name, top, ctx->kde_dir);
	mak4_remove_tree(stage, 0);
	free(top);
	free(tgz);
	free(ext);
	free(stage);
	if (!rc)
		return errf("unexpected archive layout for %s", name);
	return 0;
}

static int
ensure_preset_sources(const struct theme_ctx *ctx,
                      const struct theme_preset *preset, int *downloaded_out)
{
	char *disp = display_path(ctx->kde_dir ? ctx->kde_dir : "");
	const char *needed[3];
	size_t n = 0, i;
	int printed_check = 0;

	if (!strcmp(preset->name, "oxygen")) {
		char *pd = find_plasma_dir(ctx, "oxygen");
		char *cf = find_color_file(ctx, preset->scheme);
		char *lf = find_color_file(ctx, preset->light_scheme);
		char *id = find_icon_dir(ctx, preset->icons);
		char *bd = find_plasma_dir(ctx, "breeze");

		if (!pd || !cf || !lf)
			needed[n++] = "oxygen";
		if (!id)
			needed[n++] = "oxygen-icons";
		if (!bd)
			needed[n++] = "libplasma";
		free(pd);
		free(cf);
		free(lf);
		free(id);
		free(bd);
	} else {
		char *bd = find_plasma_dir(ctx, "breeze");
		char *pd = find_plasma_dir(ctx, preset->plasma);
		char *cf = find_color_file(ctx, preset->scheme);
		char *id = find_icon_dir(ctx, preset->icons);

		if (!bd || !pd)
			needed[n++] = "libplasma";
		if (!cf)
			needed[n++] = "breeze";
		if (!id)
			needed[n++] = "breeze-icons";
		free(bd);
		free(pd);
		free(cf);
		free(id);
	}
	for (i = 0; i < n; i++) {
		if (!printed_check) {
			printf("Checking KDE sources in %s...\n", disp);
			fflush(stdout);
			printed_check = 1;
		}
		if (fetch_kde_source(ctx, needed[i]) != 0) {
			free(disp);
			return 1;
		}
	}
	if (downloaded_out)
		*downloaded_out = n > 0;
	if (n == 0) {
		printf("Loading %s sources from %s...\n", preset->name, disp);
		fflush(stdout);
	}
	free(disp);
	return 0;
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
resolve_theme_spec(const char *name, const struct theme_ctx *ctx,
                   int allow_fetch, int *downloaded_out,
                   struct theme_spec **out)
{
	const struct theme_preset *preset = find_preset(name);
	struct theme_spec *spec = ecalloc(1, sizeof(*spec));

	*out = NULL;
	if (downloaded_out)
		*downloaded_out = 0;
	spec->name = copy_string(name);
	if (preset) {
		if (allow_fetch &&
		    ensure_preset_sources(ctx, preset, downloaded_out) != 0) {
			spec_free(spec);
			return -1;
		}
		spec->look_and_feel = copy_string(preset->lnf);
		spec->plasma_theme = copy_string(preset->plasma);
		spec->color_scheme = copy_string(preset->scheme);
		spec->icon_theme = copy_string(preset->icons);
		spec->plasma_dir = find_plasma_dir(ctx, preset->plasma);
		spec->color_file = find_color_file(ctx, preset->scheme);
		if (preset->light_scheme) {
			char *lf = find_color_file(ctx, preset->light_scheme);

			if (lf) {
				spec->dark_color_file = spec->color_file;
				spec->color_file = lf;
			}
		}
		spec->icon_dir = find_icon_dir(ctx, preset->icons);
	} else {
		char *lnf_dir = find_lnf_dir(ctx, name);

		if (lnf_dir) {
			char *def = pathf("%s/contents/defaults", lnf_dir);
			struct ini_doc *lnf = ini_read(def);
			const char *pt =
				ini_get(lnf, "plasmarc][Theme", "name");
			const char *cs = ini_get(lnf, "kdeglobals][General",
			                         "ColorScheme");
			const char *it =
				ini_get(lnf, "kdeglobals][Icons", "Theme");
			const char *dec = ini_get(
				lnf, "kwinrc][org.kde.kdecoration2", "theme");

			spec->look_and_feel = copy_string(name);
			spec->plasma_theme = copy_string(pt ? pt : name);
			spec->color_scheme = cs ? copy_string(cs) : NULL;
			spec->icon_theme = it ? copy_string(it) : NULL;
			spec->plasma_dir =
				find_plasma_dir(ctx, spec->plasma_theme);
			spec->color_file =
				find_color_file(ctx, spec->color_scheme);
			spec->icon_dir = find_icon_dir(ctx, spec->icon_theme);
			if (dec)
				spec->decoration = find_aurorae_dir(ctx, dec);
			ini_free(lnf);
			free(def);
			free(lnf_dir);
		} else {
			char *pdir = find_plasma_dir(ctx, name);

			if (pdir) {
				char *id = find_icon_dir(ctx, name);
				char *oxy = find_icon_dir(ctx, "oxygen");

				spec->plasma_theme = copy_string(name);
				spec->plasma_dir = pdir;
				spec->color_file = find_color_file(ctx, name);
				if (spec->color_file)
					spec->color_scheme = copy_string(name);
				if (id) {
					spec->icon_theme = copy_string(name);
					spec->icon_dir = id;
				} else if (oxy) {
					spec->icon_theme =
						copy_string("oxygen");
					spec->icon_dir = oxy;
				}
				spec->decoration = find_aurorae_dir(ctx, name);
			} else {
				char *cf = find_color_file(ctx, name);
				struct ini_doc *cur;
				const char *pt, *it;

				if (!cf) {
					spec_free(spec);
					return 1;
				}
				cur = ini_read(ctx->state_file);
				pt = ini_get(cur, "Theme", "plasma_theme");
				it = ini_get(cur, "Theme", "icon_theme");
				spec->scheme_only = 1;
				spec->color_scheme = copy_string(name);
				spec->color_file = cf;
				spec->plasma_theme =
					copy_string(pt ? pt : "oxygen");
				spec->plasma_dir = find_plasma_dir(
					ctx, spec->plasma_theme);
				if (it) {
					spec->icon_dir =
						find_icon_dir(ctx, it);
					if (spec->icon_dir)
						spec->icon_theme =
							copy_string(it);
				}
				if (!spec->icon_dir) {
					spec->icon_dir =
						find_icon_dir(ctx, "oxygen");
					if (spec->icon_dir)
						spec->icon_theme =
							copy_string("oxygen");
				}
				ini_free(cur);
			}
		}
	}
	if (ctx->decoration) {
		char *dec = find_aurorae_dir(ctx, ctx->decoration);

		if (!dec) {
			errf("aurorae decoration not found: %s",
			     ctx->decoration);
			spec_free(spec);
			return -1;
		}
		free(spec->decoration);
		spec->decoration = dec;
	} else if (!spec->decoration && spec->plasma_theme) {
		spec->decoration = find_aurorae_dir(ctx, spec->plasma_theme);
	}
	if (spec->plasma_dir) {
		char *pc = pathf("%s/colors", spec->plasma_dir);

		if (is_file(pc))
			spec->plasma_colors = pc;
		else
			free(pc);
	}
	*out = spec;
	return 0;
}

static char *
resolve_icon_table(const struct theme_ctx *ctx, const struct theme_spec *spec)
{
	const char *iname =
		spec->icon_theme ? path_base(spec->icon_theme) : NULL;
	char *cand;
	size_t i;

	if (iname) {
		cand = pathf("%s/themes/%s.tsv", ctx->root, iname);
		if (is_file(cand))
			return cand;
		free(cand);
		for (i = 0; i < ctx->search_dirs.n; i++) {
			cand = pathf("%s/themes/%s.tsv", ctx->search_dirs.v[i],
			             iname);
			if (is_file(cand))
				return cand;
			free(cand);
		}
	}
	cand = pathf("%s/themes/oxygen.tsv", ctx->root);
	if (is_file(cand))
		return cand;
	free(cand);
	return NULL;
}

static int
copy_plasmarc(const struct theme_ctx *ctx, const struct theme_spec *spec,
              const char *dst_dir)
{
	char *dst = pathf("%s/plasmarc", dst_dir);
	size_t i;

	if (spec->plasma_dir) {
		char *c = pathf("%s/plasmarc", spec->plasma_dir);

		if (is_file(c)) {
			int rc = copy_file_overwrite(c, dst);

			free(c);
			free(dst);
			return rc;
		}
		free(c);
	}
	for (i = 0; i < ctx->search_dirs.n; i++) {
		char *c = pathf("%s/plasma/desktoptheme/breeze/plasmarc",
		                ctx->search_dirs.v[i]);

		if (is_file(c)) {
			int rc = copy_file_overwrite(c, dst);

			free(c);
			free(dst);
			return rc;
		}
		free(c);
	}
	{
		int rc = write_atomic(dst,
		                      "[BlurBehindEffect]\nenabled=true\n");

		free(dst);
		return rc;
	}
}

static void
check_librsvg_hint(const char *log_path)
{
	char *out = read_text(log_path);

	if (out &&
	    (strstr(out, "Library not loaded") || strstr(out, "librsvg") ||
	     strstr(out, "libcairo") || strstr(out, "image not found")))
		fputs("Install librsvg via Homebrew (`brew install librsvg`) "
		      "to export custom or non-default KDE SVG themes.\n",
		      stderr);
	free(out);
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
	char *p1, *p2, *p3, *p4;
	int ok;

	if (!is_dir(dir))
		return 0;
	p1 = pathf("%s/panel/pieces.tsv", dir);
	p2 = pathf("%s/tasks/pieces.tsv", dir);
	p3 = pathf("%s/buttons/close_active@2x.png", dir);
	p4 = pathf("%s/theme.meta", dir);
	ok = is_file(p1) && is_file(p2) && is_file(p3) && is_file(p4);
	free(p1);
	free(p2);
	free(p3);
	free(p4);
	return ok;
}

static int
bundled_oxygen_ready(const struct theme_ctx *ctx)
{
	char *p1 = pathf("%s/assets/panel/pieces.tsv", ctx->root);
	char *p2 = pathf("%s/assets/tasks/pieces.tsv", ctx->root);
	char *p3 = pathf("%s/assets/icons", ctx->root);
	int ok = is_file(p1) && is_file(p2) && is_dir(p3);

	free(p1);
	free(p2);
	free(p3);
	return ok;
}

static int
swap_assets_dir(const struct theme_ctx *ctx, const char *src_dir)
{
	char *stage =
		pathf("%s/.assets-stage.%d", ctx->data_dir, (int)getpid());
	char *old = pathf("%s.old.%d", ctx->assets_dir, (int)getpid());
	int rc = 0;

	mkdir_p(ctx->data_dir);
	mak4_remove_tree(stage, 0);
	mak4_remove_tree(old, 0);
	if (copy_tree_overwrite(src_dir, stage) < 0) {
		mak4_remove_tree(stage, 0);
		rc = -1;
		goto out;
	}
	if (is_dir(ctx->assets_dir) && rename(ctx->assets_dir, old) < 0) {
		mak4_remove_tree(stage, 0);
		rc = -1;
		goto out;
	}
	if (rename(stage, ctx->assets_dir) < 0) {
		if (is_dir(old))
			rename(old, ctx->assets_dir);
		mak4_remove_tree(stage, 0);
		rc = -1;
		goto out;
	}
	mak4_remove_tree(old, 0);
out:
	free(stage);
	free(old);
	return rc;
}

static void
push_pair_fallbacks(struct vec *a, const char *flag, const char *primary,
                    const char *fb1, const char *fb2)
{
	if (fb1 && (!primary || strcmp(fb1, primary) != 0)) {
		vpush(a, flag);
		vpush(a, fb1);
	}
	if (fb2 && (!primary || strcmp(fb2, primary) != 0) &&
	    (!fb1 || strcmp(fb2, fb1) != 0)) {
		vpush(a, flag);
		vpush(a, fb2);
	}
}

static int
export_assets(const struct theme_ctx *ctx, const struct theme_spec *spec,
              const char *cache_dir)
{
	char *bin_panel, *bin_tasks, *bin_btns, *bin_icon;
	char *stage, *log_path, *out_panel, *out_solid, *out_dock, *out_tasks;
	char *out_btns, *out_tray, *out_icons, *meta;
	const char *plasma_in, *plasma_colors, *scheme_colors;
	char **envp;
	int rc = -1;

	if (!ctx->assets_dir)
		return errf("cannot locate data directory");
	bin_panel = pathf("%s/build/panel-export", ctx->root);
	bin_tasks = pathf("%s/build/tasks-export", ctx->root);
	bin_btns =
		pathf("%s/build/%s", ctx->root,
		      spec->decoration ? "aurorae-export" : "buttons-export");
	bin_icon = pathf("%s/build/icon-export", ctx->root);
	if (!is_exec(bin_panel) || !is_exec(bin_tasks) || !is_exec(bin_btns) ||
	    (spec->icon_dir && !is_exec(bin_icon))) {
		errf("missing shipped exporter binary under %s/build",
		     ctx->root);
		free(bin_panel);
		free(bin_tasks);
		free(bin_btns);
		free(bin_icon);
		return -1;
	}
	plasma_in = spec->plasma_dir ? spec->plasma_dir : spec->plasma_theme;
	if (!nonempty(plasma_in)) {
		errf("no Plasma desktop theme resolved for %s", spec->name);
		free(bin_panel);
		free(bin_tasks);
		free(bin_btns);
		free(bin_icon);
		return -1;
	}
	plasma_colors = spec->scheme_only ?
	                        (spec->color_file ? spec->color_file :
	                                            spec->plasma_colors) :
	                        (spec->plasma_colors ? spec->plasma_colors :
	                                               spec->color_file);
	scheme_colors = spec->dark_color_file ?
	                        spec->dark_color_file :
	                        (spec->color_file ? spec->color_file :
	                                            spec->plasma_colors);
	envp = build_clean_env(ctx);
	mkdir_p(ctx->data_dir);
	stage = pathf("%s/.stage.%d", ctx->data_dir, (int)getpid());
	mak4_remove_tree(stage, 0);
	mkdir_p(stage);
	log_path = pathf("%s/.export.log", stage);
	out_panel = pathf("%s/panel", stage);
	out_solid = pathf("%s/panel/solid", stage);
	out_dock = pathf("%s/dock", stage);
	out_tasks = pathf("%s/tasks", stage);
	out_btns = pathf("%s/buttons", stage);
	out_tray = pathf("%s/tray", stage);
	out_icons = pathf("%s/icons", stage);

	/* [1/5] Panel frames */
	puts("[1/5] Exporting panel frames...");
	fflush(stdout);
	{
		struct vec a = { 0 };
		int ok;

		vpush(&a, bin_panel);
		vpush(&a, "--data-dir");
		vpush(&a, ctx->data_dir);
		push_color_flags(&a, ctx, plasma_colors, scheme_colors);
		vpush(&a, plasma_in);
		vpush(&a, out_panel);
		ok = run_cmd_logged(vargv(&a), envp, log_path, ctx->verbose) ==
		     0;
		vfree(&a);
		if (!ok) {
			check_librsvg_hint(log_path);
			errf("panel-export failed for %s", spec->name);
			goto fail;
		}
	}
	{
		struct vec a = { 0 };
		int ok;

		vpush(&a, bin_panel);
		vpush(&a, "--solid");
		vpush(&a, "--data-dir");
		vpush(&a, ctx->data_dir);
		push_color_flags(&a, ctx, plasma_colors, scheme_colors);
		vpush(&a, plasma_in);
		vpush(&a, out_solid);
		ok = run_cmd_logged(vargv(&a), envp, log_path, ctx->verbose) ==
		     0;
		vfree(&a);
		if (!ok) {
			struct vec b = { 0 };

			vpush(&b, bin_panel);
			vpush(&b, "--data-dir");
			vpush(&b, ctx->data_dir);
			push_color_flags(&b, ctx, plasma_colors,
			                 scheme_colors);
			vpush(&b, plasma_in);
			vpush(&b, out_solid);
			ok = run_cmd_logged(vargv(&b), envp, log_path,
			                    ctx->verbose) == 0;
			vfree(&b);
			if (!ok) {
				check_librsvg_hint(log_path);
				errf("panel-export solid failed for %s",
				     spec->name);
				goto fail;
			}
		}
	}
	if (copy_plasmarc(ctx, spec, out_panel) < 0 ||
	    copy_tree_overwrite(out_panel, out_dock) < 0) {
		errf("failed staging dock panel assets");
		goto fail;
	}

	/* [2/5] Task frames */
	puts("[2/5] Exporting task frames...");
	fflush(stdout);
	{
		struct vec a = { 0 };
		int ok;

		vpush(&a, bin_tasks);
		vpush(&a, "--data-dir");
		vpush(&a, ctx->data_dir);
		push_color_flags(&a, ctx, plasma_colors, scheme_colors);
		vpush(&a, plasma_in);
		vpush(&a, out_tasks);
		ok = run_cmd_logged(vargv(&a), envp, log_path, ctx->verbose) ==
		     0;
		vfree(&a);
		if (!ok) {
			check_librsvg_hint(log_path);
			errf("tasks-export failed for %s", spec->name);
			goto fail;
		}
	}

	/* [3/5] Window buttons */
	puts("[3/5] Exporting window buttons...");
	fflush(stdout);
	if (spec->decoration) {
		struct vec a = { 0 };
		int ok;

		vpush(&a, bin_btns);
		push_color_flags(&a, ctx, plasma_colors, scheme_colors);
		vpush(&a, spec->decoration);
		vpush(&a, out_btns);
		ok = run_cmd_logged(vargv(&a), envp, log_path, ctx->verbose) ==
		     0;
		vfree(&a);
		if (!ok) {
			check_librsvg_hint(log_path);
			errf("aurorae-export failed for %s", spec->decoration);
			goto fail;
		}
	} else {
		const char *light_c = spec->color_file ? spec->color_file :
		                                         spec->plasma_colors;
		struct vec a = { 0 };
		int ok;

		vpush(&a, bin_btns);
		vpush(&a, out_btns);
		if (nonempty(light_c)) {
			vpush(&a, light_c);
			if (nonempty(spec->dark_color_file))
				vpush(&a, spec->dark_color_file);
		}
		ok = run_cmd_logged(vargv(&a), envp, log_path, ctx->verbose) ==
		     0;
		vfree(&a);
		if (!ok) {
			errf("buttons-export failed for %s", spec->name);
			goto fail;
		}
	}

	/* [4/5] Tray and app icons */
	puts("[4/5] Exporting tray and app icons...");
	fflush(stdout);
	if (spec->icon_dir) {
		char *table = resolve_icon_table(ctx, spec);
		char *fb_breeze = find_plasma_dir(ctx, "breeze");
		char *fb_oxygen = find_plasma_dir(ctx, "oxygen");
		char *fb_i_breeze = find_icon_dir(ctx, "breeze");
		char *fb_i_oxygen = find_icon_dir(ctx, "oxygen");
		struct vec a = { 0 }, b = { 0 };
		int ok;

		vpush(&a, bin_icon);
		vpush(&a, "tray");
		vpush(&a, "--plasma");
		vpush(&a, plasma_in);
		push_pair_fallbacks(&a, "--fallback-plasma", plasma_in,
		                    fb_breeze, fb_oxygen);
		vpush(&a, "--icons");
		vpush(&a, spec->icon_dir);
		push_pair_fallbacks(&a, "--fallback-icons", spec->icon_dir,
		                    fb_i_breeze, fb_i_oxygen);
		push_color_flags(&a, ctx, plasma_colors, scheme_colors);
		vpush(&a, "--out");
		vpush(&a, out_tray);
		ok = run_cmd_logged(vargv(&a), envp, log_path, ctx->verbose) ==
		     0;
		vfree(&a);
		if (!ok) {
			free(table);
			free(fb_breeze);
			free(fb_oxygen);
			free(fb_i_breeze);
			free(fb_i_oxygen);
			check_librsvg_hint(log_path);
			errf("icon-export tray failed for %s", spec->name);
			goto fail;
		}

		vpush(&b, bin_icon);
		vpush(&b, "icons");
		vpush(&b, "--icons");
		vpush(&b, spec->icon_dir);
		push_pair_fallbacks(&b, "--fallback-icons", spec->icon_dir,
		                    fb_i_breeze, fb_i_oxygen);
		vpush(&b, "--plasma");
		vpush(&b, plasma_in);
		push_color_flags(&b, ctx, plasma_colors, scheme_colors);
		if (table) {
			vpush(&b, "--table");
			vpush(&b, table);
		}
		vpush(&b, "--out");
		vpush(&b, out_icons);
		ok = run_cmd_logged(vargv(&b), envp, log_path, ctx->verbose) ==
		     0;
		vfree(&b);
		free(table);
		free(fb_breeze);
		free(fb_oxygen);
		free(fb_i_breeze);
		free(fb_i_oxygen);
		if (!ok) {
			check_librsvg_hint(log_path);
			errf("icon-export icons failed for %s", spec->name);
			goto fail;
		}
	}

	unlink(log_path);
	meta = pathf("%s/theme.meta", stage);
	{
		char *body = pathf(
			"name=%s\naccent=%s\ndecoration=%s\n"
			"version=%s\n",
			spec->name, ctx->has_accent ? ctx->accent_hex : "",
			spec->decoration ? spec->decoration : "", CACHE_TAG);

		if (write_atomic(meta, body) < 0) {
			free(body);
			free(meta);
			errf("failed writing cache metadata");
			goto fail;
		}
		free(body);
		free(meta);
	}
	if (cache_dir) {
		mkdir_p(ctx->cache_root);
		mak4_remove_tree(cache_dir, 0);
		if (rename(stage, cache_dir) == 0) {
			if (swap_assets_dir(ctx, cache_dir) < 0) {
				errf("cannot install assets from cache");
				goto out;
			}
			rc = 0;
			goto out;
		}
	}
	if (swap_assets_dir(ctx, stage) == 0)
		rc = 0;
	else
		errf("cannot install staged assets");
fail:
	mak4_remove_tree(stage, 0);
out:
	free_env(envp);
	free(bin_panel);
	free(bin_tasks);
	free(bin_btns);
	free(bin_icon);
	free(stage);
	free(log_path);
	free(out_panel);
	free(out_solid);
	free(out_dock);
	free(out_tasks);
	free(out_btns);
	free(out_tray);
	free(out_icons);
	return rc;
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

static void
accent_selection_text(const int rgb[3], double out[3])
{
	double lum = 0.2126 * ((double)rgb[0] / 255.0) +
	             0.7152 * ((double)rgb[1] / 255.0) +
	             0.0722 * ((double)rgb[2] / 255.0);

	if (lum > 0.5) {
		out[0] = 35.0 / 255.0;
		out[1] = 38.0 / 255.0;
		out[2] = 41.0 / 255.0;
	} else {
		out[0] = 1.0;
		out[1] = 1.0;
		out[2] = 1.0;
	}
}

static int
update_one_json(const struct theme_ctx *ctx, const char *dst_path,
                const char *fallback_tpl, const struct theme_spec *spec,
                int allow_tpl_seed)
{
	const char *src_path = is_file(dst_path) ? dst_path : fallback_tpl;
	char *raw;
	struct jval *cfg;
	struct ini_doc *inis[2] = { NULL, NULL };
	size_t ninis = 0, i;
	const char *first, *second;
	double bg[3], fg[3], sel[3], sel_fg[3];
	int have_bg = 0, have_fg = 0, have_sel = 0, have_sel_fg = 0;
	char *encoded;

	if (!nonempty(dst_path))
		return 0;
	if (!is_file(dst_path) && !allow_tpl_seed)
		return 0;
	if (!(raw = read_text(src_path)))
		return errf("missing panel config: %s", src_path);
	cfg = json_decode(raw);
	free(raw);
	if (!cfg || cfg->type != J_OBJ) {
		jfree(cfg);
		return errf("invalid JSON in %s", src_path);
	}
	first = spec->scheme_only ? spec->color_file : spec->plasma_colors;
	second = spec->scheme_only ? spec->plasma_colors : spec->color_file;
	if (nonempty(first) && (inis[ninis] = ini_read(first)))
		ninis++;
	if (nonempty(second) && (!first || strcmp(second, first)) &&
	    (inis[ninis] = ini_read(second)))
		ninis++;
	if (ninis > 0) {
		have_bg = ini_rgb(inis, ninis, "Colors:Window",
		                  "BackgroundNormal", bg) ||
		          ini_rgb(inis, ninis, "Colors:View",
		                  "BackgroundNormal", bg);
		have_fg = ini_rgb(inis, ninis, "Colors:Window",
		                  "ForegroundNormal", fg) ||
		          ini_rgb(inis, ninis, "Colors:View",
		                  "ForegroundNormal", fg);
		have_sel =
			ini_rgb(inis, ninis, "Colors:Selection",
			        "BackgroundNormal", sel) ||
			ini_rgb(inis, ninis, "Colors:Selection",
			        "BackgroundAlternate", sel) ||
			ini_rgb(inis, ninis, "Colors:Window",
			        "DecorationFocus", sel) ||
			ini_rgb(inis, ninis, "WM", "activeBackground", sel) ||
			ini_rgb(inis, ninis, "Colors:Window", "ForegroundLink",
			        sel);
		have_sel_fg = ini_rgb(inis, ninis, "Colors:Selection",
		                      "ForegroundNormal", sel_fg);
		if (!have_sel_fg && have_fg) {
			memcpy(sel_fg, fg, sizeof(fg));
			have_sel_fg = 1;
		}
	} else if (!strcmp(spec->name, "oxygen") && is_file(fallback_tpl)) {
		char *traw = read_text(fallback_tpl);
		struct jval *tcfg = traw ? json_decode(traw) : NULL;

		free(traw);
		if (tcfg && tcfg->type == J_OBJ) {
			have_bg = copy_json_color(tcfg, "background", bg);
			have_fg = copy_json_color(tcfg, "text", fg);
			have_sel = copy_json_color(tcfg, "selection", sel);
			have_sel_fg =
				copy_json_color(tcfg, "selectionText", sel_fg);
		}
		jfree(tcfg);
	}
	for (i = 0; i < ninis; i++)
		ini_free(inis[i]);
	if (ctx->has_accent) {
		sel[0] = (double)ctx->accent_rgb[0] / 255.0;
		sel[1] = (double)ctx->accent_rgb[1] / 255.0;
		sel[2] = (double)ctx->accent_rgb[2] / 255.0;
		have_sel = 1;
		accent_selection_text(ctx->accent_rgb, sel_fg);
		have_sel_fg = 1;
	}
	if (have_bg)
		json_set(cfg, "background", json_rgb_array(bg));
	if (have_fg)
		json_set(cfg, "text", json_rgb_array(fg));
	if (have_sel)
		json_set(cfg, "selection", json_rgb_array(sel));
	if (have_sel_fg)
		json_set(cfg, "selectionText", json_rgb_array(sel_fg));
	encoded = json_encode(cfg);
	jfree(cfg);
	if (write_atomic(dst_path, encoded) < 0) {
		free(encoded);
		return errf("cannot write %s", dst_path);
	}
	free(encoded);
	return 0;
}

static int
update_configs(const struct theme_ctx *ctx, const struct theme_spec *spec)
{
	char *p_tpl = pathf("%s/config/panel.json", ctx->root);
	char *m_tpl = pathf("%s/config/menubar.json", ctx->root);
	int rc;

	if (!nonempty(ctx->panel_json)) {
		free(p_tpl);
		free(m_tpl);
		return errf("cannot locate panel.json");
	}
	rc = update_one_json(ctx, ctx->panel_json, p_tpl, spec, 1);
	if (rc == 0 && nonempty(ctx->menubar_json) &&
	    is_file(ctx->menubar_json))
		rc = update_one_json(ctx, ctx->menubar_json, m_tpl, spec, 0);
	free(p_tpl);
	free(m_tpl);
	return rc;
}

static int
write_theme_state(const struct theme_ctx *ctx, const struct theme_spec *spec)
{
	const char *cf =
		spec->color_file ?
			spec->color_file :
			(spec->plasma_colors ? spec->plasma_colors : "");
	char *body = pathf("[Theme]\n"
	                   "name=%s\n"
	                   "look_and_feel=%s\n"
	                   "plasma_theme=%s\n"
	                   "color_scheme=%s\n"
	                   "color_file=%s\n"
	                   "icon_theme=%s\n"
	                   "decoration=%s\n"
	                   "accent=%s\n",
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
format_ctime_c(time_t sec, char *out, size_t cap)
{
	static const char *const wdays[7] = { "Sun", "Mon", "Tue", "Wed",
	                                      "Thu", "Fri", "Sat" };
	static const char *const mons[12] = { "Jan", "Feb", "Mar", "Apr",
	                                      "May", "Jun", "Jul", "Aug",
	                                      "Sep", "Oct", "Nov", "Dec" };
	struct tm tm;

	if (!localtime_r(&sec, &tm) || tm.tm_wday < 0 || tm.tm_wday > 6 ||
	    tm.tm_mon < 0 || tm.tm_mon > 11)
		return 0;
	snprintf(out, cap, "%s %s %d %02d:%02d:%02d %d", wdays[tm.tm_wday],
	         mons[tm.tm_mon], tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec,
	         tm.tm_year + 1900);
	return 1;
}

static int
panel_pid_alive(const char *path)
{
	char *text = read_text(path), *sp, *end = NULL;
	char now[64];
	long pid;
	struct proc_bsdinfo info;
	size_t len;
	int alive = 0;

	if (!text)
		return 0;
	len = strlen(text);
	while (len > 0 && (text[len - 1] == '\n' || text[len - 1] == '\r'))
		text[--len] = '\0';
	errno = 0;
	pid = strtol(text, &end, 10);
	if (end == text || text[0] < '0' || text[0] > '9' || *end != ' ' ||
	    !end[1] || errno || pid < 1 || pid > INT_MAX) {
		free(text);
		return 0;
	}
	sp = end + 1;
	if (proc_pidinfo((pid_t)pid, PROC_PIDTBSDINFO, 0, &info,
	                 (int)sizeof(info)) == (int)sizeof(info) &&
	    info.pbi_status != SZOMB && info.pbi_uid == getuid() &&
	    format_ctime_c((time_t)info.pbi_start_tvsec, now, sizeof(now)) &&
	    !strcmp(now, sp))
		alive = 1;
	free(text);
	return alive;
}

static int
bar_dir_active(const char *dir)
{
	char *p1 = pathf("%s/restore.pending", dir);
	char *p2 = pathf("%s/host.pid", dir);
	char *p3 = pathf("%s/menus.pid", dir);
	int active = is_file(p1) || panel_pid_alive(p2) || panel_pid_alive(p3);

	free(p1);
	free(p2);
	free(p3);
	return active;
}

static int
mark_exists(const char *dock_state, const char *name)
{
	char *p = pathf("%s/on/%s", dock_state, name);
	int ok = is_file(p);

	free(p);
	return ok;
}

static int
invoke_module(const struct theme_ctx *ctx, const char *mod_a,
              const char *mod_b, const char *verb, const char *log_path)
{
	char *argv[5];
	int n = 0;

	argv[n++] = ctx->self_bin;
	argv[n++] = (char *)mod_a;
	if (mod_b)
		argv[n++] = (char *)mod_b;
	argv[n++] = (char *)verb;
	argv[n] = NULL;
	return run_cmd_logged(argv, NULL, log_path, ctx->verbose);
}

static int
reload_active_modules(const struct theme_ctx *ctx, int *reloaded_out)
{
	struct mod_entry {
		const char *a, *b;
	} active[7];
	size_t n = 0, i;
	char *panel_dir = pathf("%s/panel", ctx->dock_state);
	char *bar_dir = pathf("%s/menu-bar-host", ctx->dock_state);
	char *wb_pid = pathf("%s/window-buttons.pid", ctx->dock_state);
	char *log_path;
	const char *tmp;

	*reloaded_out = 0;
	if (bar_dir_active(panel_dir)) {
		active[n].a = "panel";
		active[n++].b = NULL;
	} else if (bar_dir_active(bar_dir)) {
		active[n].a = "menu-bar";
		active[n++].b = NULL;
	}
	if (mark_exists(ctx->dock_state, "dock-background")) {
		active[n].a = "dock";
		active[n++].b = "background";
	}
	if (mark_exists(ctx->dock_state, "dock-finder-icon")) {
		active[n].a = "dock";
		active[n++].b = "finder-icon";
	}
	if (mark_exists(ctx->dock_state, "dock-trash-icon")) {
		active[n].a = "dock";
		active[n++].b = "trash-icon";
	}
	if (mark_exists(ctx->dock_state, "finder-folder-previews")) {
		active[n].a = "finder";
		active[n++].b = "folder-previews";
	}
	if (mark_exists(ctx->dock_state, "window-buttons") ||
	    panel_pid_alive(wb_pid)) {
		active[n].a = "window-buttons";
		active[n++].b = NULL;
	}
	free(panel_dir);
	free(bar_dir);
	free(wb_pid);
	if (n == 0)
		return 0;
	puts("[5/5] Reloading active modules...");
	fflush(stdout);
	tmp = getenv("TMPDIR");
	log_path = pathf("%s/mak4-theme-reload-%d.log",
	                 nonempty(tmp) ? tmp : "/tmp", (int)getpid());
	for (i = 0; i < n; i++) {
		if (invoke_module(ctx, active[i].a, active[i].b, "off",
		                  log_path) != 0) {
			unlink(log_path);
			free(log_path);
			return errf("reload failed during %s off",
			            active[i].a);
		}
	}
	for (i = 0; i < n; i++) {
		if (invoke_module(ctx, active[i].a, active[i].b, "on",
		                  log_path) != 0) {
			unlink(log_path);
			free(log_path);
			return errf("reload failed during %s on", active[i].a);
		}
	}
	unlink(log_path);
	free(log_path);
	*reloaded_out = 1;
	return 0;
}

static double
elapsed_sec(const struct timespec *start)
{
	struct timespec now;

	if (clock_gettime(CLOCK_MONOTONIC, &now) < 0)
		return 0.0;
	return (double)(now.tv_sec - start->tv_sec) +
	       (double)(now.tv_nsec - start->tv_nsec) / 1e9;
}

static int
cmd_status(const struct theme_ctx *ctx)
{
	static const char *const roles[6] = { "panel",   "dock", "tasks",
	                                      "buttons", "tray", "icons" };
	struct ini_doc *st = ini_read(ctx->state_file), *lnf_ini = NULL;
	const char *env, *name, *lnf, *lnf_p, *lnf_cs, *lnf_ic;
	const char *plasma, *scheme, *icons, *deco, *accent;
	char *lnf_dir, *role_paths[6];
	int any_user = 0, all_user = 1;
	size_t i;

	name = ini_get(st, "Theme", "name");
	env = getenv("MAK4_LOOK_AND_FEEL");
	lnf = nonempty(env) ? env : ini_get(st, "Theme", "look_and_feel");
	if (!nonempty(lnf))
		lnf = "org.kde.oxygen";
	lnf_dir = find_lnf_dir(ctx, lnf);
	if (lnf_dir) {
		char *def = pathf("%s/contents/defaults", lnf_dir);

		lnf_ini = ini_read(def);
		free(def);
		free(lnf_dir);
	}
	lnf_p = ini_get(lnf_ini, "plasmarc][Theme", "name");
	lnf_cs = ini_get(lnf_ini, "kdeglobals][General", "ColorScheme");
	lnf_ic = ini_get(lnf_ini, "kdeglobals][Icons", "Theme");
	env = getenv("MAK4_THEME");
	plasma = nonempty(env) ? env : ini_get(st, "Theme", "plasma_theme");
	if (!nonempty(plasma))
		plasma = lnf_p ? lnf_p : "oxygen";
	env = getenv("MAK4_COLOR_SCHEME");
	scheme = nonempty(env) ? env : ini_get(st, "Theme", "color_scheme");
	if (!nonempty(scheme))
		scheme = lnf_cs ? lnf_cs : "OxygenDark";
	env = getenv("MAK4_ICON_THEME");
	icons = nonempty(env) ? env : ini_get(st, "Theme", "icon_theme");
	if (!nonempty(icons))
		icons = lnf_ic ? lnf_ic : "oxygen";
	deco = ini_get(st, "Theme", "decoration");
	accent = ini_get(st, "Theme", "accent");

	for (i = 0; i < 6; i++) {
		char *u = ctx->assets_dir ?
		                  pathf("%s/%s", ctx->assets_dir, roles[i]) :
		                  NULL;

		if (u && is_dir(u)) {
			role_paths[i] = pathf("%s (user)", u);
			any_user = 1;
		} else {
			role_paths[i] = pathf("%s/assets/%s (bundled)",
			                      ctx->root, roles[i]);
			all_user = 0;
		}
		free(u);
	}
	printf("Theme: %s\n", nonempty(name) ? name : plasma);
	printf("Look-and-Feel: %s\n", lnf);
	printf("Plasma theme: %s\n", plasma);
	printf("Color scheme: %s\n", scheme);
	printf("Icon theme: %s\n", icons);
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
		static const char *const ckeys[4] = { "background", "text",
		                                      "selection",
		                                      "selectionText" };
		char *def_cfg = pathf("%s/config/panel.json", ctx->root);
		const char *cfg_p = (nonempty(ctx->panel_json) &&
		                     is_file(ctx->panel_json)) ?
		                            ctx->panel_json :
		                            def_cfg;
		char *raw = read_text(cfg_p);
		struct jval *cfg = raw ? json_decode(raw) : NULL;

		for (i = 0; i < 6; i++)
			printf("  %s: %s\n", roles[i], role_paths[i]);
		printf("Panel config: %s\n", cfg_p);
		for (i = 0; i < 4; i++) {
			double c[3];

			if (copy_json_color(cfg, ckeys[i], c))
				printf("  %s: [%.4g, %.4g, %.4g]\n", ckeys[i],
				       c[0], c[1], c[2]);
			else
				printf("  %s: unset\n", ckeys[i]);
		}
		jfree(cfg);
		free(raw);
		free(def_cfg);
	}
	for (i = 0; i < 6; i++)
		free(role_paths[i]);
	ini_free(lnf_ini);
	ini_free(st);
	return 0;
}

static void
collect_subdirs(const char *dir, int (*pred)(const char *),
                const char *skip_name, struct vec *set)
{
	struct vec entries;
	size_t i;

	if (!is_dir(dir) || list_entries(dir, 1, &entries) < 0)
		return;
	for (i = 0; i < entries.n; i++) {
		char *full;

		if (skip_name && !strcmp(entries.v[i], skip_name))
			continue;
		full = pathf("%s/%s", dir, entries.v[i]);
		if (!pred || pred(full))
			vec_add_unique(set, entries.v[i]);
		free(full);
	}
	vfree(&entries);
}

static void
print_list_section(const char *title, struct vec *items, int verbose)
{
	size_t i;

	if (items->n > 1)
		qsort(items->v, items->n, sizeof(*items->v), mak4_name_cmp);
	if (verbose) {
		printf("%s:\n", title);
		if (items->n == 0)
			puts("  (none)");
		else
			for (i = 0; i < items->n; i++)
				printf("  %s\n", items->v[i]);
	} else if (items->n > 0) {
		printf("%s: ", title);
		for (i = 0; i < items->n; i++)
			printf("%s%s", i > 0 ? ", " : "", items->v[i]);
		putchar('\n');
	}
}

static int
cmd_list(const struct theme_ctx *ctx)
{
	struct vec desktop = { 0 }, lnf = { 0 }, schemes = { 0 },
		   aurorae = { 0 };
	int inst[LEN(presets)];
	size_t i;

	for (i = 0; i < ctx->search_dirs.n; i++) {
		const char *d = ctx->search_dirs.v[i];
		char *p1 = pathf("%s/plasma/desktoptheme", d);
		char *p2 = pathf("%s/plasma/look-and-feel", d);
		char *p3 = pathf("%s/color-schemes", d);
		char *p4 = pathf("%s/aurorae/themes", d);
		char *p5 = pathf("%s/aurorae", d);
		struct vec cs;
		size_t j;

		collect_subdirs(p1, is_plasma_theme_dir, NULL, &desktop);
		collect_subdirs(p2, is_lnf_dir, NULL, &lnf);
		if (is_dir(p3) && list_entries(p3, 0, &cs) == 0) {
			for (j = 0; j < cs.n; j++)
				if (has_suffix(cs.v[j], ".colors")) {
					size_t n = strlen(cs.v[j]) - 7;
					char *stem = emalloc(n + 1);

					memcpy(stem, cs.v[j], n);
					stem[n] = '\0';
					vec_add_unique(&schemes, stem);
					free(stem);
				}
			vfree(&cs);
		}
		collect_subdirs(p4, is_aurorae_dir, NULL, &aurorae);
		collect_subdirs(p5, is_aurorae_dir, "themes", &aurorae);
		free(p1);
		free(p2);
		free(p3);
		free(p4);
		free(p5);
	}
	for (i = 0; i < LEN(presets); i++) {
		char *bd = find_plasma_dir(ctx, "breeze");
		char *pd = find_plasma_dir(ctx, presets[i].plasma);
		char *id = find_icon_dir(ctx, presets[i].icons);
		char *cf = find_color_file(ctx, presets[i].scheme);

		inst[i] = bd && pd && id && cf;
		free(bd);
		free(pd);
		free(id);
		free(cf);
	}
	if (ctx->verbose) {
		puts("Presets:");
		for (i = 0; i < LEN(presets); i++)
			printf("  %-14s [%s]\n", presets[i].name,
			       inst[i] ? "installed" : "downloadable");
	} else {
		fputs("Presets: ", stdout);
		for (i = 0; i < LEN(presets); i++)
			printf("%s%s [%s]", i > 0 ? ", " : "", presets[i].name,
			       inst[i] ? "installed" : "downloadable");
		putchar('\n');
	}
	print_list_section("Look-and-Feel", &lnf, ctx->verbose);
	print_list_section("Desktop themes", &desktop, ctx->verbose);
	print_list_section("Color schemes", &schemes, ctx->verbose);
	print_list_section("Aurorae decorations", &aurorae, ctx->verbose);
	vfree(&desktop);
	vfree(&lnf);
	vfree(&schemes);
	vfree(&aurorae);
	return 0;
}

static int
cmd_switch(const char *name, const struct theme_ctx *ctx)
{
	struct timespec start;
	const struct theme_preset *preset = find_preset(name);
	struct theme_spec *spec = NULL;
	char *cache_dir = theme_cache_dir(ctx, name);
	int cache_hit, bundled_hit, downloaded = 0, reloaded = 0, rrc;

	clock_gettime(CLOCK_MONOTONIC, &start);
	cache_hit = !ctx->rebuild && cache_dir && cache_is_valid(cache_dir);
	bundled_hit = !ctx->rebuild && !cache_hit && preset &&
	              !strcmp(preset->name, "oxygen") && !ctx->has_accent &&
	              !nonempty(ctx->decoration) && bundled_oxygen_ready(ctx);

	if (cache_hit) {
		char *disp = display_path(ctx->data_dir);

		printf("Loading theme %s from %s...\n", name, disp);
		fflush(stdout);
		free(disp);
		if (swap_assets_dir(ctx, cache_dir) < 0) {
			free(cache_dir);
			return errf("cannot load cached assets");
		}
		rrc = resolve_theme_spec(name, ctx, 0, &downloaded, &spec);
		if (rrc != 0) {
			spec = ecalloc(1, sizeof(*spec));
			spec->name = copy_string(name);
			if (preset) {
				spec->look_and_feel = copy_string(preset->lnf);
				spec->plasma_theme =
					copy_string(preset->plasma);
				spec->color_scheme =
					copy_string(preset->scheme);
				spec->icon_theme = copy_string(preset->icons);
			}
		}
	} else if (bundled_hit) {
		puts("Loading theme oxygen from bundled assets...");
		fflush(stdout);
		if (ctx->assets_dir)
			mak4_remove_tree(ctx->assets_dir, 0);
		rrc = resolve_theme_spec(name, ctx, 0, &downloaded, &spec);
		if (rrc != 0) {
			spec = ecalloc(1, sizeof(*spec));
			spec->name = copy_string("oxygen");
			spec->look_and_feel = copy_string("org.kde.oxygen");
			spec->plasma_theme = copy_string("oxygen");
			spec->color_scheme = copy_string("OxygenDark");
			spec->icon_theme = copy_string("oxygen");
		}
	} else {
		rrc = resolve_theme_spec(name, ctx, 1, &downloaded, &spec);
		if (rrc > 0) {
			free(cache_dir);
			return errf("unknown theme: %s", name);
		}
		if (rrc < 0) {
			free(cache_dir);
			return 1;
		}
		if (export_assets(ctx, spec, cache_dir) < 0) {
			spec_free(spec);
			free(cache_dir);
			return 1;
		}
	}
	puts("[5/5] Applying theme...");
	fflush(stdout);
	if (update_configs(ctx, spec) != 0 ||
	    write_theme_state(ctx, spec) != 0) {
		spec_free(spec);
		free(cache_dir);
		return 1;
	}
	if (!ctx->no_reload && reload_active_modules(ctx, &reloaded) != 0) {
		spec_free(spec);
		free(cache_dir);
		return 1;
	}
	printf("Theme: %s", spec->name);
	if (ctx->has_accent)
		printf(" (accent %s)", ctx->accent_hex);
	if (reloaded)
		fputs(" (reloaded)", stdout);
	printf(" (%.2fs)\n", elapsed_sec(&start));
	fflush(stdout);
	spec_free(spec);
	free(cache_dir);
	return 0;
}

static void
build_search_dirs(struct theme_ctx *ctx)
{
	const char *xdg = getenv("XDG_DATA_HOME");
	const char *home = getenv("HOME");
	char *base = NULL, *p;

	if (nonempty(ctx->data_dir)) {
		p = pathf("%s/kde", ctx->data_dir);
		vec_add_unique(&ctx->search_dirs, p);
		free(p);
		vec_add_unique(&ctx->search_dirs, ctx->data_dir);
	}
	if (nonempty(xdg))
		base = copy_string(xdg);
	else if (nonempty(home))
		base = pathf("%s/.local/share", home);
	if (base) {
		p = pathf("%s/mak4/kde", base);
		vec_add_unique(&ctx->search_dirs, p);
		free(p);
		p = pathf("%s/mak4", base);
		vec_add_unique(&ctx->search_dirs, p);
		free(p);
		vec_add_unique(&ctx->search_dirs, base);
		free(base);
	}
	vec_add_unique(&ctx->search_dirs, "/opt/homebrew/share");
	vec_add_unique(&ctx->search_dirs, "/usr/local/share");
	p = pathf("%s/../../share/mak4", ctx->root);
	if (is_dir(p))
		vec_add_unique(&ctx->search_dirs, p);
	free(p);
}

static void
ctx_init(struct theme_ctx *ctx, const struct theme_opts *opts)
{
	const char *env;
	const char *home = getenv("HOME");
	const char *tmp = getenv("TMPDIR");
	char dd[PATH_MAX];

	memset(ctx, 0, sizeof(*ctx));
	ctx->root = copy_string(nonempty(opts->root) ? opts->root : ".");
	if (nonempty(opts->self)) {
		ctx->self_bin = copy_string(opts->self);
	} else if (nonempty(env = getenv("MAK4_SELF"))) {
		ctx->self_bin = copy_string(env);
	} else {
		char *c1 = pathf("%s/mak4", ctx->root);
		char *c2 = pathf("%s/build/mak4", ctx->root);

		if (is_exec(c1))
			ctx->self_bin = c1;
		else if (is_exec(c2))
			ctx->self_bin = c2;
		else
			ctx->self_bin = copy_string("mak4");
		if (ctx->self_bin != c1)
			free(c1);
		if (ctx->self_bin != c2)
			free(c2);
	}
	if (nonempty(opts->data_dir))
		ctx->data_dir = copy_string(opts->data_dir);
	else if (mak4_kde_data_dir(dd, sizeof(dd)))
		ctx->data_dir = copy_string(dd);
	if (ctx->data_dir) {
		ctx->kde_dir = pathf("%s/kde", ctx->data_dir);
		ctx->assets_dir = pathf("%s/assets", ctx->data_dir);
		ctx->cache_root = pathf("%s/cache", ctx->data_dir);
		ctx->state_file = pathf("%s/theme", ctx->data_dir);
	}
	if (nonempty(opts->settings))
		ctx->settings_dir = copy_string(opts->settings);
	else if (nonempty(env = getenv("MAK4_CONFIG_DIR")))
		ctx->settings_dir = copy_string(env);
	else if (nonempty(home))
		ctx->settings_dir =
			pathf("%s/Library/Application Support/mak4", home);
	if (nonempty(env = getenv("MAK4_MENU_CONFIG")))
		ctx->panel_json = copy_string(env);
	else if (ctx->settings_dir)
		ctx->panel_json = pathf("%s/panel.json", ctx->settings_dir);
	if (ctx->settings_dir)
		ctx->menubar_json =
			pathf("%s/menubar.json", ctx->settings_dir);
	ctx->dock_state = pathf("%s/mak4", nonempty(tmp) ? tmp : "/tmp");
	ctx->decoration = opts->decoration;
	ctx->verbose = opts->verbose;
	ctx->no_reload = opts->no_reload;
	ctx->rebuild = opts->rebuild;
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
	fputs("usage: mak4 theme [-v | --verbose] [status | list | <name>]\n"
	      "                  [--accent <#RRGGBB|R,G,B|none>] "
	      "[--decoration <name>]\n"
	      "                  [--no-reload] [--rebuild]\n"
	      "\n"
	      "   status               Show active theme and asset source\n"
	      "   list                 List installed KDE themes and presets\n"
	      "   <name>               Switch theme, export assets and "
	      "reload active modules\n"
	      "   --accent <spec>      Override accent color (#RRGGBB, R,G,B, "
	      "or none)\n"
	      "   --decoration <name>  Use an Aurorae decoration for window "
	      "buttons\n"
	      "   --no-reload          Skip reloading active modules\n"
	      "   --rebuild            Bypass asset cache and re-export\n"
	      "   -v, --verbose        Show full asset roles, colors and "
	      "exporter logs\n",
	      out);
}

int
mak4_theme_switch(const char *root, const char *self, const char *settings,
                  int argc, char **argv)
{
	struct theme_opts opts;
	struct theme_ctx ctx;
	const char *target = "status", *env_nr, *env_v;
	int npos = 0, i, rc, has_acc = 0, acc_rgb[3] = { 0 };
	char acc_hex[8] = "";

	memset(&opts, 0, sizeof(opts));
	opts.root = root;
	opts.self = self;
	opts.settings = settings;
	env_nr = getenv("MAK4_THEME_NO_RELOAD");
	env_v = getenv("MAK4_VERBOSE");
	opts.no_reload = nonempty(env_nr) && strcmp(env_nr, "0") != 0;
	opts.verbose = nonempty(env_v) && strcmp(env_v, "0") != 0;

	for (i = 0; i < argc; i++) {
		const char *a = argv[i];

		if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
			print_usage(stdout);
			return 0;
		} else if (!strcmp(a, "-v") || !strcmp(a, "--verbose")) {
			opts.verbose = 1;
		} else if (!strcmp(a, "--no-reload")) {
			opts.no_reload = 1;
		} else if (!strcmp(a, "--rebuild")) {
			opts.rebuild = 1;
		} else if (!strcmp(a, "--root") || !strcmp(a, "--data-dir") ||
		           !strcmp(a, "--decoration") ||
		           !strcmp(a, "--accent")) {
			if (i + 1 >= argc) {
				errf("missing value for '%s'", a);
				return 2;
			}
			if (!strcmp(a, "--root"))
				opts.root = argv[++i];
			else if (!strcmp(a, "--data-dir"))
				opts.data_dir = argv[++i];
			else if (!strcmp(a, "--decoration"))
				opts.decoration = argv[++i];
			else
				opts.accent_raw = argv[++i];
		} else if (mak4_starts(a, "--accent=")) {
			opts.accent_raw = a + 9;
		} else if (mak4_starts(a, "--decoration=")) {
			opts.decoration = a + 13;
		} else if (a[0] == '-' && a[1] != '\0') {
			errf("unknown option '%s'", a);
			return 2;
		} else if (npos == 0) {
			target = a;
			npos++;
		} else {
			errf("unexpected argument '%s'", a);
			return 2;
		}
	}
	if (opts.accent_raw && parse_accent_spec(opts.accent_raw, &has_acc,
	                                         acc_hex, acc_rgb) < 0) {
		errf("invalid --accent '%s' (expected #RRGGBB, R,G,B, or "
		     "none)",
		     opts.accent_raw);
		return 2;
	}
	ctx_init(&ctx, &opts);
	ctx.has_accent = has_acc;
	if (has_acc) {
		memcpy(ctx.accent_hex, acc_hex, sizeof(acc_hex));
		memcpy(ctx.accent_rgb, acc_rgb, sizeof(acc_rgb));
	}
	if (!strcmp(target, "status"))
		rc = cmd_status(&ctx);
	else if (!strcmp(target, "list"))
		rc = cmd_list(&ctx);
	else
		rc = cmd_switch(target, &ctx);
	ctx_free(&ctx);
	return rc;
}
