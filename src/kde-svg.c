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
pick_existing_colors(const struct vec *chain, const char *data_dir)
{
	const char *cs;
	char *cand;
	size_t i;

	if (chain->n > 0 &&
	    (cand = first_path(pathf("%s/colors", chain->v[0]))))
		return cand;
	if ((cs = getenv("MAK4_COLOR_SCHEME")) && *cs &&
	    (cand = find_color_scheme(cs, data_dir)))
		return cand;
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

static void
add_css_rule(struct str_buf *css, const char *ini, const char *group,
             const char *key, const char *pfx, const char *name)
{
	char grp[64], val[128], rule[160];
	int r, g, b, n;

	snprintf(grp, sizeof(grp), "Colors:%s", group);
	if (ini_get_buf(ini, grp, key, val, sizeof(val)) &&
	    sscanf(val, " %d , %d , %d", &r, &g, &b) == 3) {
		n = snprintf(rule, sizeof(rule),
		             ".ColorScheme-%s%s{color:#%02x%02x%02x;}", pfx,
		             name, r & 0xff, g & 0xff, b & 0xff);
		if (n > 0)
			sb_add(css, rule, (size_t)n);
	}
}

char *
kde_stylesheet(const char *colors_path, int full_sets)
{
	static const struct {
		const char *name, *key, *grp;
		int in_set;
	} roles[13] = { { "Text", "ForegroundNormal", NULL, 1 },
	                { "Background", "BackgroundNormal", NULL, 1 },
	                { "Highlight", "BackgroundNormal", "Selection", 0 },
	                { "HighlightedText", "ForegroundNormal", "Selection",
		          1 },
	                { "PositiveText", "ForegroundPositive", NULL, 1 },
	                { "NeutralText", "ForegroundNeutral", NULL, 1 },
	                { "NegativeText", "ForegroundNegative", NULL, 1 },
	                { "ActiveText", "ForegroundActive", NULL, 1 },
	                { "InactiveText", "ForegroundInactive", NULL, 1 },
	                { "LinkText", "ForegroundLink", NULL, 0 },
	                { "VisitedText", "ForegroundVisited", NULL, 0 },
	                { "Hover", "DecorationHover", NULL, 1 },
	                { "Focus", "DecorationFocus", NULL, 1 } };
	static const char *const sets[5] = { "Button", "View", "Tooltip",
	                                     "Complementary", "Header" };
	struct str_buf css = { 0 };
	char *ini;
	int i, s, j, limit = full_sets ? 11 : 7;

	sb_adds(&css, "");
	if (!colors_path || !*colors_path || !(ini = read_text(colors_path)))
		return css.data;
	for (i = 0; i < limit; i++)
		add_css_rule(&css, ini, roles[i].grp ? roles[i].grp : "Window",
		             roles[i].key, "", roles[i].name);
	if (full_sets)
		for (s = 0; s < 5; s++)
			for (j = 0; j < 13; j++)
				if (roles[j].in_set)
					add_css_rule(&css, ini,
					             roles[j].grp ?
					                     roles[j].grp :
					                     sets[s],
					             roles[j].key, sets[s],
					             roles[j].name);
	free(ini);
	return css.data;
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

struct kde_svg *
kde_svg_open_css(const char *svg_path, const char *css)
{
	GError *err = NULL;
	char *raw, *recoloured, *wrapped;
	size_t raw_len = 0, rec_len = 0, wlen = 0;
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
	} else {
		recoloured = raw;
		rec_len = raw_len;
	}
	wrapped = normalize_images(recoloured, rec_len, &wlen);
	free(recoloured);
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
kde_svg_open_theme(const char *input, const char *rel_path,
                   const char *data_override, const char *colors_override,
                   int full_sets)
{
	static const char *const exts[2] = { ".svgz", ".svg" };
	char *data_dir, *theme_dir, *svg_path = NULL, *colors_path = NULL,
				    *css;
	struct vec roots = { 0 }, chain = { 0 };
	struct kde_svg *svg;
	size_t i;
	int e;

	data_dir = kde_data_dir(data_override);
	if (path_kind(input) == 'f') {
		svg_path = copy_string(input);
		if (colors_override && *colors_override)
			colors_path = (colors_path = find_color_scheme(
					       colors_override, data_dir)) ?
			                      colors_path :
			                      copy_string(colors_override);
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
		if (colors_override && *colors_override)
			colors_path = (colors_path = find_color_scheme(
					       colors_override, data_dir)) ?
			                      colors_path :
			                      copy_string(colors_override);
		else
			colors_path = pick_existing_colors(&chain, data_dir);
		vfree(&chain);
	}
	free(data_dir);
	css = kde_stylesheet(colors_path, full_sets);
	svg = kde_svg_open_css(svg_path, css);
	free(css);
	if (!svg)
		die("cannot open %s", svg_path);
	free(svg_path);
	free(colors_path);
	return svg;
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
	double sx, sy, max_sx, max_sy;
	int rw, rh, ok;
	cairo_surface_t *tmp;
	cairo_t *rcr;

	if (!svg || !cr || !id || !*id || dst.w <= 0.0 || dst.h <= 0.0 ||
	    !kde_svg_bounds(svg, id, &r) || r.w <= 0.0 || r.h <= 0.0)
		return 0;
	format_sub(sub, sizeof(sub), id);
	sx = dst.w / r.w;
	sy = dst.h / r.h;
	max_sx = svg->vp.width > 0.0 ? 16384.0 / svg->vp.width : sx;
	max_sy = svg->vp.height > 0.0 ? 16384.0 / svg->vp.height : sy;
	if (sx <= max_sx && sy <= max_sy)
		return render_layer(svg, cr, sub, dst.x, dst.y, sx, sy, r);
	rw = (int)ceil(r.w * (sx > max_sx ? max_sx : sx));
	rh = (int)ceil(r.h * (sy > max_sy ? max_sy : sy));
	if (rw < 1)
		rw = 1;
	if (rh < 1)
		rh = 1;
	tmp = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, rw, rh);
	if (cairo_surface_status(tmp) != CAIRO_STATUS_SUCCESS) {
		cairo_surface_destroy(tmp);
		return 0;
	}
	rcr = cairo_create(tmp);
	ok = render_layer(svg, rcr, sub, 0.0, 0.0, (double)rw / r.w,
	                  (double)rh / r.h, r);
	cairo_destroy(rcr);
	if (ok) {
		cairo_save(cr);
		cairo_rectangle(cr, dst.x, dst.y, dst.w, dst.h);
		cairo_clip(cr);
		cairo_translate(cr, dst.x, dst.y);
		cairo_scale(cr, dst.w / (double)rw, dst.h / (double)rh);
		cairo_set_source_surface(cr, tmp, 0.0, 0.0);
		cairo_pattern_set_filter(cairo_get_source(cr),
		                         CAIRO_FILTER_BILINEAR);
		cairo_pattern_set_extend(cairo_get_source(cr),
		                         CAIRO_EXTEND_PAD);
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
