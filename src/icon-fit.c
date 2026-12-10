#define _DARWIN_C_SOURCE

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <dirent.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "asset-path.h"
#include "icon-bitmap.h"
#include "util.h"
#include "icon-cache.h"
#include "icon-fit.h"
#include "image.h"
#include "objc.h"

struct source {
	char path[PATH_MAX];
	CGImageRef image;
	CGRect body;
};

struct sources {
	struct source *items;
	size_t count;
};

struct plan {
	struct mak4_icon_bytes pixels;
	CGRect reference;
	CGRect placed;
	char source[PATH_MAX];
};

struct moments {
	double mass;
	double cx;
	double cy;
};

struct planned_item {
	char name[44];
	CGRect rect;
	CGRect apple;
	char source[256];
};

struct cached_source {
	char name[256];
	struct source src;
	struct moments mom;
};

static struct source
decode_source(const char *path)
{
	struct source out = { 0 };
	CGImageRef cg = mak4_image_load(path);
	CGRect r;

	if (!cg)
		die("Cannot decode image: %s", path);
	r = mak4_icon_image_bounds(cg, MAK4_BODY_ALPHA);
	if (CGRectIsEmpty(r))
		die("Image has no visible artwork: %s", path);
	snprintf(out.path, sizeof(out.path), "%s", path);
	out.image = cg;
	out.body = r;
	return out;
}

static void
sources_free(struct sources *srcs)
{
	size_t i;

	for (i = 0; i < srcs->count; i++)
		if (srcs->items[i].image)
			CGImageRelease(srcs->items[i].image);
	free(srcs->items);
	srcs->items = NULL;
	srcs->count = 0;
}

static int
has_image_ext(const char *name)
{
	static const char *const exts[6] = { ".png",  ".tif", ".tiff",
	                                     ".webp", ".jpg", ".jpeg" };
	const char *dot = strrchr(name, '.');
	size_t i;

	if (!dot || dot == name)
		return 0;
	for (i = 0; i < 6; i++)
		if (!strcasecmp(dot, exts[i]))
			return 1;
	return 0;
}

static void
load_sources(const char *input, struct sources *out)
{
	struct vec files = { 0 };
	size_t i;

	memset(out, 0, sizeof(*out));
	if (mak4_icon_is_dir(input)) {
		DIR *d = opendir(input);
		struct dirent *e;

		if (!d)
			die("No images found in %s", input);
		while ((e = readdir(d))) {
			char full[PATH_MAX];

			if (!strcmp(e->d_name, ".") ||
			    !strcmp(e->d_name, "..") ||
			    !has_image_ext(e->d_name))
				continue;
			mak4_icon_join(full, sizeof(full), input, e->d_name);
			if (mak4_icon_is_reg(full))
				mak4_icon_set_add(&files, full);
		}
		closedir(d);
	} else {
		mak4_icon_set_add(&files, input);
	}
	if (!files.n)
		die("No images found in %s", input);
	out->items = ecalloc(files.n, sizeof(*out->items));
	out->count = files.n;
	for (i = 0; i < files.n; i++)
		out->items[i] = decode_source(files.v[i]);
	vfree(&files);
}

static CGRect
source_region(const struct source *s, int use_body)
{
	return use_body ? s->body :
	                  CGRectMake(0, 0, (double)CGImageGetWidth(s->image),
	                             (double)CGImageGetHeight(s->image));
}

static double
fit_scale(CGRect src, double want_w, double want_h)
{
	double kx = want_w / src.size.width;
	double ky = want_h / src.size.height;

	return kx < ky ? kx : ky;
}

static const struct source *
pick_source(const struct sources *all, double want_w, double want_h,
            int use_body)
{
	const struct source *best = NULL, *largest = NULL;
	double best_k = 0, largest_k = 0;
	size_t i;

	for (i = 0; i < all->count; i++) {
		const struct source *s = &all->items[i];
		double k =
			fit_scale(source_region(s, use_body), want_w, want_h);

		if (!largest || k < largest_k) {
			largest = s;
			largest_k = k;
		}
		if (k <= 1.0 && (!best || k > best_k)) {
			best = s;
			best_k = k;
		}
	}
	return best ? best : largest;
}

static struct plan
fit_repaint(const struct mak4_icon_bytes *old_bytes, const struct sources *all,
            int match)
{
	struct mak4_icon_canvas c = mak4_icon_canvas_create(old_bytes);
	CGRect ref =
		match ? mak4_icon_cache_bounds(old_bytes, MAK4_BODY_ALPHA) :
			CGRectMake(0, 0, c.width, c.height);
	CGRect src, placed;
	const struct source *s;
	struct plan out = { 0 };
	double ratio, iw, ih;

	if (CGRectIsEmpty(ref))
		die("Original cache bitmap has no visible artwork");
	s = pick_source(all, ref.size.width, ref.size.height, match);
	src = source_region(s, match);
	ratio = fit_scale(src, ref.size.width, ref.size.height);
	placed = CGRectMake(
		round(ref.origin.x +
		      (ref.size.width - src.size.width * ratio) / 2),
		round(ref.origin.y +
		      (ref.size.height - src.size.height * ratio) / 2),
		src.size.width * ratio, src.size.height * ratio);
	iw = (double)CGImageGetWidth(s->image) * ratio;
	ih = (double)CGImageGetHeight(s->image) * ratio;
	CGContextDrawImage(
		c.context,
		CGRectMake(placed.origin.x - src.origin.x * ratio,
		           c.height -
		                   (placed.origin.y - src.origin.y * ratio) -
		                   ih,
		           iw, ih),
		s->image);
	CGContextRelease(c.context);
	out.pixels = c.bytes;
	out.reference = ref;
	out.placed = placed;
	snprintf(out.source, sizeof(out.source), "%s", s->path);
	return out;
}

void
mak4_icon_app_path(const char *arg, int require_valid, char *out, size_t cap)
{
	char candidate[PATH_MAX], plist[PATH_MAX], resolved[PATH_MAX];
	const char *p = arg;
	size_t n;

	out[0] = '\0';
	if (!mak4_icon_exists(arg)) {
		id ws = MSG(id, mak4_icon_cls("NSWorkspace"),
		            "sharedWorkspace");
		id found = MSG1(id, ws,
		                "URLForApplicationWithBundleIdentifier:", id,
		                STR(arg));

		if (!found) {
			if (require_valid)
				die("Application not found. Supply a .app "
				    "path or bundle identifier.");
			return;
		}
		snprintf(candidate, sizeof(candidate), "%s",
		         mak4_icon_text(MSG(id, found, "path")));
		p = candidate;
	}
	if (!mak4_icon_exists(p))
		return;
	if (!realpath(p, resolved) || (n = strlen(resolved)) >= cap) {
		if (require_valid)
			die("Cannot resolve path: %s", p);
		return;
	}
	memcpy(out, resolved, n + 1);
	mak4_icon_join(plist, sizeof(plist), out, "Contents/Info.plist");
	if (n < 4 || strcmp(out + n - 4, ".app") != 0 ||
	    !mak4_icon_exists(plist)) {
		out[0] = '\0';
		if (require_valid)
			die("Not a .app bundle");
	}
}

id
mak4_icon_new_icon(id url_or_type, const char *init)
{
	return MSG1(id, MSG(id, mak4_icon_cls("ISIcon"), "alloc"), init, id,
	            url_or_type);
}

static void
check_generic_folder(id icon)
{
	char tmp[] = "/tmp/foldericon-probe-XXXXXX";
	id probe;
	char a[256], b[256];

	if (!mkdtemp(tmp))
		die("Cannot create probe directory");
	probe = mak4_icon_new_icon(mak4_icon_url(tmp), "initWithURL:");
	snprintf(a, sizeof(a), "%s", mak4_icon_text(MSG(id, icon, "digest")));
	snprintf(b, sizeof(b), "%s",
	         probe ? mak4_icon_text(MSG(id, probe, "digest")) : "");
	rmdir(tmp);
	if (!a[0] || strcmp(a, b) != 0)
		die("A plain folder does not use the generic public.folder "
		    "icon on this macOS release (%s); refusing to continue.",
		    probe ? object_getClassName(probe) : "nil");
	MSG(void, probe, "release");
}

id
mak4_icon_target_icon(const char *target, int strict)
{
	id icon = nil;

	if (!strcmp(target, "folder")) {
		icon = mak4_icon_new_icon(STR("public.folder"),
		                          "initWithType:");
		if (strict) {
			mak4_icon_supports(icon, "digest");
			check_generic_folder(icon);
		}
	} else if (mak4_starts(target, "type:")) {
		icon = mak4_icon_new_icon(STR(target + 5), "initWithType:");
	} else if (mak4_starts(target, "app:")) {
		char apath[PATH_MAX];

		mak4_icon_app_path(target + 4, strict, apath, sizeof(apath));
		if (!apath[0])
			return nil;
		icon = mak4_icon_new_icon(mak4_icon_url(apath),
		                          "initWithURL:");
	} else {
		if (!mak4_icon_exists(target)) {
			if (strict)
				die("Target not found: %s", target);
			return nil;
		}
		icon = mak4_icon_new_icon(mak4_icon_url(target),
		                          "initWithURL:");
		if (icon && strict &&
		    !strcmp(object_getClassName(icon), "ISGenericFolderIcon"))
			die("%s uses the generic folder icon; use the folder "
			    "target instead.",
			    target);
	}
	if (strict) {
		mak4_icon_supports(icon, "digest");
	} else if (!icon || !MSG1(BOOL, icon, "respondsToSelector:", SEL,
	                          sel_registerName("digest"))) {
		if (icon)
			MSG(void, icon, "release");
		return nil;
	}
	return icon;
}

void
mak4_icon_target_digest(const char *target, char *out, size_t cap)
{
	id icon = mak4_icon_target_icon(target, 0);

	out[0] = '\0';
	if (!icon)
		return;
	snprintf(out, cap, "%s", mak4_icon_text(MSG(id, icon, "digest")));
	MSG(void, icon, "release");
}

static void
target_cache_names(const char *target, int warm,
                   const struct mak4_icon_cache_index *index, struct vec *out)
{
	static const long bgs[2] = { 0, 1 };
	id icon;

	memset(out, 0, sizeof(*out));
	if (!warm && index) {
		char dig[256];
		const struct vec *hit;
		size_t i;

		mak4_icon_target_digest(target, dig, sizeof(dig));
		hit = mak4_icon_cache_index_find(index, dig);
		for (i = 0; hit && i < hit->n; i++)
			mak4_icon_set_add(out, hit->v[i]);
		return;
	}
	icon = mak4_icon_target_icon(target, 1);
	mak4_icon_cache_names(icon, warm, bgs, 2, out);
	MSG(void, icon, "release");
}

static int
read_line_trim(FILE *f, char *out, size_t cap)
{
	size_t len;

	if (!fgets(out, (int)cap, f))
		return 0;
	len = strlen(out);
	while (len && (out[len - 1] == '\n' || out[len - 1] == '\r'))
		out[--len] = '\0';
	return 1;
}

int
mak4_icon_read_fit(const char *dir, struct mak4_icon_fit_info *out, int strict)
{
	char path[PATH_MAX], raw_image[PATH_MAX], legacy[PATH_MAX];
	FILE *f;
	int ok;

	memset(out, 0, sizeof(*out));
	mak4_icon_join(path, sizeof(path), dir, "fit.txt");
	f = fopen(path, "r");
	ok = f && read_line_trim(f, out->fit, sizeof(out->fit)) &&
	     read_line_trim(f, raw_image, sizeof(raw_image));
	if (!ok) {
		if (f)
			fclose(f);
		if (strict)
			die("Missing fit.txt; not a measured-fit backup");
		return -1;
	}
	if (!read_line_trim(f, out->target, sizeof(out->target)) ||
	    !out->target[0])
		snprintf(out->target, sizeof(out->target), "folder");
	fclose(f);
	mak4_icon_resolve_path(
		mak4_asset_path(raw_image, legacy, sizeof(legacy)), out->image,
		sizeof(out->image));
	return 0;
}

static void
read_layout_lines(const char *dir, const struct vec *names, int keep_in_set,
                  struct vec *out)
{
	char path[PATH_MAX], line[2048];
	FILE *f;

	memset(out, 0, sizeof(*out));
	mak4_icon_join(path, sizeof(path), dir, "layout.tsv");
	if (!(f = fopen(path, "r")))
		return;
	while (read_line_trim(f, line, sizeof(line))) {
		const char *tab;
		char key[128];
		size_t klen;

		if (!line[0] || line[0] == '#')
			continue;
		tab = strchr(line, '\t');
		klen = tab ? (size_t)(tab - line) : strlen(line);
		if (klen >= sizeof(key))
			klen = sizeof(key) - 1;
		memcpy(key, line, klen);
		key[klen] = '\0';
		if ((mak4_icon_set_has(names, key) != 0) == keep_in_set)
			vpush(out, line);
	}
	fclose(f);
}

static void
write_layout(const char *dir, struct vec *ll, int sort_lines)
{
	char path[PATH_MAX];
	FILE *f;
	size_t i;

	if (sort_lines && ll->n > 1)
		qsort(ll->v, ll->n, sizeof(*ll->v), mak4_name_cmp);
	mak4_icon_join(path, sizeof(path), dir, "layout.tsv");
	if (!(f = fopen(path, "w")))
		die("Cannot write %s:", path);
	fputs("# name\tpoints@scale\treference x y w h\tplaced x y w "
	      "h\tsource\n",
	      f);
	for (i = 0; i < ll->n; i++)
		fprintf(f, "%s\n", ll->v[i]);
	if (ferror(f) || fclose(f) != 0)
		die("Write failed: %s", path);
}

static void
write_plan(const char *output, const struct mak4_icon_fit_info *info,
           const struct vec *names, struct mak4_icon_backup_list *list,
           struct vec *ll)
{
	struct sources all;
	size_t i, planned = 0;
	int match = !strcmp(info->fit, "match");
	char stored_img[PATH_MAX], fit_path[PATH_MAX], fit_text[PATH_MAX * 2];

	load_sources(info->image, &all);
	for (i = 0; i < names->n; i++) {
		const char *name = names->v[i], *base;
		char store_p[PATH_MAX], sum[65];
		struct mak4_icon_bytes original;
		struct plan plan;
		struct mak4_icon_bitmap h;

		if (!mak4_icon_valid_name(name))
			die("Unexpected cache filename");
		mak4_icon_join(store_p, sizeof(store_p), MAK4_ICON_STORE,
		               name);
		if (!mak4_icon_exists(store_p))
			continue;
		mak4_icon_must_read(store_p, &original);
		mak4_icon_sha256(original.data, original.len, sum);
		plan = fit_repaint(&original, &all, match);
		h = mak4_icon_header(&original);
		mak4_icon_bytes_free(&original);
		mak4_icon_backup_list_put(list, name, sum, plan.pixels.data,
		                          plan.pixels.len);
		base = strrchr(plan.source, '/');
		base = base ? base + 1 : plan.source;
		vpushf(ll, "%s\t%g@%u\t%g %g %g %g\t%g %g %g %g\t%s", name,
		       (double)h.width, h.scale, plan.reference.origin.x,
		       plan.reference.origin.y, plan.reference.size.width,
		       plan.reference.size.height, plan.placed.origin.x,
		       plan.placed.origin.y, plan.placed.size.width,
		       plan.placed.size.height, base);
		planned++;
	}
	sources_free(&all);
	mak4_icon_save_backup(output, list);
	write_layout(output, ll, 1);
	mak4_icon_store_path(info->image, stored_img, sizeof(stored_img));
	mak4_icon_join(fit_path, sizeof(fit_path), output, "fit.txt");
	snprintf(fit_text, sizeof(fit_text), "%s\n%s\n%s\n", info->fit,
	         stored_img, info->target);
	if (mak4_write_text(fit_path, fit_text) < 0)
		die("Cannot write %s:", fit_path);
	printf("Prepared %zu cache images for %s (%zu in backup)\nFit: %s%s\n"
	       "Backup: %s\n",
	       planned, info->target, list->count, info->fit,
	       match ? " (each bitmap's measured Apple body)" :
	               " (whole source canvas)",
	       output);
}

void
mak4_icon_prepare_fit(const struct mak4_icon_fit_info *info,
                      const char *output)
{
	struct vec names = { 0 }, ll = { 0 };
	struct mak4_icon_backup_list list = { 0 };

	if (strcmp(info->fit, "match") != 0 &&
	    strcmp(info->fit, "canvas") != 0)
		die("Fit must be match or canvas");
	if (mak4_icon_exists(output))
		die("Backup directory already exists; restore first or choose "
		    "a new directory.");
	target_cache_names(info->target, 1, NULL, &names);
	if (!names.n)
		die("No icon cache entries resolved for %s", info->target);
	write_plan(output, info, &names, &list, &ll);
	vfree(&names);
	mak4_icon_backup_list_free(&list);
	vfree(&ll);
}

int
mak4_icon_update_fit(const char *dir, int warm,
                     const struct mak4_icon_cache_index *index)
{
	struct mak4_icon_fit_info info;
	struct mak4_icon_records rs = { 0 };
	struct mak4_icon_backup_list list = { 0 };
	struct vec kept = { 0 }, stale = { 0 }, excluded = { 0 };
	struct vec names = { 0 }, tnames = { 0 }, ll = { 0 };
	size_t i;
	int updated = 0;

	mak4_icon_read_fit(dir, &info, 1);
	mak4_icon_must_read_records(dir, &rs);
	for (i = 0; i < rs.count; i++) {
		const struct mak4_icon_record *r = &rs.items[i];
		char store_p[PATH_MAX], repl_p[PATH_MAX], now[65], rsum[65];
		struct mak4_icon_bytes cur, rep;

		mak4_icon_join(store_p, sizeof(store_p), MAK4_ICON_STORE,
		               r->name);
		if (snprintf(repl_p, sizeof(repl_p), "%s/replacement/%s", dir,
		             r->name) >= (int)sizeof(repl_p))
			die("Path too long");
		if (mak4_icon_exists(store_p)) {
			mak4_icon_must_read(store_p, &cur);
			mak4_icon_sha256(cur.data, cur.len, now);
			mak4_icon_bytes_free(&cur);
		} else {
			snprintf(now, sizeof(now), "%s", r->after);
		}
		if (strcmp(now, r->before) != 0 &&
		    strcmp(now, r->after) != 0) {
			mak4_icon_set_add(&stale, r->name);
			continue;
		}
		mak4_icon_must_read(repl_p, &rep);
		mak4_icon_sha256(rep.data, rep.len, rsum);
		if (strcmp(rsum, r->after) != 0)
			die("Backup checksum mismatch: %s", r->name);
		mak4_icon_backup_list_put(&list, r->name, r->before, rep.data,
		                          rep.len);
		mak4_icon_set_add(&kept, r->name);
	}
	read_layout_lines(dir, &kept, 1, &ll);
	mak4_icon_read_tokens(dir, "exclude.txt", &excluded);
	target_cache_names(info.target, warm, index, &tnames);
	for (i = 0; i < tnames.n; i++)
		if (!mak4_icon_set_has(&kept, tnames.v[i]) &&
		    !mak4_icon_set_has(&excluded, tnames.v[i]))
			mak4_icon_set_add(&names, tnames.v[i]);
	for (i = 0; i < stale.n; i++)
		mak4_icon_set_add(&names, stale.v[i]);
	if (!names.n) {
		printf("No new variants of %s; backup already covers %zu "
		       "cache images.\n",
		       info.target, kept.n);
	} else {
		write_plan(dir, &info, &names, &list, &ll);
		updated = 1;
	}
	mak4_icon_records_free(&rs);
	mak4_icon_backup_list_free(&list);
	vfree(&kept);
	vfree(&stale);
	vfree(&excluded);
	vfree(&names);
	vfree(&tnames);
	vfree(&ll);
	return updated;
}

void
mak4_icon_forget_names(const char *dir, const struct vec *names)
{
	static const char *const subs[2] = { "original", "replacement" };
	static const char *const exts[2] = { "", ".gz" };
	struct mak4_icon_records rs = { 0 };
	struct mak4_icon_backup_list list = { 0 };
	struct vec ll = { 0 };
	char ex_path[PATH_MAX];
	FILE *f;
	size_t i, si, ei;

	mak4_icon_must_read_records(dir, &rs);
	for (i = 0; i < rs.count; i++) {
		const struct mak4_icon_record *r = &rs.items[i];
		char store_p[PATH_MAX], repl_p[PATH_MAX], sum[65];
		struct mak4_icon_bytes cur, rep;

		if (mak4_icon_set_has(names, r->name)) {
			mak4_icon_join(store_p, sizeof(store_p),
			               MAK4_ICON_STORE, r->name);
			if (mak4_icon_exists(store_p)) {
				mak4_icon_must_read(store_p, &cur);
				mak4_icon_sha256(cur.data, cur.len, sum);
				mak4_icon_bytes_free(&cur);
				if (strcmp(sum, r->after) == 0)
					die("Bitmap is applied from this "
					    "backup; restore it first: %s",
					    r->name);
			}
			continue;
		}
		if (snprintf(repl_p, sizeof(repl_p), "%s/replacement/%s", dir,
		             r->name) >= (int)sizeof(repl_p))
			die("Path too long");
		mak4_icon_must_read(repl_p, &rep);
		mak4_icon_backup_list_put(&list, r->name, r->before, rep.data,
		                          rep.len);
	}
	read_layout_lines(dir, names, 0, &ll);
	for (i = 0; i < names->n; i++) {
		for (si = 0; si < 2; si++) {
			for (ei = 0; ei < 2; ei++) {
				char p[PATH_MAX];

				if (snprintf(p, sizeof(p), "%s/%s/%s%s", dir,
				             subs[si], names->v[i],
				             exts[ei]) < (int)sizeof(p))
					unlink(p);
			}
		}
	}
	mak4_icon_save_backup(dir, &list);
	write_layout(dir, &ll, 0);
	mak4_icon_join(ex_path, sizeof(ex_path), dir, "exclude.txt");
	if (!(f = fopen(ex_path, "a")))
		die("Cannot rewrite backup");
	for (i = 0; i < names->n; i++)
		fprintf(f, "%s\n", names->v[i]);
	if (ferror(f) || fclose(f) != 0)
		die("Cannot rewrite backup");
	mak4_icon_records_free(&rs);
	mak4_icon_backup_list_free(&list);
	vfree(&ll);
}

static struct moments
moments_calc(const unsigned char *rgba, int w, int h)
{
	struct moments m = { 0, 0, 0 };
	int x, y;

	for (y = 0; y < h; y++) {
		for (x = 0; x < w; x++) {
			double a =
				rgba[((size_t)y * (size_t)w + (size_t)x) * 4 +
				     3];

			m.mass += a;
			m.cx += a * (x + 0.5);
			m.cy += a * (y + 0.5);
		}
	}
	if (m.mass > 0) {
		m.cx /= m.mass;
		m.cy /= m.mass;
	}
	return m;
}

static void
load_planned(const char *dir, struct planned_item **out_items,
             size_t *out_count)
{
	char path[PATH_MAX], line[2048];
	FILE *f;
	struct planned_item *items = NULL;
	size_t count = 0, cap = 0;

	*out_items = NULL;
	*out_count = 0;
	mak4_icon_join(path, sizeof(path), dir, "layout.tsv");
	if (!(f = fopen(path, "r")))
		return;
	while (read_line_trim(f, line, sizeof(line))) {
		char name[64], sz[64], src[256];
		double rx, ry, rw, rh, x, y, w, h;

		if (!line[0] || line[0] == '#')
			continue;
		if (sscanf(line,
		           "%63s %63s %lf %lf %lf %lf %lf %lf %lf %lf "
		           "%255s",
		           name, sz, &rx, &ry, &rw, &rh, &x, &y, &w, &h,
		           src) != 11)
			continue;
		if (count == cap)
			items = erealloc(items, (cap = cap ? cap * 2 : 32) *
			                                sizeof(*items));
		snprintf(items[count].name, sizeof(items[count].name), "%s",
		         name);
		items[count].rect = CGRectMake(x, y, w, h);
		items[count].apple = CGRectMake(rx, ry, rw, rh);
		snprintf(items[count].source, sizeof(items[count].source),
		         "%s", src);
		count++;
	}
	fclose(f);
	*out_items = items;
	*out_count = count;
}

static const struct planned_item *
find_planned(const struct planned_item *items, size_t count, const char *name)
{
	size_t i;

	for (i = 0; i < count; i++)
		if (!strcmp(items[i].name, name))
			return &items[i];
	return NULL;
}

static const struct cached_source *
get_cached_source(struct cached_source **cache, size_t *count, size_t *cap,
                  const char *image_root, const char *src_name)
{
	size_t i, w, h;
	char spath[PATH_MAX];
	struct source s = { 0 };
	CGImageRef cg;
	CGRect r;
	unsigned char *px;

	for (i = 0; i < *count; i++)
		if (!strcmp((*cache)[i].name, src_name))
			return &(*cache)[i];
	if (mak4_icon_is_dir(image_root))
		mak4_icon_join(spath, sizeof(spath), image_root, src_name);
	else
		snprintf(spath, sizeof(spath), "%s", image_root);
	if (!(cg = mak4_image_load(spath)))
		die("Cannot decode image: %s", spath);
	if (!(px = mak4_image_pixels_limit(cg, &w, &h, 8192)))
		die("Cannot measure source artwork");
	r = mak4_image_alpha_bounds(px, (int)w, (int)h, MAK4_BODY_ALPHA);
	if (CGRectIsEmpty(r))
		die("Image has no visible artwork: %s", spath);
	snprintf(s.path, sizeof(s.path), "%s", spath);
	s.image = cg;
	s.body = r;
	if (*count == *cap)
		*cache = erealloc(*cache, (*cap = *cap ? *cap * 2 : 8) *
		                                  sizeof(**cache));
	snprintf((*cache)[*count].name, sizeof((*cache)[*count].name), "%s",
	         src_name);
	(*cache)[*count].src = s;
	(*cache)[*count].mom = moments_calc(px, (int)w, (int)h);
	free(px);
	return &(*cache)[(*count)++];
}

static void
verify_fit_size(const char *dir, int prepared)
{
	struct mak4_icon_fit_info info;
	struct mak4_icon_records rs = { 0 };
	struct planned_item *planned = NULL;
	size_t nplanned = 0, ncache = 0, ccap = 0, i, good = 0, total = 0;
	struct cached_source *cache = NULL;

	mak4_icon_read_fit(dir, &info, 1);
	if (strcmp(info.fit, "match") != 0)
		die("Size audit applies to measured (match) backups.");
	if (!prepared) {
		char err[MAK4_ICON_ERRSZ] = "";
		size_t vgood = 0;

		if (mak4_icon_verify(dir, 0, &vgood, err, sizeof(err)) < 0)
			die("%s", err);
		printf("Verified %zu cache files byte-for-byte.\n", vgood);
	}
	load_planned(dir, &planned, &nplanned);
	mak4_icon_must_read_records(dir, &rs);
	for (i = 0; i < rs.count; i++) {
		const struct mak4_icon_record *r = &rs.items[i];
		char path[PATH_MAX];
		struct mak4_icon_bytes now, pixels;
		struct mak4_icon_bitmap h;
		const struct planned_item *pl;
		const struct cached_source *cs;
		CGRect a, p, b;
		double l, t, rr, bb, k, offset, mass;
		struct moments m;
		int w, ht, fills, inside, centred, rendered, ok;

		if (prepared)
			snprintf(path, sizeof(path), "%s/replacement/%s", dir,
			         r->name);
		else
			mak4_icon_join(path, sizeof(path), MAK4_ICON_STORE,
			               r->name);
		mak4_icon_must_read(path, &now);
		h = mak4_icon_header(&now);
		w = (int)(h.width * h.scale);
		ht = (int)(h.height * h.scale);
		if (!(pl = find_planned(planned, nplanned, r->name)))
			die("No planned layout for %s", r->name);
		a = pl->apple;
		p = pl->rect;
		if (CGRectIsEmpty(a))
			die("No measured Apple body for %s", r->name);
		l = p.origin.x - a.origin.x;
		t = p.origin.y - a.origin.y;
		rr = CGRectGetMaxX(a) - CGRectGetMaxX(p);
		bb = CGRectGetMaxY(a) - CGRectGetMaxY(p);
		fills = fabs(p.size.width - a.size.width) < 0.01 ||
		        fabs(p.size.height - a.size.height) < 0.01;
		inside = l >= -0.5 && t >= -0.5 && rr >= -0.5 && bb >= -0.5;
		centred = fabs(l - rr) <= 1.0 && fabs(t - bb) <= 1.0;
		cs = get_cached_source(&cache, &ncache, &ccap, info.image,
		                       pl->source);
		pixels = mak4_icon_cache_pixels(&now, NULL);
		mak4_icon_bytes_free(&now);
		k = p.size.width / cs->src.body.size.width;
		m = moments_calc(pixels.data, w, ht);
		offset = hypot(
			m.cx - (p.origin.x +
			        (cs->mom.cx - cs->src.body.origin.x) * k),
			m.cy - (p.origin.y +
			        (cs->mom.cy - cs->src.body.origin.y) * k));
		mass = m.mass / (cs->mom.mass * k * k);
		rendered = offset <= 0.5 && fabs(mass - 1.0) <= 0.05;
		ok = fills && inside && centred && rendered;
		b = mak4_image_alpha_bounds(pixels.data, w, ht,
		                            MAK4_BODY_ALPHA);
		mak4_icon_bytes_free(&pixels);
		printf("%dpt@%ux %.8s: Apple body (%g,%g) %gx%g; planned "
		       "(%g,%g) %gx%g%s(%g,%g) %gx%g; centre off %g px, mass "
		       "x%g%s%s%s%s%s\n",
		       (int)h.width, h.scale, r->name, a.origin.x, a.origin.y,
		       a.size.width, a.size.height, p.origin.x, p.origin.y,
		       p.size.width, p.size.height,
		       prepared ? "; new body " : "; live body ", b.origin.x,
		       b.origin.y, b.size.width, b.size.height, offset, mass,
		       ok ? " OK" : " FAIL",
		       fills ? "" : " [does not fill Apple's body]",
		       inside ? "" : " [outside]",
		       centred ? "" : " [off-centre]",
		       rendered ? "" : " [rendered off plan]");
		good += (size_t)ok;
		total++;
	}
	if (good != total)
		die("Sizing audit failed for %s.", info.target);
	printf("PASS: all %zu%s%s bitmaps: planned body fills Apple's "
	       "measured body on one axis, inside and centred; rendering "
	       "matches the plan (centre <= 0.5 px, mass within 5%%).\n",
	       total, prepared ? " prepared " : " live ", info.target);
	for (i = 0; i < ncache; i++)
		CGImageRelease(cache[i].src.image);
	free(cache);
	free(planned);
	mak4_icon_records_free(&rs);
}

void
mak4_icon_inspect_target(const char *target)
{
	struct vec names;
	size_t i;

	target_cache_names(target, 1, NULL, &names);
	for (i = 0; i < names.n; i++) {
		char p[PATH_MAX];

		mak4_icon_join(p, sizeof(p), MAK4_ICON_STORE, names.v[i]);
		printf("%s", p);
		if (mak4_icon_exists(p)) {
			struct mak4_icon_bytes b;
			struct mak4_icon_bitmap h;
			CGRect r;

			mak4_icon_must_read(p, &b);
			h = mak4_icon_header(&b);
			r = mak4_icon_cache_bounds(&b, MAK4_BODY_ALPHA);
			mak4_icon_bytes_free(&b);
			printf("\t%dpt@%ux\tbody %g,%g %gx%g", (int)h.width,
			       h.scale, r.origin.x, r.origin.y, r.size.width,
			       r.size.height);
		}
		putchar('\n');
	}
	vfree(&names);
}

struct batch_ctx {
	char **argv;
	int kind;
	int flag;
	size_t *counts;
};

static int
batch_step(int i, void *raw, char *err, size_t errcap)
{
	struct batch_ctx *ctx = raw;
	char dir[PATH_MAX];

	mak4_icon_normalize_path(ctx->argv[i + 2], dir, sizeof(dir));
	if (ctx->kind == 0)
		return mak4_icon_expand(dir, NULL, err, errcap);
	if (ctx->kind == 1)
		return mak4_icon_change(dir, ctx->flag, &ctx->counts[i], err,
		                        errcap);
	return mak4_icon_verify(dir, ctx->flag, &ctx->counts[i], err, errcap);
}

static void
run_batch(int argc, char **argv, int parallel, int kind, int flag)
{
	int n = argc - 2, i;
	struct batch_ctx ctx = { argv, kind, flag, NULL };

	if (kind)
		ctx.counts = ecalloc((size_t)n, sizeof(*ctx.counts));
	if (parallel) {
		mak4_icon_each_parallel(n, batch_step, &ctx);
	} else {
		char err[MAK4_ICON_ERRSZ] = "";

		for (i = 0; i < n; i++)
			if (batch_step(i, &ctx, err, sizeof(err)) < 0)
				die("%s", err);
	}
	for (i = 0; kind && i < n; i++) {
		if (kind == 1)
			printf("%s %zu shared cache bitmaps%s\n",
			       flag ? "Removed" : "Replaced", ctx.counts[i],
			       flag ? "; macOS renders Apple's again." : ".");
		else
			printf("Verified %zu cache files byte-for-byte.\n",
			       ctx.counts[i]);
	}
	free(ctx.counts);
}

int
mak4_icon_dispatch_common(const char *cmd, int argc, char **argv, int parallel,
                          int *out_status, void (*on_small)(const char *dir))
{
	char dir[PATH_MAX], fit_path[PATH_MAX];

	if (!strcmp(cmd, "update") && argc == 3) {
		mak4_icon_normalize_path(argv[2], dir, sizeof(dir));
		*out_status = mak4_icon_update_fit(dir, 1, NULL) ? 0 : 3;
		return 1;
	}
	if (!strcmp(cmd, "expand") && argc >= 3)
		return run_batch(argc, argv, parallel, 0, 0), 1;
	if ((!strcmp(cmd, "apply") || !strcmp(cmd, "restore")) && argc >= 3)
		return run_batch(argc, argv, parallel, 1,
		                 !strcmp(cmd, "restore")),
		       1;
	if ((!strcmp(cmd, "verify") || !strcmp(cmd, "verify-restored")) &&
	    argc >= 3)
		return run_batch(argc, argv, parallel, 2,
		                 !strcmp(cmd, "verify-restored")),
		       1;
	if (!strcmp(cmd, "verify-size") && argc == 3) {
		mak4_icon_normalize_path(argv[2], dir, sizeof(dir));
		mak4_icon_join(fit_path, sizeof(fit_path), dir, "fit.txt");
		if (on_small && !mak4_icon_exists(fit_path))
			on_small(dir);
		else
			verify_fit_size(dir, 0);
		return 1;
	}
	if (!strcmp(cmd, "check-size") && argc == 3) {
		mak4_icon_normalize_path(argv[2], dir, sizeof(dir));
		verify_fit_size(dir, 1);
		return 1;
	}
	return 0;
}
