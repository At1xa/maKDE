/* Fast multi-threaded KDE icon and symbolic tray exporter. */
#define _POSIX_C_SOURCE 200809L
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <cairo.h>
#include <ctype.h>
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "asset-path.h"
#include "kde-svg.h"
#include "util.h"

#define MAX_BASES 32
#define MAX_THEMES 32
#define MAX_FB 8

enum {
	DIR_FIXED,
	DIR_SCALABLE,
	DIR_THRESHOLD
};

struct icon_dir {
	char *path;
	int size, scale, type, min, max, threshold;
};

struct icon_theme {
	char root[PATH_MAX];
	char inherits[512];
	struct icon_dir *dirs;
	int ndirs, cap;
};

struct icon_store {
	char bases[MAX_BASES][PATH_MAX];
	int nbases;
	struct icon_theme themes[MAX_THEMES];
	int nthemes;
};

struct tray_work {
	const char **names;
	const char **plasma_dirs;
	int nplasma;
	const struct icon_store *store;
	const char *icons_dir;
	const char *css;
	const char *out_dir;
	int *ok;
	char (*errs)[512];
};

struct icons_work {
	char **items;
	const struct icon_store *store;
	const char *icons_dir;
	int has_scalable;
	const char *css;
	const char *out_dir;
	int *made;
	int *failed;
	char (*errs)[512];
};

char *argv0 = "icon-export";

static void
usage(FILE *fp, int code)
{
	fputs("usage:\n"
	      "  icon-export tray [--plasma DIR] [--fallback-plasma DIR]...\n"
	      "      --icons DIR [--fallback-icons DIR]... [--colors PATH]\n"
	      "      [--scheme-colors PATH] [--accent SPEC] --out DIR\n"
	      "  icon-export icons [--table TSV] --icons DIR\n"
	      "      [--fallback-icons DIR]... [--plasma DIR] [--colors "
	      "PATH]\n"
	      "      [--scheme-colors PATH] [--accent SPEC] --out DIR\n"
	      "      [CATEGORY/NAME...]\n",
	      fp);
	exit(code);
}

static int
is_file_path(const char *path)
{
	struct stat st;

	return path && *path && stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static int
is_dir_path(const char *path)
{
	struct stat st;

	return path && *path && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static char *
trim_ws(char *s)
{
	size_t n;

	while (*s == ' ' || *s == '\t')
		s++;
	n = strlen(s);
	while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t'))
		s[--n] = '\0';
	return s;
}

static void
strip_slashes(char *s)
{
	size_t n = strlen(s);

	while (n > 1 && s[n - 1] == '/')
		s[--n] = '\0';
}

static const char *
base_name(const char *path, char *buf, size_t cap)
{
	const char *slash;
	size_t n;

	if (!path || !*path)
		return "unknown";
	snprintf(buf, cap, "%s", path);
	n = strlen(buf);
	while (n > 1 && buf[n - 1] == '/')
		buf[--n] = '\0';
	slash = strrchr(buf, '/');
	return slash && slash[1] ? slash + 1 : buf;
}

static int
has_png_ext(const char *path)
{
	size_t n = strlen(path);

	return n >= 4 && !strcmp(path + n - 4, ".png");
}

static void
store_add_base(struct icon_store *st, const char *dir)
{
	char buf[PATH_MAX];
	int i;

	if (!dir || !*dir || st->nbases >= MAX_BASES)
		return;
	snprintf(buf, sizeof(buf), "%s", dir);
	strip_slashes(buf);
	if (!is_dir_path(buf))
		return;
	for (i = 0; i < st->nbases; i++)
		if (!strcmp(st->bases[i], buf))
			return;
	snprintf(st->bases[st->nbases++], PATH_MAX, "%s", buf);
}

static int
store_loaded_match(const struct icon_store *st, const char *val, int base_only)
{
	int i;

	for (i = 0; i < st->nthemes; i++) {
		const char *s = st->themes[i].root, *slash;

		if (base_only && (slash = strrchr(s, '/')))
			s = slash + 1;
		if (!strcmp(s, val))
			return 1;
	}
	return 0;
}

static struct icon_dir *
theme_add_dir(struct icon_theme *theme, const char *path)
{
	struct icon_dir *d;

	if (theme->ndirs >= theme->cap) {
		int cap = theme->cap ? theme->cap * 2 : 64;

		theme->dirs = erealloc(theme->dirs,
		                       (size_t)cap * sizeof(*theme->dirs));
		theme->cap = cap;
	}
	d = &theme->dirs[theme->ndirs++];
	memset(d, 0, sizeof(*d));
	d->path = copy_string(path);
	d->scale = 1;
	d->type = DIR_THRESHOLD;
	d->threshold = 2;
	return d;
}

static int
store_load(struct icon_store *st, const char *name)
{
	char root[PATH_MAX], path[PATH_MAX], line[8192], group[512] = "";
	char *key, *value, *part, *save;
	struct icon_theme *theme;
	struct icon_dir *dir = NULL;
	FILE *file = NULL;
	int i;

	if (!name || !*name || st->nthemes >= MAX_THEMES)
		return 0;
	for (i = -1; i < st->nbases && !file; i++) {
		if (i < 0 && !strchr(name, '/'))
			continue;
		snprintf(root, sizeof(root), "%s%s%s",
		         i < 0 ? "" : st->bases[i], i < 0 ? "" : "/", name);
		strip_slashes(root);
		if (store_loaded_match(st, root, 0))
			return 1;
		snprintf(path, sizeof(path), "%s/index.theme", root);
		file = fopen(path, "r");
	}
	if (!file)
		return 0;
	theme = &st->themes[st->nthemes++];
	memset(theme, 0, sizeof(*theme));
	snprintf(theme->root, sizeof(theme->root), "%s", root);
	while (fgets(line, sizeof(line), file)) {
		line[strcspn(line, "\r\n")] = '\0';
		if (line[0] == '[') {
			snprintf(group, sizeof(group), "%.*s",
			         (int)strcspn(line + 1, "]"), line + 1);
			for (dir = NULL, i = 0; i < theme->ndirs; i++)
				if (!strcmp(theme->dirs[i].path, group))
					dir = &theme->dirs[i];
			continue;
		}
		if (!(value = strchr(line, '=')))
			continue;
		*value++ = '\0';
		key = trim_ws(line);
		value = trim_ws(value);
		if (!strcmp(group, "Icon Theme")) {
			if (!strcmp(key, "Inherits"))
				snprintf(theme->inherits,
				         sizeof(theme->inherits), "%s", value);
			if (strcmp(key, "Directories") &&
			    strcmp(key, "ScaledDirectories"))
				continue;
			for (part = strtok_r(value, ",", &save); part;
			     part = strtok_r(NULL, ",", &save)) {
				if (!*(part = trim_ws(part)))
					continue;
				dir = theme_add_dir(theme, part);
			}
			dir = NULL;
		} else if (dir) {
			if (!strcmp(key, "Size"))
				dir->size = atoi(value);
			else if (!strcmp(key, "Scale"))
				dir->scale = atoi(value);
			else if (!strcmp(key, "MinSize"))
				dir->min = atoi(value);
			else if (!strcmp(key, "MaxSize"))
				dir->max = atoi(value);
			else if (!strcmp(key, "Threshold"))
				dir->threshold = atoi(value);
			else if (!strcmp(key, "Type"))
				dir->type = !strcmp(value, "Fixed") ?
				                    DIR_FIXED :
				            !strcmp(value, "Scalable") ?
				                    DIR_SCALABLE :
				                    DIR_THRESHOLD;
		}
	}
	fclose(file);
	for (i = 0; i < theme->ndirs; i++) {
		if (!theme->dirs[i].min)
			theme->dirs[i].min = theme->dirs[i].size;
		if (!theme->dirs[i].max)
			theme->dirs[i].max = theme->dirs[i].size;
	}
	snprintf(line, sizeof(line), "%s", theme->inherits);
	for (part = strtok_r(line, ",", &save); part;
	     part = strtok_r(NULL, ",", &save))
		if (*(part = trim_ws(part)))
			store_load(st, part);
	return 1;
}

static void
store_init(struct icon_store *st, const char *icons_dir, const char **fb_icons,
           int nfb)
{
	char parent[PATH_MAX], dir[1024], *slash;
	const char *env;
	size_t idx;
	int i, rc;

	memset(st, 0, sizeof(*st));
	if (strchr(icons_dir, '/')) {
		snprintf(parent, sizeof(parent), "%s", icons_dir);
		strip_slashes(parent);
		if ((slash = strrchr(parent, '/')) && slash != parent) {
			*slash = '\0';
			store_add_base(st, parent);
		}
	}
	for (i = 0; i < nfb; i++) {
		char idx_path[PATH_MAX];

		snprintf(parent, sizeof(parent), "%s", fb_icons[i]);
		strip_slashes(parent);
		snprintf(idx_path, sizeof(idx_path), "%s/index.theme", parent);
		if (is_file_path(idx_path)) {
			if ((slash = strrchr(parent, '/')) &&
			    slash != parent) {
				*slash = '\0';
				store_add_base(st, parent);
			}
		} else {
			store_add_base(st, parent);
		}
	}
	if ((env = getenv("MAK4_DATA_DIR")) && *env) {
		snprintf(dir, sizeof(dir), "%s/kde/icons", env);
		store_add_base(st, dir);
		snprintf(dir, sizeof(dir), "%s/icons", env);
		store_add_base(st, dir);
	}
	for (idx = 0; (rc = mak4_kde_search_dir(idx, dir, sizeof(dir))) >= 0;
	     idx++) {
		char icons_sub[PATH_MAX];

		if (!rc)
			continue;
		snprintf(icons_sub, sizeof(icons_sub), "%s/icons", dir);
		store_add_base(st, icons_sub);
	}
	if ((env = getenv("MAK4_VENDOR_DIR")) && *env)
		store_add_base(st, env);
	if ((env = getenv("MAK4_ROOT")) && *env) {
		snprintf(dir, sizeof(dir), "%s/vendor", env);
		store_add_base(st, dir);
	}
	if (!store_load(st, icons_dir))
		die("icon theme not found: %s", icons_dir);
	for (i = 0; i < nfb; i++) {
		char idx_path[PATH_MAX];

		snprintf(parent, sizeof(parent), "%s", fb_icons[i]);
		strip_slashes(parent);
		snprintf(idx_path, sizeof(idx_path), "%s/index.theme", parent);
		if (is_file_path(idx_path))
			store_load(st, parent);
	}
	if (!store_loaded_match(st, "hicolor", 1))
		store_load(st, "hicolor");
	if (!store_loaded_match(st, "oxygen", 1) &&
	    !store_loaded_match(st, "oxygen-icons", 1)) {
		if (!store_load(st, "oxygen"))
			store_load(st, "oxygen-icons");
	}
}

static void
store_free(struct icon_store *st)
{
	int i, j;

	for (i = 0; i < st->nthemes; i++) {
		for (j = 0; j < st->themes[i].ndirs; j++)
			free(st->themes[i].dirs[j].path);
		free(st->themes[i].dirs);
	}
	memset(st, 0, sizeof(*st));
}

static int
find_in_theme(const struct icon_theme *theme, const char *name, int size,
              int scale, int exact, char *out, size_t cap)
{
	static const char *const exts[3] = { "png", "svg", "svgz" };
	char path[PATH_MAX];
	int i, e, best = INT_MAX, d, lo, hi, want = size * scale;

	for (i = 0; i < theme->ndirs; i++) {
		const struct icon_dir *dir = &theme->dirs[i];

		lo = dir->type == DIR_FIXED    ? dir->size :
		     dir->type == DIR_SCALABLE ? dir->min :
		                                 dir->size - dir->threshold;
		hi = dir->type == DIR_FIXED    ? dir->size :
		     dir->type == DIR_SCALABLE ? dir->max :
		                                 dir->size + dir->threshold;
		if (exact && (dir->scale != scale || size < lo || size > hi))
			continue;
		lo *= dir->scale;
		hi *= dir->scale;
		d = exact     ? 0 :
		    want < lo ? lo - want :
		    want > hi ? want - hi :
		                0;
		if (d >= best)
			continue;
		for (e = 0; e < 3; e++) {
			snprintf(path, sizeof(path), "%s/%s/%s.%s",
			         theme->root, dir->path, name, exts[e]);
			if (!access(path, R_OK)) {
				snprintf(out, cap, "%s", path);
				if (exact)
					return 1;
				best = d;
				break;
			}
		}
	}
	return best != INT_MAX;
}

static int
lookup_exact_or_best(const struct icon_store *st, const char *name, int size,
                     int scale, char *out, size_t cap)
{
	int i;

	for (i = 0; i < st->nthemes; i++)
		if (find_in_theme(&st->themes[i], name, size, scale, 1, out,
		                  cap) ||
		    find_in_theme(&st->themes[i], name, size, scale, 0, out,
		                  cap))
			return 1;
	return 0;
}

static int
icon_store_lookup(const struct icon_store *st, const char *name_in, int size,
                  int scale, char *out, size_t cap)
{
	char name[512], regular[512], want[600], *dash;
	size_t n = strlen(name_in);
	int symbolic, pass;

	symbolic = n > 9 && !strcmp(name_in + n - 9, "-symbolic");
	snprintf(regular, sizeof(regular), "%.*s", (int)(symbolic ? n - 9 : n),
	         name_in);
	for (pass = symbolic ? 0 : 1; pass < 2; pass++) {
		snprintf(name, sizeof(name), "%s", regular);
		for (;;) {
			snprintf(want, sizeof(want), "%s%s", name,
			         pass ? "" : "-symbolic");
			if (lookup_exact_or_best(st, want, size, scale, out,
			                         cap))
				return 1;
			if (!(dash = strrchr(name, '-')))
				break;
			*dash = '\0';
		}
	}
	return 0;
}

static CGImageRef
load_png_cg(const char *path)
{
	CFURLRef url;
	CGImageSourceRef src;
	CGImageRef img;

	if (!(url = CFURLCreateFromFileSystemRepresentation(
		      NULL, (const UInt8 *)path, (CFIndex)strlen(path), 0)))
		return NULL;
	src = CGImageSourceCreateWithURL(url, NULL);
	CFRelease(url);
	if (!src)
		return NULL;
	img = CGImageSourceCreateImageAtIndex(src, 0, NULL);
	CFRelease(src);
	return img;
}

static int
write_png_cg(CGImageRef img, const char *path)
{
	CFURLRef url;
	CGImageDestinationRef dst;
	int ok;

	if (!(url = CFURLCreateFromFileSystemRepresentation(
		      NULL, (const UInt8 *)path, (CFIndex)strlen(path), 0)))
		return 0;
	dst = CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1,
	                                      NULL);
	CFRelease(url);
	if (!dst)
		return 0;
	CGImageDestinationAddImage(dst, img, NULL);
	ok = CGImageDestinationFinalize(dst) ? 1 : 0;
	CFRelease(dst);
	return ok;
}

static int
scale_png_to(const char *src_path, const char *dst_path, int size_px,
             char *err, size_t err_cap)
{
	CGImageRef img, scaled;
	CGColorSpaceRef cs;
	CGContextRef ctx;
	size_t w, h;
	int ok;

	if (!(img = load_png_cg(src_path))) {
		snprintf(err, err_cap, "cannot decode %s", src_path);
		return 0;
	}
	w = CGImageGetWidth(img);
	h = CGImageGetHeight(img);
	if (w == (size_t)size_px && h == (size_t)size_px) {
		CGImageRelease(img);
		if (mak4_copy_file(src_path, dst_path, 0644) < 0) {
			snprintf(err, err_cap, "cannot copy %s to %s",
			         src_path, dst_path);
			return 0;
		}
		return 1;
	}
	cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	ctx = cs ? CGBitmapContextCreate(
			   NULL, (size_t)size_px, (size_t)size_px, 8,
			   (size_t)size_px * 4, cs,
			   (CGBitmapInfo)kCGImageAlphaPremultipliedLast) :
	           NULL;
	if (cs)
		CGColorSpaceRelease(cs);
	if (!ctx) {
		CGImageRelease(img);
		snprintf(err, err_cap, "cannot create bitmap context");
		return 0;
	}
	CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
	CGContextDrawImage(
		ctx, CGRectMake(0.0, 0.0, (CGFloat)size_px, (CGFloat)size_px),
		img);
	CGImageRelease(img);
	scaled = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	if (!scaled) {
		snprintf(err, err_cap, "cannot extract scaled image");
		return 0;
	}
	ok = write_png_cg(scaled, dst_path);
	CGImageRelease(scaled);
	if (!ok)
		snprintf(err, err_cap, "cannot write %s", dst_path);
	return ok;
}

static int
try_plasma_tray_svg(const struct tray_work *w, const char *name,
                    const char *dir)
{
	static const char *const exts[2] = { ".svgz", ".svg" };
	static const int sizes[2] = { 22, 44 };
	char seg[128], cand[2][128], id22[160], path[PATH_MAX], dst[PATH_MAX];
	const char *dash;
	int nc = 1, p, c, e, i;

	dash = strchr(name, '-');
	if (dash && (size_t)(dash - name) < sizeof(seg))
		snprintf(seg, sizeof(seg), "%.*s", (int)(dash - name), name);
	else
		snprintf(seg, sizeof(seg), "%s", name);
	snprintf(cand[0], sizeof(cand[0]), "%s", seg);
	if (strcmp(seg, name) != 0)
		snprintf(cand[nc++], sizeof(cand[1]), "%s", name);
	snprintf(id22, sizeof(id22), "22-22-%s", name);
	for (p = 0; p < w->nplasma; p++) {
		if (!w->plasma_dirs[p] || !*w->plasma_dirs[p])
			continue;
		for (c = 0; c < nc; c++) {
			for (e = 0; e < 2; e++) {
				struct kde_svg *svg;
				struct kde_rect b;
				const char *eid = NULL;

				snprintf(path, sizeof(path), "%s/icons/%s%s",
				         w->plasma_dirs[p], cand[c], exts[e]);
				if (!is_file_path(path))
					continue;
				if (!(svg = kde_svg_open_css(path, w->css)))
					continue;
				if (kde_svg_has(svg, id22) &&
				    kde_svg_bounds(svg, id22, &b) &&
				    b.w > 0.0 && b.h > 0.0)
					eid = id22;
				else if (kde_svg_has(svg, name) &&
				         kde_svg_bounds(svg, name, &b) &&
				         b.w > 0.0 && b.h > 0.0)
					eid = name;
				if (!eid) {
					kde_svg_close(svg);
					continue;
				}
				for (i = 0; i < 2; i++) {
					double sz = (double)sizes[i];
					double fit = fmin(sz / b.w, sz / b.h);
					struct kde_rect tgt = {
						(sz - b.w * fit) / 2.0,
						(sz - b.h * fit) / 2.0,
						b.w * fit, b.h * fit
					};

					snprintf(dst, sizeof(dst), "%s/%d.png",
					         dir, sizes[i]);
					if (!kde_svg_render_png(
						    svg, eid, sizes[i],
						    sizes[i], dst, 0, &tgt)) {
						kde_svg_close(svg);
						return 0;
					}
				}
				kde_svg_close(svg);
				return 1;
			}
		}
	}
	return 0;
}

static void
tray_worker(void *ctx, size_t idx)
{
	static const int sizes[2] = { 22, 44 };
	struct tray_work *w = ctx;
	const char *name = w->names[idx];
	char dir[PATH_MAX], sym[160], src[PATH_MAX], dst[PATH_MAX];
	struct kde_svg *svg;
	int i;

	snprintf(dir, sizeof(dir), "%s/%s", w->out_dir, name);
	if (try_plasma_tray_svg(w, name, dir)) {
		w->ok[idx] = 1;
		return;
	}
	snprintf(sym, sizeof(sym), "%s-symbolic", name);
	if (!icon_store_lookup(w->store, sym, 22, 1, src, sizeof(src))) {
		snprintf(w->errs[idx], 512, "missing %s in %s", sym,
		         w->icons_dir);
		return;
	}
	if (has_png_ext(src)) {
		for (i = 0; i < 2; i++) {
			snprintf(dst, sizeof(dst), "%s/%d.png", dir, sizes[i]);
			if (!scale_png_to(src, dst, sizes[i], w->errs[idx],
			                  512))
				return;
		}
		w->ok[idx] = 1;
		return;
	}
	if (!(svg = kde_svg_open_icon(src, w->css))) {
		snprintf(w->errs[idx], 512, "cannot open %s", src);
		return;
	}
	for (i = 0; i < 2; i++) {
		snprintf(dst, sizeof(dst), "%s/%d.png", dir, sizes[i]);
		if (!kde_svg_render_doc_png(svg, sizes[i], dst, w->errs[idx],
		                            512)) {
			kde_svg_close(svg);
			return;
		}
	}
	kde_svg_close(svg);
	w->ok[idx] = 1;
}

static int
first_svg_path(const char *dir, const char *name, char *out, size_t cap)
{
	static const char *const exts[2] = { ".svgz", ".svg" };
	int i;

	for (i = 0; i < 2; i++) {
		snprintf(out, cap, "%s/%s%s", dir, name, exts[i]);
		if (is_file_path(out))
			return 1;
	}
	return 0;
}

static int
resolve_scalable_item(const char *icons_dir, const char *cat, const char *name,
                      int size, char *out, size_t cap, int *is_exact_png)
{
	char sub[PATH_MAX], dir[PATH_MAX];

	*is_exact_png = 0;
	snprintf(out, cap, "%s/%dx%d/%s/%s.png", icons_dir, size, size, cat,
	         name);
	if (is_file_path(out)) {
		*is_exact_png = 1;
		return 1;
	}
	if (size <= 64) {
		snprintf(sub, sizeof(sub), "%s/scalable/%s/small/%dx%d",
		         icons_dir, cat, size, size);
		if (first_svg_path(sub, name, out, cap))
			return 1;
	} else if (size >= 128) {
		snprintf(sub, sizeof(sub), "%s/scalable/%s/hidef", icons_dir,
		         cat);
		if (first_svg_path(sub, name, out, cap))
			return 1;
	}
	snprintf(dir, sizeof(dir), "%s/scalable/%s", icons_dir, cat);
	return first_svg_path(dir, name, out, cap);
}

static void
icons_worker(void *ctx, size_t idx)
{
	static const int sizes[9] = {
		16, 22, 32, 48, 64, 128, 256, 512, 1024
	};
	struct icons_work *w = ctx;
	const char *item = w->items[idx], *slash;
	char cat[256] = "", name[256], dir[PATH_MAX], src[PATH_MAX];
	char dst[PATH_MAX], last_src[PATH_MAX] = "";
	struct kde_svg *svg = NULL;
	int i;

	if ((slash = strchr(item, '/'))) {
		snprintf(cat, sizeof(cat), "%.*s", (int)(slash - item), item);
		snprintf(name, sizeof(name), "%s", slash + 1);
	} else {
		snprintf(name, sizeof(name), "%s", item);
	}
	snprintf(dir, sizeof(dir), "%s/%s", w->out_dir, item);
	for (i = 0; i < 9; i++) {
		int sz = sizes[i], found = 0, exact_png = 0;

		if (w->has_scalable)
			found = resolve_scalable_item(w->icons_dir, cat, name,
			                              sz, src, sizeof(src),
			                              &exact_png);
		if (!found)
			found = icon_store_lookup(w->store, name, sz, 1, src,
			                          sizeof(src));
		if (!found)
			continue;
		snprintf(dst, sizeof(dst), "%s/%d.png", dir, sz);
		if (exact_png) {
			if (mak4_copy_file(src, dst, 0644) < 0) {
				snprintf(w->errs[idx], 512,
				         "cannot copy %s to %s", src, dst);
				w->failed[idx] = 1;
				break;
			}
			w->made[idx]++;
		} else if (has_png_ext(src)) {
			if (!scale_png_to(src, dst, sz, w->errs[idx], 512)) {
				w->failed[idx] = 1;
				break;
			}
			w->made[idx]++;
		} else {
			if (strcmp(last_src, src) != 0) {
				kde_svg_close(svg);
				svg = kde_svg_open_icon(src, w->css);
				if (!svg) {
					snprintf(w->errs[idx], 512,
					         "cannot open %s", src);
					w->failed[idx] = 1;
					break;
				}
				snprintf(last_src, sizeof(last_src), "%s",
				         src);
			}
			if (!kde_svg_render_doc_png(svg, sz, dst, w->errs[idx],
			                            512)) {
				w->failed[idx] = 1;
				break;
			}
			w->made[idx]++;
		}
	}
	kde_svg_close(svg);
}

static void
copy_icon_license(const char *icons_dir, const char *out_dir)
{
	static const char *const names[4] = { "COPYING.LIB", "COPYING",
	                                      "COPYING-ICONS", "LICENSE" };
	char src[PATH_MAX], dst[PATH_MAX];
	int i;

	snprintf(dst, sizeof(dst), "%s/COPYING", out_dir);
	for (i = 0; i < 4; i++) {
		snprintf(src, sizeof(src), "%s/%s", icons_dir, names[i]);
		if (is_file_path(src)) {
			mak4_copy_file(src, dst, 0644);
			return;
		}
	}
}

static void
parse_table_items(const char *tsv_path, struct vec *items)
{
	char *text, *p, *nl;

	if (!(text = read_text(tsv_path)))
		die("cannot read table: %s", tsv_path);
	for (p = text; *p; p = *nl ? nl + 1 : nl) {
		char *t1, *t2, *t3, *end;
		size_t i;
		int dup = 0;

		nl = p + strcspn(p, "\r\n");
		if (p == nl || *p == '#')
			continue;
		if (!(t1 = memchr(p, '\t', (size_t)(nl - p))))
			continue;
		t1++;
		if (!(t2 = memchr(t1, '\t', (size_t)(nl - t1))))
			continue;
		t2++;
		end = memchr(t2, '\t', (size_t)(nl - t2));
		if (!end)
			end = nl;
		while (end > t2 && isspace((unsigned char)end[-1]))
			end--;
		if (end <= t2)
			continue;
		t3 = pathf("%.*s", (int)(end - t2), t2);
		for (i = 0; i < items->n; i++)
			if (!strcmp(items->v[i], t3)) {
				dup = 1;
				break;
			}
		if (dup)
			free(t3);
		else
			vpush_owned(items, t3);
	}
	free(text);
	if (items->n > 1)
		qsort(items->v, items->n, sizeof(*items->v), mak4_name_cmp);
}

static int
run_tray(const char *icons_dir, const char **fb_icons, int nfb_icons,
         const char **plasma_dirs, int nplasma, const char *plasma_colors,
         const char *scheme_colors, const char *accent, const char *css,
         const char *out_dir)
{
	static const char *const fixed_names[29] = {
		"audio-volume-high",
		"audio-volume-medium",
		"audio-volume-low",
		"audio-volume-muted",
		"network-wireless-connected-00",
		"network-wireless-connected-25",
		"network-wireless-connected-50",
		"network-wireless-connected-75",
		"network-wireless-connected-100",
		"network-wireless-disconnected",
		"network-wireless-off",
		"network-bluetooth",
		"network-bluetooth-activated",
		"network-bluetooth-inactive",
		"battery-missing",
		"media-playback-playing",
		"media-playback-paused",
		"input-keyboard",
		"arrow-down",
		"arrow-up",
		"input-keyboard-virtual-on",
		"kdeconnect-tray",
		"brightness-high",
		"audio-headphones",
		"audio-input-microphone",
		"juk",
		"preferences-desktop-display",
		"user-desktop",
		"user-identity"
	};
	const char *names[51];
	char bat_buf[22][32], colors_txt[256], src_txt[512];
	char ibuf[PATH_MAX], pbuf[PATH_MAX];
	char *path;
	struct icon_store store;
	struct tray_work work;
	struct kde_rgb text_c, bg_c, hi_c;
	int ok_arr[51];
	char errs[51][512];
	int nnames = 0, pct, i, failed = 0;

	for (i = 0; i < 29; i++)
		names[nnames++] = fixed_names[i];
	for (pct = 0; pct <= 100; pct += 10) {
		int bi = (pct / 10) * 2;

		snprintf(bat_buf[bi], sizeof(bat_buf[bi]), "battery-%03d",
		         pct);
		snprintf(bat_buf[bi + 1], sizeof(bat_buf[bi + 1]),
		         "battery-%03d-charging", pct);
		names[nnames++] = bat_buf[bi];
		names[nnames++] = bat_buf[bi + 1];
	}
	store_init(&store, icons_dir, fb_icons, nfb_icons);
	mak4_remove_tree(out_dir, 0);
	mkdir_p(out_dir);
	for (i = 0; i < nnames; i++) {
		path = pathf("%s/%s", out_dir, names[i]);
		mkdir_p(path);
		free(path);
	}
	memset(ok_arr, 0, sizeof(ok_arr));
	memset(errs, 0, sizeof(errs));
	work.names = names;
	work.plasma_dirs = plasma_dirs;
	work.nplasma = nplasma;
	work.store = &store;
	work.icons_dir = icons_dir;
	work.css = css;
	work.out_dir = out_dir;
	work.ok = ok_arr;
	work.errs = errs;
	kde_svg_init_threads();
	dispatch_apply_f(
		(size_t)nnames,
		dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), &work,
		tray_worker);
	store_free(&store);
	for (i = 0; i < nnames; i++) {
		if (!ok_arr[i]) {
			fprintf(stderr, "icon-export: %s\n",
			        errs[i][0] ? errs[i] : names[i]);
			failed = 1;
		}
	}
	if (failed)
		return 1;
	copy_icon_license(icons_dir, out_dir);
	kde_svg_resolve_tray_colors(plasma_colors, scheme_colors, accent,
	                            &text_c, &bg_c, &hi_c);
	snprintf(colors_txt, sizeof(colors_txt),
	         "text=%d,%d,%d\nbackground=%d,%d,%d\nhighlight=%d,%d,%d\n",
	         text_c.r, text_c.g, text_c.b, bg_c.r, bg_c.g, bg_c.b, hi_c.r,
	         hi_c.g, hi_c.b);
	path = pathf("%s/colors", out_dir);
	if (mak4_write_text(path, colors_txt) < 0)
		die("write %s:", path);
	free(path);
	snprintf(src_txt, sizeof(src_txt),
	         "Symbolic tray icons from KDE icon theme %s, coloured with "
	         "%s (#%02x%02x%02x).\n",
	         base_name(icons_dir, ibuf, sizeof(ibuf)),
	         (nplasma > 0 && plasma_dirs[0] && *plasma_dirs[0]) ?
	                 base_name(plasma_dirs[0], pbuf, sizeof(pbuf)) :
	                 "default",
	         text_c.r & 0xff, text_c.g & 0xff, text_c.b & 0xff);
	path = pathf("%s/SOURCE.txt", out_dir);
	if (mak4_write_text(path, src_txt) < 0)
		die("write %s:", path);
	free(path);
	printf("%d icons in %s (text #%02x%02x%02x)\n", nnames, out_dir,
	       text_c.r & 0xff, text_c.g & 0xff, text_c.b & 0xff);
	return 0;
}

static int
run_icons(const char *icons_dir, const char **fb_icons, int nfb_icons,
          const char *table_path, struct vec *items, const char *css,
          const char *out_dir)
{
	struct icon_store store;
	struct icons_work work;
	char ibuf[PATH_MAX], src_txt[512], *path;
	int *made, *failed_arr;
	char (*errs)[512];
	int from_pos = items->n > 0, err_exit = 0, total_made = 0;
	size_t i;

	if (!from_pos) {
		if (!table_path || !*table_path)
			usage(stderr, 2);
		parse_table_items(table_path, items);
	}
	if (items->n == 0)
		die("no icons requested");
	store_init(&store, icons_dir, fb_icons, nfb_icons);
	mkdir_p(out_dir);
	for (i = 0; i < items->n; i++) {
		path = pathf("%s/%s", out_dir, items->v[i]);
		mak4_remove_tree(path, 0);
		mkdir_p(path);
		free(path);
	}
	made = ecalloc(items->n, sizeof(*made));
	failed_arr = ecalloc(items->n, sizeof(*failed_arr));
	errs = ecalloc(items->n, sizeof(*errs));
	path = pathf("%s/scalable", icons_dir);
	work.items = items->v;
	work.store = &store;
	work.icons_dir = icons_dir;
	work.has_scalable = is_dir_path(path);
	work.css = css;
	work.out_dir = out_dir;
	work.made = made;
	work.failed = failed_arr;
	work.errs = errs;
	free(path);
	kde_svg_init_threads();
	dispatch_apply_f(
		items->n,
		dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), &work,
		icons_worker);
	store_free(&store);
	for (i = 0; i < items->n; i++) {
		if (failed_arr[i]) {
			fprintf(stderr, "icon-export: %s: %s\n", items->v[i],
			        errs[i]);
			err_exit = 1;
		}
		if (made[i] == 0) {
			path = pathf("%s/%s", out_dir, items->v[i]);
			rmdir(path);
			free(path);
			fprintf(stderr, "missing icon: %s\n", items->v[i]);
			if (from_pos)
				err_exit = 1;
		} else {
			total_made += made[i];
		}
	}
	free(made);
	free(failed_arr);
	free(errs);
	if (!from_pos && total_made == 0)
		err_exit = 1;
	copy_icon_license(icons_dir, out_dir);
	snprintf(src_txt, sizeof(src_txt),
	         "Icons from KDE icon theme %s; see COPYING.\n",
	         base_name(icons_dir, ibuf, sizeof(ibuf)));
	path = pathf("%s/SOURCE.txt", out_dir);
	if (mak4_write_text(path, src_txt) < 0)
		die("write %s:", path);
	free(path);
	printf("Exported %zu icons (%d PNGs) into %s.\n", items->n, total_made,
	       out_dir);
	return err_exit;
}

int
main(int argc, char **argv)
{
	const char *mode = NULL, *icons_dir = NULL, *out_dir = NULL;
	const char *colors = NULL, *scheme_colors = NULL, *accent = NULL;
	const char *table = NULL;
	const char *fb_icons[MAX_FB], *plasma_dirs[MAX_FB + 1];
	int nfb_icons = 0, nplasma = 0, i, rc;
	char *plasma_colors_buf = NULL, *css;
	const char *plasma_colors = NULL;
	struct kde_rgb rgb;
	struct vec items = { 0 };

	plasma_dirs[0] = NULL;
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
			usage(stdout, 0);
		} else if (!mode && (!strcmp(argv[i], "tray") ||
		                     !strcmp(argv[i], "icons"))) {
			mode = argv[i];
		} else if (!strcmp(argv[i], "--plasma") && i + 1 < argc) {
			plasma_dirs[0] = argv[++i];
			if (nplasma == 0)
				nplasma = 1;
		} else if (!strcmp(argv[i], "--fallback-plasma") &&
		           i + 1 < argc) {
			if (nplasma == 0)
				nplasma = 1;
			if (nplasma < MAX_FB + 1)
				plasma_dirs[nplasma++] = argv[++i];
			else
				i++;
		} else if (!strcmp(argv[i], "--icons") && i + 1 < argc) {
			icons_dir = argv[++i];
		} else if (!strcmp(argv[i], "--fallback-icons") &&
		           i + 1 < argc) {
			if (nfb_icons < MAX_FB)
				fb_icons[nfb_icons++] = argv[++i];
			else
				i++;
		} else if (!strcmp(argv[i], "--colors") && i + 1 < argc) {
			colors = argv[++i];
		} else if (!strcmp(argv[i], "--scheme-colors") &&
		           i + 1 < argc) {
			scheme_colors = argv[++i];
		} else if (!strcmp(argv[i], "--accent") && i + 1 < argc) {
			accent = argv[++i];
		} else if (!strcmp(argv[i], "--table") && i + 1 < argc) {
			table = argv[++i];
		} else if (!strcmp(argv[i], "--out") && i + 1 < argc) {
			out_dir = argv[++i];
		} else if (argv[i][0] == '-') {
			die("unknown option: %s", argv[i]);
		} else {
			vpush(&items, argv[i]);
		}
	}
	if (!mode || !icons_dir || !*icons_dir || !out_dir || !*out_dir)
		usage(stderr, 2);
	if (!strcmp(mode, "tray") && items.n > 0)
		usage(stderr, 2);
	if (accent && *accent && !kde_svg_parse_color(accent, &rgb))
		die("invalid accent color: %s", accent);
	if (colors && *colors) {
		plasma_colors = colors;
	} else if (plasma_dirs[0] && *plasma_dirs[0]) {
		plasma_colors_buf = pathf("%s/colors", plasma_dirs[0]);
		if (is_file_path(plasma_colors_buf))
			plasma_colors = plasma_colors_buf;
	}
	css = kde_svg_stylesheet_layered(plasma_colors, scheme_colors, accent);
	if (!strcmp(mode, "tray"))
		rc = run_tray(icons_dir, fb_icons, nfb_icons, plasma_dirs,
		              nplasma, plasma_colors, scheme_colors, accent,
		              css, out_dir);
	else
		rc = run_icons(icons_dir, fb_icons, nfb_icons, table, &items,
		               css, out_dir);
	free(css);
	free(plasma_colors_buf);
	vfree(&items);
	return rc;
}
