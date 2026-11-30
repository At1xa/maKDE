/*
 * Preserve upstream SVG bytes except the two substitutions used by our
 * exports. Sources may be .svg or gzip-compressed .svgz; zlib reads both.
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static void *
xrealloc(void *p, size_t size)
{
	void *r = realloc(p, size);

	if (!r) {
		free(p);
		fputs("svg-filter: out of memory\n", stderr);
		exit(1);
	}
	return r;
}

static char *
slurp(const char *path, size_t *length)
{
	gzFile file = gzopen(path, "rb");
	char *data = NULL, buffer[65536];
	size_t size = 0, capacity = 0;
	int n, error = 0, eof;
	const char *message;

	if (!file) {
		fprintf(stderr, "svg-filter: cannot read %s\n", path);
		exit(1);
	}
	while ((n = gzread(file, buffer, sizeof(buffer))) > 0) {
		while (size + (size_t)n + 1 > capacity)
			data = xrealloc(data, capacity = capacity ?
			                                         capacity * 2 :
			                                         65536);
		memcpy(data + size, buffer, (size_t)n);
		size += (size_t)n;
	}
	eof = gzeof(file);
	message = gzerror(file, &error);
	if (n < 0 || (!eof && error == Z_OK))
		error = error ? error : Z_DATA_ERROR;
	if (n < 0 || error != Z_OK || gzclose(file) != Z_OK) {
		fprintf(stderr, "svg-filter: %s: %s\n", path,
		        (message && *message) ? message :
		                                "corrupt or truncated input");
		if (n < 0 || error != Z_OK)
			gzclose(file);
		free(data);
		exit(1);
	}
	if (!data)
		data = xrealloc(NULL, 1);
	data[size] = '\0';
	*length = size;
	return data;
}

static int
word(char c)
{
	return isalnum((unsigned char)c) || c == '_';
}

static int
tag(const char *s, size_t len, size_t i, const char *name)
{
	size_t n = strlen(name);

	return i + n <= len && !memcmp(s + i, name, n) &&
	       (i + n == len || !word(s[i + n]));
}

static const char *
find_attr(const char *p, const char *gt, const char *s, const char *marker)
{
	const char *id;

	for (id = strstr(p, marker); id && id < gt;
	     id = strstr(id + 1, marker))
		if (id == s || !word(id[-1]))
			return id;
	return NULL;
}

struct span {
	const char *ptr;
	size_t len;
};

static struct span *
pattern_ids(const char *s, size_t len, size_t *count)
{
	struct span *ids = NULL;
	size_t n = 0, cap = 0;
	const char *p, *end, *id, *close;

	for (p = strstr(s, "<pattern"); p; p = strstr(p + 1, "<pattern")) {
		if (!tag(s, len, (size_t)(p - s) + 1, "pattern"))
			continue;
		if (!(end = strchr(p, '>')))
			break;
		id = find_attr(p, end, s, "id=\"");
		if (!id || !(close = strchr(id + 4, '"')) || close == id + 4)
			continue;
		if (n == cap)
			ids = xrealloc(ids, (cap = cap ? cap * 2 : 8) *
			                            sizeof(*ids));
		ids[n].ptr = id + 4;
		ids[n].len = (size_t)(close - (id + 4));
		n++;
		p = close;
	}
	*count = n;
	return ids;
}

static int
has_url_ref(const char *slice, size_t slen, const struct span *id)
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
static void
qt4(const char *s, size_t len)
{
	static const char *const shapes[] = { "path", "rect", "ellipse",
	                                      "circle", "polygon" };
	size_t nids = 0, copied = 0, i, k, at, end;
	struct span *ids = pattern_ids(s, len, &nids);
	const char *p, *gt;

	for (p = strchr(s, '<'); p; p = strchr(p + 1, '<')) {
		at = (size_t)(p - s);
		for (i = 0; i < 5 && !tag(s, len, at + 1, shapes[i]); i++)
			;
		if (i == 5 || !(gt = strchr(p, '>')))
			continue;
		end = (size_t)(gt - s);
		if (end == 0 || s[end - 1] != '/')
			continue;
		for (k = 0;
		     k < nids && !has_url_ref(s + at, end - at, &ids[k]); k++)
			;
		if (k < nids) {
			fwrite(s + copied, 1, at - copied, stdout);
			copied = end + 1;
		}
		p = gt;
	}
	fwrite(s + copied, 1, len - copied, stdout);
	free(ids);
}

static int
valid_color(const char *color)
{
	size_t i;

	for (i = 1;
	     color[0] == '#' && i < 7 && isxdigit((unsigned char)color[i]);
	     i++)
		;
	return i == 7 && !color[7];
}

struct rgb {
	int r, g, b;
};

enum {
	SF_WINDOW,
	SF_SELECTION,
	SF_BUTTON,
	SF_VIEW,
	SF_TOOLTIP,
	SF_COMPLEMENTARY,
	SF_HEADER,
	SF_NSETS
};

enum {
	SF_BG_NORMAL,
	SF_FG_NORMAL,
	SF_FG_INACTIVE,
	SF_FG_ACTIVE,
	SF_FG_LINK,
	SF_FG_VISITED,
	SF_FG_POSITIVE,
	SF_FG_NEUTRAL,
	SF_FG_NEGATIVE,
	SF_DEC_HOVER,
	SF_DEC_FOCUS,
	SF_NROLES
};

struct scheme {
	struct rgb sets[SF_NSETS][SF_NROLES];
	struct rgb accent;
	int has_accent;
};

static int
hex_nibble(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static int
parse_color(const char *spec, struct rgb *out)
{
	const char *s, *e, *p;
	long vals[3];
	int i;

	if (!spec)
		return 0;
	s = spec;
	while (*s && isspace((unsigned char)*s))
		s++;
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
			if ((d[i] = hex_nibble(s[i])) < 0)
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

static char *
read_file_text(const char *path)
{
	FILE *f;
	char *buf = NULL;
	size_t n = 0, cap = 0, r;

	if (!path || !*path || !(f = fopen(path, "rb")))
		return NULL;
	for (;;) {
		if (n + 4096 + 1 > cap)
			buf = xrealloc(buf, cap = cap ? cap * 2 : 8192);
		r = fread(buf + n, 1, 4096, f);
		n += r;
		if (r < 4096)
			break;
	}
	fclose(f);
	if (!buf)
		buf = xrealloc(NULL, 1);
	buf[n] = '\0';
	return buf;
}

static int
file_readable(const char *path)
{
	FILE *f;

	if (!path || !*path || !(f = fopen(path, "r")))
		return 0;
	fclose(f);
	return 1;
}

static char *
resolve_scheme_path(const char *name)
{
	const char *env;
	char buf[2048], *out;

	if (!name || !*name)
		return NULL;
	if (file_readable(name)) {
		out = xrealloc(NULL, strlen(name) + 1);
		strcpy(out, name);
		return out;
	}
	if ((env = getenv("MAK4_DATA_DIR")) && *env) {
		snprintf(buf, sizeof(buf), "%s/kde/color-schemes/%s.colors",
		         env, name);
		if (file_readable(buf))
			return strcpy(xrealloc(NULL, strlen(buf) + 1), buf);
		snprintf(buf, sizeof(buf), "%s/color-schemes/%s.colors", env,
		         name);
		if (file_readable(buf))
			return strcpy(xrealloc(NULL, strlen(buf) + 1), buf);
	}
	if ((env = getenv("XDG_DATA_HOME")) && *env) {
		snprintf(buf, sizeof(buf),
		         "%s/mak4/kde/color-schemes/%s.colors", env, name);
		if (file_readable(buf))
			return strcpy(xrealloc(NULL, strlen(buf) + 1), buf);
	} else if ((env = getenv("HOME")) && *env) {
		snprintf(buf, sizeof(buf),
		         "%s/.local/share/mak4/kde/color-schemes/%s.colors",
		         env, name);
		if (file_readable(buf))
			return strcpy(xrealloc(NULL, strlen(buf) + 1), buf);
	}
	if ((env = getenv("MAK4_VENDOR_DIR")) && *env) {
		snprintf(buf, sizeof(buf), "%s/oxygen/color-schemes/%s.colors",
		         env, name);
		if (file_readable(buf))
			return strcpy(xrealloc(NULL, strlen(buf) + 1), buf);
	}
	snprintf(buf, sizeof(buf), "vendor/oxygen/color-schemes/%s.colors",
	         name);
	if (file_readable(buf))
		return strcpy(xrealloc(NULL, strlen(buf) + 1), buf);
	return NULL;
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

static const char *const sf_sets[SF_NSETS] = { "Window",  "Selection",
                                               "Button",  "View",
                                               "Tooltip", "Complementary",
                                               "Header" };

static const char *const sf_keys[SF_NROLES] = {
	"BackgroundNormal",   "ForegroundNormal",  "ForegroundInactive",
	"ForegroundActive",   "ForegroundLink",    "ForegroundVisited",
	"ForegroundPositive", "ForegroundNeutral", "ForegroundNegative",
	"DecorationHover",    "DecorationFocus"
};

static void
init_defaults(struct scheme *sc)
{
	static const struct rgb base_win[SF_NROLES] = {
		{ 239, 240, 241 }, { 35, 38, 41 },   { 127, 140, 141 },
		{ 61, 174, 233 },  { 41, 128, 185 }, { 155, 89, 182 },
		{ 39, 174, 96 },   { 246, 116, 0 },  { 218, 68, 83 },
		{ 147, 206, 233 }, { 61, 174, 233 }
	};
	static const struct rgb base_sel[SF_NROLES] = {
		{ 61, 174, 233 },  { 252, 252, 252 }, { 239, 240, 241 },
		{ 252, 252, 252 }, { 253, 188, 75 },  { 155, 89, 182 },
		{ 39, 174, 96 },   { 246, 116, 0 },   { 218, 68, 83 },
		{ 147, 206, 233 }, { 61, 174, 233 }
	};
	int s, r;

	memset(sc, 0, sizeof(*sc));
	for (s = 0; s < SF_NSETS; s++)
		for (r = 0; r < SF_NROLES; r++)
			sc->sets[s][r] = (s == SF_SELECTION) ? base_sel[r] :
			                                       base_win[r];
	sc->sets[SF_BUTTON][SF_BG_NORMAL] = (struct rgb){ 252, 252, 252 };
	sc->sets[SF_VIEW][SF_BG_NORMAL] = (struct rgb){ 255, 255, 255 };
	sc->sets[SF_TOOLTIP][SF_BG_NORMAL] = (struct rgb){ 247, 247, 247 };
	sc->sets[SF_HEADER][SF_BG_NORMAL] = (struct rgb){ 222, 224, 226 };
	sc->sets[SF_COMPLEMENTARY][SF_BG_NORMAL] = (struct rgb){ 42, 46, 50 };
	sc->sets[SF_COMPLEMENTARY][SF_FG_NORMAL] =
		(struct rgb){ 252, 252, 252 };
	sc->sets[SF_COMPLEMENTARY][SF_FG_INACTIVE] =
		(struct rgb){ 161, 169, 177 };
	sc->sets[SF_COMPLEMENTARY][SF_FG_LINK] = (struct rgb){ 29, 153, 243 };
	sc->accent = sc->sets[SF_SELECTION][SF_BG_NORMAL];
}

static void
overlay_ini(struct scheme *sc, const char *ini, int header_fallback)
{
	static const int prop_roles[3] = { SF_DEC_FOCUS, SF_DEC_HOVER,
	                                   SF_FG_ACTIVE };
	int present[SF_NSETS][SF_NROLES];
	int s, r, k, header_any = 0, window_any = 0;

	memset(present, 0, sizeof(present));
	for (s = 0; s < SF_NSETS; s++) {
		char grp[64];

		snprintf(grp, sizeof(grp), "Colors:%s", sf_sets[s]);
		for (r = 0; r < SF_NROLES; r++) {
			char val[128];
			struct rgb c;

			if (ini_get_buf(ini, grp, sf_keys[r], val,
			                sizeof(val)) &&
			    parse_color(val, &c)) {
				sc->sets[s][r] = c;
				present[s][r] = 1;
				if (s == SF_HEADER)
					header_any = 1;
				if (s == SF_WINDOW)
					window_any = 1;
			}
		}
	}
	if (header_fallback && !header_any && window_any) {
		for (r = 0; r < SF_NROLES; r++) {
			sc->sets[SF_HEADER][r] = sc->sets[SF_WINDOW][r];
			present[SF_HEADER][r] = present[SF_WINDOW][r];
		}
	}
	for (k = 0; k < 3; k++) {
		int rk = prop_roles[k];

		if (!present[SF_WINDOW][rk])
			continue;
		for (s = 0; s < SF_NSETS; s++) {
			if (s == SF_SELECTION || present[s][rk])
				continue;
			sc->sets[s][rk] = sc->sets[SF_WINDOW][rk];
		}
	}
}

static char *
build_stylesheet(const char *plasma_colors, const char *scheme_colors,
                 const char *accent_spec, const char *text_override)
{
	static const struct {
		const char *name;
		int set;
		int role;
	} base_rules[13] = { { "Text", SF_WINDOW, SF_FG_NORMAL },
	                     { "Background", SF_WINDOW, SF_BG_NORMAL },
	                     { "Highlight", SF_SELECTION, SF_BG_NORMAL },
	                     { "HighlightedText", SF_SELECTION, SF_FG_NORMAL },
	                     { "PositiveText", SF_WINDOW, SF_FG_POSITIVE },
	                     { "NeutralText", SF_WINDOW, SF_FG_NEUTRAL },
	                     { "NegativeText", SF_WINDOW, SF_FG_NEGATIVE },
	                     { "ActiveText", SF_WINDOW, SF_FG_ACTIVE },
	                     { "InactiveText", SF_WINDOW, SF_FG_INACTIVE },
	                     { "LinkText", SF_WINDOW, SF_FG_LINK },
	                     { "VisitedText", SF_WINDOW, SF_FG_VISITED },
	                     { "Hover", SF_WINDOW, SF_DEC_HOVER },
	                     { "Focus", SF_WINDOW, SF_DEC_FOCUS } };
	static const struct {
		const char *name;
		int role;
		int from_sel;
	} set_rules[10] = { { "Text", SF_FG_NORMAL, 0 },
	                    { "Background", SF_BG_NORMAL, 0 },
	                    { "Hover", SF_DEC_HOVER, 0 },
	                    { "Focus", SF_DEC_FOCUS, 0 },
	                    { "HighlightedText", SF_FG_NORMAL, 1 },
	                    { "PositiveText", SF_FG_POSITIVE, 0 },
	                    { "NeutralText", SF_FG_NEUTRAL, 0 },
	                    { "NegativeText", SF_FG_NEGATIVE, 0 },
	                    { "ActiveText", SF_FG_ACTIVE, 0 },
	                    { "InactiveText", SF_FG_INACTIVE, 0 } };
	static const int extra_sets[5] = { SF_BUTTON, SF_VIEW, SF_TOOLTIP,
	                                   SF_COMPLEMENTARY, SF_HEADER };
	struct scheme sc;
	const char *eff_scheme, *eff_accent;
	char *sp, *pp, *ini, *css = NULL;
	size_t len = 0, cap = 0;
	struct rgb acc;
	int i, s, j;

	init_defaults(&sc);
	eff_scheme = (scheme_colors && *scheme_colors) ?
	                     scheme_colors :
	                     getenv("MAK4_COLOR_SCHEME");
	if (eff_scheme && *eff_scheme &&
	    (sp = resolve_scheme_path(eff_scheme))) {
		if ((ini = read_file_text(sp))) {
			overlay_ini(&sc, ini, 1);
			free(ini);
		}
		free(sp);
	}
	if (plasma_colors && *plasma_colors &&
	    (pp = resolve_scheme_path(plasma_colors))) {
		if ((ini = read_file_text(pp))) {
			overlay_ini(&sc, ini, 0);
			free(ini);
		}
		free(pp);
	}
	eff_accent = (accent_spec && *accent_spec) ?
	                     accent_spec :
	                     getenv("MAK4_ACCENT_COLOR");
	if (eff_accent && *eff_accent && parse_color(eff_accent, &acc)) {
		struct rgb hover;

		hover.r = (3 * acc.r + 255 + 2) / 4;
		hover.g = (3 * acc.g + 255 + 2) / 4;
		hover.b = (3 * acc.b + 255 + 2) / 4;
		sc.sets[SF_SELECTION][SF_BG_NORMAL] = acc;
		sc.accent = acc;
		sc.has_accent = 1;
		for (s = 0; s < SF_NSETS; s++) {
			if (s == SF_SELECTION)
				continue;
			sc.sets[s][SF_DEC_FOCUS] = acc;
			sc.sets[s][SF_DEC_HOVER] = hover;
			sc.sets[s][SF_FG_ACTIVE] = acc;
		}
	} else {
		sc.accent = sc.sets[SF_SELECTION][SF_BG_NORMAL];
	}
	if (text_override && parse_color(text_override, &acc))
		sc.sets[SF_WINDOW][SF_FG_NORMAL] = acc;
	cap = 4096;
	css = xrealloc(NULL, cap);
	css[0] = '\0';
	for (i = 0; i < 13; i++) {
		struct rgb c = sc.sets[base_rules[i].set][base_rules[i].role];
		int n = snprintf(css + len, cap - len,
		                 ".ColorScheme-%s{color:#%02x%02x%02x;}",
		                 base_rules[i].name, c.r & 0xff, c.g & 0xff,
		                 c.b & 0xff);
		if (n > 0)
			len += (size_t)n;
	}
	len += (size_t)snprintf(css + len, cap - len,
	                        ".ColorScheme-Accent{color:#%02x%02x%02x;}",
	                        sc.accent.r & 0xff, sc.accent.g & 0xff,
	                        sc.accent.b & 0xff);
	for (s = 0; s < 5; s++) {
		int sid = extra_sets[s];

		for (j = 0; j < 10; j++) {
			int ss = set_rules[j].from_sel ? SF_SELECTION : sid;
			struct rgb c = sc.sets[ss][set_rules[j].role];
			int n;

			if (len + 128 > cap)
				css = xrealloc(css, cap *= 2);
			n = snprintf(css + len, cap - len,
			             ".ColorScheme-%s%s{color:#%02x%02x%02x;}",
			             sf_sets[sid], set_rules[j].name,
			             c.r & 0xff, c.g & 0xff, c.b & 0xff);
			if (n > 0)
				len += (size_t)n;
		}
	}
	return css;
}

static const char *
find_style(const char *s, size_t len, const char **close_end)
{
	const char *p, *gt, *end;

	for (p = strstr(s, "<style"); p; p = strstr(p + 1, "<style")) {
		if (!tag(s, len, (size_t)(p - s) + 1, "style"))
			continue;
		if (!(gt = strchr(p, '>')))
			return NULL;
		if (find_attr(p, gt, s, "id=\"current-color-scheme\"") ||
		    find_attr(p, gt, s, "id='current-color-scheme'")) {
			if (gt > p && gt[-1] == '/') {
				*close_end = gt + 1;
				return p;
			}
			if (!(end = strstr(gt + 1, "</style>")))
				return NULL;
			*close_end = end + 8;
			return p;
		}
	}
	return NULL;
}

static void
recolor(const char *css, const char *s, size_t len, int require_style)
{
	const char *cursor = s, *match, *close_end, *p, *gt;
	int found = 0;

	while ((match = find_style(cursor, len - (size_t)(cursor - s),
	                           &close_end))) {
		found = 1;
		fwrite(cursor, 1, (size_t)(match - cursor), stdout);
		printf("<style id=\"current-color-scheme\" "
		       "type=\"text/css\">%s</style>",
		       css);
		cursor = close_end;
	}
	if (!found) {
		if (require_style) {
			fputs("svg-filter: no current-color-scheme in source "
			      "SVG\n",
			      stderr);
			exit(1);
		}
		if (strstr(s, "ColorScheme-")) {
			for (p = strstr(s, "<svg"); p;
			     p = strstr(p + 1, "<svg")) {
				if (!tag(s, len, (size_t)(p - s) + 1, "svg"))
					continue;
				if ((gt = strchr(p, '>')) && gt[-1] != '/') {
					fwrite(s, 1, (size_t)(gt + 1 - s),
					       stdout);
					printf("<style id="
					       "\"current-color-scheme\" "
					       "type=\"text/css\">%s</style>",
					       css);
					cursor = gt + 1;
				}
				break;
			}
		}
	}
	fwrite(cursor, 1, len - (size_t)(cursor - s), stdout);
}

int
main(int argc, char **argv)
{
	const char *colors = NULL, *scheme_colors = NULL, *accent = NULL;
	const char *pos[4];
	char *data, *css;
	size_t len = 0;
	int i, npos = 0, is_qt4, is_color, is_scheme;
	struct rgb acc;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--colors") && i + 1 < argc)
			colors = argv[++i];
		else if (!strcmp(argv[i], "--scheme-colors") && i + 1 < argc)
			scheme_colors = argv[++i];
		else if (!strcmp(argv[i], "--accent") && i + 1 < argc)
			accent = argv[++i];
		else if (argv[i][0] == '-')
			npos = 99;
		else if (npos < 4)
			pos[npos++] = argv[i];
		else
			npos++;
	}
	is_qt4 = npos == 2 && !strcmp(pos[0], "qt4");
	is_color = npos == 3 && !strcmp(pos[0], "color");
	is_scheme = npos == 2 && !strcmp(pos[0], "scheme");
	if (!is_qt4 && !is_color && !is_scheme) {
		fputs("usage: svg-filter qt4 FILE | "
		      "{color HEX | scheme} [--colors FILE] "
		      "[--scheme-colors FILE] [--accent COLOR] FILE\n",
		      stderr);
		return 2;
	}
	if (accent && *accent && !parse_color(accent, &acc)) {
		fputs("svg-filter: invalid accent color\n", stderr);
		return 1;
	}
	if (is_color && !valid_color(pos[1])) {
		fputs("svg-filter: invalid SVG text color\n", stderr);
		return 1;
	}
	data = slurp(pos[npos - 1], &len);
	if (is_qt4) {
		qt4(data, len);
	} else {
		css = build_stylesheet(colors, scheme_colors, accent,
		                       is_color ? pos[1] : NULL);
		recolor(css, data, len, is_color);
		free(css);
	}
	free(data);
	return ferror(stdout) || fflush(stdout) == EOF ? 1 : 0;
}
