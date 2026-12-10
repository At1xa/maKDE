#define _DARWIN_C_SOURCE

#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <spawn.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/clonefile.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <unistd.h>
#include <zlib.h>

#include "icon-bitmap.h"
#include "util.h"
#include "icon-cache.h"
#include "image.h"
#include "objc.h"

enum {
	MAK4_ICON_MAX_BYTES = 32u * 1024u * 1024u
};

extern char **environ;

static pthread_mutex_t claim_lock = PTHREAD_MUTEX_INITIALIZER;
static struct vec claimed_names;

static int errf(char *err, size_t cap, const char *fmt, ...)
	__attribute__((format(printf, 3, 4)));

static int
errf(char *err, size_t cap, const char *fmt, ...)
{
	va_list ap;

	if (err && cap) {
		va_start(ap, fmt);
		vsnprintf(err, cap, fmt, ap);
		va_end(ap);
	}
	return -1;
}

static size_t
lower_bound(const void *base, size_t n, size_t stride, const char *key,
            const char *(*keyfn)(const void *), int *found)
{
	size_t lo = 0, hi = n;

	*found = 0;
	while (lo < hi) {
		size_t mid = lo + (hi - lo) / 2;
		int cmp =
			strcmp(keyfn((const char *)base + mid * stride), key);

		if (cmp == 0) {
			*found = 1;
			return mid;
		}
		if (cmp < 0)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo;
}

static const char *
str_key(const void *p)
{
	return *(char *const *)p;
}

static const char *
index_key(const void *p)
{
	return ((const struct mak4_icon_index_entry *)p)->digest;
}

static int
backup_cmp(const void *a, const void *b)
{
	return strcmp(((const struct mak4_icon_backup_item *)a)->name,
	              ((const struct mak4_icon_backup_item *)b)->name);
}

static void
split_normalize(const char *abs, char *out, size_t cap)
{
	size_t offs[512], depth = 0, pos = 0;
	const char *p = abs;

	while (*p) {
		const char *end;
		size_t len;

		while (*p == '/')
			p++;
		if (!*p)
			break;
		end = strchr(p, '/');
		len = end ? (size_t)(end - p) : strlen(p);
		if (len == 2 && p[0] == '.' && p[1] == '.') {
			if (depth > 0)
				pos = offs[--depth];
		} else if (!(len == 1 && p[0] == '.')) {
			if (depth >= sizeof(offs) / sizeof(*offs))
				die("Path too deep");
			if (pos + 1 + len >= cap)
				die("Path too long");
			offs[depth++] = pos;
			out[pos++] = '/';
			memcpy(out + pos, p, len);
			pos += len;
		}
		p += len;
	}
	if (!pos) {
		if (cap < 2)
			die("Path too long");
		out[pos++] = '/';
	}
	out[pos] = '\0';
}

void
mak4_icon_normalize_path(const char *path, char *out, size_t cap)
{
	char joined[PATH_MAX * 2], cwd[PATH_MAX];

	if (path && path[0] == '/') {
		split_normalize(path, out, cap);
		return;
	}
	if (!getcwd(cwd, sizeof(cwd)))
		die("getcwd:");
	if (!path || !*path) {
		split_normalize(cwd, out, cap);
		return;
	}
	if (snprintf(joined, sizeof(joined), "%s/%s", cwd, path) >=
	    (int)sizeof(joined))
		die("Path too long");
	split_normalize(joined, out, cap);
}

void
mak4_icon_store_path(const char *path, char *out, size_t cap)
{
	char abs[PATH_MAX], rabs[PATH_MAX];
	const char *root = getenv("MAK4_ROOT"), *src = abs;
	size_t rlen, skip = 0;

	mak4_icon_normalize_path(path, abs, sizeof(abs));
	if (root && *root) {
		mak4_icon_normalize_path(root, rabs, sizeof(rabs));
		rlen = strlen(rabs);
		if (!strcmp(rabs, "/"))
			skip = 1;
		else if (!strncmp(abs, rabs, rlen) && abs[rlen] == '/')
			skip = rlen + 1;
		if (skip && abs[skip])
			src = abs + skip;
	}
	if (snprintf(out, cap, "%s", src) >= (int)cap)
		die("Path too long");
}

void
mak4_icon_resolve_path(const char *stored, char *out, size_t cap)
{
	const char *root = getenv("MAK4_ROOT");
	char joined[PATH_MAX * 2];

	if (stored[0] != '/' && root && *root) {
		mak4_icon_join(joined, sizeof(joined), root, stored);
		mak4_icon_normalize_path(joined, out, cap);
		return;
	}
	mak4_icon_normalize_path(stored, out, cap);
}

void
mak4_icon_join(char *out, size_t cap, const char *dir, const char *rel)
{
	size_t dlen = strlen(dir);
	int n;

	while (dlen > 1 && dir[dlen - 1] == '/')
		dlen--;
	if (dlen == 1 && dir[0] == '/')
		n = snprintf(out, cap, "/%s", rel);
	else
		n = snprintf(out, cap, "%.*s/%s", (int)dlen, dir, rel);
	if (n < 0 || (size_t)n >= cap)
		die("Path too long");
}

int
mak4_icon_exists(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0;
}

int
mak4_icon_is_dir(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int
mak4_icon_is_reg(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

void
mak4_icon_sha256(const unsigned char *data, size_t len, char out[65])
{
	unsigned char d[CC_SHA256_DIGEST_LENGTH];
	int i;

	CC_SHA256(data, (CC_LONG)len, d);
	for (i = 0; i < CC_SHA256_DIGEST_LENGTH; i++)
		snprintf(out + 2 * i, 3, "%02x", d[i]);
}

void *
mak4_icon_init(void)
{
	if (!dlopen("/System/Library/PrivateFrameworks/IconServices.framework/"
	            "IconServices",
	            RTLD_NOW))
		die("Cannot load IconServices");
	dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", RTLD_NOW);
	return objc_autoreleasePoolPush();
}

id
mak4_icon_cls(const char *name)
{
	id c = CLS(name);

	if (!c)
		die("Missing macOS class: %s", name);
	return c;
}

void
mak4_icon_supports(id obj, const char *sel)
{
	if (!obj || !MSG1(BOOL, obj, "respondsToSelector:", SEL,
	                  sel_registerName(sel)))
		die("Unsupported macOS private API: %s", sel);
}

const char *
mak4_icon_text(id obj)
{
	const char *p = obj ? MSG(const char *, MSG(id, obj, "description"),
	                          "UTF8String") :
	                      NULL;

	return p ? p : "";
}

id
mak4_icon_url(const char *path)
{
	return MSG1(id, mak4_icon_cls("NSURL"), "fileURLWithPath:", id,
	            STR(path));
}

static id
descriptor(double size, double scale)
{
	return MSG2(id, MSG(id, mak4_icon_cls("ISImageDescriptor"), "alloc"),
	            "initWithSize:scale:", CGSize, CGSizeMake(size, size),
	            double, scale);
}

static id
descriptor_image(id icon, id desc, int generate_placeholder)
{
	id im = MSG1(id, icon, "imageForDescriptor:", id, desc);

	if (generate_placeholder && (!im || MSG(BOOL, im, "placeholder")))
		return MSG1(id, icon, "generateImageWithDescriptor:", id,
		            desc);
	return im;
}

void
mak4_icon_bytes_free(struct mak4_icon_bytes *b)
{
	free(b->data);
	b->data = NULL;
	b->len = 0;
}

static int
backup_role(const char *path)
{
	const char *s = strrchr(path, '/');

	if (!s)
		return 0;
	if ((s - path == 8 || (s - path > 8 && s[-9] == '/')) &&
	    !strncmp(s - 8, "original", 8))
		return 1;
	if ((s - path == 11 || (s - path > 11 && s[-12] == '/')) &&
	    !strncmp(s - 11, "replacement", 11))
		return 2;
	return 0;
}

static int
read_gzip(const char *path, struct mak4_icon_bytes *out, char *err,
          size_t errcap)
{
	gzFile f = gzopen(path, "rb");
	unsigned char chunk[65536], *buf = NULL;
	size_t len = 0, cap = 0;
	int n, eof, zok;

	if (!f)
		return errf(err, errcap, "Cannot read %s", path);
	while ((n = gzread(f, chunk, sizeof(chunk))) > 0 &&
	       len + (size_t)n <= MAK4_ICON_MAX_BYTES) {
		if (len + (size_t)n > cap) {
			cap = cap ? cap * 2 : 65536;
			while (cap < len + (size_t)n)
				cap *= 2;
			buf = erealloc(buf, cap);
		}
		memcpy(buf + len, chunk, (size_t)n);
		len += (size_t)n;
	}
	eof = gzeof(f);
	zok = (gzclose(f) == Z_OK);
	if (n != 0 || !eof || !zok) {
		free(buf);
		return errf(err, errcap,
		            "Invalid/oversized compressed backup: %s", path);
	}
	out->data = buf;
	out->len = len;
	return 0;
}

int
mak4_icon_read(const char *path, struct mak4_icon_bytes *out, char *err,
               size_t errcap)
{
	char gzpath[PATH_MAX];
	int gzext, fd;
	size_t slen = strlen(path), pos = 0;
	struct stat st;
	unsigned char *buf;

	out->data = NULL;
	out->len = 0;
	gzext = slen >= 3 && !strcmp(path + slen - 3, ".gz");
	if (gzext)
		snprintf(gzpath, sizeof(gzpath), "%s", path);
	else if (snprintf(gzpath, sizeof(gzpath), "%s.gz", path) >=
	         (int)sizeof(gzpath))
		return errf(err, errcap, "Path too long");
	if (backup_role(path) &&
	    (gzext || (!mak4_icon_exists(path) && mak4_icon_exists(gzpath))))
		return read_gzip(gzpath, out, err, errcap);
	if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0)
		return errf(err, errcap, "Cannot read %s", path);
	if (fstat(fd, &st) != 0 || st.st_size < 0 ||
	    (uint64_t)st.st_size > MAK4_ICON_MAX_BYTES) {
		close(fd);
		return errf(err, errcap, "Invalid/oversized file: %s", path);
	}
	buf = emalloc(st.st_size ? (size_t)st.st_size : 1);
	while (pos < (size_t)st.st_size) {
		ssize_t n = read(fd, buf + pos, (size_t)st.st_size - pos);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0) {
			free(buf);
			close(fd);
			return errf(err, errcap, "Read failed: %s", path);
		}
		pos += (size_t)n;
	}
	close(fd);
	out->data = buf;
	out->len = (size_t)st.st_size;
	return 0;
}

void
mak4_icon_must_read(const char *path, struct mak4_icon_bytes *out)
{
	char err[MAK4_ICON_ERRSZ] = "";

	if (mak4_icon_read(path, out, err, sizeof(err)) < 0)
		die("%s", err);
}

static int
write_all_fd(int fd, const unsigned char *data, size_t size, int use_pwrite)
{
	size_t pos = 0;

	while (pos < size) {
		ssize_t n = use_pwrite ? pwrite(fd, data + pos, size - pos,
		                                (off_t)pos) :
		                         write(fd, data + pos, size - pos);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return 0;
		pos += (size_t)n;
	}
	return 1;
}

static int
compress_hfs(const char *path, char *err, size_t errcap)
{
	char tmp[PATH_MAX];
	const char *argv[5] = { "/usr/bin/ditto", "--hfsCompression", path,
	                        tmp, NULL };
	pid_t pid;
	int status = 0;

	if (snprintf(tmp, sizeof(tmp), "%s.compressed", path) >=
	    (int)sizeof(tmp))
		return errf(err, errcap, "Path too long");
	if (posix_spawn(&pid, argv[0], NULL, NULL, (char *const *)argv,
	                environ) != 0)
		return errf(err, errcap, "Cannot run ditto for %s", path);
	while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
		;
	if (!WIFEXITED(status) || WEXITSTATUS(status) ||
	    rename(tmp, path) != 0) {
		unlink(tmp);
		return errf(err, errcap, "Cannot compress %s", path);
	}
	return 0;
}

int
mak4_icon_write(const char *path, const unsigned char *data, size_t len,
                char *err, size_t errcap)
{
	char tmp[PATH_MAX], other[PATH_MAX];
	int role = backup_role(path), repl = role == 2, fd, ok = 0;

	if (role) {
		if (snprintf(tmp, sizeof(tmp), "%s.XXXXXX", path) >=
		            (int)sizeof(tmp) ||
		    snprintf(other, sizeof(other), "%s.gz", path) >=
		            (int)sizeof(other))
			return errf(err, errcap, "Path too long");
		if ((fd = mkstemp(tmp)) < 0)
			return errf(err, errcap, "Cannot create backup: %s",
			            path);
		if (repl) {
			char sum[65];

			mak4_icon_sha256(data, len, sum);
			ok = write_all_fd(fd, data, len, 0) &&
			     !fchmod(fd, 0644) &&
			     !fsetxattr(fd, MAK4_THEME_TAG, sum, 64, 0, 0);
			ok = !close(fd) && ok;
		} else {
			gzFile f = gzdopen(fd, "wb6");

			if (f) {
				const void *src = len ? (const void *)data :
				                        (const void *)"";

				ok = gzwrite(f, src, (unsigned)len) ==
				     (int)len;
				ok = gzclose(f) == Z_OK && ok;
			} else {
				close(fd);
			}
		}
		if (!ok || rename(tmp, repl ? path : other) != 0) {
			unlink(tmp);
			return errf(err, errcap, "Cannot finish backup: %s",
			            path);
		}
		unlink(repl ? other : path);
		return repl ? compress_hfs(path, err, errcap) : 0;
	}
	if ((fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666)) <
	    0)
		return errf(err, errcap, "Cannot write %s", path);
	ok = write_all_fd(fd, data, len, 0);
	ok = !close(fd) && ok;
	return ok ? 0 : errf(err, errcap, "Write failed: %s", path);
}

struct mak4_icon_bitmap
mak4_icon_header(const struct mak4_icon_bytes *b)
{
	struct mak4_icon_bitmap h = { 0 };

	if (!mak4_icon_bitmap_read(b->data, b->len, &h))
		die("Unsupported cache image header or pixel layout");
	return h;
}

struct mak4_icon_bytes
mak4_icon_cache_pixels(const struct mak4_icon_bytes *b,
                       struct mak4_icon_bitmap *hdr)
{
	struct mak4_icon_bitmap h = mak4_icon_header(b);
	struct mak4_icon_bytes out;

	out.len =
		(size_t)(h.width * h.scale) * (size_t)(h.height * h.scale) * 4;
	out.data = emalloc(out.len);
	if (!mak4_icon_bitmap_rgba8(b->data, b->len, out.data, out.len))
		die("Unsupported cache image header or pixel layout");
	if (hdr)
		*hdr = h;
	return out;
}

CGRect
mak4_icon_cache_bounds(const struct mak4_icon_bytes *b, int min_alpha)
{
	struct mak4_icon_bitmap h;
	struct mak4_icon_bytes px = mak4_icon_cache_pixels(b, &h);
	CGRect r =
		mak4_image_alpha_bounds(px.data, (int)(h.width * h.scale),
		                        (int)(h.height * h.scale), min_alpha);

	mak4_icon_bytes_free(&px);
	return r;
}

CGRect
mak4_icon_image_bounds(CGImageRef image, int min_alpha)
{
	size_t w, h;
	unsigned char *px = mak4_image_pixels_limit(image, &w, &h, 8192);
	CGRect r;

	if (!px)
		die("Cannot measure source artwork");
	r = mak4_image_alpha_bounds(px, (int)w, (int)h, min_alpha);
	free(px);
	return r;
}

struct mak4_icon_canvas
mak4_icon_canvas_create(const struct mak4_icon_bytes *old_bytes)
{
	struct mak4_icon_bitmap h = mak4_icon_header(old_bytes);
	struct mak4_icon_canvas c = { 0 };
	int f16 = h.format == MAK4_ICON_RGBA16F;
	CGColorSpaceRef cs;
	CGBitmapInfo info;

	c.width = (int)(h.width * h.scale);
	c.height = (int)(h.height * h.scale);
	c.bytes.len = old_bytes->len;
	c.bytes.data = ecalloc(old_bytes->len, 1);
	memcpy(c.bytes.data, old_bytes->data, h.offset);
	cs = CGColorSpaceCreateWithName(f16 ? kCGColorSpaceExtendedSRGB :
	                                      kCGColorSpaceSRGB);
	info = (CGBitmapInfo)(kCGImageAlphaPremultipliedLast |
	                      (f16 ? (kCGBitmapFloatComponents |
	                              kCGBitmapByteOrder16Host) :
	                             kCGBitmapByteOrderDefault));
	c.context = CGBitmapContextCreate(
		c.bytes.data + h.offset, (size_t)c.width, (size_t)c.height,
		f16 ? 16 : 8, (size_t)c.width * (f16 ? 8 : 4), cs, info);
	if (cs)
		CGColorSpaceRelease(cs);
	if (!c.context)
		die("Cannot create bitmap context");
	CGContextSetInterpolationQuality(c.context, kCGInterpolationHigh);
	return c;
}

int
mak4_icon_set_add(struct vec *set, const char *val)
{
	int found;
	size_t idx = lower_bound(set->v, set->n, sizeof(*set->v), val, str_key,
	                         &found);

	if (found)
		return 0;
	if (set->n + 2 > set->cap)
		set->v = erealloc(set->v,
		                  (set->cap = set->cap ? set->cap * 2 : 16) *
		                          sizeof(*set->v));
	if (idx < set->n)
		memmove(&set->v[idx + 1], &set->v[idx],
		        (set->n - idx) * sizeof(*set->v));
	set->v[idx] = copy_string(val);
	set->v[++set->n] = NULL;
	return 1;
}

int
mak4_icon_set_has(const struct vec *set, const char *val)
{
	int found;

	lower_bound(set->v, set->n, sizeof(*set->v), val, str_key, &found);
	return found;
}

void
mak4_icon_read_tokens(const char *dir, const char *file, struct vec *out)
{
	char path[PATH_MAX], token[128];
	FILE *f;

	mak4_icon_join(path, sizeof(path), dir, file);
	if (!(f = fopen(path, "r")))
		return;
	while (fscanf(f, "%127s", token) == 1)
		mak4_icon_set_add(out, token);
	fclose(f);
}

void
mak4_icon_cache_index_free(struct mak4_icon_cache_index *idx)
{
	size_t i;

	for (i = 0; i < idx->count; i++) {
		free(idx->items[i].digest);
		vfree(&idx->items[i].names);
	}
	free(idx->items);
	idx->items = NULL;
	idx->count = idx->cap = 0;
}

static void
index_add(struct mak4_icon_cache_index *idx, const char *digest,
          const char *name)
{
	int found;
	size_t pos = lower_bound(idx->items, idx->count, sizeof(*idx->items),
	                         digest, index_key, &found);

	if (!found) {
		if (idx->count == idx->cap)
			idx->items = erealloc(
				idx->items,
				(idx->cap = idx->cap ? idx->cap * 2 : 64) *
					sizeof(*idx->items));
		if (pos < idx->count)
			memmove(&idx->items[pos + 1], &idx->items[pos],
			        (idx->count - pos) * sizeof(*idx->items));
		idx->items[pos].digest = copy_string(digest);
		memset(&idx->items[pos].names, 0,
		       sizeof(idx->items[pos].names));
		idx->count++;
	}
	mak4_icon_set_add(&idx->items[pos].names, name);
}

void
mak4_icon_cache_index_read(struct mak4_icon_cache_index *out)
{
	const char *p = mak4_icon_text(
		MSG(id, mak4_icon_cls("ISIconCache"), "defaultIconCache"));
	char digest[256] = "";

	memset(out, 0, sizeof(*out));
	while (*p) {
		const char *nl = strchr(p, '\n'), *lead, *bmp;
		size_t len = nl ? (size_t)(nl - p) : strlen(p);
		char line[1024];

		if (len && p[len - 1] == '\r')
			len--;
		if (len >= sizeof(line))
			len = sizeof(line) - 1;
		memcpy(line, p, len);
		line[len] = '\0';
		p = nl ? nl + 1 : p + strlen(p);
		if (mak4_starts(line, "Item ["))
			digest[0] = '\0';
		else if (lead = line + strspn(line, " \t"),
		         mak4_starts(lead, "UUID: "))
			snprintf(digest, sizeof(digest), "%s", lead + 6);
		else if (digest[0] &&
		         (bmp = strstr(line, "Bitmap filename: ")))
			index_add(out, digest, bmp + 17);
	}
}

const struct vec *
mak4_icon_cache_index_find(const struct mak4_icon_cache_index *idx,
                           const char *digest)
{
	int found;
	size_t pos;

	if (!digest || !*digest)
		return NULL;
	pos = lower_bound(idx->items, idx->count, sizeof(*idx->items), digest,
	                  index_key, &found);
	return found ? &idx->items[pos].names : NULL;
}

static void
warm_one(id icon, id cache, long bg, int app, int sel, int sz, double sc,
         struct vec *out)
{
	void *pool = objc_autoreleasePoolPush();
	id d = descriptor(sz, sc), im, uuid = nil, token = nil;
	char name[64];

	MSG1(void, d, "setAppearance:", long, (long)app);
	MSG1(void, d, "setSelectedVariant:", BOOL, (BOOL)sel);
	if (bg)
		MSG1(void, d, "setBackgroundStyle:", long, bg);
	im = descriptor_image(icon, d, 1);
	if (!im || MSG(BOOL, im, "placeholder"))
		die("IconServices returned a placeholder; refusing to replace "
		    "a generic icon.");
	if (MSG4(BOOL, cache,
	         "findStoreUnitForIcon:descriptor:UUID:validationToken:", id,
	         icon, id, d, id *, &uuid, id *, &token) &&
	    uuid) {
		snprintf(name, sizeof(name), "%s.isdata",
		         mak4_icon_text(uuid));
		mak4_icon_set_add(out, name);
	}
	MSG(void, d, "release");
	objc_autoreleasePoolPop(pool);
}

void
mak4_icon_cache_names(id icon, int warm, const long *bg_styles, size_t nbg,
                      struct vec *out)
{
	static const int sizes[10] = { 16, 18, 24,  32,  48,
	                               64, 96, 128, 256, 512 };
	static const double scales[2] = { 1.0, 2.0 };
	id cache;
	struct mak4_icon_cache_index index;
	const struct vec *hit;
	size_t bi, si, sci, i;
	int app, sel;

	memset(out, 0, sizeof(*out));
	mak4_icon_supports(icon, "generateImageWithDescriptor:");
	cache = MSG(id, mak4_icon_cls("ISIconCache"), "defaultIconCache");
	mak4_icon_supports(
		cache,
		"findStoreUnitForIcon:descriptor:UUID:validationToken:");
	for (bi = 0; warm && bi < nbg; bi++)
		for (app = 0; app < 3; app++)
			for (sel = 0; sel < 2; sel++)
				for (si = 0; si < 10; si++)
					for (sci = 0; sci < 2; sci++)
						warm_one(icon, cache,
						         bg_styles[bi], app,
						         sel, sizes[si],
						         scales[sci], out);
	mak4_icon_cache_index_read(&index);
	hit = mak4_icon_cache_index_find(
		&index, mak4_icon_text(MSG(id, icon, "digest")));
	for (i = 0; hit && i < hit->n; i++)
		mak4_icon_set_add(out, hit->v[i]);
	mak4_icon_cache_index_free(&index);
}

int
mak4_icon_valid_name(const char *s)
{
	size_t i;

	if (!s || strlen(s) != 43 || strcmp(s + 36, ".isdata") != 0)
		return 0;
	for (i = 0; i < 36; i++) {
		if (i == 8 || i == 13 || i == 18 || i == 23) {
			if (s[i] != '-')
				return 0;
		} else if (!((s[i] >= 'A' && s[i] <= 'F') ||
		             (s[i] >= '0' && s[i] <= '9'))) {
			return 0;
		}
	}
	return 1;
}

void
mak4_icon_unlink_entries(const struct vec *names)
{
	int dirfd;
	size_t i, removed = 0;

	if (geteuid() != 0)
		die("Administrator access required to write the shared icon "
		    "cache.");
	if (!names->n)
		die("No cache entries to reset for this icon");
	if ((dirfd = open(MAK4_ICON_STORE, O_DIRECTORY | O_CLOEXEC)) < 0)
		die("Cannot open the icon cache store");
	for (i = 0; i < names->n; i++) {
		const char *name = names->v[i];
		int fd, ok;
		struct stat st;

		if (!mak4_icon_valid_name(name))
			die("Unexpected cache filename: %s", name);
		fd = openat(dirfd, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
		if (fd < 0 && errno == ENOENT)
			continue;
		if (fd < 0)
			die("Cannot open cache: %s:", name);
		ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode);
		close(fd);
		if (!ok)
			die("Refusing to delete a non-regular cache entry: %s",
			    name);
		if (unlinkat(dirfd, name, 0) != 0 && errno != ENOENT)
			die("Cannot delete cache: %s:", name);
		removed++;
	}
	close(dirfd);
	printf("Deleted %zu cache bitmaps; macOS will re-render them from "
	       "source.\n",
	       removed);
}

void
mak4_icon_records_free(struct mak4_icon_records *rs)
{
	free(rs->items);
	rs->items = NULL;
	rs->count = 0;
}

int
mak4_icon_read_records(const char *dir, struct mak4_icon_records *out,
                       char *err, size_t errcap)
{
	char path[PATH_MAX], name[128], before[128], after[128];
	FILE *f;
	struct mak4_icon_record *items = NULL;
	size_t count = 0, cap = 0;

	out->items = NULL;
	out->count = 0;
	mak4_icon_join(path, sizeof(path), dir, "manifest.tsv");
	if (!(f = fopen(path, "r")))
		return errf(err, errcap, "Missing manifest.tsv");
	for (;;) {
		int rc = fscanf(f, "%127s", name);

		if (rc == EOF)
			break;
		if (rc != 1 || fscanf(f, "%127s%127s", before, after) != 2 ||
		    !mak4_icon_valid_name(name) || strlen(before) != 64 ||
		    strlen(after) != 64) {
			errf(err, errcap, "Invalid manifest");
			goto fail;
		}
		if (count >= 999) {
			errf(err, errcap, "Invalid/empty manifest");
			goto fail;
		}
		if (count == cap)
			items = erealloc(items, (cap = cap ? cap * 2 : 32) *
			                                sizeof(*items));
		memcpy(items[count].name, name, 44);
		memcpy(items[count].before, before, 65);
		memcpy(items[count].after, after, 65);
		count++;
	}
	if (ferror(f) || !count) {
		errf(err, errcap, "Invalid/empty manifest");
		goto fail;
	}
	fclose(f);
	out->items = items;
	out->count = count;
	return 0;

fail:
	fclose(f);
	free(items);
	return -1;
}

void
mak4_icon_must_read_records(const char *dir, struct mak4_icon_records *out)
{
	char err[MAK4_ICON_ERRSZ] = "";

	if (mak4_icon_read_records(dir, out, err, sizeof(err)) < 0)
		die("%s", err);
}

void
mak4_icon_backup_list_free(struct mak4_icon_backup_list *list)
{
	size_t i;

	for (i = 0; i < list->count; i++)
		mak4_icon_bytes_free(&list->items[i].replacement);
	free(list->items);
	list->items = NULL;
	list->count = list->cap = 0;
}

void
mak4_icon_backup_list_put(struct mak4_icon_backup_list *list, const char *name,
                          const char *before, unsigned char *data, size_t len)
{
	struct mak4_icon_backup_item *it;

	if (strlen(name) >= sizeof(list->items[0].name) ||
	    strlen(before) != 64)
		die("Invalid backup entry");
	if (list->count == list->cap)
		list->items =
			erealloc(list->items,
			         (list->cap = list->cap ? list->cap * 2 : 32) *
			                 sizeof(*list->items));
	it = &list->items[list->count++];
	snprintf(it->name, sizeof(it->name), "%s", name);
	snprintf(it->before, sizeof(it->before), "%s", before);
	mak4_icon_sha256(data, len, it->after);
	it->replacement.data = data;
	it->replacement.len = len;
}

void
mak4_icon_save_backup(const char *output,
                      const struct mak4_icon_backup_list *list)
{
	char rdir[PATH_MAX], odir[PATH_MAX], path[PATH_MAX];
	char err[MAK4_ICON_ERRSZ] = "";
	FILE *f;
	size_t i;

	if (!list->count)
		die("No accessible rendered cache entries");
	if (list->count > 1)
		qsort(list->items, list->count, sizeof(*list->items),
		      backup_cmp);
	mak4_icon_join(rdir, sizeof(rdir), output, "replacement");
	mak4_icon_join(odir, sizeof(odir), output, "original");
	mkdir_p(rdir);
	mak4_remove_tree(odir, 0);
	chmod(output, 0700);
	for (i = 0; i < list->count; i++) {
		const struct mak4_icon_backup_item *it = &list->items[i];

		mak4_icon_join(path, sizeof(path), rdir, it->name);
		if (mak4_icon_write(path, it->replacement.data,
		                    it->replacement.len, err, sizeof(err)) < 0)
			die("%s", err);
	}
	mak4_icon_join(path, sizeof(path), output, "manifest.tsv");
	if (!(f = fopen(path, "w")))
		die("Cannot write %s:", path);
	for (i = 0; i < list->count; i++) {
		const struct mak4_icon_backup_item *it = &list->items[i];

		fprintf(f, "%s\t%s\t%s\n", it->name, it->before, it->after);
	}
	if (ferror(f) || fclose(f) != 0)
		die("Write failed: %s", path);
	mak4_icon_join(path, sizeof(path), output, ".compressed");
	mak4_write_text(path, "");
}

static void
read_tag(const char *path, char out[65])
{
	ssize_t n = getxattr(path, MAK4_THEME_TAG, out, 64, 0, XATTR_NOFOLLOW);

	out[n == 64 ? 64 : 0] = '\0';
}

static int
our_clone(const char *dir, const struct mak4_icon_record *r, const char *entry,
          const struct stat *st)
{
	char tag[65], rpath[PATH_MAX];
	struct stat source;

	read_tag(entry, tag);
	if (strcmp(tag, r->after) != 0 ||
	    snprintf(rpath, sizeof(rpath), "%s/replacement/%s", dir,
	             r->name) >= (int)sizeof(rpath))
		return 0;
	return stat(rpath, &source) == 0 && source.st_size == st->st_size &&
	       source.st_mtimespec.tv_sec == st->st_mtimespec.tv_sec &&
	       source.st_mtimespec.tv_nsec == st->st_mtimespec.tv_nsec;
}

static int
file_hash(const char *path, char out[65], char *err, size_t errcap)
{
	struct mak4_icon_bytes b;

	if (mak4_icon_read(path, &b, err, errcap) < 0)
		return -1;
	mak4_icon_sha256(b.data, b.len, out);
	mak4_icon_bytes_free(&b);
	return 0;
}

static int
is_applied(const char *dir, const struct mak4_icon_record *r, int *out_yes,
           char *err, size_t errcap)
{
	char p[PATH_MAX], sum[65];
	struct stat st;

	*out_yes = 0;
	mak4_icon_join(p, sizeof(p), MAK4_ICON_STORE, r->name);
	if (lstat(p, &st) != 0 || !S_ISREG(st.st_mode))
		return 0;
	if (our_clone(dir, r, p, &st)) {
		*out_yes = 1;
		return 0;
	}
	if (file_hash(p, sum, err, errcap) < 0)
		return -1;
	*out_yes = strcmp(sum, r->after) == 0;
	return 0;
}

static int
claim_name(const char *name)
{
	int fresh;

	pthread_mutex_lock(&claim_lock);
	fresh = mak4_icon_set_add(&claimed_names, name);
	pthread_mutex_unlock(&claim_lock);
	return fresh;
}

static int
clone_entry(int storefd, const struct stat *owner, const char *dir,
            const struct mak4_icon_record *r, char *err, size_t errcap)
{
	char source[PATH_MAX];

	if (snprintf(source, sizeof(source), "%s/replacement/%s", dir,
	             r->name) >= (int)sizeof(source))
		return errf(err, errcap, "Path too long");
	if (clonefileat(AT_FDCWD, source, storefd, r->name, CLONE_NOFOLLOW) !=
	    0) {
		struct mak4_icon_bytes next;
		struct mak4_icon_bitmap h;
		char sum[65];
		int fd, wrote;

		if (mak4_icon_read(source, &next, err, errcap) < 0)
			return -1;
		mak4_icon_sha256(next.data, next.len, sum);
		if (strcmp(sum, r->after) != 0) {
			mak4_icon_bytes_free(&next);
			return errf(err, errcap,
			            "Backup checksum mismatch: %s", r->name);
		}
		if (!mak4_icon_bitmap_read(next.data, next.len, &h)) {
			mak4_icon_bytes_free(&next);
			return errf(err, errcap,
			            "Unsupported cache image header or pixel "
			            "layout");
		}
		fd = openat(storefd, r->name,
		            O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW |
		                    O_CLOEXEC,
		            0644);
		if (fd < 0) {
			mak4_icon_bytes_free(&next);
			return errf(err, errcap, "Cannot create cache: %s: %s",
			            r->name, strerror(errno));
		}
		wrote = write_all_fd(fd, next.data, next.len, 1);
		close(fd);
		mak4_icon_bytes_free(&next);
		if (!wrote) {
			unlinkat(storefd, r->name, 0);
			return errf(err, errcap, "Cache write failed: %s",
			            r->name);
		}
	}
	if (fchownat(storefd, r->name, owner->st_uid, owner->st_gid,
	             AT_SYMLINK_NOFOLLOW) != 0 ||
	    fchmodat(storefd, r->name, 0644, AT_SYMLINK_NOFOLLOW) != 0) {
		unlinkat(storefd, r->name, 0);
		return errf(
			err, errcap,
			"Cannot give the cache entry the store's owner: %s",
			r->name);
	}
	return 0;
}

int
mak4_icon_change(const char *dir, int restore, size_t *out_count, char *err,
                 size_t errcap)
{
	struct mak4_icon_records rs;
	int sdir;
	struct stat owner;
	struct vec created = { 0 };
	size_t i, count = 0;

	*out_count = 0;
	if (geteuid() != 0)
		return errf(
			err, errcap,
			"Administrator access required to write the shared "
			"icon cache.");
	if (mak4_icon_read_records(dir, &rs, err, errcap) < 0)
		return -1;
	if ((sdir = open(MAK4_ICON_STORE, O_DIRECTORY | O_CLOEXEC)) < 0) {
		mak4_icon_records_free(&rs);
		return errf(err, errcap, "Cannot open the icon cache store");
	}
	if (fstat(sdir, &owner) != 0) {
		errf(err, errcap, "Cannot inspect the icon cache store");
		goto rollback;
	}
	for (i = 0; i < rs.count; i++) {
		const struct mak4_icon_record *r = &rs.items[i];
		char entry[PATH_MAX], sum[65];
		struct stat st;
		int present, exact, ours;

		if (!strcmp(r->before, r->after) || !claim_name(r->name))
			continue;
		mak4_icon_join(entry, sizeof(entry), MAK4_ICON_STORE, r->name);
		present =
			fstatat(sdir, r->name, &st, AT_SYMLINK_NOFOLLOW) == 0;
		if (!present && errno != ENOENT) {
			errf(err, errcap, "Cannot inspect cache: %s: %s",
			     r->name, strerror(errno));
			goto rollback;
		}
		if (present && (!S_ISREG(st.st_mode) || st.st_nlink != 1)) {
			errf(err, errcap, "Cache layout changed: %s", r->name);
			goto rollback;
		}
		exact = present && our_clone(dir, r, entry, &st);
		ours = exact;
		if (!ours && present) {
			if (file_hash(entry, sum, err, errcap) < 0)
				goto rollback;
			ours = strcmp(sum, r->after) == 0;
		}
		if (restore) {
			if (!ours)
				continue;
			if (unlinkat(sdir, r->name, 0) != 0 &&
			    errno != ENOENT) {
				errf(err, errcap,
				     "Cannot delete cache: %s: %s", r->name,
				     strerror(errno));
				goto rollback;
			}
			count++;
			continue;
		}
		if (exact)
			continue;
		if (present) {
			if (!ours && strcmp(sum, r->before) != 0) {
				errf(err, errcap,
				     "Cache changed since backup; refusing to "
				     "overwrite %s",
				     r->name);
				goto rollback;
			}
			if (unlinkat(sdir, r->name, 0) != 0) {
				errf(err, errcap, "Cannot replace cache: %s",
				     r->name);
				goto rollback;
			}
		}
		if (clone_entry(sdir, &owner, dir, r, err, errcap) < 0)
			goto rollback;
		vpush(&created, r->name);
		count++;
	}
	vfree(&created);
	close(sdir);
	mak4_icon_records_free(&rs);
	*out_count = count;
	return 0;

rollback:
	for (i = 0; i < created.n; i++)
		unlinkat(sdir, created.v[i], 0);
	vfree(&created);
	close(sdir);
	mak4_icon_records_free(&rs);
	return -1;
}

int
mak4_icon_expand(const char *dir, size_t *out_done, char *err, size_t errcap)
{
	struct mak4_icon_records rs;
	char stamp[PATH_MAX], plain[PATH_MAX];
	int stamped, fd, rc = 0;
	size_t i, done = 0;

	if (out_done)
		*out_done = 0;
	mak4_icon_join(stamp, sizeof(stamp), dir, ".compressed");
	stamped = mak4_icon_exists(stamp);
	if (mak4_icon_read_records(dir, &rs, err, errcap) < 0)
		return -1;
	for (i = 0; i < rs.count; i++) {
		const struct mak4_icon_record *r = &rs.items[i];
		char tag[65], sum[65];
		struct mak4_icon_bytes bytes = { 0 };

		if (snprintf(plain, sizeof(plain), "%s/replacement/%s", dir,
		             r->name) >= (int)sizeof(plain)) {
			rc = errf(err, errcap, "Path too long");
			break;
		}
		if (mak4_icon_exists(plain)) {
			read_tag(plain, tag);
			if (strcmp(tag, r->after) == 0) {
				if (!stamped &&
				    compress_hfs(plain, err, errcap) < 0) {
					rc = -1;
					break;
				}
				continue;
			}
		}
		if (mak4_icon_read(plain, &bytes, err, errcap) < 0) {
			rc = -1;
			break;
		}
		mak4_icon_sha256(bytes.data, bytes.len, sum);
		if (strcmp(sum, r->after) != 0 ||
		    mak4_icon_write(plain, bytes.data, bytes.len, err,
		                    errcap) < 0) {
			if (strcmp(sum, r->after) != 0)
				errf(err, errcap,
				     "Backup checksum mismatch: %s", r->name);
			mak4_icon_bytes_free(&bytes);
			rc = -1;
			break;
		}
		mak4_icon_bytes_free(&bytes);
		done++;
	}
	mak4_icon_records_free(&rs);
	if (rc == 0) {
		if ((fd = open(stamp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
		               0644)) >= 0)
			close(fd);
		if (out_done)
			*out_done = done;
	}
	return rc;
}

struct parallel_state {
	int n, next;
	int (*fn)(int idx, void *ctx, char *err, size_t errcap);
	void *ctx;
	char *errors;
};

static void *
parallel_worker(void *raw)
{
	struct parallel_state *s = raw;

	for (;;) {
		int i = __atomic_fetch_add(&s->next, 1, __ATOMIC_RELAXED);
		char *ebuf;

		if (i >= s->n)
			break;
		ebuf = s->errors + (size_t)i * MAK4_ICON_ERRSZ;
		if (s->fn(i, s->ctx, ebuf, MAK4_ICON_ERRSZ) < 0 && !ebuf[0])
			errf(ebuf, MAK4_ICON_ERRSZ, "Operation failed");
	}
	return NULL;
}

void
mak4_icon_each_parallel(int n,
                        int (*fn)(int idx, void *ctx, char *err,
                                  size_t errcap),
                        void *ctx)
{
	struct parallel_state s = { n, 0, fn, ctx, NULL };
	long cpus = sysconf(_SC_NPROCESSORS_ONLN);
	int nw = cpus > 0 ? (int)cpus : 1, i;
	pthread_t *threads;

	if (n <= 0)
		return;
	if (nw > n)
		nw = n;
	s.errors = ecalloc((size_t)n, MAK4_ICON_ERRSZ);
	threads = ecalloc((size_t)nw, sizeof(*threads));
	for (i = 0; i < nw; i++)
		if (pthread_create(&threads[i], NULL, parallel_worker, &s) !=
		    0) {
			nw = i;
			break;
		}
	if (!nw)
		parallel_worker(&s);
	else
		for (i = 0; i < nw; i++)
			pthread_join(threads[i], NULL);
	for (i = 0; i < n; i++)
		if (s.errors[i * MAK4_ICON_ERRSZ])
			die("%s", s.errors + i * MAK4_ICON_ERRSZ);
	free(threads);
	free(s.errors);
}

int
mak4_icon_verify(const char *dir, int restored, size_t *out_good, char *err,
                 size_t errcap)
{
	struct mak4_icon_records rs;
	size_t i, good = 0;
	int rc = 0;

	*out_good = 0;
	if (mak4_icon_read_records(dir, &rs, err, errcap) < 0)
		return -1;
	for (i = 0; i < rs.count; i++) {
		const struct mak4_icon_record *r = &rs.items[i];
		char p[PATH_MAX], sum[65];
		int ok = 0;

		if (!strcmp(r->before, r->after))
			continue;
		mak4_icon_join(p, sizeof(p), MAK4_ICON_STORE, r->name);
		if (restored && !mak4_icon_exists(p)) {
			good++;
			continue;
		}
		if (!mak4_icon_exists(p)) {
			rc = errf(err, errcap, "Cache entry was evicted: %s",
			          r->name);
			break;
		}
		if (restored) {
			if (file_hash(p, sum, err, errcap) < 0) {
				rc = -1;
				break;
			}
			ok = strcmp(sum, r->before) == 0;
		} else if (is_applied(dir, r, &ok, err, errcap) < 0) {
			rc = -1;
			break;
		}
		if (!ok) {
			rc = errf(err, errcap, "Cache verification failed: %s",
			          r->name);
			break;
		}
		good++;
	}
	mak4_icon_records_free(&rs);
	*out_good = good;
	return rc;
}

const char *
mak4_icon_apply_state(const char *dir, const struct vec *live)
{
	struct mak4_icon_records rs;
	struct vec covered = { 0 };
	char err[MAK4_ICON_ERRSZ], path[PATH_MAX];
	size_t i, ours = 0, total = 0;
	const char *res;

	if (mak4_icon_read_records(dir, &rs, err, sizeof(err)) < 0)
		return "invalid";
	for (i = 0; i < rs.count; i++) {
		const struct mak4_icon_record *r = &rs.items[i];
		int yes = 0;

		if (live)
			mak4_icon_set_add(&covered, r->name);
		if (!strcmp(r->before, r->after))
			continue;
		total++;
		if (is_applied(dir, r, &yes, err, sizeof(err)) < 0) {
			vfree(&covered);
			mak4_icon_records_free(&rs);
			return "invalid";
		}
		ours += (size_t)yes;
	}
	mak4_icon_records_free(&rs);
	res = ours == total ? "applied" : ours ? "partial" : "none";
	if (ours == total && live && live->n > 0) {
		mak4_icon_read_tokens(dir, "exclude.txt", &covered);
		for (i = 0; i < live->n; i++) {
			if (!mak4_icon_set_has(&covered, live->v[i])) {
				mak4_icon_join(path, sizeof(path),
				               MAK4_ICON_STORE, live->v[i]);
				if (mak4_icon_exists(path)) {
					res = "partial";
					break;
				}
			}
		}
	}
	vfree(&covered);
	return res;
}

void
mak4_icon_render(id icon, const char *output, int size)
{
	id d = descriptor(size, 1.0), im = descriptor_image(icon, d, 1);
	CGImageRef cg = im ? MSG(CGImageRef, im, "CGImage") : NULL;
	CFURLRef u;
	CGImageDestinationRef dest;
	int ok;

	if (!cg)
		die("Cannot render icon");
	u = CFURLCreateFromFileSystemRepresentation(
		NULL, (const UInt8 *)output, (CFIndex)strlen(output), false);
	dest = u ? CGImageDestinationCreateWithURL(u, CFSTR("public.png"), 1,
	                                           NULL) :
	           NULL;
	if (u)
		CFRelease(u);
	if (!dest)
		die("PNG export failed");
	CGImageDestinationAddImage(dest, cg, NULL);
	ok = CGImageDestinationFinalize(dest);
	CFRelease(dest);
	MSG(void, d, "release");
	if (!ok)
		die("PNG export failed");
	printf("Rendered actual IconServices icon: %s\n", output);
}
