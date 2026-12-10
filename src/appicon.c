#define _DARWIN_C_SOURCE

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#include "icon-bitmap.h"
#include "util.h"
#include "icon-cache.h"
#include "icon-fit.h"
#include "image.h"
#include "objc.h"

char *argv0 = "appicon-core";

struct profile_entry {
	int w, h, s;
	CGRect rect;
};

struct profile {
	struct profile_entry *items;
	size_t count;
};

static void
load_profile(const char *path, struct profile *out)
{
	FILE *f;
	char line[1024];
	size_t cap = 0;

	memset(out, 0, sizeof(*out));
	if (!path || !*path || !(f = fopen(path, "r")))
		die("Cannot read measured sizing profile: %s",
		    path ? path : "");
	while (fgets(line, sizeof(line), f)) {
		size_t len = strlen(line), i;
		int w, h, s, x, y, bw, bh;
		char digest[128], extra[16];

		if (len && line[len - 1] != '\n' && !feof(f))
			die("Malformed sizing profile");
		while (len && (line[len - 1] == '\n' || line[len - 1] == '\r'))
			line[--len] = '\0';
		if (!line[0] || line[0] == '#')
			continue;
		if (sscanf(line, "%d %d %d %d %d %d %d %127s %15s", &w, &h, &s,
		           &x, &y, &bw, &bh, digest, extra) != 8)
			die("Malformed sizing profile");
		if (w <= 0 || h <= 0 || w > 4096 || h > 4096 ||
		    (s != 1 && s != 2) || x < 0 || y < 0 || bw <= 0 ||
		    bh <= 0 || bw > w * s - x || bh > h * s - y ||
		    strlen(digest) != 64)
			die("Invalid sizing profile bounds");
		for (i = 0; i < out->count; i++)
			if (out->items[i].w == w && out->items[i].h == h &&
			    out->items[i].s == s)
				die("Duplicate sizing profile entry");
		if (out->count == cap)
			out->items = erealloc(out->items,
			                      (cap = cap ? cap * 2 : 32) *
			                              sizeof(*out->items));
		out->items[out->count].w = w;
		out->items[out->count].h = h;
		out->items[out->count].s = s;
		out->items[out->count].rect = CGRectMake(x, y, bw, bh);
		out->count++;
	}
	fclose(f);
	if (!out->count)
		die("Empty sizing profile");
}

static CGRect
target_bounds(const struct mak4_icon_bitmap *h, const struct profile *prof)
{
	size_t i;

	for (i = 0; i < prof->count; i++)
		if (prof->items[i].w == (int)h->width &&
		    prof->items[i].h == (int)h->height &&
		    prof->items[i].s == (int)h->scale)
			return prof->items[i].rect;
	die("No measured square-icon bounds for %dx%d@%u; refusing to "
	    "guess. Use --size large to preserve canvas sizing.",
	    (int)h->width, (int)h->height, h->scale);
}

static CGRect
opaque_bounds(CGImageRef image)
{
	CGRect r = mak4_icon_image_bounds(image, 255);

	if (CGRectIsEmpty(r))
		die("Small sizing needs an opaque artwork body; use --size "
		    "large for translucent artwork.");
	return r;
}

static struct mak4_icon_bytes
repaint(const struct mak4_icon_bytes *old_bytes, CGImageRef image,
        const CGRect *target, const CGRect *body)
{
	struct mak4_icon_canvas c = mak4_icon_canvas_create(old_bytes);
	double iw = (double)CGImageGetWidth(image);
	double ih = (double)CGImageGetHeight(image);
	CGRect src = body ? *body : CGRectMake(0, 0, iw, ih);
	CGRect dst = target ? *target : CGRectMake(0, 0, c.width, c.height);
	double kx = dst.size.width / src.size.width;
	double ky = dst.size.height / src.size.height;
	double ratio = kx < ky ? kx : ky;
	double ox =
		dst.origin.x + (dst.size.width - src.size.width * ratio) / 2.0;
	double oy = c.height - dst.origin.y -
	            (dst.size.height - src.size.height * ratio) / 2.0;

	CGContextDrawImage(c.context,
	                   CGRectMake(ox - src.origin.x * ratio,
	                              oy - (ih - src.origin.y) * ratio,
	                              iw * ratio, ih * ratio),
	                   image);
	if (body && target) {
		CGImageRef cropped = CGImageCreateWithImageInRect(image, src);

		if (!cropped)
			die("Cannot isolate source artwork body");
		CGContextSetBlendMode(c.context, kCGBlendModeCopy);
		CGContextDrawImage(
			c.context,
			CGRectMake(ox,
			           c.height - dst.origin.y -
			                   (dst.size.height +
			                    src.size.height * ratio) /
			                           2.0,
			           src.size.width * ratio,
			           src.size.height * ratio),
			cropped);
		CGImageRelease(cropped);
	}
	CGContextRelease(c.context);
	return c.bytes;
}

static id
icon_for_app(const char *path)
{
	id icon = mak4_icon_new_icon(mak4_icon_url(path), "initWithURL:");

	mak4_icon_supports(icon, "generateImageWithDescriptor:");
	return icon;
}

static void
app_cache_names(const char *app, int warm, struct vec *out)
{
	static const long bg = 0;
	id icon = icon_for_app(app);

	mak4_icon_cache_names(icon, warm, &bg, 1, out);
	MSG(void, icon, "release");
}

static void
app_prepare(const char *app, const char *image, const char *output,
            const char *size, const char *profile_path)
{
	int small = !strcmp(size, "small");
	struct profile prof = { 0 };
	CGImageRef cg;
	CGRect body = { 0 };
	struct vec names = { 0 };
	struct mak4_icon_backup_list list = { 0 };
	char buf[PATH_MAX * 2], ppath[PATH_MAX];
	size_t i;

	if (!small && strcmp(size, "large") != 0)
		die("Size must be small or large");
	if (small)
		load_profile(profile_path, &prof);
	if (mak4_icon_exists(output))
		die("Backup directory already exists; restore first or choose "
		    "a new directory.");
	if (!(cg = mak4_image_load(image)))
		die("Cannot decode image: %s", image);
	if (small)
		body = opaque_bounds(cg);
	app_cache_names(app, 1, &names);
	if (!names.n)
		die("No icon cache entries resolved");
	for (i = 0; i < names.n; i++) {
		const char *name = names.v[i];
		char p[PATH_MAX], sum[65];
		struct mak4_icon_bytes old, next;
		struct mak4_icon_bitmap h;
		CGRect t;

		if (!mak4_icon_valid_name(name))
			die("Unexpected cache filename");
		mak4_icon_join(p, sizeof(p), MAK4_ICON_STORE, name);
		if (!mak4_icon_exists(p))
			continue;
		mak4_icon_must_read(p, &old);
		mak4_icon_sha256(old.data, old.len, sum);
		if (small) {
			h = mak4_icon_header(&old);
			t = target_bounds(&h, &prof);
			next = repaint(&old, cg, &t, &body);
		} else {
			next = repaint(&old, cg, NULL, NULL);
		}
		mak4_icon_bytes_free(&old);
		mak4_icon_backup_list_put(&list, name, sum, next.data,
		                          next.len);
	}
	CGImageRelease(cg);
	mak4_icon_save_backup(output, &list);
	snprintf(buf, sizeof(buf), "%s\n", app);
	mak4_icon_join(ppath, sizeof(ppath), output, "app.txt");
	if (mak4_write_text(ppath, buf) < 0)
		die("Cannot write %s:", ppath);
	snprintf(buf, sizeof(buf), "%s\n", size);
	mak4_icon_join(ppath, sizeof(ppath), output, "size.txt");
	if (mak4_write_text(ppath, buf) < 0)
		die("Cannot write %s:", ppath);
	if (small) {
		mak4_icon_join(ppath, sizeof(ppath), output,
		               "reference-profile.tsv");
		if (mak4_copy_file(profile_path, ppath, 0644) < 0)
			die("Cannot copy %s:", profile_path);
	}
	printf("Prepared %zu cache images for %s\nArtwork size: %s%s\n"
	       "Backup: %s\n",
	       list.count, app, size,
	       small ? " (measured stock Settings body bounds)" :
	               " (original canvas fit)",
	       output);
	free(prof.items);
	vfree(&names);
	mak4_icon_backup_list_free(&list);
}

static void
verify_size(const char *dir)
{
	char spath[PATH_MAX], ppath[PATH_MAX], err[MAK4_ICON_ERRSZ] = "";
	char *mode;
	struct profile prof = { 0 };
	struct mak4_icon_records rs = { 0 };
	size_t vgood = 0, matched = 0, i;

	mak4_icon_join(spath, sizeof(spath), dir, "size.txt");
	mode = mak4_read_line(spath, 1);
	if (!mode || strcmp(mode, "small") != 0)
		die("Size audit requires a small-mode backup with a measured "
		    "reference profile.");
	free(mode);
	mak4_icon_join(ppath, sizeof(ppath), dir, "reference-profile.tsv");
	load_profile(ppath, &prof);
	if (mak4_icon_verify(dir, 0, &vgood, err, sizeof(err)) < 0)
		die("%s", err);
	printf("Verified %zu cache files byte-for-byte.\n", vgood);
	mak4_icon_must_read_records(dir, &rs);
	for (i = 0; i < rs.count; i++) {
		char p[PATH_MAX];
		struct mak4_icon_bytes pixels;
		struct mak4_icon_bitmap h;
		CGRect actual, expected;
		int equal;

		mak4_icon_join(p, sizeof(p), MAK4_ICON_STORE,
		               rs.items[i].name);
		mak4_icon_must_read(p, &pixels);
		h = mak4_icon_header(&pixels);
		actual = mak4_icon_cache_bounds(&pixels, 255);
		mak4_icon_bytes_free(&pixels);
		if (CGRectIsEmpty(actual))
			die("Live cache image has no opaque body: %s",
			    rs.items[i].name);
		expected = target_bounds(&h, &prof);
		equal = CGRectEqualToRect(actual, expected);
		printf("%dpt @%ux: opaque body (%g,%g) %gx%g; native "
		       "reference (%g,%g) %gx%g%s\n",
		       (int)h.width, h.scale, actual.origin.x, actual.origin.y,
		       actual.size.width, actual.size.height,
		       expected.origin.x, expected.origin.y,
		       expected.size.width, expected.size.height,
		       equal ? " MATCH" : " MISMATCH");
		matched += (size_t)equal;
	}
	if (matched != rs.count)
		die("Square-body sizing audit failed. This strict check "
		    "expects a square opaque body; freeform or translucent "
		    "artwork can have different bounds.");
	printf("PASS: all %zu live cache images match the measured "
	       "square-body bounds exactly.\n",
	       matched);
	free(prof.items);
	mak4_icon_records_free(&rs);
}

int
main(int argc, char **argv)
{
	void *pool = mak4_icon_init();
	const char *cmd = argc > 1 ? argv[1] : "";
	const char *size = argc >= 6 ? argv[5] : "large";
	char app[PATH_MAX], img[PATH_MAX], out[PATH_MAX];
	struct vec names = { 0 };
	size_t i;
	int status = 0;

	if (!strcmp(cmd, "prepare") && argc == 6 && !strcmp(size, "match")) {
		struct mak4_icon_fit_info info;

		mak4_icon_app_path(argv[2], 1, app, sizeof(app));
		mak4_icon_normalize_path(argv[3], img, sizeof(img));
		mak4_icon_normalize_path(argv[4], out, sizeof(out));
		snprintf(info.fit, sizeof(info.fit), "match");
		snprintf(info.image, sizeof(info.image), "%s", img);
		snprintf(info.target, sizeof(info.target), "app:%s", app);
		mak4_icon_prepare_fit(&info, out);
	} else if (!strcmp(cmd, "prepare") && argc >= 5 && argc <= 7) {
		mak4_icon_app_path(argv[2], 1, app, sizeof(app));
		mak4_icon_normalize_path(argv[3], img, sizeof(img));
		mak4_icon_normalize_path(argv[4], out, sizeof(out));
		app_prepare(app, img, out, size, argc == 7 ? argv[6] : "");
	} else if (!strcmp(cmd, "reset-list") && argc == 3) {
		mak4_icon_app_path(argv[2], 1, app, sizeof(app));
		app_cache_names(app, 0, &names);
		for (i = 0; i < names.n; i++)
			printf("%s\n", names.v[i]);
		vfree(&names);
	} else if (!strcmp(cmd, "reset-delete") && argc >= 3) {
		int k;

		for (k = 2; k < argc; k++)
			mak4_icon_set_add(&names, argv[k]);
		mak4_icon_unlink_entries(&names);
		vfree(&names);
	} else if (mak4_icon_dispatch_common(cmd, argc, argv, 0, &status,
	                                     verify_size)) {
	} else if (!strcmp(cmd, "render") && argc == 4) {
		id icon;

		mak4_icon_app_path(argv[2], 1, app, sizeof(app));
		mak4_icon_normalize_path(argv[3], out, sizeof(out));
		icon = icon_for_app(app);
		mak4_icon_render(icon, out, 256);
		MSG(void, icon, "release");
	} else if (!strcmp(cmd, "inspect") && argc == 3) {
		mak4_icon_app_path(argv[2], 1, app, sizeof(app));
		app_cache_names(app, 0, &names);
		for (i = 0; i < names.n; i++)
			printf("%s/%s\n", MAK4_ICON_STORE, names.v[i]);
		vfree(&names);
	} else {
		die("Usage: appicon-core prepare APP IMAGE BACKUP_DIR "
		    "[small|large|match] [PROFILE.tsv] | reset-list APP | "
		    "reset-delete NAME... | update BACKUP_DIR | expand "
		    "BACKUP_DIR... | apply BACKUP_DIR... | restore "
		    "BACKUP_DIR... | verify BACKUP_DIR... | verify-size "
		    "BACKUP_DIR | check-size BACKUP_DIR | verify-restored "
		    "BACKUP_DIR... | render APP OUTPUT.png | inspect APP");
	}
	objc_autoreleasePoolPop(pool);
	return status;
}
