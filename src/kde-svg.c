/*
 * Shared KDE Plasma/Aurorae SVG loading, KColorScheme recolouring,
 * and librsvg/cairo rendering.
 */
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <librsvg/rsvg.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#include "asset-path.h"
#include "kde-svg.h"
#include "util.h"

struct kde_svg {
	RsvgHandle *handle;
	RsvgRectangle vp;
	int has_viewbox;
};

struct str_buf {
	char *data;
	size_t len, cap;
};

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
	if (s && *s && !vec_has(v, s))
		vpush(v, s);
}

static int
path_kind(const char *path)
{
	struct stat st;

	if (!path || !*path || stat(path, &st) != 0)
		return 0;
	return S_ISDIR(st.st_mode) ? 'd' : (S_ISREG(st.st_mode) ? 'f' : 'o');
}

static char *
abs_path(const char *path)
{
	char cwd[PATH_MAX], *full;
	size_t n;

	if (!path || !*path)
		return NULL;
	full = (path[0] == '/' || !getcwd(cwd, sizeof(cwd))) ?
	               copy_string(path) :
	               pathf("%s/%s", cwd, path);
	n = strlen(full);
	while (n > 1 && full[n - 1] == '/')
		full[--n] = '\0';
	return full;
}

static void
add_comma_names(struct vec *out, const char *val)
{
	char *copy, *p, *comma, *e;

	if (!val || !*val)
		return;
	for (p = copy = copy_string(val); p; p = comma ? comma + 1 : NULL) {
		if ((comma = strchr(p, ',')))
			*comma = '\0';
		while (*p && isspace((unsigned char)*p))
			p++;
		for (e = p + strlen(p);
		     e > p && isspace((unsigned char)e[-1]);)
			*--e = '\0';
		vec_add_unique(out, p);
	}
	free(copy);
}

static int
ini_get_buf(const char *ini, const char *group, const char *key, char *out,
            size_t cap)
{
	const char *p = ini, *nl, *s, *e, *eq, *ke, *vs, *rb;
	char cur[256] = "";
	size_t klen = strlen(key), gl;

	for (; *p; p = *nl ? nl + 1 : nl) {
		nl = p + strcspn(p, "\r\n");
		for (s = p; s < nl && isspace((unsigned char)*s); s++)
			;
		for (e = nl; e > s && isspace((unsigned char)e[-1]); e--)
			;
		if (s == e || *s == '#' || *s == ';')
			continue;
		if (*s == '[') {
			if ((rb = memchr(s, ']', (size_t)(e - s)))) {
				gl = (size_t)(rb - (s + 1));
				if (gl >= sizeof(cur))
					gl = sizeof(cur) - 1;
				memcpy(cur, s + 1, gl);
				cur[gl] = '\0';
			}
			continue;
		}
		if (strcmp(cur, group) != 0 ||
		    !(eq = memchr(s, '=', (size_t)(e - s))))
			continue;
		for (ke = eq; ke > s && isspace((unsigned char)ke[-1]); ke--)
			;
		if ((size_t)(ke - s) != klen || memcmp(s, key, klen))
			continue;
		for (vs = eq + 1; vs < e && isspace((unsigned char)*vs); vs++)
			;
		snprintf(out, cap, "%.*s", (int)(e - vs), vs);
		return 1;
	}
	return 0;
}

int
kde_ini_get(const char *path, const char *group, const char *key, char *out,
            size_t cap)
{
	char *text = read_text(path);
	int ok = text ? ini_get_buf(text, group, key, out, cap) : 0;

	free(text);
	return ok;
}

static char *
kde_data_dir(const char *override_dir)
{
	char buf[1024];

	if (override_dir && *override_dir)
		return copy_string(override_dir);
	if (mak4_kde_data_dir(buf, sizeof(buf)))
		return copy_string(buf);
	return NULL;
}

static int
is_theme_dir(const char *dir)
{
	static const char *const subs[4] = { "widgets", "solid", "colors",
	                                     "plasmarc" };
	int i;

	if (path_kind(dir) != 'd')
		return 0;
	for (i = 0; i < 4; i++) {
		char *sub = pathf("%s/%s", dir, subs[i]);
		int k = path_kind(sub);

		free(sub);
		if (i < 2 ? k == 'd' : k != 0)
			return 1;
	}
	return 0;
}

static void
theme_search_roots(const char *data_dir, const char *first, struct vec *roots)
{
	static const char *const statics[4] = {
		"vendor/oxygen/desktoptheme",
		"vendor/libplasma/src/desktoptheme", "oxygen/desktoptheme",
		"libplasma/src/desktoptheme"
	};
	char dir[1024], *p;
	const char *env;
	size_t idx;
	int i, rc;

	vec_add_unique(roots, first);
	if (data_dir && *data_dir) {
		p = pathf("%s/kde/plasma/desktoptheme", data_dir);
		vec_add_unique(roots, p);
		free(p);
		p = pathf("%s/plasma/desktoptheme", data_dir);
		vec_add_unique(roots, p);
		free(p);
	}
	for (idx = 0; (rc = mak4_kde_search_dir(idx, dir, sizeof(dir))) >= 0;
	     idx++) {
		if (!rc)
			continue;
		p = pathf("%s/plasma/desktoptheme", dir);
		vec_add_unique(roots, p);
		free(p);
	}
	if ((env = getenv("MAK4_VENDOR_DIR")) && *env) {
		p = pathf("%s/oxygen/desktoptheme", env);
		vec_add_unique(roots, p);
		free(p);
		p = pathf("%s/libplasma/src/desktoptheme", env);
		vec_add_unique(roots, p);
		free(p);
	}
	if ((env = getenv("MAK4_ROOT")) && *env) {
		p = pathf("%s/vendor/oxygen/desktoptheme", env);
		vec_add_unique(roots, p);
		free(p);
		p = pathf("%s/vendor/libplasma/src/desktoptheme", env);
		vec_add_unique(roots, p);
		free(p);
	}
	for (i = 0; i < 4; i++)
		vec_add_unique(roots, statics[i]);
}

static char *
resolve_in_roots(const struct vec *roots, const char *name)
{
	size_t i;

	for (i = 0; i < roots->n; i++) {
		char *cand = pathf("%s/%s", roots->v[i], name);
		int ok = is_theme_dir(cand);
		char *res = ok ? abs_path(cand) : NULL;

		free(cand);
		if (ok)
			return res;
	}
	return NULL;
}

static const char *
skip_ws(const char *p)
{
	while (*p && isspace((unsigned char)*p))
		p++;
	return p;
}

static const char *
json_str(const char *p, struct str_buf *out)
{
	if (*p++ != '"')
		return NULL;
	if (out) {
		out->len = 0;
		sb_add(out, "", 0);
	}
	for (; *p && *p != '"'; p++) {
		char ch = *p;

		if (ch == '\\' && p[1]) {
			p++;
			ch = *p == 'n' ? '\n' : (*p == 't' ? '\t' : *p);
		}
		if (out)
			sb_add(out, &ch, 1);
	}
	return *p == '"' ? p + 1 : NULL;
}

static const char *
json_scan(const char *p, int active, int collect, struct vec *out)
{
	struct str_buf key = { 0 }, val = { 0 };
	int want, kplugin;

	p = skip_ws(p);
	if (*p == '"') {
		p = json_str(p, collect ? &val : NULL);
		if (p && collect && val.len)
			add_comma_names(out, val.data);
		free(val.data);
		return p;
	}
	if (*p == '{') {
		for (p = skip_ws(p + 1); p && *p && *p != '}';) {
			if (!(p = json_str(p, &key)) ||
			    *(p = skip_ws(p)) != ':') {
				p = NULL;
				break;
			}
			kplugin = active && !strcmp(key.data, "KPlugin");
			want = active &&
			       (!strcmp(key.data, "X-Plasma-FallbackTheme") ||
			        !strcmp(key.data, "Inherits"));
			p = json_scan(p + 1, kplugin, want, out);
			if (p && *(p = skip_ws(p)) == ',')
				p = skip_ws(p + 1);
		}
		free(key.data);
		return (p && *p == '}') ? p + 1 : NULL;
	}
	if (*p == '[') {
		for (p = skip_ws(p + 1); p && *p && *p != ']';) {
			p = json_scan(p, 0, collect, out);
			if (p && *(p = skip_ws(p)) == ',')
				p = skip_ws(p + 1);
		}
		return (p && *p == ']') ? p + 1 : NULL;
	}
	while (*p && *p != ',' && *p != '}' && *p != ']' &&
	       !isspace((unsigned char)*p))
		p++;
	return p;
}

static void
add_ini_fallbacks(const char *dir, const char *file, const char *grp,
                  const char *k1, const char *k2, struct vec *out)
{
	char val[1024], *path = pathf("%s/%s", dir, file), *text;

	if ((text = read_text(path))) {
		if (ini_get_buf(text, grp, k1, val, sizeof(val)))
			add_comma_names(out, val);
		if (k2 && ini_get_buf(text, grp, k2, val, sizeof(val)))
			add_comma_names(out, val);
		free(text);
	}
	free(path);
}

static void
read_fallback_names(const char *dir, struct vec *out)
{
	static const char *const metas[2] = { "metadata.json",
	                                      "metadata.json.cmake" };
	char *path, *text;
	int i;

	add_ini_fallbacks(dir, "plasmarc", "Settings", "FallbackTheme", NULL,
	                  out);
	for (i = 0; i < 2; i++) {
		path = pathf("%s/%s", dir, metas[i]);
		if ((text = read_text(path))) {
			json_scan(text, 1, 0, out);
			free(text);
		}
		free(path);
	}
	add_ini_fallbacks(dir, "metadata.desktop", "Desktop Entry",
	                  "X-Plasma-FallbackTheme", "Inherits", out);
}

static void
visit_chain(const char *dir, const struct vec *roots, struct vec *chain)
{
	struct vec fbs = { 0 };
	size_t i;

	if (!dir || !*dir || vec_has(chain, dir))
		return;
	vpush(chain, dir);
	read_fallback_names(dir, &fbs);
	for (i = 0; i < fbs.n; i++) {
		char *next = resolve_in_roots(roots, fbs.v[i]);

		visit_chain(next, roots, chain);
		free(next);
	}
	vfree(&fbs);
}

static void
visit_named(const struct vec *roots, struct vec *chain, const char *name)
{
	char *fb = resolve_in_roots(roots, name);

	visit_chain(fb, roots, chain);
	free(fb);
}

static void
build_theme_chain(const char *theme_dir, const char *data_dir,
                  struct vec *chain)
{
	struct vec roots = { 0 };
	char *abs_dir = abs_path(theme_dir), *parent, *slash;
	const char *base;

	if (!abs_dir)
		return;
	parent = copy_string(abs_dir);
	if ((slash = strrchr(parent, '/')) && slash != parent)
		*slash = '\0';
	else if (slash)
		parent[1] = '\0';
	theme_search_roots(data_dir, parent, &roots);
	visit_chain(abs_dir, &roots, chain);

	base = (slash = strrchr(abs_dir, '/')) ? slash + 1 : abs_dir;
	if (mak4_starts(base, "breeze"))
		visit_named(&roots, chain, "breeze");
	visit_named(&roots, chain, "oxygen");
	free(parent);
	free(abs_dir);
	vfree(&roots);
}

static char *
first_path(char *cand)
{
	if (path_kind(cand))
		return cand;
	free(cand);
	return NULL;
}

static char *
find_color_scheme(const char *name, const char *data_dir)
{
	static const char *const cs_dirs[2] = { "vendor/oxygen/color-schemes",
	                                        "oxygen/color-schemes" };
	char dir[1024], *cand;
	const char *env;
	size_t idx;
	int i, rc;

	if (!name || !*name)
		return NULL;
	if (path_kind(name) == 'f')
		return copy_string(name);
	if (data_dir && *data_dir) {
		if ((cand = first_path(pathf("%s/kde/color-schemes/%s.colors",
		                             data_dir, name))))
			return cand;
		if ((cand = first_path(pathf("%s/color-schemes/%s.colors",
		                             data_dir, name))))
			return cand;
	}
	for (idx = 0; (rc = mak4_kde_search_dir(idx, dir, sizeof(dir))) >= 0;
	     idx++) {
		if (!rc)
			continue;
		if ((cand = first_path(
			     pathf("%s/color-schemes/%s.colors", dir, name))))
			return cand;
	}
	if ((env = getenv("MAK4_VENDOR_DIR")) && *env &&
	    (cand = first_path(
		     pathf("%s/oxygen/color-schemes/%s.colors", env, name))))
		return cand;
	if ((env = getenv("MAK4_ROOT")) && *env &&
	    (cand = first_path(pathf(
		     "%s/vendor/oxygen/color-schemes/%s.colors", env, name))))
		return cand;
	for (i = 0; i < 2; i++)
		if ((cand = first_path(
			     pathf("%s/%s.colors", cs_dirs[i], name))))
			return cand;
	return NULL;
}

static char *
pick_existing_colors(const struct vec *chain, const char *data_dir,
                     int skip_fallback)
{
	char *cand;
	size_t i;

	(void)data_dir;
	if (chain->n > 0 &&
	    (cand = first_path(pathf("%s/colors", chain->v[0]))))
		return cand;
	if (skip_fallback)
		return NULL;
	for (i = 1; i < chain->n; i++)
		if ((cand = first_path(pathf("%s/colors", chain->v[i]))))
			return cand;
	return NULL;
}

static char *
read_svg_bytes(const char *path, size_t *out_len)
{
	gzFile file;
	char *data = NULL, buf[65536];
	size_t size = 0, cap = 0;
	int n, err = 0, eof;

	if (!(file = gzopen(path, "rb")))
		return NULL;
	while ((n = gzread(file, buf, sizeof(buf))) > 0) {
		while (size + (size_t)n + 1 > cap)
			data = erealloc(data, cap = cap ? cap * 2 : 65536);
		memcpy(data + size, buf, (size_t)n);
		size += (size_t)n;
	}
	eof = gzeof(file);
	gzerror(file, &err);
	if (n < 0 || (!eof && err == Z_OK))
		err = err ? err : Z_DATA_ERROR;
	if (n < 0 || err != Z_OK || gzclose(file) != Z_OK || !data ||
	    size == 0) {
		if (n < 0 || err != Z_OK)
			gzclose(file);
		free(data);
		return NULL;
	}
	data[size] = '\0';
	if (out_len)
		*out_len = size;
	return data;
}

enum {
	SET_WINDOW,
	SET_SELECTION,
	SET_BUTTON,
	SET_VIEW,
	SET_TOOLTIP,
	SET_COMPLEMENTARY,
	SET_HEADER,
	N_SETS
};

enum {
	ROLE_BG_NORMAL,
	ROLE_FG_NORMAL,
	ROLE_FG_INACTIVE,
	ROLE_FG_ACTIVE,
	ROLE_FG_LINK,
	ROLE_FG_VISITED,
	ROLE_FG_POSITIVE,
	ROLE_FG_NEUTRAL,
	ROLE_FG_NEGATIVE,
	ROLE_DEC_HOVER,
	ROLE_DEC_FOCUS,
	N_ROLES
};

struct kde_color_set {
	struct kde_rgb roles[N_ROLES];
};

struct kde_scheme {
	struct kde_color_set sets[N_SETS];
	struct kde_rgb accent;
	int has_accent;
};

static const char *const set_names[N_SETS] = { "Window",  "Selection",
                                               "Button",  "View",
                                               "Tooltip", "Complementary",
                                               "Header" };

static const char *const role_keys[N_ROLES] = {
	"BackgroundNormal",   "ForegroundNormal",  "ForegroundInactive",
	"ForegroundActive",   "ForegroundLink",    "ForegroundVisited",
	"ForegroundPositive", "ForegroundNeutral", "ForegroundNegative",
	"DecorationHover",    "DecorationFocus"
};

static int
clamp_u8(int v)
{
	return v < 0 ? 0 : (v > 255 ? 255 : v);
}

static int
hex_val(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

int
kde_svg_parse_color(const char *spec, struct kde_rgb *out)
{
	const char *s, *e, *p;
	long vals[3];
	int i;

	if (!spec)
		return 0;
	s = skip_ws(spec);
	e = s + strlen(s);
	while (e > s && isspace((unsigned char)e[-1]))
		e--;
	if (s == e)
		return 0;
	if (*s == '#')
		s++;
	if (e - s == 6) {
		int d[6];

		for (i = 0; i < 6; i++)
			if ((d[i] = hex_val(s[i])) < 0)
				break;
		if (i == 6) {
			if (out) {
				out->r = (d[0] << 4) | d[1];
				out->g = (d[2] << 4) | d[3];
				out->b = (d[4] << 4) | d[5];
			}
			return 1;
		}
	}
	p = s;
	for (i = 0; i < 3; i++) {
		char *endp;

		while (p < e && isspace((unsigned char)*p))
			p++;
		if (p >= e || !isdigit((unsigned char)*p))
			return 0;
		vals[i] = strtol(p, &endp, 10);
		if (endp == p || vals[i] < 0 || vals[i] > 255)
			return 0;
		p = endp;
		while (p < e && isspace((unsigned char)*p))
			p++;
		if (i < 2) {
			if (p >= e || *p != ',')
				return 0;
			p++;
		}
	}
	if (p != e)
		return 0;
	if (out) {
		out->r = (int)vals[0];
		out->g = (int)vals[1];
		out->b = (int)vals[2];
	}
	return 1;
}

static void
init_breeze_defaults(struct kde_scheme *sc)
{
	static const struct kde_rgb base_win[N_ROLES] = {
		{ 239, 240, 241 }, { 35, 38, 41 },   { 127, 140, 141 },
		{ 61, 174, 233 },  { 41, 128, 185 }, { 155, 89, 182 },
		{ 39, 174, 96 },   { 246, 116, 0 },  { 218, 68, 83 },
		{ 147, 206, 233 }, { 61, 174, 233 }
	};
	static const struct kde_rgb base_sel[N_ROLES] = {
		{ 61, 174, 233 },  { 252, 252, 252 }, { 239, 240, 241 },
		{ 252, 252, 252 }, { 253, 188, 75 },  { 155, 89, 182 },
		{ 39, 174, 96 },   { 246, 116, 0 },   { 218, 68, 83 },
		{ 147, 206, 233 }, { 61, 174, 233 }
	};
	int s, r;

	memset(sc, 0, sizeof(*sc));
	for (s = 0; s < N_SETS; s++)
		for (r = 0; r < N_ROLES; r++)
			sc->sets[s].roles[r] = (s == SET_SELECTION) ?
			                               base_sel[r] :
			                               base_win[r];
	sc->sets[SET_BUTTON].roles[ROLE_BG_NORMAL] =
		(struct kde_rgb){ 252, 252, 252 };
	sc->sets[SET_VIEW].roles[ROLE_BG_NORMAL] =
		(struct kde_rgb){ 255, 255, 255 };
	sc->sets[SET_TOOLTIP].roles[ROLE_BG_NORMAL] =
		(struct kde_rgb){ 247, 247, 247 };
	sc->sets[SET_HEADER].roles[ROLE_BG_NORMAL] =
		(struct kde_rgb){ 222, 224, 226 };
	sc->sets[SET_COMPLEMENTARY].roles[ROLE_BG_NORMAL] =
		(struct kde_rgb){ 42, 46, 50 };
	sc->sets[SET_COMPLEMENTARY].roles[ROLE_FG_NORMAL] =
		(struct kde_rgb){ 252, 252, 252 };
	sc->sets[SET_COMPLEMENTARY].roles[ROLE_FG_INACTIVE] =
		(struct kde_rgb){ 161, 169, 177 };
	sc->sets[SET_COMPLEMENTARY].roles[ROLE_FG_LINK] =
		(struct kde_rgb){ 29, 153, 243 };
	sc->accent = sc->sets[SET_SELECTION].roles[ROLE_BG_NORMAL];
}

static void
overlay_colors_ini(struct kde_scheme *sc, const char *ini,
                   int inherit_window_decor, int header_fallback)
{
	static const int prop_roles[3] = { ROLE_DEC_FOCUS, ROLE_DEC_HOVER,
	                                   ROLE_FG_ACTIVE };
	int present[N_SETS][N_ROLES];
	int s, r, k, header_any = 0, window_any = 0;

	memset(present, 0, sizeof(present));
	for (s = 0; s < N_SETS; s++) {
		char grp[64];

		snprintf(grp, sizeof(grp), "Colors:%s", set_names[s]);
		for (r = 0; r < N_ROLES; r++) {
			char val[128];
			struct kde_rgb rgb;

			if (ini_get_buf(ini, grp, role_keys[r], val,
			                sizeof(val)) &&
			    kde_svg_parse_color(val, &rgb)) {
				sc->sets[s].roles[r] = rgb;
				present[s][r] = 1;
				if (s == SET_HEADER)
					header_any = 1;
				if (s == SET_WINDOW)
					window_any = 1;
			}
		}
	}
	if (header_fallback && !header_any && window_any) {
		sc->sets[SET_HEADER] = sc->sets[SET_WINDOW];
		for (r = 0; r < N_ROLES; r++)
			present[SET_HEADER][r] = present[SET_WINDOW][r];
	}
	if (!inherit_window_decor)
		return;
	for (k = 0; k < 3; k++) {
		int rk = prop_roles[k];

		if (!present[SET_WINDOW][rk])
			continue;
		for (s = 0; s < N_SETS; s++) {
			if (s == SET_SELECTION || present[s][rk])
				continue;
			sc->sets[s].roles[rk] = sc->sets[SET_WINDOW].roles[rk];
		}
	}
}

static char *
resolve_color_path(const char *spec, const char *data_dir)
{
	char *p;

	if (!spec || !*spec)
		return NULL;
	if ((p = find_color_scheme(spec, data_dir)))
		return p;
	return copy_string(spec);
}

static void
apply_accent(struct kde_scheme *sc, struct kde_rgb a)
{
	struct kde_rgb hover;
	int s;

	hover.r = clamp_u8((int)lround(a.r * 0.75 + 255.0 * 0.25));
	hover.g = clamp_u8((int)lround(a.g * 0.75 + 255.0 * 0.25));
	hover.b = clamp_u8((int)lround(a.b * 0.75 + 255.0 * 0.25));
	sc->sets[SET_SELECTION].roles[ROLE_BG_NORMAL] = a;
	sc->accent = a;
	sc->has_accent = 1;
	for (s = 0; s < N_SETS; s++) {
		if (s == SET_SELECTION)
			continue;
		sc->sets[s].roles[ROLE_DEC_FOCUS] = a;
		sc->sets[s].roles[ROLE_DEC_HOVER] = hover;
		sc->sets[s].roles[ROLE_FG_ACTIVE] = a;
	}
}

static void
resolve_scheme(const char *plasma_colors, const char *scheme_colors,
               const char *accent_spec, const char *data_override,
               struct kde_scheme *out)
{
	const char *eff_scheme, *eff_accent;
	char *data_dir, *sp = NULL, *pp = NULL, *ini;
	struct kde_rgb acc;

	init_breeze_defaults(out);
	data_dir = kde_data_dir(data_override);
	eff_scheme = (scheme_colors && *scheme_colors) ?
	                     scheme_colors :
	                     getenv("MAK4_COLOR_SCHEME");
	if (eff_scheme && *eff_scheme) {
		sp = (scheme_colors && *scheme_colors) ?
		             resolve_color_path(eff_scheme, data_dir) :
		             find_color_scheme(eff_scheme, data_dir);
		if (sp && (ini = read_text(sp))) {
			overlay_colors_ini(out, ini, 1, 1);
			free(ini);
		}
		free(sp);
	}
	if (plasma_colors && *plasma_colors) {
		pp = resolve_color_path(plasma_colors, data_dir);
		if (pp && (ini = read_text(pp))) {
			overlay_colors_ini(out, ini, 1, 0);
			free(ini);
		}
		free(pp);
	}
	free(data_dir);
	eff_accent = (accent_spec && *accent_spec) ?
	                     accent_spec :
	                     getenv("MAK4_ACCENT_COLOR");
	if (eff_accent && *eff_accent && kde_svg_parse_color(eff_accent, &acc))
		apply_accent(out, acc);
	else
		out->accent = out->sets[SET_SELECTION].roles[ROLE_BG_NORMAL];
}

static void
sb_add_rule(struct str_buf *css, const char *pfx, const char *name,
            struct kde_rgb c)
{
	char rule[160];
	int n;

	n = snprintf(rule, sizeof(rule),
	             ".ColorScheme-%s%s{color:#%02x%02x%02x;}", pfx, name,
	             c.r & 0xff, c.g & 0xff, c.b & 0xff);
	if (n > 0)
		sb_add(css, rule, (size_t)n);
}

static char *
stylesheet_layered_with_dir(const char *plasma_colors,
                            const char *scheme_colors, const char *accent_spec,
                            const char *data_override)
{
	static const struct {
		const char *name;
		int set;
		int role;
	} base_rules[13] = { { "Text", SET_WINDOW, ROLE_FG_NORMAL },
	                     { "Background", SET_WINDOW, ROLE_BG_NORMAL },
	                     { "Highlight", SET_SELECTION, ROLE_BG_NORMAL },
	                     { "HighlightedText", SET_SELECTION,
		               ROLE_FG_NORMAL },
	                     { "PositiveText", SET_WINDOW, ROLE_FG_POSITIVE },
	                     { "NeutralText", SET_WINDOW, ROLE_FG_NEUTRAL },
	                     { "NegativeText", SET_WINDOW, ROLE_FG_NEGATIVE },
	                     { "ActiveText", SET_WINDOW, ROLE_FG_ACTIVE },
	                     { "InactiveText", SET_WINDOW, ROLE_FG_INACTIVE },
	                     { "LinkText", SET_WINDOW, ROLE_FG_LINK },
	                     { "VisitedText", SET_WINDOW, ROLE_FG_VISITED },
	                     { "Hover", SET_WINDOW, ROLE_DEC_HOVER },
	                     { "Focus", SET_WINDOW, ROLE_DEC_FOCUS } };
	static const struct {
		const char *name;
		int role;
		int from_sel;
	} set_rules[10] = { { "Text", ROLE_FG_NORMAL, 0 },
	                    { "Background", ROLE_BG_NORMAL, 0 },
	                    { "Hover", ROLE_DEC_HOVER, 0 },
	                    { "Focus", ROLE_DEC_FOCUS, 0 },
	                    { "HighlightedText", ROLE_FG_NORMAL, 1 },
	                    { "PositiveText", ROLE_FG_POSITIVE, 0 },
	                    { "NeutralText", ROLE_FG_NEUTRAL, 0 },
	                    { "NegativeText", ROLE_FG_NEGATIVE, 0 },
	                    { "ActiveText", ROLE_FG_ACTIVE, 0 },
	                    { "InactiveText", ROLE_FG_INACTIVE, 0 } };
	static const int extra_sets[5] = { SET_BUTTON, SET_VIEW, SET_TOOLTIP,
	                                   SET_COMPLEMENTARY, SET_HEADER };
	struct kde_scheme sc;
	struct str_buf css = { 0 };
	int i, s, j;

	resolve_scheme(plasma_colors, scheme_colors, accent_spec,
	               data_override, &sc);
	sb_adds(&css, "");
	for (i = 0; i < 13; i++)
		sb_add_rule(
			&css, "", base_rules[i].name,
			sc.sets[base_rules[i].set].roles[base_rules[i].role]);
	sb_add_rule(&css, "", "Accent", sc.accent);
	for (s = 0; s < 5; s++) {
		int sid = extra_sets[s];

		for (j = 0; j < 10; j++) {
			int src_set =
				set_rules[j].from_sel ? SET_SELECTION : sid;

			sb_add_rule(&css, set_names[sid], set_rules[j].name,
			            sc.sets[src_set].roles[set_rules[j].role]);
		}
	}
	return css.data;
}

char *
kde_svg_stylesheet_layered(const char *plasma_colors,
                           const char *scheme_colors, const char *accent_spec)
{
	return stylesheet_layered_with_dir(plasma_colors, scheme_colors,
	                                   accent_spec, NULL);
}

void
kde_svg_resolve_tray_colors(const char *plasma_colors,
                            const char *scheme_colors, const char *accent_spec,
                            struct kde_rgb *text, struct kde_rgb *background,
                            struct kde_rgb *highlight)
{
	struct kde_scheme sc;

	resolve_scheme(plasma_colors, scheme_colors, accent_spec, NULL, &sc);
	if (text)
		*text = sc.sets[SET_WINDOW].roles[ROLE_FG_NORMAL];
	if (background)
		*background = sc.sets[SET_WINDOW].roles[ROLE_BG_NORMAL];
	if (highlight)
		*highlight = sc.sets[SET_SELECTION].roles[ROLE_BG_NORMAL];
}

char *
kde_stylesheet(const char *colors_path, int full_sets)
{
	(void)full_sets;
	return kde_svg_stylesheet_layered(colors_path, NULL, NULL);
}

static int
is_tag(const char *s, size_t len, size_t i, const char *name)
{
	size_t n = strlen(name);

	return i + n <= len && !memcmp(s + i, name, n) &&
	       (i + n == len ||
	        (!isalnum((unsigned char)s[i + n]) && s[i + n] != '_'));
}

static const char *
find_tag_gt(const char *p, const char *limit)
{
	char quote = 0;

	for (; p < limit; p++) {
		if (quote) {
			if (*p == quote)
				quote = 0;
		} else if (*p == '"' || *p == '\'') {
			quote = *p;
		} else if (*p == '>') {
			return p;
		}
	}
	return NULL;
}

static const char *
find_attr(const char *p, const char *gt, const char *key, const char **vs,
          const char **ve)
{
	size_t klen = strlen(key);
	const char *cur, *m, *q;
	char quote;

	for (cur = p; (m = strstr(cur, key)) && m < gt; cur = m + 1) {
		if (m == p || !isspace((unsigned char)m[-1]))
			continue;
		for (q = m + klen; q < gt && isspace((unsigned char)*q); q++)
			;
		if (q >= gt || *q++ != '=')
			continue;
		while (q < gt && isspace((unsigned char)*q))
			q++;
		if (q >= gt || (*q != '"' && *q != '\''))
			continue;
		quote = *q++;
		if (!(*ve = memchr(q, quote, (size_t)(gt - q))))
			return NULL;
		*vs = q;
		return m;
	}
	return NULL;
}

static char *
recolour_svg(const char *contents, size_t len, const char *css,
             size_t *out_len)
{
	struct str_buf out = { 0 };
	const char *cursor = contents, *limit = contents + len, *p;

	for (p = strstr(cursor, "<style"); p; p = strstr(p + 1, "<style")) {
		const char *gt, *vs, *ve, *end, *q;

		if (!is_tag(contents, len, (size_t)(p - contents) + 1,
		            "style"))
			continue;
		if (!(gt = find_tag_gt(p, limit)))
			goto fail;
		if (!find_attr(p, gt, "id", &vs, &ve) ||
		    (size_t)(ve - vs) != strlen("current-color-scheme") ||
		    memcmp(vs, "current-color-scheme", (size_t)(ve - vs)))
			continue;
		sb_add(&out, cursor, (size_t)(p - cursor));
		if (gt > p && gt[-1] == '/') {
			sb_add(&out, p, (size_t)(gt - 1 - p));
			sb_adds(&out, ">");
			cursor = gt + 1;
			p = gt;
		} else {
			if (!(end = strstr(gt + 1, "</style>")))
				goto fail;
			for (q = gt + 1; q < end; q++)
				if (*q == '<' && q + 1 < end &&
				    isalpha((unsigned char)q[1]))
					goto fail;
			sb_add(&out, p, (size_t)(gt + 1 - p));
			cursor = end + 8;
			p = cursor - 1;
		}
		sb_adds(&out, css);
		sb_adds(&out, "</style>");
	}
	sb_add(&out, cursor, (size_t)(limit - cursor));
	if (out_len)
		*out_len = out.len;
	return out.data;
fail:
	free(out.data);
	return NULL;
}

/*
 * Normalise <image> elements for librsvg:
 * 1) librsvg 2.63 computes logical_rect on <image transform="..."> without
 *    applying the image's own transform; moving transform onto a wrapper <g>
 *    preserves rendering and fixes logical bounds.
 * 2) Qt's QSvgRenderer stretches <image> elements to width x height, whereas
 *    librsvg defaults to preserveAspectRatio="xMidYMid meet"; inject
 *    preserveAspectRatio="none" when omitted.
 */
static char *
normalize_images(const char *s, size_t len, size_t *out_len)
{
	struct str_buf out = { 0 };
	const char *cursor = s, *limit = s + len, *p;

	for (p = strstr(cursor, "<image"); p; p = strstr(p + 1, "<image")) {
		const char *gt, *attr, *vs, *ve, *pvs, *pve, *tag_end, *close;
		int need_par, self_close;

		if (!is_tag(s, len, (size_t)(p - s) + 1, "image"))
			continue;
		if (!(gt = find_tag_gt(p, limit)))
			break;
		attr = find_attr(p, gt, "transform", &vs, &ve);
		need_par =
			!find_attr(p, gt, "preserveAspectRatio", &pvs, &pve);
		if (!attr && !need_par) {
			p = gt;
			continue;
		}
		self_close = (gt > p && gt[-1] == '/');
		tag_end = self_close ? gt - 1 : gt;
		sb_add(&out, cursor, (size_t)(p - cursor));
		if (attr) {
			sb_adds(&out, "<g transform=\"");
			sb_add(&out, vs, (size_t)(ve - vs));
			sb_adds(&out, "\">");
			sb_add(&out, p, (size_t)(attr - p));
			if (tag_end > ve + 1)
				sb_add(&out, ve + 1,
				       (size_t)(tag_end - (ve + 1)));
		} else {
			sb_add(&out, p, (size_t)(tag_end - p));
		}
		if (need_par)
			sb_adds(&out, " preserveAspectRatio=\"none\"");
		sb_adds(&out, self_close ? "/>" : ">");
		if (!attr) {
			cursor = gt + 1;
			p = gt;
			continue;
		}
		if (self_close || !(close = strstr(gt + 1, "</image>"))) {
			cursor = gt + 1;
			p = gt;
		} else {
			sb_add(&out, gt + 1, (size_t)(close + 8 - (gt + 1)));
			cursor = close + 8;
			p = cursor - 1;
		}
		sb_adds(&out, "</g>");
	}
	sb_add(&out, cursor, (size_t)(limit - cursor));
	if (out_len)
		*out_len = out.len;
	return out.data;
}

static char *
inject_style_after_svg(const char *contents, size_t len, const char *css,
                       size_t *out_len)
{
	struct str_buf out = { 0 };
	const char *limit = contents + len, *p, *gt;

	for (p = strstr(contents, "<svg"); p; p = strstr(p + 1, "<svg")) {
		if (!is_tag(contents, len, (size_t)(p - contents) + 1, "svg"))
			continue;
		if (!(gt = find_tag_gt(p, limit)))
			break;
		if (gt > p && gt[-1] == '/')
			break;
		sb_add(&out, contents, (size_t)(gt + 1 - contents));
		sb_adds(&out, "<style id=\"current-color-scheme\" "
		              "type=\"text/css\">");
		sb_adds(&out, css);
		sb_adds(&out, "</style>");
		sb_add(&out, gt + 1, (size_t)(limit - (gt + 1)));
		if (out_len)
			*out_len = out.len;
		return out.data;
	}
	sb_add(&out, contents, len);
	if (out_len)
		*out_len = out.len;
	return out.data;
}

struct qt4_span {
	const char *ptr;
	size_t len;
};

static int
has_url_ref(const char *slice, size_t slen, const struct qt4_span *id)
{
	const char *p = slice, *limit = slice + slen;

	while ((size_t)(limit - p) >= id->len + 6) {
		p = memchr(p, 'u', (size_t)(limit - p));
		if (!p || (size_t)(limit - p) < id->len + 6)
			return 0;
		if (!memcmp(p, "url(#", 5) &&
		    !memcmp(p + 5, id->ptr, id->len) && p[5 + id->len] == ')')
			return 1;
		p++;
	}
	return 0;
}

/* KDE 4's QtSvg skips pattern fills: drop self-closing shapes that use one. */
static char *
strip_qt4_patterns(const char *s, size_t len, size_t *out_len)
{
	static const char *const shapes[5] = { "path", "rect", "ellipse",
	                                       "circle", "polygon" };
	struct qt4_span *ids = NULL;
	struct str_buf out = { 0 };
	size_t nids = 0, cap = 0, copied = 0, i, k, at, end;
	const char *p, *gt, *vs, *ve, *limit = s + len;

	if (!strstr(s, "<pattern")) {
		sb_add(&out, s, len);
		if (out_len)
			*out_len = out.len;
		return out.data;
	}
	for (p = strstr(s, "<pattern"); p; p = strstr(p + 1, "<pattern")) {
		if (!is_tag(s, len, (size_t)(p - s) + 1, "pattern"))
			continue;
		if (!(gt = find_tag_gt(p, limit)))
			break;
		if (!find_attr(p, gt, "id", &vs, &ve) || ve == vs)
			continue;
		if (nids == cap)
			ids = erealloc(ids, (cap = cap ? cap * 2 : 8) *
			                            sizeof(*ids));
		ids[nids].ptr = vs;
		ids[nids].len = (size_t)(ve - vs);
		nids++;
		p = gt;
	}
	for (p = strchr(s, '<'); nids > 0 && p; p = strchr(p + 1, '<')) {
		at = (size_t)(p - s);
		for (i = 0; i < 5 && !is_tag(s, len, at + 1, shapes[i]); i++)
			;
		if (i == 5 || !(gt = find_tag_gt(p, limit)))
			continue;
		end = (size_t)(gt - s);
		if (end == 0 || s[end - 1] != '/')
			continue;
		for (k = 0;
		     k < nids && !has_url_ref(s + at, end - at, &ids[k]); k++)
			;
		if (k < nids) {
			sb_add(&out, s + copied, at - copied);
			copied = end + 1;
		}
		p = gt;
	}
	sb_add(&out, s + copied, len - copied);
	free(ids);
	if (out_len)
		*out_len = out.len;
	return out.data;
}

static struct kde_svg *
open_svg_internal(const char *svg_path, const char *css, int strip_qt4)
{
	GError *err = NULL;
	char *raw, *recoloured, *filtered, *wrapped;
	size_t raw_len = 0, rec_len = 0, flen = 0, wlen = 0;
	RsvgHandle *h;
	struct kde_svg *svg;
	gboolean hw = 0, hh = 0, hv = 0;
	RsvgLength lw, lh;
	RsvgRectangle vb = { 0 };
	gdouble pw = 0, ph = 0;

	if (!(raw = read_svg_bytes(svg_path, &raw_len)))
		return NULL;
	if (css && *css && strstr(raw, "current-color-scheme")) {
		recoloured = recolour_svg(raw, raw_len, css, &rec_len);
		free(raw);
		if (!recoloured || rec_len == 0) {
			free(recoloured);
			return NULL;
		}
	} else if (css && *css && strstr(raw, "ColorScheme-")) {
		recoloured =
			inject_style_after_svg(raw, raw_len, css, &rec_len);
		free(raw);
	} else {
		recoloured = raw;
		rec_len = raw_len;
	}
	if (strip_qt4) {
		filtered = strip_qt4_patterns(recoloured, rec_len, &flen);
		free(recoloured);
	} else {
		filtered = recoloured;
		flen = rec_len;
	}
	wrapped = normalize_images(filtered, flen, &wlen);
	free(filtered);
	h = rsvg_handle_new_from_data((const guint8 *)wrapped, wlen, &err);
	free(wrapped);
	if (!h) {
		if (err)
			g_clear_error(&err);
		return NULL;
	}
	rsvg_handle_set_dpi(h, 96.0);
	svg = emalloc(sizeof(*svg));
	svg->handle = h;
	svg->vp.x = 0.0;
	svg->vp.y = 0.0;
	rsvg_handle_get_intrinsic_dimensions(h, &hw, &lw, &hh, &lh, &hv, &vb);
	svg->has_viewbox = hv ? 1 : 0;
	svg->vp.width = 100.0;
	svg->vp.height = 100.0;
	if (rsvg_handle_get_intrinsic_size_in_pixels(h, &pw, &ph) &&
	    pw > 0.0 && ph > 0.0) {
		svg->vp.width = pw;
		svg->vp.height = ph;
	} else if (hv && vb.width > 0.0 && vb.height > 0.0) {
		svg->vp.width = vb.width;
		svg->vp.height = vb.height;
	}
	return svg;
}

struct kde_svg *
kde_svg_open_css(const char *svg_path, const char *css)
{
	return open_svg_internal(svg_path, css, 0);
}

struct kde_svg *
kde_svg_open_icon(const char *svg_path, const char *css)
{
	return open_svg_internal(svg_path, css, 1);
}

void
kde_svg_init_threads(void)
{
	(void)rsvg_handle_get_type();
}

struct kde_svg *
kde_svg_open_theme_layered(const char *input, const char *rel_path,
                           const char *data_override,
                           const char *plasma_colors,
                           const char *scheme_colors, const char *accent_spec,
                           int full_sets)
{
	static const char *const exts[2] = { ".svgz", ".svg" };
	char *data_dir, *theme_dir, *svg_path = NULL, *plasma_path = NULL,
				    *scheme_path = NULL, *css;
	const char *eff_scheme;
	struct vec roots = { 0 }, chain = { 0 };
	struct kde_svg *svg;
	size_t i;
	int e;

	(void)full_sets;
	data_dir = kde_data_dir(data_override);
	eff_scheme = (scheme_colors && *scheme_colors) ?
	                     scheme_colors :
	                     getenv("MAK4_COLOR_SCHEME");
	if (eff_scheme && *eff_scheme) {
		scheme_path = find_color_scheme(eff_scheme, data_dir);
		if (!scheme_path && scheme_colors && *scheme_colors)
			scheme_path = copy_string(scheme_colors);
	}
	if (path_kind(input) == 'f') {
		svg_path = copy_string(input);
		if (plasma_colors && *plasma_colors)
			plasma_path =
				resolve_color_path(plasma_colors, data_dir);
	} else {
		if (path_kind(input) == 'd') {
			theme_dir = abs_path(input);
		} else {
			theme_search_roots(data_dir, NULL, &roots);
			theme_dir = resolve_in_roots(&roots, input);
			vfree(&roots);
		}
		if (!theme_dir)
			die("theme or SVG not found: %s", input);
		build_theme_chain(theme_dir, data_dir, &chain);
		free(theme_dir);
		for (i = 0; i < chain.n && !svg_path; i++)
			for (e = 0; e < 2 && !svg_path; e++)
				svg_path =
					first_path(pathf("%s/%s%s", chain.v[i],
					                 rel_path, exts[e]));
		if (!svg_path)
			die("missing %s.svg[z] in theme chain", rel_path);
		if (plasma_colors && *plasma_colors)
			plasma_path =
				resolve_color_path(plasma_colors, data_dir);
		else
			plasma_path = pick_existing_colors(
				&chain, data_dir, scheme_path != NULL);
		vfree(&chain);
	}
	css = stylesheet_layered_with_dir(plasma_path, scheme_path,
	                                  accent_spec, data_override);
	free(data_dir);
	svg = kde_svg_open_css(svg_path, css);
	free(css);
	if (!svg)
		die("cannot open %s", svg_path);
	free(svg_path);
	free(plasma_path);
	free(scheme_path);
	return svg;
}

struct kde_svg *
kde_svg_open_theme(const char *input, const char *rel_path,
                   const char *data_override, const char *colors_override,
                   int full_sets)
{
	return kde_svg_open_theme_layered(input, rel_path, data_override,
	                                  colors_override, NULL, NULL,
	                                  full_sets);
}

void
kde_svg_close(struct kde_svg *svg)
{
	if (!svg)
		return;
	if (svg->handle)
		g_object_unref(svg->handle);
	free(svg);
}

static void
format_sub(char *buf, size_t cap, const char *id)
{
	snprintf(buf, cap, id[0] == '#' ? "%s" : "#%s", id);
}

int
kde_svg_has(const struct kde_svg *svg, const char *id)
{
	char sub[512];

	if (!svg || !id || !*id)
		return 0;
	format_sub(sub, sizeof(sub), id);
	return rsvg_handle_has_sub(svg->handle, sub) ? 1 : 0;
}

int
kde_svg_bounds(const struct kde_svg *svg, const char *id, struct kde_rect *out)
{
	char sub[512];
	GError *err = NULL;
	RsvgRectangle ink = { 0 }, log = { 0 };

	if (!svg || !id || !*id)
		return 0;
	format_sub(sub, sizeof(sub), id);
	if (!rsvg_handle_get_geometry_for_layer(svg->handle, sub, &svg->vp,
	                                        &ink, &log, &err)) {
		if (err)
			g_clear_error(&err);
		return 0;
	}
	if (out) {
		out->x = log.x;
		out->y = log.y;
		out->w = log.width;
		out->h = log.height;
	}
	return 1;
}

static int
render_layer(const struct kde_svg *svg, cairo_t *cr, const char *sub,
             double dx, double dy, double sx, double sy, struct kde_rect r)
{
	GError *err = NULL;
	gboolean ok;

	cairo_save(cr);
	cairo_translate(cr, dx, dy);
	cairo_scale(cr, sx, sy);
	cairo_translate(cr, -r.x, -r.y);
	ok = rsvg_handle_render_layer(svg->handle, cr, sub, &svg->vp, &err);
	cairo_restore(cr);
	if (!ok && err)
		g_clear_error(&err);
	return ok ? 1 : 0;
}

int
kde_svg_paint(const struct kde_svg *svg, cairo_t *cr, const char *id,
              struct kde_rect dst)
{
	struct kde_rect r;
	char sub[512];
	double sx, sy, max_sx, max_sy, ksx, ksy, rsx, rsy, sw, sh, lim;
	int tw, th, ok;
	cairo_surface_t *tmp;
	cairo_t *rcr;
	cairo_pattern_t *pat;

	if (!svg || !cr || !id || !*id || dst.w <= 0.0 || dst.h <= 0.0 ||
	    !kde_svg_bounds(svg, id, &r) || r.w <= 0.0 || r.h <= 0.0)
		return 0;
	format_sub(sub, sizeof(sub), id);
	sx = dst.w / r.w;
	sy = dst.h / r.h;
	max_sx = svg->vp.width > 0.0 ? 16384.0 / svg->vp.width : sx;
	max_sy = svg->vp.height > 0.0 ? 16384.0 / svg->vp.height : sy;
	if (fabs(sx - round(sx)) <= 1e-6 && fabs(sy - round(sy)) <= 1e-6 &&
	    sx <= max_sx && sy <= max_sy)
		return render_layer(svg, cr, sub, dst.x, dst.y, sx, sy, r);
	ksx = fmax(1.0, ceil(sx));
	ksy = fmax(1.0, ceil(sy));
	if (ksx > max_sx)
		ksx = max_sx >= 1.0 ? floor(max_sx) : max_sx;
	if (ksy > max_sy)
		ksy = max_sy >= 1.0 ? floor(max_sy) : max_sy;
	if (r.w * ksx > 4096.0) {
		lim = 4096.0 / r.w;
		ksx = lim >= 1.0 ? floor(lim) : lim;
	}
	if (r.h * ksy > 4096.0) {
		lim = 4096.0 / r.h;
		ksy = lim >= 1.0 ? floor(lim) : lim;
	}
	tw = (int)ceil(r.w * ksx - 1e-3);
	if (tw < 1)
		tw = 1;
	if (tw > 4096)
		tw = 4096;
	th = (int)ceil(r.h * ksy - 1e-3);
	if (th < 1)
		th = 1;
	if (th > 4096)
		th = 4096;
	if (r.w * ksx < 1.0) {
		rsx = (double)tw / r.w;
		sw = (double)tw;
	} else {
		rsx = ksx;
		sw = fmin((double)tw, r.w * ksx);
	}
	if (r.h * ksy < 1.0) {
		rsy = (double)th / r.h;
		sh = (double)th;
	} else {
		rsy = ksy;
		sh = fmin((double)th, r.h * ksy);
	}
	tmp = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, tw, th);
	if (cairo_surface_status(tmp) != CAIRO_STATUS_SUCCESS) {
		cairo_surface_destroy(tmp);
		return 0;
	}
	rcr = cairo_create(tmp);
	ok = render_layer(svg, rcr, sub, 0.0, 0.0, rsx, rsy, r);
	cairo_destroy(rcr);
	if (ok) {
		cairo_save(cr);
		cairo_rectangle(cr, dst.x, dst.y, dst.w, dst.h);
		cairo_clip(cr);
		cairo_translate(cr, dst.x, dst.y);
		cairo_scale(cr, dst.w / sw, dst.h / sh);
		cairo_set_source_surface(cr, tmp, 0.0, 0.0);
		pat = cairo_get_source(cr);
		cairo_pattern_set_filter(pat, CAIRO_FILTER_BILINEAR);
		cairo_pattern_set_extend(pat, CAIRO_EXTEND_PAD);
		cairo_paint(cr);
		cairo_restore(cr);
	}
	cairo_surface_destroy(tmp);
	return ok;
}

static void
mirror_surface_h(cairo_surface_t *surf)
{
	int w = cairo_image_surface_get_width(surf);
	int h = cairo_image_surface_get_height(surf);
	int stride = cairo_image_surface_get_stride(surf);
	unsigned char *data, tmp[4];
	int y, x;

	cairo_surface_flush(surf);
	data = cairo_image_surface_get_data(surf);
	for (y = 0; y < h; y++) {
		unsigned char *row = data + y * stride;

		for (x = 0; x < w / 2; x++) {
			int rx = w - 1 - x;

			memcpy(tmp, row + x * 4, 4);
			memcpy(row + x * 4, row + rx * 4, 4);
			memcpy(row + rx * 4, tmp, 4);
		}
	}
	cairo_surface_mark_dirty(surf);
}

int
kde_svg_render_png(const struct kde_svg *svg, const char *id, int w, int h,
                   const char *out_path, int mirror_h,
                   const struct kde_rect *target)
{
	int pw = w > 1 ? w : 1, ph = h > 1 ? h : 1, ok;
	cairo_surface_t *surf;
	cairo_t *cr;
	struct kde_rect dst;
	cairo_status_t st;

	surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
	if (cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
		cairo_surface_destroy(surf);
		return 0;
	}
	cr = cairo_create(surf);
	dst.x = target ? target->x : 0.0;
	dst.y = target ? target->y : 0.0;
	dst.w = target ? target->w : (double)pw;
	dst.h = target ? target->h : (double)ph;
	ok = kde_svg_paint(svg, cr, id, dst);
	cairo_destroy(cr);
	if (!ok) {
		cairo_surface_destroy(surf);
		return 0;
	}
	if (mirror_h)
		mirror_surface_h(surf);
	st = cairo_surface_write_to_png(surf, out_path);
	cairo_surface_destroy(surf);
	return st == CAIRO_STATUS_SUCCESS;
}

int
kde_svg_render_doc_png(const struct kde_svg *svg, int size_px,
                       const char *png_out, char *err, size_t err_cap)
{
	cairo_surface_t *surf;
	cairo_t *cr;
	RsvgRectangle vp;
	GError *gerr = NULL;
	cairo_status_t st;
	gboolean ok;

	if (!svg || size_px <= 0 || !png_out || !*png_out) {
		if (err && err_cap)
			snprintf(err, err_cap, "invalid render arguments");
		return 0;
	}
	surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size_px,
	                                  size_px);
	if (cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
		if (err && err_cap)
			snprintf(err, err_cap, "cannot allocate surface");
		cairo_surface_destroy(surf);
		return 0;
	}
	cr = cairo_create(surf);
	vp.x = 0.0;
	vp.y = 0.0;
	if (!svg->has_viewbox && svg->vp.width > 0.0 && svg->vp.height > 0.0) {
		cairo_scale(cr, (double)size_px / svg->vp.width,
		            (double)size_px / svg->vp.height);
		vp.width = svg->vp.width;
		vp.height = svg->vp.height;
	} else {
		vp.width = (double)size_px;
		vp.height = (double)size_px;
	}
	ok = rsvg_handle_render_document(svg->handle, cr, &vp, &gerr);
	cairo_destroy(cr);
	if (!ok) {
		if (err && err_cap)
			snprintf(err, err_cap, "%s",
			         (gerr && gerr->message) ? gerr->message :
			                                   "render failed");
		if (gerr)
			g_clear_error(&gerr);
		cairo_surface_destroy(surf);
		return 0;
	}
	st = cairo_surface_write_to_png(surf, png_out);
	cairo_surface_destroy(surf);
	if (st != CAIRO_STATUS_SUCCESS) {
		if (err && err_cap)
			snprintf(err, err_cap, "cannot write %s: %s", png_out,
			         cairo_status_to_string(st));
		return 0;
	}
	return 1;
}

int
kde_svg_render_icon(const char *svg_path, const char *css, int size_px,
                    const char *png_out, char *err, size_t err_cap)
{
	struct kde_svg *svg;
	int ok;

	if (!(svg = kde_svg_open_icon(svg_path, css))) {
		if (err && err_cap)
			snprintf(err, err_cap, "cannot open %s",
			         svg_path ? svg_path : "(null)");
		return 0;
	}
	ok = kde_svg_render_doc_png(svg, size_px, png_out, err, err_cap);
	kde_svg_close(svg);
	return ok;
}

double
kde_svg_hint(const struct kde_svg *svg, const char *pfx, const char *edge,
             const char *kind, int vertical, double dflt)
{
	char id[128];
	struct kde_rect r;

	snprintf(id, sizeof(id), "%shint-%s-%s", pfx, edge, kind);
	if (kde_svg_has(svg, id) && kde_svg_bounds(svg, id, &r))
		return vertical ? r.h : r.w;
	if (!strcmp(kind, "margin")) {
		snprintf(id, sizeof(id), "%s%s", pfx, edge);
		if (kde_svg_has(svg, id) && kde_svg_bounds(svg, id, &r))
			return vertical ? r.h : r.w;
	}
	return dflt;
}

void
kde_svg_write_hints(FILE *tsv, const struct kde_svg *svg, const char *row,
                    const char *label, const char *pfx, const char *kind,
                    double dflt)
{
	fprintf(tsv, "%s\t%s\t%g\t%g\t%g\t%g\n", row, label,
	        kde_svg_hint(svg, pfx, "left", kind, 0, dflt),
	        kde_svg_hint(svg, pfx, "top", kind, 1, dflt),
	        kde_svg_hint(svg, pfx, "right", kind, 0, dflt),
	        kde_svg_hint(svg, pfx, "bottom", kind, 1, dflt));
}

void
kde_svg_export_piece(const struct kde_svg *svg, FILE *tsv, const char *out_dir,
                     const char *out_id, const char *src_id, int w, int h,
                     int mirror_h)
{
	char *png;
	struct kde_rect b;

	if (!kde_svg_has(svg, src_id) || !kde_svg_bounds(svg, src_id, &b))
		die("missing %s", src_id);
	if (w <= 0)
		w = (int)lround(b.w * 2.0);
	if (h <= 0)
		h = (int)lround(b.h * 2.0);
	png = pathf("%s/%s.png", out_dir, out_id);
	if (!kde_svg_render_png(svg, src_id, w, h, png, mirror_h, NULL))
		die("cannot render %s", png);
	free(png);
	fprintf(tsv, "%s\t%g\t%g\n", out_id, b.w, b.h);
}
