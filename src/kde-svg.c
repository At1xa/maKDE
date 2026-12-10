/*
 * Shared KDE Plasma/Aurorae SVG loading, KColorScheme recolouring,
 * and librsvg/cairo rendering.
 */
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <librsvg/rsvg.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <zlib.h>

#include "asset-path.h"
#include "kde-svg.h"
#include "util.h"

struct kde_svg {
	RsvgHandle *handle;
	RsvgRectangle vp, vb;
	int has_viewbox, par_none;
	char *xml;
	size_t xml_len;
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
	char sub[PATH_MAX];
	int i, k;

	if (path_kind(dir) != 'd')
		return 0;
	for (i = 0; i < 4; i++) {
		snprintf(sub, sizeof(sub), "%s/%s", dir, subs[i]);
		k = path_kind(sub);
		if (i < 2 ? k == 'd' : k != 0)
			return 1;
	}
	return 0;
}

static void
add_rootf(struct vec *v, const char *fmt, ...)
{
	char buf[PATH_MAX];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	vec_add_unique(v, buf);
}

static void
add_kde_roots(const char *data_dir, const char *first, const char *sub,
              const char *vsub, int with_plasma, struct vec *roots)
{
	static const char *const pkgs[2] = { "oxygen", "libplasma/src" };
	char dir[1024];
	const char *env;
	size_t idx;
	int k, rc;

	vec_add_unique(roots, first);
	if (data_dir && *data_dir) {
		add_rootf(roots, "%s/kde/%s", data_dir, sub);
		add_rootf(roots, "%s/%s", data_dir, sub);
	}
	for (idx = 0; (rc = mak4_kde_search_dir(idx, dir, sizeof(dir))) >= 0;
	     idx++)
		if (rc)
			add_rootf(roots, "%s/%s", dir, sub);
	for (k = 0; k < (with_plasma ? 2 : 1); k++) {
		if ((env = getenv("MAK4_VENDOR_DIR")) && *env)
			add_rootf(roots, "%s/%s/%s", env, pkgs[k], vsub);
		if ((env = getenv("MAK4_ROOT")) && *env)
			add_rootf(roots, "%s/vendor/%s/%s", env, pkgs[k],
			          vsub);
		add_rootf(roots, "vendor/%s/%s", pkgs[k], vsub);
		add_rootf(roots, "%s/%s", pkgs[k], vsub);
	}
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
	if (!strcmp(name, "default"))
		return resolve_in_roots(roots, "breeze");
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
add_ini_fallbacks_buf(const char *text, const char *grp, const char *k1,
                      const char *k2, struct vec *out)
{
	char val[1024];

	if (ini_get_buf(text, grp, k1, val, sizeof(val)))
		add_comma_names(out, val);
	if (k2 && ini_get_buf(text, grp, k2, val, sizeof(val)))
		add_comma_names(out, val);
}

static void
read_fallback_names(const char *dir, struct vec *out)
{
	static const char *const metas[2] = { "metadata.json",
	                                      "metadata.json.cmake" };
	char *path, *text;
	int i;

	for (i = 0; i < 2; i++) {
		path = pathf("%s/%s", dir, metas[i]);
		if ((text = read_text(path))) {
			json_scan(text, 1, 0, out);
			free(text);
		}
		free(path);
	}
	path = pathf("%s/plasmarc", dir);
	if ((text = read_text(path))) {
		add_ini_fallbacks_buf(text, "Settings", "FallbackTheme",
		                      "FallbackImageSet", out);
		free(text);
	}
	free(path);
	path = pathf("%s/metadata.desktop", dir);
	if ((text = read_text(path))) {
		add_ini_fallbacks_buf(text, "Settings", "FallbackTheme",
		                      "FallbackImageSet", out);
		add_ini_fallbacks_buf(text, "Desktop Entry",
		                      "X-Plasma-FallbackTheme", "Inherits",
		                      out);
		free(text);
	}
	free(path);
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
build_theme_chain(const char *theme_dir, const char *data_dir,
                  struct vec *chain)
{
	static const char *const fbs[2] = { "breeze", "oxygen" };
	struct vec roots = { 0 };
	char *abs_dir = abs_path(theme_dir), *parent, *slash;
	int i;

	if (!abs_dir)
		return;
	parent = copy_string(abs_dir);
	if ((slash = strrchr(parent, '/')) && slash != parent)
		*slash = '\0';
	else if (slash)
		parent[1] = '\0';
	add_kde_roots(data_dir, parent, "plasma/desktoptheme", "desktoptheme",
	              1, &roots);
	visit_chain(abs_dir, &roots, chain);
	for (i = 0; i < 2; i++) {
		char *fb = resolve_in_roots(&roots, fbs[i]);

		visit_chain(fb, &roots, chain);
		free(fb);
	}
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
	struct vec roots = { 0 };
	char *cand = NULL;
	size_t i;

	if (!name || !*name)
		return NULL;
	if (path_kind(name) == 'f')
		return copy_string(name);
	add_kde_roots(data_dir, NULL, "color-schemes", "color-schemes", 0,
	              &roots);
	for (i = 0; i < roots.n && !cand; i++)
		cand = first_path(pathf("%s/%s.colors", roots.v[i], name));
	vfree(&roots);
	return cand;
}

static char *
pick_existing_colors(const struct vec *chain, int skip_fallback)
{
	char *cand;
	size_t i, n = skip_fallback && chain->n > 0 ? 1 : chain->n;

	for (i = 0; i < n; i++)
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

int
kde_svg_parse_color(const char *spec, struct kde_rgb *out)
{
	const char *s, *e, *p;
	long vals[4];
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
		unsigned u[3];

		for (i = 0; i < 6 && isxdigit((unsigned char)s[i]); i++)
			;
		if (i == 6 &&
		    sscanf(s, "%2x%2x%2x", &u[0], &u[1], &u[2]) == 3) {
			if (out)
				*out = (struct kde_rgb){ (int)u[0], (int)u[1],
				                         (int)u[2] };
			return 1;
		}
	}
	for (i = 0, p = s; i < 4; i++) {
		char *endp;

		p = skip_ws(p);
		if (p >= e || !isdigit((unsigned char)*p))
			return 0;
		vals[i] = strtol(p, &endp, 10);
		if (endp == p || vals[i] < 0 || vals[i] > 255)
			return 0;
		for (p = endp; p < e && isspace((unsigned char)*p); p++)
			;
		if (p == e) {
			if (i < 2)
				return 0;
			break;
		}
		if (i == 3 || *p++ != ',')
			return 0;
	}
	if (out)
		*out = (struct kde_rgb){ (int)vals[0], (int)vals[1],
		                         (int)vals[2] };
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
	static const struct {
		int s, r;
		struct kde_rgb c;
	} ov[8] = {
		{ SET_BUTTON, ROLE_BG_NORMAL, { 252, 252, 252 } },
		{ SET_VIEW, ROLE_BG_NORMAL, { 255, 255, 255 } },
		{ SET_TOOLTIP, ROLE_BG_NORMAL, { 247, 247, 247 } },
		{ SET_HEADER, ROLE_BG_NORMAL, { 222, 224, 226 } },
		{ SET_COMPLEMENTARY, ROLE_BG_NORMAL, { 42, 46, 50 } },
		{ SET_COMPLEMENTARY, ROLE_FG_NORMAL, { 252, 252, 252 } },
		{ SET_COMPLEMENTARY, ROLE_FG_INACTIVE, { 161, 169, 177 } },
		{ SET_COMPLEMENTARY, ROLE_FG_LINK, { 29, 153, 243 } },
	};
	int s, r;

	memset(sc, 0, sizeof(*sc));
	for (s = 0; s < N_SETS; s++)
		for (r = 0; r < N_ROLES; r++)
			sc->sets[s].roles[r] = (s == SET_SELECTION) ?
			                               base_sel[r] :
			                               base_win[r];
	for (s = 0; s < 8; s++)
		sc->sets[ov[s].s].roles[ov[s].r] = ov[s].c;
	sc->accent = sc->sets[SET_SELECTION].roles[ROLE_BG_NORMAL];
}

static void
overlay_colors_ini(struct kde_scheme *sc, const char *ini,
                   int inherit_window_decor, int header_fallback)
{
	static const int prop_roles[3] = { ROLE_DEC_FOCUS, ROLE_DEC_HOVER,
	                                   ROLE_FG_ACTIVE };
	int present[N_SETS][N_ROLES], seen[N_SETS][N_ROLES];
	const char *p, *nl, *s_ptr, *e, *eq, *ke, *vs, *rb;
	int cur_set = -1, s, r, k, header_any = 0, window_any = 0;

	memset(present, 0, sizeof(present));
	memset(seen, 0, sizeof(seen));
	for (p = ini; *p; p = *nl ? nl + 1 : nl) {
		nl = p + strcspn(p, "\r\n");
		for (s_ptr = p; s_ptr < nl && isspace((unsigned char)*s_ptr);
		     s_ptr++)
			;
		for (e = nl; e > s_ptr && isspace((unsigned char)e[-1]); e--)
			;
		if (s_ptr == e || *s_ptr == '#' || *s_ptr == ';')
			continue;
		if (*s_ptr == '[') {
			if ((rb = memchr(s_ptr, ']', (size_t)(e - s_ptr)))) {
				size_t gl = (size_t)(rb - (s_ptr + 1));

				cur_set = -1;
				if (gl > 7 && !memcmp(s_ptr + 1, "Colors:", 7))
					for (s = 0; s < N_SETS; s++)
						if (strlen(set_names[s]) ==
						            gl - 7 &&
						    !memcmp(s_ptr + 8,
						            set_names[s],
						            gl - 7)) {
							cur_set = s;
							break;
						}
			}
			continue;
		}
		if (cur_set < 0 ||
		    !(eq = memchr(s_ptr, '=', (size_t)(e - s_ptr))))
			continue;
		for (ke = eq; ke > s_ptr && isspace((unsigned char)ke[-1]);
		     ke--)
			;
		for (r = 0; r < N_ROLES; r++) {
			size_t klen = strlen(role_keys[r]);

			if ((size_t)(ke - s_ptr) == klen &&
			    !memcmp(s_ptr, role_keys[r], klen))
				break;
		}
		if (r == N_ROLES || seen[cur_set][r])
			continue;
		seen[cur_set][r] = 1;
		for (vs = eq + 1; vs < e && isspace((unsigned char)*vs); vs++)
			;
		{
			char val[128];
			struct kde_rgb rgb;

			snprintf(val, sizeof(val), "%.*s", (int)(e - vs), vs);
			if (kde_svg_parse_color(val, &rgb)) {
				sc->sets[cur_set].roles[r] = rgb;
				present[cur_set][r] = 1;
				if (cur_set == SET_HEADER)
					header_any = 1;
				if (cur_set == SET_WINDOW)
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
apply_color_file(struct kde_scheme *sc, const char *path, int hd)
{
	char *ini = path ? read_text(path) : NULL;

	if (ini) {
		overlay_colors_ini(sc, ini, 1, hd);
		free(ini);
	}
}

static void
resolve_scheme(const char *plasma_colors, const char *scheme_colors,
               const char *accent_spec, const char *data_override,
               struct kde_scheme *out)
{
	const char *eff_scheme, *eff_accent;
	char *data_dir, *sp = NULL, *pp = NULL;
	struct kde_rgb acc;

	init_breeze_defaults(out);
	data_dir = kde_data_dir(data_override);
	eff_scheme = (scheme_colors && *scheme_colors) ?
	                     scheme_colors :
	                     getenv("MAK4_COLOR_SCHEME");
	if (eff_scheme && *eff_scheme)
		sp = (scheme_colors && *scheme_colors) ?
		             resolve_color_path(eff_scheme, data_dir) :
		             find_color_scheme(eff_scheme, data_dir);
	if (plasma_colors && *plasma_colors)
		pp = resolve_color_path(plasma_colors, data_dir);
	apply_color_file(out, sp, 1);
	apply_color_file(out, pp, 0);
	free(sp);
	free(pp);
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
		int set, role, extra;
	} rules[13] = {
		{ "Text", SET_WINDOW, ROLE_FG_NORMAL, 1 },
		{ "Background", SET_WINDOW, ROLE_BG_NORMAL, 1 },
		{ "Highlight", SET_SELECTION, ROLE_BG_NORMAL, 0 },
		{ "HighlightedText", SET_SELECTION, ROLE_FG_NORMAL, 1 },
		{ "PositiveText", SET_WINDOW, ROLE_FG_POSITIVE, 1 },
		{ "NeutralText", SET_WINDOW, ROLE_FG_NEUTRAL, 1 },
		{ "NegativeText", SET_WINDOW, ROLE_FG_NEGATIVE, 1 },
		{ "ActiveText", SET_WINDOW, ROLE_FG_ACTIVE, 1 },
		{ "InactiveText", SET_WINDOW, ROLE_FG_INACTIVE, 1 },
		{ "LinkText", SET_WINDOW, ROLE_FG_LINK, 0 },
		{ "VisitedText", SET_WINDOW, ROLE_FG_VISITED, 0 },
		{ "Hover", SET_WINDOW, ROLE_DEC_HOVER, 1 },
		{ "Focus", SET_WINDOW, ROLE_DEC_FOCUS, 1 },
	};
	static const int extra_sets[5] = { SET_BUTTON, SET_VIEW, SET_TOOLTIP,
	                                   SET_COMPLEMENTARY, SET_HEADER };
	struct kde_scheme sc;
	struct str_buf css = { 0 };
	int i, s;

	resolve_scheme(plasma_colors, scheme_colors, accent_spec,
	               data_override, &sc);
	sb_adds(&css, "");
	for (i = 0; i < 13; i++)
		sb_add_rule(&css, "", rules[i].name,
		            sc.sets[rules[i].set].roles[rules[i].role]);
	sb_add_rule(&css, "", "Accent", sc.accent);
	for (s = 0; s < 5; s++) {
		int es = extra_sets[s];

		for (i = 0; i < 13; i++)
			if (rules[i].extra) {
				int ss = rules[i].set == SET_SELECTION ?
				                 SET_SELECTION :
				                 es;

				sb_add_rule(&css, set_names[es], rules[i].name,
				            sc.sets[ss].roles[rules[i].role]);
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

static const char *
find_root_svg(const char *s, size_t len, const char **gt_out)
{
	const char *p = s, *limit = s + len, *gt;

	while (p < limit && (p = memchr(p, '<', (size_t)(limit - p)))) {
		const char *skip_end = NULL;

		if (limit - p >= 4 && !memcmp(p, "<!--", 4))
			skip_end = "-->";
		else if (limit - p >= 2 && p[1] == '?')
			skip_end = "?>";
		if (skip_end) {
			const char *e = strstr(p + 2, skip_end);

			p = e ? e + strlen(skip_end) : limit;
			continue;
		}
		if (is_tag(s, len, (size_t)(p - s) + 1, "svg")) {
			if (!(gt = find_tag_gt(p, limit)) ||
			    (gt > p && gt[-1] == '/'))
				return NULL;
			if (gt_out)
				*gt_out = gt;
			return p;
		}
		p++;
	}
	return NULL;
}

static char *
inject_style_after_svg(const char *contents, size_t len, const char *css,
                       size_t *out_len)
{
	struct str_buf out = { 0 };
	const char *gt;

	if (find_root_svg(contents, len, &gt)) {
		sb_add(&out, contents, (size_t)(gt + 1 - contents));
		sb_adds(&out, "<style id=\"current-color-scheme\" "
		              "type=\"text/css\">");
		sb_adds(&out, css);
		sb_adds(&out, "</style>");
		sb_add(&out, gt + 1, (size_t)(contents + len - (gt + 1)));
	} else {
		sb_add(&out, contents, len);
	}
	if (out_len)
		*out_len = out.len;
	return out.data;
}

static struct kde_rect
svg_user_bounds(const struct kde_svg *svg, struct kde_rect r)
{
	double sx, sy, ox = 0.0, oy = 0.0;

	if (!svg->has_viewbox || svg->vb.width <= 0.0 ||
	    svg->vb.height <= 0.0 || svg->vp.width <= 0.0 ||
	    svg->vp.height <= 0.0)
		return r;
	sx = svg->vp.width / svg->vb.width;
	sy = svg->vp.height / svg->vb.height;
	if (!svg->par_none && fabs(sx - sy) > 1e-6) {
		sx = sy = fmin(sx, sy);
		ox = (svg->vp.width - svg->vb.width * sx) / 2.0;
		oy = (svg->vp.height - svg->vb.height * sy) / 2.0;
	}
	return (struct kde_rect){ svg->vb.x + (r.x - ox) / sx,
	                          svg->vb.y + (r.y - oy) / sy, r.w / sx,
	                          r.h / sy };
}

static char *
patch_svg_viewport(const struct kde_svg *svg, struct kde_rect r,
                   size_t *out_len)
{
	struct kde_rect u = svg_user_bounds(svg, r);
	struct str_buf out = { 0 };
	const char *xml = svg->xml, *limit = xml + svg->xml_len, *p, *gt, *cur;
	char buf[256];

	if (!xml || !(p = find_root_svg(xml, svg->xml_len, &gt)))
		return NULL;
	sb_add(&out, xml, (size_t)(p + 4 - xml));
	for (cur = p + 4; cur < gt;) {
		const char *sp = cur, *eq, *ke, *q, *ve;
		size_t klen;
		char qt;

		for (; sp < gt && isspace((unsigned char)*sp); sp++)
			;
		if (sp >= gt)
			break;
		if (!(eq = memchr(sp, '=', (size_t)(gt - sp)))) {
			sb_add(&out, cur, (size_t)(gt - cur));
			break;
		}
		for (ke = eq; ke > sp && isspace((unsigned char)ke[-1]); ke--)
			;
		for (q = eq + 1; q < gt && isspace((unsigned char)*q); q++)
			;
		qt = (q < gt && (*q == '"' || *q == '\'')) ? *q : 0;
		ve = qt ? memchr(q + 1, qt, (size_t)(gt - (q + 1))) : NULL;
		if (!ve) {
			sb_add(&out, cur, (size_t)(gt - cur));
			break;
		}
		klen = (size_t)(ke - sp);
		if (!((klen == 5 && !memcmp(sp, "width", 5)) ||
		      (klen == 6 && !memcmp(sp, "height", 6)) ||
		      (klen == 7 && !memcmp(sp, "viewBox", 7)) ||
		      (klen == 19 && !memcmp(sp, "preserveAspectRatio", 19))))
			sb_add(&out, cur, (size_t)(ve + 1 - cur));
		cur = ve + 1;
	}
	snprintf(buf, sizeof(buf),
	         " width=\"%.17g\" height=\"%.17g\" "
	         "viewBox=\"%.17g %.17g %.17g %.17g\" "
	         "preserveAspectRatio=\"none\"",
	         r.w, r.h, u.x, u.y, u.w, u.h);
	sb_adds(&out, buf);
	sb_add(&out, gt, (size_t)(limit - gt));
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

static char *
apply_svg_pass(char *buf, size_t *len, const char *needle,
               char *(*fn)(const char *, size_t, size_t *))
{
	char *next;

	if (!strstr(buf, needle))
		return buf;
	next = fn(buf, *len, len);
	free(buf);
	return next;
}

static struct kde_svg *
open_svg_internal(const char *svg_path, const char *css, int strip_qt4)
{
	GError *err = NULL;
	char *buf, *next;
	const char *rp, *gt, *vs, *ve;
	size_t len = 0;
	RsvgHandle *h;
	struct kde_svg *svg;
	gboolean hw = 0, hh = 0, hv = 0;
	RsvgLength lw, lh;
	RsvgRectangle vb = { 0 };
	gdouble pw = 0, ph = 0;

	if (!(buf = read_svg_bytes(svg_path, &len)))
		return NULL;
	if (css && *css && strstr(buf, "current-color-scheme")) {
		next = recolour_svg(buf, len, css, &len);
		free(buf);
		if (!(buf = next) || len == 0) {
			free(buf);
			return NULL;
		}
	} else if (css && *css && strstr(buf, "ColorScheme-")) {
		next = inject_style_after_svg(buf, len, css, &len);
		free(buf);
		buf = next;
	}
	if (strip_qt4)
		buf = apply_svg_pass(buf, &len, "<pattern",
		                     strip_qt4_patterns);
	buf = apply_svg_pass(buf, &len, "<image", normalize_images);
	h = rsvg_handle_new_from_data((const guint8 *)buf, len, &err);
	if (!h) {
		free(buf);
		if (err)
			g_clear_error(&err);
		return NULL;
	}
	rsvg_handle_set_dpi(h, 96.0);
	svg = emalloc(sizeof(*svg));
	svg->handle = h;
	svg->xml = buf;
	svg->xml_len = len;
	svg->par_none = (rp = find_root_svg(buf, len, &gt)) &&
	                find_attr(rp, gt, "preserveAspectRatio", &vs, &ve) &&
	                ve - vs == 4 && !memcmp(vs, "none", 4);
	rsvg_handle_get_intrinsic_dimensions(h, &hw, &lw, &hh, &lh, &hv, &vb);
	svg->has_viewbox = hv ? 1 : 0;
	svg->vb = vb;
	svg->vp = (RsvgRectangle){ 0.0, 0.0, 100.0, 100.0 };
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

void
kde_svg_theme_chain(const char *input, const char *data_dir, struct vec *chain)
{
	struct vec roots = { 0 };
	char *dd, *theme_dir;

	if (!input || !*input || !chain)
		return;
	dd = kde_data_dir(data_dir);
	if (path_kind(input) == 'd') {
		theme_dir = abs_path(input);
	} else {
		add_kde_roots(dd, NULL, "plasma/desktoptheme", "desktoptheme",
		              1, &roots);
		theme_dir = resolve_in_roots(&roots, input);
		vfree(&roots);
	}
	if (theme_dir) {
		build_theme_chain(theme_dir, dd, chain);
		free(theme_dir);
	}
	free(dd);
}

struct kde_svg *
kde_svg_open_theme_layered(const char *input, const char *rel_path,
                           const char *data_override,
                           const char *plasma_colors,
                           const char *scheme_colors, const char *accent_spec)
{
	static const char *const exts[2] = { ".svgz", ".svg" };
	char *data_dir, *svg_path = NULL, *plasma_path = NULL,
			*scheme_path = NULL, *css;
	const char *eff_scheme;
	struct vec chain = { 0 };
	struct kde_svg *svg;
	size_t i;
	int e, r_idx;

	data_dir = kde_data_dir(data_override);
	eff_scheme = (scheme_colors && *scheme_colors) ?
	                     scheme_colors :
	                     getenv("MAK4_COLOR_SCHEME");
	if (eff_scheme && *eff_scheme) {
		scheme_path = find_color_scheme(eff_scheme, data_dir);
		if (!scheme_path && scheme_colors && *scheme_colors)
			scheme_path = copy_string(scheme_colors);
	}
	if (plasma_colors && *plasma_colors)
		plasma_path = resolve_color_path(plasma_colors, data_dir);
	if (path_kind(input) == 'f') {
		svg_path = copy_string(input);
	} else {
		kde_svg_theme_chain(input, data_override, &chain);
		for (i = 0; i < chain.n && !svg_path; i++) {
			const char *rels[2] = {
				rel_path, mak4_starts(rel_path, "solid/") ?
						  rel_path + 6 :
						  NULL
			};

			for (r_idx = 0; r_idx < 2 && rels[r_idx] && !svg_path;
			     r_idx++)
				for (e = 0; e < 2 && !svg_path; e++)
					svg_path = first_path(
						pathf("%s/%s%s", chain.v[i],
						      rels[r_idx], exts[e]));
		}
		if (!svg_path)
			die("missing %s.svg[z] in theme chain", rel_path);
		if (!plasma_path)
			plasma_path = pick_existing_colors(
				&chain, scheme_path != NULL);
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

void
kde_svg_close(struct kde_svg *svg)
{
	if (!svg)
		return;
	if (svg->handle)
		g_object_unref(svg->handle);
	free(svg->xml);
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

static float
clamp_unit(float v)
{
	return !(v > 0.0f) ? 0.0f : (v >= 1.0f ? 1.0f : v);
}

static void
unpremul_px(const float p[4], float out[4])
{
	float a = clamp_unit(p[3]);
	int c;

	if (a < 0.5f / 65535.0f) {
		out[0] = out[1] = out[2] = out[3] = 0.0f;
		return;
	}
	for (c = 0; c < 3; c++)
		out[c] = clamp_unit(p[c] / p[3]);
	out[3] = a;
}

static int
rgba128f_is_exact_u8(cairo_surface_t *surf)
{
	int w = cairo_image_surface_get_width(surf);
	int h = cairo_image_surface_get_height(surf);
	int ss = cairo_image_surface_get_stride(surf) / (int)sizeof(float);
	const float *sp;
	int x, y, c;

	cairo_surface_flush(surf);
	sp = (const float *)cairo_image_surface_get_data(surf);
	for (y = 0; y < h; y++) {
		const float *row = sp + y * ss;

		for (x = 0; x < w; x++) {
			float u[4], a8;

			unpremul_px(row + x * 4, u);
			a8 = u[3] * 255.0f;
			if (a8 > 1e-3f && a8 < 255.0f - 1e-3f)
				return 0;
			for (c = 0; c < 3; c++) {
				float v = u[c] * 255.0f;

				if (fabsf(v - roundf(v)) > 1e-3f)
					return 0;
			}
		}
	}
	return 1;
}

static void
rgba128f_to_argb32(cairo_surface_t *src, cairo_surface_t *dst)
{
	int w = cairo_image_surface_get_width(src);
	int h = cairo_image_surface_get_height(src);
	int ss = cairo_image_surface_get_stride(src) / (int)sizeof(float);
	int ds = cairo_image_surface_get_stride(dst);
	const float *sp;
	unsigned char *dp;
	int x, y, c;

	cairo_surface_flush(src);
	sp = (const float *)cairo_image_surface_get_data(src);
	dp = cairo_image_surface_get_data(dst);
	for (y = 0; y < h; y++) {
		const float *srow = sp + y * ss;
		unsigned char *drow = dp + y * ds;

		for (x = 0; x < w; x++) {
			float u[4];
			uint32_t out = 0;
			int a, ch[3];

			unpremul_px(srow + x * 4, u);
			a = clamp_u8((int)lroundf(u[3] * 255.0f));
			if (a > 0) {
				for (c = 0; c < 3; c++)
					ch[c] = (clamp_u8((int)lroundf(
							 u[c] * 255.0f)) *
					                 a +
					         127) /
					        255;
				out = ((uint32_t)a << 24) |
				      ((uint32_t)ch[0] << 16) |
				      ((uint32_t)ch[1] << 8) | (uint32_t)ch[2];
			}
			memcpy(drow + x * 4, &out, 4);
		}
	}
	cairo_surface_mark_dirty(dst);
}

static void
put_be32(unsigned char dst[4], uint32_t v)
{
	dst[0] = (unsigned char)(v >> 24);
	dst[1] = (unsigned char)(v >> 16);
	dst[2] = (unsigned char)(v >> 8);
	dst[3] = (unsigned char)(v & 0xff);
}

static int
write_png_chunk(FILE *fp, const char type[4], const unsigned char *data,
                size_t len)
{
	unsigned char hdr[8], tail[4];
	uLong crc;
	size_t off;

	if (len > 0x7fffffffU)
		return 0;
	put_be32(hdr, (uint32_t)len);
	memcpy(hdr + 4, type, 4);
	crc = crc32(0L, Z_NULL, 0);
	crc = crc32(crc, (const Bytef *)type, 4);
	for (off = 0; off < len;) {
		uInt step = len - off > 0x40000000U ? 0x40000000U :
		                                      (uInt)(len - off);

		crc = crc32(crc, data + off, step);
		off += step;
	}
	put_be32(tail, (uint32_t)crc);
	return fwrite(hdr, 1, 8, fp) == 8 &&
	       (len == 0 || fwrite(data, 1, len, fp) == len) &&
	       fwrite(tail, 1, 4, fp) == 4;
}

static uint16_t
quant_u16(float v)
{
	long q = lround((double)clamp_unit(v) * 65535.0);

	return q <= 0 ? 0 : (q >= 65535 ? 65535 : (uint16_t)q);
}

static int
write_png_rgba16(cairo_surface_t *surf, const char *out_path)
{
	static const unsigned char sig[8] = { 0x89, 0x50, 0x4e, 0x47,
	                                      0x0d, 0x0a, 0x1a, 0x0a };
	static const unsigned char srgb[1] = { 0 };
	int w = cairo_image_surface_get_width(surf);
	int h = cairo_image_surface_get_height(surf);
	int ss = cairo_image_surface_get_stride(surf) / (int)sizeof(float);
	const float *sp;
	unsigned char *raw = NULL, *zbuf = NULL, ihdr[13];
	size_t row_len, raw_len;
	uLongf zlen;
	FILE *fp = NULL;
	int x, y, c, ok = 0;

	if (w <= 0 || h <= 0 || w > 16384 || h > 16384)
		return 0;
	row_len = 1 + (size_t)w * 8;
	raw_len = (size_t)h * row_len;
	if (!(raw = malloc(raw_len)))
		return 0;
	cairo_surface_flush(surf);
	sp = (const float *)cairo_image_surface_get_data(surf);
	for (y = 0; y < h; y++) {
		const float *srow = sp + y * ss;
		unsigned char *dst = raw + (size_t)y * row_len;
		unsigned char prev[8] = { 0 };

		*dst++ = 1;
		for (x = 0; x < w; x++, dst += 8) {
			float u[4];
			unsigned char cur[8];

			unpremul_px(srow + x * 4, u);
			for (c = 0; c < 4; c++) {
				uint16_t v = quant_u16(u[c]);

				cur[c * 2] = (unsigned char)(v >> 8);
				cur[c * 2 + 1] = (unsigned char)(v & 0xff);
			}
			for (c = 0; c < 8; c++) {
				dst[c] = (unsigned char)(cur[c] - prev[c]);
				prev[c] = cur[c];
			}
		}
	}
	zlen = compressBound((uLong)raw_len);
	if (!(zbuf = malloc((size_t)zlen)) ||
	    compress2(zbuf, &zlen, raw, (uLong)raw_len,
	              Z_DEFAULT_COMPRESSION) != Z_OK)
		goto out;
	put_be32(ihdr, (uint32_t)w);
	put_be32(ihdr + 4, (uint32_t)h);
	ihdr[8] = 16;
	ihdr[9] = 6;
	ihdr[10] = 0;
	ihdr[11] = 0;
	ihdr[12] = 0;
	if (!(fp = fopen(out_path, "wb")))
		goto out;
	ok = fwrite(sig, 1, sizeof(sig), fp) == sizeof(sig) &&
	     write_png_chunk(fp, "IHDR", ihdr, sizeof(ihdr)) &&
	     write_png_chunk(fp, "sRGB", srgb, sizeof(srgb)) &&
	     write_png_chunk(fp, "IDAT", zbuf, (size_t)zlen) &&
	     write_png_chunk(fp, "IEND", NULL, 0);
	if (fclose(fp) != 0)
		ok = 0;
	fp = NULL;
	if (!ok)
		unlink(out_path);
out:
	if (fp)
		fclose(fp);
	free(zbuf);
	free(raw);
	return ok;
}

static int
render_cropped_layer(const struct kde_svg *svg, cairo_t *cr, const char *sub,
                     struct kde_rect r, struct kde_rect dst)
{
	size_t plen = 0;
	char *patched = patch_svg_viewport(svg, r, &plen);
	RsvgHandle *ch;
	RsvgRectangle cvp = { 0.0, 0.0, r.w, r.h };
	GError *err = NULL;
	int ok;

	if (!patched)
		return 0;
	ch = rsvg_handle_new_from_data((const guint8 *)patched, plen, &err);
	free(patched);
	if (!ch) {
		if (err)
			g_clear_error(&err);
		return 0;
	}
	rsvg_handle_set_dpi(ch, 96.0);
	cairo_save(cr);
	cairo_translate(cr, dst.x, dst.y);
	cairo_scale(cr, dst.w / r.w, dst.h / r.h);
	ok = rsvg_handle_render_layer(ch, cr, sub, &cvp, &err);
	cairo_restore(cr);
	if (!ok && err)
		g_clear_error(&err);
	g_object_unref(ch);
	return ok ? 1 : 0;
}

static int
paint_fit(const struct kde_svg *svg, cairo_t *cr, const char *sub,
          struct kde_rect r, struct kde_rect dst)
{
	double sx = dst.w / r.w, sy = dst.h / r.h;
	double msx = svg->vp.width > 0.0 ? 16384.0 / svg->vp.width : sx;
	double msy = svg->vp.height > 0.0 ? 16384.0 / svg->vp.height : sy;

	if (round(sx) >= 1.0 && round(sy) >= 1.0 &&
	    fabs(sx - round(sx)) <= 1e-3 && fabs(sy - round(sy)) <= 1e-3 &&
	    sx <= msx && sy <= msy)
		return render_layer(svg, cr, sub, dst.x, dst.y, sx, sy, r);
	return render_cropped_layer(svg, cr, sub, r, dst) ||
	       render_layer(svg, cr, sub, dst.x, dst.y, sx, sy, r);
}

static void
mirror_rgba128f_h(cairo_surface_t *surf)
{
	int w = cairo_image_surface_get_width(surf);
	int h = cairo_image_surface_get_height(surf);
	int ss = cairo_image_surface_get_stride(surf) / (int)sizeof(float);
	float *d, t;
	int y, x, c;

	cairo_surface_flush(surf);
	d = (float *)cairo_image_surface_get_data(surf);
	for (y = 0; y < h; y++, d += ss)
		for (x = 0; x < w / 2; x++)
			for (c = 0; c < 4; c++) {
				t = d[x * 4 + c];
				d[x * 4 + c] = d[(w - 1 - x) * 4 + c];
				d[(w - 1 - x) * 4 + c] = t;
			}
	cairo_surface_mark_dirty(surf);
}

static cairo_surface_t *
render_float_surface(const struct kde_svg *svg, const char *sub,
                     struct kde_rect r, struct kde_rect dst, int pw, int ph,
                     int mirror_h)
{
	cairo_surface_t *fsurf;
	cairo_t *fcr;
	int ok;

	fsurf = cairo_image_surface_create(CAIRO_FORMAT_RGBA128F, pw, ph);
	if (cairo_surface_status(fsurf) != CAIRO_STATUS_SUCCESS) {
		cairo_surface_destroy(fsurf);
		return NULL;
	}
	fcr = cairo_create(fsurf);
	ok = paint_fit(svg, fcr, sub, r, dst);
	cairo_destroy(fcr);
	if (!ok) {
		cairo_surface_destroy(fsurf);
		return NULL;
	}
	if (mirror_h)
		mirror_rgba128f_h(fsurf);
	return fsurf;
}

int
kde_svg_paint(const struct kde_svg *svg, cairo_t *cr, const char *id,
              struct kde_rect dst)
{
	struct kde_rect r, td;
	char sub[512];
	cairo_surface_t *fsurf, *asurf;
	int tw, th;

	if (!svg || !cr || !id || !*id || dst.w <= 0.0 || dst.h <= 0.0 ||
	    !kde_svg_bounds(svg, id, &r) || r.w <= 0.0 || r.h <= 0.0)
		return 0;
	format_sub(sub, sizeof(sub), id);
	tw = (int)ceil(dst.w);
	th = (int)ceil(dst.h);
	if (tw >= 1 && tw <= 4096 && th >= 1 && th <= 4096) {
		td = (struct kde_rect){ 0.0, 0.0, dst.w, dst.h };
		if ((fsurf = render_float_surface(svg, sub, r, td, tw, th,
		                                  0))) {
			asurf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
			                                   tw, th);
			if (cairo_surface_status(asurf) ==
			    CAIRO_STATUS_SUCCESS) {
				rgba128f_to_argb32(fsurf, asurf);
				cairo_save(cr);
				cairo_set_source_surface(cr, asurf, dst.x,
				                         dst.y);
				cairo_paint(cr);
				cairo_restore(cr);
				cairo_surface_destroy(asurf);
				cairo_surface_destroy(fsurf);
				return 1;
			}
			cairo_surface_destroy(asurf);
			cairo_surface_destroy(fsurf);
		}
	}
	return paint_fit(svg, cr, sub, r, dst);
}

int
kde_svg_render_png(const struct kde_svg *svg, const char *id, int w, int h,
                   const char *out_path, int mirror_h,
                   const struct kde_rect *target)
{
	int pw = w > 1 ? w : 1, ph = h > 1 ? h : 1;
	struct kde_rect r, dst;
	char sub[512];
	cairo_surface_t *fsurf, *asurf;
	int ok;

	if (!svg || !id || !*id || !out_path || !kde_svg_bounds(svg, id, &r) ||
	    r.w <= 0.0 || r.h <= 0.0)
		return 0;
	dst = target ? *target :
	               (struct kde_rect){ 0.0, 0.0, (double)pw, (double)ph };
	if (dst.w <= 0.0 || dst.h <= 0.0)
		return 0;
	format_sub(sub, sizeof(sub), id);
	if (!(fsurf = render_float_surface(svg, sub, r, dst, pw, ph,
	                                   mirror_h)))
		return 0;
	if (rgba128f_is_exact_u8(fsurf)) {
		asurf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw,
		                                   ph);
		if (cairo_surface_status(asurf) == CAIRO_STATUS_SUCCESS) {
			rgba128f_to_argb32(fsurf, asurf);
			ok = cairo_surface_write_to_png(asurf, out_path) ==
			     CAIRO_STATUS_SUCCESS;
		} else {
			ok = 0;
		}
		cairo_surface_destroy(asurf);
	} else {
		ok = write_png_rgba16(fsurf, out_path);
	}
	cairo_surface_destroy(fsurf);
	return ok;
}

static int
fail_err(char *err, size_t cap, const char *fmt, ...)
{
	va_list ap;

	if (err && cap) {
		va_start(ap, fmt);
		vsnprintf(err, cap, fmt, ap);
		va_end(ap);
	}
	return 0;
}

int
kde_svg_render_doc_png(const struct kde_svg *svg, int size_px,
                       const char *png_out, char *err, size_t err_cap)
{
	cairo_surface_t *surf;
	cairo_t *cr;
	RsvgRectangle vp = { 0.0, 0.0, (double)size_px, (double)size_px };
	GError *gerr = NULL;
	cairo_status_t st;
	gboolean ok;

	if (!svg || size_px <= 0 || !png_out || !*png_out)
		return fail_err(err, err_cap, "invalid render arguments");
	surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size_px,
	                                  size_px);
	if (cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
		cairo_surface_destroy(surf);
		return fail_err(err, err_cap, "cannot allocate surface");
	}
	cr = cairo_create(surf);
	if (!svg->has_viewbox && svg->vp.width > 0.0 && svg->vp.height > 0.0) {
		cairo_scale(cr, (double)size_px / svg->vp.width,
		            (double)size_px / svg->vp.height);
		vp.width = svg->vp.width;
		vp.height = svg->vp.height;
	}
	ok = rsvg_handle_render_document(svg->handle, cr, &vp, &gerr);
	cairo_destroy(cr);
	if (!ok) {
		fail_err(err, err_cap, "%s",
		         (gerr && gerr->message) ? gerr->message :
		                                   "render failed");
		if (gerr)
			g_clear_error(&gerr);
		cairo_surface_destroy(surf);
		return 0;
	}
	st = cairo_surface_write_to_png(surf, png_out);
	cairo_surface_destroy(surf);
	return st == CAIRO_STATUS_SUCCESS ?
	               1 :
	               fail_err(err, err_cap, "cannot write %s: %s", png_out,
	                        cairo_status_to_string(st));
}

int
kde_svg_render_icon(const char *svg_path, const char *css, int size_px,
                    const char *png_out, char *err, size_t err_cap)
{
	struct kde_svg *svg;
	int ok;

	if (!(svg = kde_svg_open_icon(svg_path, css)))
		return fail_err(err, err_cap, "cannot open %s",
		                svg_path ? svg_path : "(null)");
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
	if (kde_svg_bounds(svg, id, &r))
		return vertical ? r.h : r.w;
	if (!strcmp(kind, "margin")) {
		snprintf(id, sizeof(id), "%s%s", pfx, edge);
		if (kde_svg_bounds(svg, id, &r))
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

int
kde_svg_export_piece(const struct kde_svg *svg, FILE *tsv, const char *out_dir,
                     const char *out_id, const char *src_id, int w, int h,
                     int mirror_h)
{
	char *png;
	struct kde_rect b;

	if (!kde_svg_bounds(svg, src_id, &b) || b.w <= 0.0 || b.h <= 0.0)
		return 0;
	if (w <= 0)
		w = (int)lround(b.w * 2.0);
	if (h <= 0)
		h = (int)lround(b.h * 2.0);
	png = pathf("%s/%s.png", out_dir, out_id);
	if (!kde_svg_render_png(svg, src_id, w, h, png, mirror_h, NULL))
		die("cannot render %s", png);
	free(png);
	fprintf(tsv, "%s\t%g\t%g\n", out_id, b.w, b.h);
	return 1;
}
