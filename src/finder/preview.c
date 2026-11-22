/* KDE 4 folder previews drawn live by Finder, for every plain folder.
 * Pure C99 runtime (no Objective-C metadata) so dyld can unload it cleanly. */
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreServices/CoreServices.h>
#include <ImageIO/ImageIO.h>
#include <QuickLook/QuickLook.h>
#include <crt_externs.h>
#include <ctype.h>
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../dock/port.h"
#include "../image.h"
#include "../objc.h"
#include "artwork.h"
#include "factory.h"
#include "image.h"
#include "watch.h"

enum {
	NBUCKETS = 6,
	MAX_WORKERS = 4,
	ENTRY_LIMIT = 4096,
	CACHE_LIMIT = 128u << 20,
	RESOLVED_CAP = 16,
	UTI_CAP = 128
};

static const int buckets[NBUCKETS] = { 32, 64, 128, 256, 512, 1024 };

struct pick {
	char *files[4];
	size_t count;
	size_t real;
};

struct thumb_item {
	char *key;
	int size;
	CGImageRef image;
};

struct thumbs {
	struct thumb_item *items;
	size_t count, cap;
};

struct resolved_item {
	uint64_t key;
	id image;
};

struct entry {
	char *path;
	id icon;
	id base;
	id bag;
	struct resolved_item resolved[RESOLVED_CAP];
	size_t nresolved;
	CGImageRef reps[NBUCKETS];
	unsigned done_mask;
	unsigned queued_mask;
	struct pick pick;
	int picked;
	char *sig;
	uint64_t gen;
	uint64_t used;
	size_t bytes;
	size_t resolved_bytes;
	struct entry *next;
};

struct job {
	char *path;
	int bucket_idx;
	uint64_t gen;
};

struct uti_entry {
	char ext[32];
	CFStringRef uti;
	uint64_t used;
	int occupied;
};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static struct entry **entry_buckets;
static size_t entry_nbuckets, entry_count;
static struct job *jobs;
static size_t njobs, cap_jobs;
static size_t cache_bytes;
static uint64_t use_clock, generation;
static int workers_running;
static unsigned worker_count, busy_workers;
static int enabled, reload_pending;
static unsigned long rendered_count;

static dispatch_group_t work;
static Class icon_class;
static id placeholder;
static pthread_mutex_t plain_lock = PTHREAD_MUTEX_INITIALIZER;
static struct resolved_item plain_resolved[RESOLVED_CAP];
static size_t nplain_resolved;
static const char path_key, base_key;

static pthread_mutex_t uti_lock = PTHREAD_MUTEX_INITIALIZER;
static struct uti_entry uti_cache[UTI_CAP];
static uint64_t uti_clock;

static struct mak4_folder_watch folder_watch;
static int installed;

static size_t
rep_bytes(CGImageRef r)
{
	return r ? CGImageGetBytesPerRow(r) * CGImageGetHeight(r) : 0;
}

static void
pick_free(struct pick *p)
{
	for (size_t i = 0; i < p->count; i++) {
		free(p->files[i]);
		p->files[i] = NULL;
	}
	p->count = 0;
	p->real = 0;
}

static int
pick_copy(struct pick *dst, const struct pick *src)
{
	memset(dst, 0, sizeof(*dst));
	dst->real = src->real;
	for (size_t i = 0; i < src->count; i++) {
		if (!(dst->files[i] = strdup(src->files[i]))) {
			pick_free(dst);
			return 0;
		}
		dst->count++;
	}
	return 1;
}

static void
thumbs_free(struct thumbs *t)
{
	for (size_t i = 0; i < t->count; i++) {
		free(t->items[i].key);
		if (t->items[i].image)
			CFRelease(t->items[i].image);
	}
	free(t->items);
	t->items = NULL;
	t->count = t->cap = 0;
}

static const char *
file_ext(const char *path)
{
	const char *slash = strrchr(path, '/');
	const char *base = slash ? slash + 1 : path;
	const char *dot = strrchr(base, '.');
	return (dot && dot != base) ? dot : "";
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static CFStringRef
uti_for_ext(const char *ext)
{
	CFStringRef result = NULL;

	if (!ext || strlen(ext) < 2 || strlen(ext) >= sizeof(uti_cache[0].ext))
		return NULL;
	pthread_mutex_lock(&uti_lock);
	for (int i = 0; i < UTI_CAP; i++) {
		if (uti_cache[i].occupied && strcmp(uti_cache[i].ext, ext) == 0) {
			uti_cache[i].used = ++uti_clock;
			result = uti_cache[i].uti ?
			    (CFStringRef)CFRetain(uti_cache[i].uti) : NULL;
			pthread_mutex_unlock(&uti_lock);
			return result;
		}
	}
	{
		CFStringRef tag = CFStringCreateWithCString(NULL, ext + 1,
		    kCFStringEncodingUTF8);
		CFStringRef uti = tag ? UTTypeCreatePreferredIdentifierForTag(
		    kUTTagClassFilenameExtension, tag, NULL) : NULL;
		int slot = 0;
		if (tag)
			CFRelease(tag);
		for (int i = 0; i < UTI_CAP; i++) {
			if (!uti_cache[i].occupied) {
				slot = i;
				break;
			}
			if (uti_cache[i].used < uti_cache[slot].used)
				slot = i;
		}
		if (uti_cache[slot].occupied && uti_cache[slot].uti)
			CFRelease(uti_cache[slot].uti);
		snprintf(uti_cache[slot].ext, sizeof(uti_cache[slot].ext),
		    "%s", ext);
		uti_cache[slot].uti = uti;
		uti_cache[slot].used = ++uti_clock;
		uti_cache[slot].occupied = 1;
		result = uti ? (CFStringRef)CFRetain(uti) : NULL;
	}
	pthread_mutex_unlock(&uti_lock);
	return result;
}

static int
ext_in_video_list(const char *ext)
{
	static const char *const videos[] = {
		".mkv", ".webm", ".avi", ".flv", ".wmv", ".ogv",
		".mpg", ".mpeg", ".ts", ".m2ts", ".3gp", ".vob"
	};
	char low[16];
	size_t len = strlen(ext);

	if (len >= sizeof(low))
		return 0;
	for (size_t i = 0; i <= len; i++)
		low[i] = (char)tolower((unsigned char)ext[i]);
	for (size_t i = 0; i < sizeof(videos) / sizeof(*videos); i++)
		if (strcmp(low, videos[i]) == 0)
			return 1;
	return 0;
}

static int
is_previewable(const char *file)
{
	static CFStringRef types[9];
	static int inited;
	const char *ext = file_ext(file);
	CFStringRef uti = uti_for_ext(ext);
	int ok = 0;

	if (!uti)
		return 0;
	if (!inited) {
		types[0] = CFSTR("public.image");
		types[1] = CFSTR("public.audiovisual-content");
		types[2] = CFSTR("public.audio");
		types[3] = CFSTR("com.adobe.pdf");
		types[4] = CFSTR("com.adobe.postscript");
		types[5] = CFSTR("com.adobe.encapsulated-postscript");
		types[6] = CFSTR("public.font");
		types[7] = CFSTR("org.idpf.epub-container");
		types[8] = CFSTR("org.oasis-open.opendocument");
		inited = 1;
	}
	for (size_t i = 0; i < 9; i++) {
		if (UTTypeConformsTo(uti, types[i])) {
			ok = 1;
			break;
		}
	}
	if (ok && (UTTypeConformsTo(uti, CFSTR("public.text")) ||
	    CFStringHasPrefix(uti, CFSTR("dyn."))))
		ok = 0;
	CFRelease(uti);
	return ok || ext_in_video_list(ext);
}

static int
conforms_to(const char *file, CFStringRef type)
{
	CFStringRef uti = uti_for_ext(file_ext(file));
	int ok = uti && UTTypeConformsTo(uti, type);

	if (uti)
		CFRelease(uti);
	return ok;
}

static int
is_video(const char *file)
{
	return conforms_to(file, CFSTR("public.movie")) ||
	    ext_in_video_list(file_ext(file));
}

static CGImageRef
quick_look(const char *file, int max_pixels)
{
	CFURLRef u = CFURLCreateFromFileSystemRepresentation(NULL,
	    (const UInt8 *)file, (CFIndex)strlen(file), false);
	const void *keys[] = { kQLThumbnailOptionIconModeKey };
	const void *values[] = { kCFBooleanFalse };
	CFDictionaryRef opts;
	CGImageRef img;

	if (!u)
		return NULL;
	opts = CFDictionaryCreate(NULL, keys, values, 1,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	img = opts ? QLThumbnailImageCreate(NULL, u,
	    CGSizeMake(max_pixels, max_pixels), opts) : NULL;
	if (opts)
		CFRelease(opts);
	CFRelease(u);
	return img;
}
#pragma clang diagnostic pop

static unsigned char *
capture_cmd(char *const argv[], size_t *out_len)
{
	int out[2];
	posix_spawn_file_actions_t actions;
	posix_spawnattr_t attrs;
	pid_t pid;
	unsigned char *data = NULL;
	size_t len = 0, cap = 0;
	int rc, status = 0, failed = 0;

	*out_len = 0;
	if (pipe(out) != 0)
		return NULL;
	posix_spawn_file_actions_init(&actions);
	posix_spawn_file_actions_adddup2(&actions, out[1], 1);
	posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
	posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
	if (out[0] > STDERR_FILENO)
		posix_spawn_file_actions_addclose(&actions, out[0]);
	if (out[1] > STDERR_FILENO)
		posix_spawn_file_actions_addclose(&actions, out[1]);
	posix_spawnattr_init(&attrs);
	posix_spawnattr_setflags(&attrs, POSIX_SPAWN_CLOEXEC_DEFAULT);
	rc = posix_spawn(&pid, argv[0], &actions, &attrs, argv,
	    *_NSGetEnviron());
	posix_spawnattr_destroy(&attrs);
	posix_spawn_file_actions_destroy(&actions);
	close(out[1]);
	if (rc != 0) {
		close(out[0]);
		return NULL;
	}
	for (;;) {
		unsigned char buf[65536];
		ssize_t n = read(out[0], buf, sizeof(buf));
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0) {
			failed = n < 0;
			break;
		}
		if ((size_t)n > (64u << 20) - len) {
			failed = 1;
			break;
		}
		if (len + (size_t)n > cap) {
			size_t next = cap ? cap * 2 : 65536;
			while (next < len + (size_t)n)
				next *= 2;
			unsigned char *grown = realloc(data, next);
			if (!grown) {
				failed = 1;
				break;
			}
			data = grown;
			cap = next;
		}
		memcpy(data + len, buf, (size_t)n);
		len += (size_t)n;
	}
	close(out[0]);
	if (failed)
		kill(pid, SIGKILL);
	while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
	if (failed || !WIFEXITED(status) || WEXITSTATUS(status)) {
		free(data);
		return NULL;
	}
	*out_len = len;
	return data;
}

static char thumbnail_tool_path[PATH_MAX];
static pthread_once_t thumbnail_tool_once = PTHREAD_ONCE_INIT;

static void
init_thumbnail_tool(void)
{
	static const char *const prefixes[] = { "/opt/homebrew", "/usr/local" };
	Dl_info info;

	if (dladdr((void *)&init_thumbnail_tool, &info) && info.dli_fname) {
		const char *slash = strrchr(info.dli_fname, '/');
		if (slash) {
			snprintf(thumbnail_tool_path, sizeof(thumbnail_tool_path),
			    "%.*s/mak4-thumbnail", (int)(slash - info.dli_fname),
			    info.dli_fname);
			if (access(thumbnail_tool_path, X_OK) == 0)
				return;
		}
	}
	for (size_t i = 0; i < 2; i++) {
		snprintf(thumbnail_tool_path, sizeof(thumbnail_tool_path),
		    "%s/libexec/mak4/build/mak4-thumbnail", prefixes[i]);
		if (access(thumbnail_tool_path, X_OK) == 0)
			return;
	}
	thumbnail_tool_path[0] = '\0';
}

static const char *
thumbnail_tool(void)
{
	pthread_once(&thumbnail_tool_once, init_thumbnail_tool);
	return thumbnail_tool_path[0] ? thumbnail_tool_path : NULL;
}

static CGImageRef
media_thumbnail(const char *file, int max_pixels, int cover)
{
	const char *tool = thumbnail_tool();
	char max_buf[32], head[65];
	char *argv[5];
	int argc = 0, header = 0;
	unsigned w = 0, h = 0;
	size_t rlen = 0, hlen;
	unsigned char *reply;
	CFDataRef data;
	CGDataProviderRef prov;
	CGColorSpaceRef cs;
	CGImageRef img;

	if (!tool || !*tool)
		return NULL;
	snprintf(max_buf, sizeof(max_buf), "%d", max_pixels);
	argv[argc++] = (char *)tool;
	if (cover)
		argv[argc++] = "-c";
	argv[argc++] = (char *)file;
	argv[argc++] = max_buf;
	argv[argc] = NULL;
	if (!(reply = capture_cmd(argv, &rlen)))
		return NULL;
	hlen = rlen < 64 ? rlen : 64;
	memcpy(head, reply, hlen);
	head[hlen] = '\0';
	if (sscanf(head, "mak4-thumbnail %u %u\n%n", &w, &h, &header) != 2 ||
	    !header || !w || !h || w > 16384 || h > 16384 ||
	    rlen != (size_t)header + (size_t)w * h * 4) {
		free(reply);
		return NULL;
	}
	data = CFDataCreate(NULL, reply + header, (CFIndex)((size_t)w * h * 4));
	free(reply);
	prov = data ? CGDataProviderCreateWithCFData(data) : NULL;
	if (data)
		CFRelease(data);
	cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	img = (prov && cs) ? CGImageCreate(w, h, 8, 32, (size_t)w * 4, cs,
	    (CGBitmapInfo)(kCGImageAlphaPremultipliedFirst |
	    kCGBitmapByteOrder32Little), prov, NULL, false,
	    kCGRenderingIntentDefault) : NULL;
	if (cs) CGColorSpaceRelease(cs);
	if (prov) CGDataProviderRelease(prov);
	return img;
}

static CGImageRef
type_icon(const char *file, int pixels)
{
	void *pool = objc_autoreleasePoolPush();
	CGImageRef cg = NULL;
	id u = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id, STR(file));
	id icon = u ? MSG1(id, MSG(id, CLS("ISIcon"), "alloc"),
	    "initWithURL:", id, u) : nil;

	if (icon) {
		double scale = pixels >= 32 ? 2.0 : 1.0;
		id d = MSG2(id, MSG(id, CLS("ISImageDescriptor"), "alloc"),
		    "initWithSize:scale:", CGSize,
		    CGSizeMake(pixels / scale, pixels / scale), double, scale);
		id im = d ? MSG1(id, icon, "imageForDescriptor:", id, d) : nil;
		if (!im || MSG(BOOL, im, "placeholder"))
			im = MSG1(id, icon, "generateImageWithDescriptor:",
			    id, d);
		if (im && (cg = MSG(CGImageRef, im, "CGImage")))
			CGImageRetain(cg);
		if (d) MSG(void, d, "release");
		MSG(void, icon, "release");
	}
	objc_autoreleasePoolPop(pool);
	return cg;
}

static int
pool_size(int pixels)
{
	if (pixels <= 128) return 128;
	if (pixels <= 256) return 256;
	if (pixels <= 512) return 512;
	return 1024;
}

static void
mkdirs_for_file(const char *path)
{
	char tmp[PATH_MAX], *p;

	if (snprintf(tmp, sizeof(tmp), "%s", path) >= (int)sizeof(tmp))
		return;
	for (p = tmp + 1; *p; p++) {
		if (*p == '/') {
			*p = '\0';
			mkdir(tmp, 0755);
			*p = '/';
		}
	}
}

static void
cache_file_path(const char *file, int size, char *out, size_t cap)
{
	const char *home = getenv("HOME");
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];
	char hex[33];

	CC_SHA256(file, (CC_LONG)strlen(file), digest);
	for (int i = 0; i < 16; i++)
		snprintf(hex + 2 * i, 3, "%02x", digest[i]);
	snprintf(out, cap, "%s/Library/Caches/mak4/thumbnails/v2/%d/%s.png",
	    home ? home : "/tmp", size, hex);
}

static void
store_thumb(const char *cached, CGImageRef image, const struct stat *src)
{
	char tmp[PATH_MAX];

	mkdirs_for_file(cached);
	if (snprintf(tmp, sizeof(tmp), "%s.%d.%lx", cached, (int)getpid(),
	    (unsigned long)(uintptr_t)pthread_self()) >= (int)sizeof(tmp))
		return;
	if (image) {
		CFURLRef u = CFURLCreateFromFileSystemRepresentation(NULL,
		    (const UInt8 *)tmp, (CFIndex)strlen(tmp), false);
		CGImageDestinationRef dst = u ? CGImageDestinationCreateWithURL(
		    u, CFSTR("public.png"), 1, NULL) : NULL;
		int ok = 0;
		if (u) CFRelease(u);
		if (!dst)
			return;
		CGImageDestinationAddImage(dst, image, NULL);
		ok = CGImageDestinationFinalize(dst);
		CFRelease(dst);
		if (!ok) {
			unlink(tmp);
			return;
		}
	} else {
		int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
		if (fd < 0)
			return;
		close(fd);
	}
	{
		struct timespec times[2] = { src->st_mtimespec, src->st_mtimespec };
		utimensat(AT_FDCWD, tmp, times, 0);
	}
	if (rename(tmp, cached) != 0)
		unlink(tmp);
}

static CGImageRef
thumbnail(const char *file, int size)
{
	struct stat src, hit;
	char cached[PATH_MAX];
	CGImageRef image = NULL;

	if (stat(file, &src) != 0)
		return NULL;
	cache_file_path(file, size, cached, sizeof(cached));
	if (stat(cached, &hit) == 0 &&
	    hit.st_mtimespec.tv_sec == src.st_mtimespec.tv_sec &&
	    hit.st_mtimespec.tv_nsec == src.st_mtimespec.tv_nsec) {
		if (hit.st_size == 0)
			return NULL;
		if ((image = mak4_image_load(cached)))
			return image;
	}
	if (conforms_to(file, CFSTR("public.audio")) &&
	    !conforms_to(file, CFSTR("public.movie"))) {
		image = media_thumbnail(file, size, 1);
	} else {
		if (conforms_to(file, CFSTR("public.image"))) {
			CFURLRef u = CFURLCreateFromFileSystemRepresentation(
			    NULL, (const UInt8 *)file, (CFIndex)strlen(file),
			    false);
			CGImageSourceRef source = u ?
			    CGImageSourceCreateWithURL(u, NULL) : NULL;
			if (u) CFRelease(u);
			if (source) {
				CFNumberRef limit = CFNumberCreate(NULL,
				    kCFNumberIntType, &size);
				const void *keys[] = {
					kCGImageSourceCreateThumbnailFromImageAlways,
					kCGImageSourceThumbnailMaxPixelSize,
					kCGImageSourceCreateThumbnailWithTransform
				};
				const void *values[] = {
					kCFBooleanTrue, limit, kCFBooleanTrue
				};
				CFDictionaryRef opts = limit ?
				    CFDictionaryCreate(NULL, keys, values, 3,
				    &kCFTypeDictionaryKeyCallBacks,
				    &kCFTypeDictionaryValueCallBacks) : NULL;
				if (opts) {
					image = CGImageSourceCreateThumbnailAtIndex(
					    source, 0, opts);
					CFRelease(opts);
				}
				if (limit) CFRelease(limit);
				CFRelease(source);
			}
		}
		if (!image)
			image = quick_look(file, size);
		if (!image && is_video(file))
			image = media_thumbnail(file, size, 0);
	}
	store_thumb(cached, image, &src);
	return image;
}

static int
image_opaque(CGImageRef image)
{
	CGImageAlphaInfo alpha = CGImageGetAlphaInfo(image);
	size_t w = 0, h = 0;
	unsigned char *px;
	int ok;

	if (alpha == kCGImageAlphaNone ||
	    alpha == kCGImageAlphaNoneSkipFirst ||
	    alpha == kCGImageAlphaNoneSkipLast)
		return 1;
	px = mak4_image_pixels_limit(image, &w, &h, 8192);
	if (!px || !w || !h) {
		free(px);
		return 0;
	}
	ok = px[3] == 255 && px[(w - 1) * 4 + 3] == 255 &&
	    px[((h - 1) * w) * 4 + 3] == 255 &&
	    px[((h - 1) * w + w - 1) * 4 + 3] == 255;
	free(px);
	return ok;
}

static int
seeded_tilt(const char *seed)
{
	uint64_t state = 1469598103934665603ULL;

	for (const unsigned char *c = (const unsigned char *)seed; *c; c++)
		state = (state ^ *c) * 1099511628211ULL;
	state = state * 6364136223846793005ULL + 1442695040888963407ULL;
	return -8 + (int)((state >> 33) % 17ULL);
}

static void
draw_picture_frame(CGContextRef ctx, CGPoint centre, CGImageRef image,
    int border, CGSize target, int angle)
{
	double w = (double)CGImageGetWidth(image);
	double h = (double)CGImageGetHeight(image);
	double scaling = fmin(1.0, fmin(target.width / w, target.height / h));
	double frame = border / scaling;
	double fw = w + 2.0 * frame, fh = h + 2.0 * frame;
	int radius = border > 1 ? border : 1;
	CGColorRef black = CGColorCreateSRGB(0, 0, 0, 0.5);

	CGContextSaveGState(ctx);
	CGContextTranslateCTM(ctx, centre.x, centre.y);
	CGContextRotateCTM(ctx, angle * M_PI / 180.0);
	CGContextScaleCTM(ctx, scaling, scaling);
	CGContextTranslateCTM(ctx, -fw / 2.0, -fh / 2.0);
	CGContextSetShadowWithColor(ctx,
	    CGSizeMake(radius / 2.0, radius / 2.0), radius, black);
	CGColorRelease(black);
	CGContextBeginTransparencyLayer(ctx, NULL);
	if (image_opaque(image)) {
		CGColorRef white = CGColorCreateSRGB(1, 1, 1, 1);
		CGPathRef path = CGPathCreateWithRoundedRect(
		    CGRectMake(0, 0, fw, fh), frame / 2.0, frame / 2.0, NULL);
		CGContextSetFillColorWithColor(ctx, white);
		CGColorRelease(white);
		CGContextAddPath(ctx, path);
		CGContextFillPath(ctx);
		CGPathRelease(path);
	}
	CGContextSaveGState(ctx);
	CGContextTranslateCTM(ctx, frame, frame + h);
	CGContextScaleCTM(ctx, 1, -1);
	CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), image);
	CGContextRestoreGState(ctx);
	CGContextEndTransparencyLayer(ctx);
	CGContextRestoreGState(ctx);
}

static struct pick
choose_files(const char *dir, int depth)
{
	struct pick p;
	char *others[4] = {0}, *subdirs[64] = {0};
	size_t nothers = 0, nsubdirs = 0;
	DIR *d;
	struct dirent *e;
	int iterations = 0;

	memset(&p, 0, sizeof(p));
	if (!(d = opendir(dir)))
		return p;
	while ((e = readdir(d))) {
		char full[PATH_MAX];
		struct stat st;
		if (!e->d_name[0] || e->d_name[0] == '.' ||
		    strcmp(e->d_name, "Icon\r") == 0)
			continue;
		if (snprintf(full, sizeof(full), "%s/%s", dir, e->d_name) >=
		    (int)sizeof(full))
			continue;
		if (e->d_type == DT_DIR) {
			if (nsubdirs < 64 && strcmp(e->d_name, "VIDEO_TS") == 0)
				subdirs[nsubdirs++] = strdup(full);
			continue;
		}
		if (e->d_type == DT_LNK || stat(full, &st) != 0 ||
		    !S_ISREG(st.st_mode))
			continue;
		if (++iterations > 500)
			break;
		if (st.st_size == 0)
			continue;
		{
			CGImageRef t = is_previewable(full) ?
			    thumbnail(full, 128) : NULL;
			if (!t) {
				if (nothers < 4)
					others[nothers++] = strdup(full);
				continue;
			}
			CGImageRelease(t);
		}
		if ((p.files[p.count] = strdup(full)))
			p.count++;
		if (p.count == 4)
			break;
	}
	closedir(d);
	if (p.count == 0 && depth < 2) {
		for (size_t i = 0; i < nsubdirs; i++) {
			struct pick inner = choose_files(subdirs[i], depth + 1);
			if (inner.real) {
				for (size_t j = 0; j < nothers; j++)
					free(others[j]);
				for (size_t j = 0; j < nsubdirs; j++)
					free(subdirs[j]);
				return inner;
			}
			pick_free(&inner);
		}
	}
	for (size_t i = 0; i < nsubdirs; i++)
		free(subdirs[i]);
	p.real = p.count;
	for (size_t i = 0; i < nothers && p.count < 4; i++) {
		p.files[p.count++] = others[i];
		others[i] = NULL;
	}
	for (size_t i = 0; i < nothers; i++)
		free(others[i]);
	return p;
}

static CGImageRef
thumbs_get(struct thumbs *t, const char *key, int size)
{
	for (size_t i = 0; i < t->count; i++)
		if (t->items[i].size == size && strcmp(t->items[i].key, key) == 0)
			return t->items[i].image;
	return NULL;
}

static void
thumbs_put(struct thumbs *t, const char *key, int size, CGImageRef img)
{
	if (t->count == t->cap) {
		size_t next = t->cap ? t->cap * 2 : 8;
		struct thumb_item *grown = realloc(t->items,
		    next * sizeof(*grown));
		if (!grown) {
			if (img) CFRelease(img);
			return;
		}
		t->items = grown;
		t->cap = next;
	}
	t->items[t->count].key = strdup(key);
	if (!t->items[t->count].key) {
		if (img) CFRelease(img);
		return;
	}
	t->items[t->count].size = size;
	t->items[t->count].image = img;
	t->count++;
}

static CGImageRef
render_preview(const struct pick *pick, CGImageRef folder, int size,
    struct thumbs *thumbs)
{
	const int tiles = 2, spacing = 1;
	int width = size, height = size;
	int top = height * 30 / 100, bottom = height / 6;
	int left = width / 13, right = left;
	int border = (int)lround(width / 85.0);
	int seg_w = (width - left - right + spacing) / tiles - spacing;
	int seg_h = (height - top - bottom + spacing) / tiles - spacing;
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef ctx = CGBitmapContextCreate(NULL, (size_t)width,
	    (size_t)height, 8, 0, cs,
	    (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
	CGImageRef image = NULL;
	int drew = 0;

	CGColorSpaceRelease(cs);
	if (!ctx)
		return NULL;
	CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
	CGContextDrawImage(ctx, CGRectMake(0, 0, width, height), folder);
	if (seg_w >= 5 && seg_h >= 5 && pick->count > 0) {
		int one = pick->count == 1;
		int tile_w = one ? width - left - right : seg_w;
		int tile_h = one ? height - top - bottom : seg_h;
		int x = left, y = top;
		int thumb_sz = pool_size(tile_w > tile_h ? tile_w : tile_h);

		CGContextTranslateCTM(ctx, 0, height);
		CGContextScaleCTM(ctx, 1, -1);
		for (size_t i = 0; i < pick->count; i++) {
			const char *file = pick->files[i];
			int is_icon = i >= pick->real;
			char tkey[PATH_MAX + 8];
			CGImageRef t, sized;
			double k;

			snprintf(tkey, sizeof(tkey), "%s%s",
			    is_icon ? "icon:" : "", file);
			t = thumbs_get(thumbs, tkey, thumb_sz);
			if (!t) {
				t = is_icon ? type_icon(file, thumb_sz) :
				    thumbnail(file, thumb_sz);
				if (t)
					thumbs_put(thumbs, tkey, thumb_sz, t);
			}
			if (!t)
				continue;
			k = fmin(1.0, fmin((double)tile_w / CGImageGetWidth(t),
			    (double)tile_h / CGImageGetHeight(t)));
			sized = t;
			if (k < 1.0) {
				int tw = (int)fmax(1.0, CGImageGetWidth(t) * k);
				int th = (int)fmax(1.0, CGImageGetHeight(t) * k);
				CGColorSpaceRef scs = CGColorSpaceCreateWithName(
				    kCGColorSpaceSRGB);
				CGContextRef sctx = CGBitmapContextCreate(NULL,
				    (size_t)tw, (size_t)th, 8, 0, scs,
				    (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
				CGColorSpaceRelease(scs);
				if (sctx) {
					CGContextSetInterpolationQuality(sctx,
					    kCGInterpolationHigh);
					CGContextDrawImage(sctx,
					    CGRectMake(0, 0, tw, th), t);
					sized = CGBitmapContextCreateImage(sctx);
					CGContextRelease(sctx);
				}
			}
			draw_picture_frame(ctx,
			    CGPointMake(x + tile_w / 2.0, y + tile_h / 2.0),
			    sized, border, CGSizeMake(tile_w, tile_h),
			    seeded_tilt(file));
			if (sized != t)
				CGImageRelease(sized);
			drew = 1;
			x += seg_w + spacing;
			if (x > width - right - seg_w) {
				x = left;
				y += seg_h + spacing;
			}
		}
	}
	if (drew)
		image = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	return image;
}

static uint64_t
fnv1a(const char *s)
{
	uint64_t h = 1469598103934665603ULL;

	for (const unsigned char *p = (const unsigned char *)s; *p; p++)
		h = (h ^ *p) * 1099511628211ULL;
	return h;
}

static struct entry *
entry_find(const char *path)
{
	uint64_t h;
	struct entry *e;

	if (!entry_nbuckets || !path)
		return NULL;
	h = fnv1a(path) & (entry_nbuckets - 1);
	for (e = entry_buckets[h]; e; e = e->next)
		if (strcmp(e->path, path) == 0)
			return e;
	return NULL;
}

static struct entry *
entry_get_or_add(const char *path)
{
	struct entry *e = entry_find(path);
	uint64_t h;

	if (e)
		return e;
	if (!entry_nbuckets || entry_count * 2 >= entry_nbuckets) {
		size_t next_n = entry_nbuckets ? entry_nbuckets * 2 : 256;
		struct entry **nb = calloc(next_n, sizeof(*nb));
		if (nb) {
			for (size_t i = 0; i < entry_nbuckets; i++) {
				struct entry *cur = entry_buckets[i];
				while (cur) {
					struct entry *nxt = cur->next;
					size_t idx = (size_t)(fnv1a(cur->path) &
					    (next_n - 1));
					cur->next = nb[idx];
					nb[idx] = cur;
					cur = nxt;
				}
			}
			free(entry_buckets);
			entry_buckets = nb;
			entry_nbuckets = next_n;
		}
	}
	if (!entry_nbuckets || !(e = calloc(1, sizeof(*e))))
		return NULL;
	if (!(e->path = strdup(path))) {
		free(e);
		return NULL;
	}
	h = fnv1a(path) & (entry_nbuckets - 1);
	e->next = entry_buckets[h];
	entry_buckets[h] = e;
	entry_count++;
	return e;
}

static void
entry_unlink(struct entry *target)
{
	size_t idx = (size_t)(fnv1a(target->path) & (entry_nbuckets - 1));
	struct entry **link = &entry_buckets[idx];

	while (*link && *link != target)
		link = &(*link)->next;
	if (*link == target) {
		*link = target->next;
		entry_count--;
	}
}

static void
clear_resolved(struct resolved_item *items, size_t *count)
{
	for (size_t i = 0; i < *count; i++)
		MSG(void, items[i].image, "release");
	*count = 0;
}

static void
forget_entry(struct entry *e)
{
	for (int i = 0; i < NBUCKETS; i++) {
		if (e->reps[i]) {
			CGImageRelease(e->reps[i]);
			e->reps[i] = NULL;
		}
	}
	cache_bytes -= e->resolved_bytes;
	e->resolved_bytes = 0;
	e->done_mask = 0;
	cache_bytes -= e->bytes;
	e->bytes = 0;
	if (e->bag) {
		MSG(void, e->bag, "release");
		e->bag = nil;
	}
	clear_resolved(e->resolved, &e->nresolved);
}

static void
rebuild_bag(struct entry *e)
{
	id images = MSG(id, CLS("NSMutableArray"), "array");
	id old;

	for (int i = 0; i < NBUCKETS; i++) {
		if (!e->reps[i])
			continue;
		id im = MSG2(id, MSG(id, CLS("IFImage"), "alloc"),
		    "initWithCGImage:scale:", CGImageRef, e->reps[i],
		    double, 2.0);
		if (im) {
			MSG1(void, images, "addObject:", id, im);
			MSG(void, im, "release");
		}
	}
	cache_bytes -= e->resolved_bytes;
	e->resolved_bytes = 0;
	clear_resolved(e->resolved, &e->nresolved);
	old = e->bag;
	e->bag = MSG(unsigned long, images, "count") ?
	    MSG1(id, MSG(id, CLS("ISIcon"), "alloc"), "initWithImages:",
	    id, images) : nil;
	if (old)
		MSG(void, old, "release");
}

static void
evict_cache(const char *keep)
{
	while (cache_bytes > CACHE_LIMIT) {
		struct entry *oldest = NULL;
		for (size_t i = 0; i < entry_nbuckets; i++) {
			for (struct entry *e = entry_buckets[i]; e; e = e->next) {
				if ((e->bytes || e->resolved_bytes) &&
				    (!keep || strcmp(e->path, keep) != 0) &&
				    (!oldest || e->used < oldest->used))
					oldest = e;
			}
		}
		if (!oldest)
			return;
		forget_entry(oldest);
		oldest->picked = 0;
	}
}

static void
drop_jobs_for(const char *path)
{
	size_t w = 0;

	for (size_t i = 0; i < njobs; i++) {
		if (strcmp(jobs[i].path, path) == 0)
			free(jobs[i].path);
		else
			jobs[w++] = jobs[i];
	}
	njobs = w;
}

static void
trim_entries(const char *keep)
{
	while (entry_count > ENTRY_LIMIT) {
		struct entry *oldest = NULL;
		for (size_t i = 0; i < entry_nbuckets; i++) {
			for (struct entry *e = entry_buckets[i]; e; e = e->next) {
				if ((!keep || strcmp(e->path, keep) != 0) &&
				    (!oldest || e->used < oldest->used))
					oldest = e;
			}
		}
		if (!oldest)
			return;
		entry_unlink(oldest);
		drop_jobs_for(oldest->path);
		forget_entry(oldest);
		pick_free(&oldest->pick);
		free(oldest->sig);
		free(oldest->path);
		MSG(void, oldest->icon, "release");
		MSG(void, oldest->base, "release");
		free(oldest);
	}
}

static char *
build_signature(const char *dir, const struct pick *pick)
{
	uint64_t names = 0;
	DIR *d = opendir(dir);
	char buf[512];
	size_t pos = 0;

	if (d) {
		struct dirent *e;
		int n = 0;
		while ((e = readdir(d))) {
			if (++n > 500)
				break;
			if (e->d_name[0] != '.')
				names = names ^ fnv1a(e->d_name);
		}
		closedir(d);
	}
	pos = (size_t)snprintf(buf, sizeof(buf), "%llx",
	    (unsigned long long)names);
	for (size_t i = 0; i < pick->count && pos + 1 < sizeof(buf); i++) {
		struct stat st;
		memset(&st, 0, sizeof(st));
		stat(pick->files[i], &st);
		pos += (size_t)snprintf(buf + pos, sizeof(buf) - pos,
		    " %lld.%ld.%ld", (long long)st.st_size,
		    (long)st.st_mtimespec.tv_sec,
		    (long)st.st_mtimespec.tv_nsec);
	}
	return strdup(buf);
}

static void
collect_views(id view, id **out, size_t *n, size_t *cap)
{
	id r = MSG(id, view, "nextResponder");
	id subviews;
	unsigned long cnt;

	if (r && MSG1(BOOL, r, "respondsToSelector:", SEL,
	    sel_registerName("reloadIconsInView"))) {
		for (size_t i = 0; i < *n; i++)
			if ((*out)[i] == r)
				return;
		if (*n == *cap) {
			size_t next = *cap ? *cap * 2 : 16;
			id *grown = realloc(*out, next * sizeof(*grown));
			if (!grown)
				return;
			*out = grown;
			*cap = next;
		}
		(*out)[(*n)++] = r;
		return;
	}
	subviews = MSG(id, view, "subviews");
	cnt = mak4_count(subviews);
	for (unsigned long i = 0; i < cnt; i++)
		collect_views(mak4_at(subviews, i), out, n, cap);
}

static void
reload_views(void)
{
	void *pool = objc_autoreleasePoolPush();
	id *controllers = NULL;
	size_t n = 0, cap = 0;
	id windows = MSG(id, MSG(id, CLS("NSApplication"), "sharedApplication"),
	    "windows");
	unsigned long wcount = mak4_count(windows);

	__atomic_store_n(&reload_pending, 0, __ATOMIC_RELAXED);
	for (unsigned long i = 0; i < wcount; i++) {
		id content = MSG(id, mak4_at(windows, i), "contentView");
		if (content)
			collect_views(content, &controllers, &n, &cap);
	}
	for (size_t i = 0; i < n; i++)
		MSG(void, controllers[i], "reloadIconsInView");
	free(controllers);
	objc_autoreleasePoolPop(pool);
}

static void
reload_later(void *ctx)
{
	(void)ctx;
	reload_views();
	dispatch_group_leave(work);
}

static void
schedule_reload(void)
{
	if (!__atomic_exchange_n(&reload_pending, 1, __ATOMIC_ACQ_REL)) {
		dispatch_group_enter(work);
		dispatch_after_f(
		    dispatch_time(DISPATCH_TIME_NOW, 150 * NSEC_PER_MSEC),
		    dispatch_get_main_queue(), NULL, reload_later);
	}
}

static CGImageRef
base_image(id base, int size)
{
	CGImageRef img = mak4_folder_artwork_image((unsigned)size);
	id d, im;
	CGImageRef cg;

	if (img)
		return img;
	d = MSG2(id, MSG(id, CLS("ISImageDescriptor"), "alloc"),
	    "initWithSize:scale:", CGSize,
	    CGSizeMake(size / 2.0, size / 2.0), double, 2.0);
	im = d ? MSG1(id, base, "imageForDescriptor:", id, d) : nil;
	if (!im || MSG(BOOL, im, "placeholder"))
		im = MSG1(id, base, "generateImageWithDescriptor:", id, d);
	if (d) MSG(void, d, "release");
	cg = im ? MSG(CGImageRef, im, "CGImage") : NULL;
	return cg ? CGImageRetain(cg) : NULL;
}

static void
render_job_work(void *raw)
{
	struct job *j = raw;
	int bidx = j->bucket_idx, size = buckets[bidx];
	unsigned bbit = 1u << bidx;
	id base = nil;
	struct pick pick;
	int picked = 0, changed = 0;
	uint64_t gen = j->gen;
	char *sig = NULL;
	CGImageRef image = NULL;

	memset(&pick, 0, sizeof(pick));
	pthread_mutex_lock(&lock);
	{
		struct entry *e = entry_find(j->path);
		if (!e || e->gen != gen) {
			pthread_mutex_unlock(&lock);
			return;
		}
		if (e->done_mask & bbit) {
			e->queued_mask &= ~bbit;
			pthread_mutex_unlock(&lock);
			return;
		}
		base = MSG(id, e->base, "retain");
		picked = e->picked;
		if (picked && !pick_copy(&pick, &e->pick)) {
			e->queued_mask &= ~bbit;
			pthread_mutex_unlock(&lock);
			MSG(void, base, "release");
			return;
		}
	}
	pthread_mutex_unlock(&lock);

	if (!picked) {
		pick = choose_files(j->path, 0);
		sig = build_signature(j->path, &pick);
	}
	if (pick.count > 0) {
		CGImageRef folder = base_image(base, size);
		if (folder) {
			struct thumbs thumbs = { NULL, 0, 0 };
			image = render_preview(&pick, folder, size, &thumbs);
			thumbs_free(&thumbs);
			CGImageRelease(folder);
		}
	}
	MSG(void, base, "release");

	pthread_mutex_lock(&lock);
	{
		struct entry *e = entry_find(j->path);
		if (!e || e->gen != gen) {
			if (image) CGImageRelease(image);
			pthread_mutex_unlock(&lock);
			pick_free(&pick);
			free(sig);
			return;
		}
		if (!picked) {
			if (!e->picked || !e->sig || !sig ||
			    strcmp(e->sig, sig) != 0) {
				for (int i = 0; i < NBUCKETS; i++) {
					if (e->reps[i])
						changed = 1;
					e->done_mask &= ~(1u << i);
				}
			}
			pick_free(&e->pick);
			e->pick = pick;
			memset(&pick, 0, sizeof(pick));
			free(e->sig);
			e->sig = sig;
			sig = NULL;
			e->picked = 1;
			if (e->pick.count == 0 && (changed || e->bag)) {
				forget_entry(e);
				changed = 1;
			}
		}
		if (e->reps[bidx]) {
			size_t oldb = rep_bytes(e->reps[bidx]);
			cache_bytes -= oldb;
			e->bytes -= oldb;
			CGImageRelease(e->reps[bidx]);
		}
		e->reps[bidx] = image;
		{
			size_t newb = rep_bytes(image);
			cache_bytes += newb;
			e->bytes += newb;
		}
		e->done_mask |= bbit;
		e->queued_mask &= ~bbit;
		if (image || changed) {
			rebuild_bag(e);
			changed = 1;
		}
		evict_cache(j->path);
	}
	pthread_mutex_unlock(&lock);

	pick_free(&pick);
	free(sig);
	__atomic_add_fetch(&rendered_count, 1, __ATOMIC_RELAXED);
	if (changed)
		schedule_reload();
}

static void
worker(void *ctx)
{
	(void)ctx;
	for (;;) {
		struct job job;
		void *pool;

		pthread_mutex_lock(&lock);
		while (workers_running && njobs == 0)
			pthread_cond_wait(&wake, &lock);
		if (!workers_running) {
			worker_count--;
			pthread_mutex_unlock(&lock);
			return;
		}
		job = jobs[--njobs];
		busy_workers++;
		pthread_mutex_unlock(&lock);

		pool = objc_autoreleasePoolPush();
		if (mak4_try(render_job_work, &job) != 0) {
			pthread_mutex_lock(&lock);
			struct entry *e = entry_find(job.path);
			if (e && e->gen == job.gen)
				e->queued_mask &= ~(1u << job.bucket_idx);
			pthread_mutex_unlock(&lock);
		}
		free(job.path);
		pthread_mutex_lock(&lock);
		busy_workers--;
		pthread_mutex_unlock(&lock);
		objc_autoreleasePoolPop(pool);
	}
}

static void
add_workers_locked(void)
{
	size_t want = busy_workers + njobs;

	if (want > MAX_WORKERS)
		want = MAX_WORKERS;
	while (worker_count < want) {
		worker_count++;
		dispatch_group_async_f(work,
		    dispatch_get_global_queue(QOS_CLASS_UTILITY, 0),
		    NULL, worker);
	}
}

static void
start_workers(void)
{
	pthread_mutex_lock(&lock);
	workers_running = 1;
	add_workers_locked();
	pthread_mutex_unlock(&lock);
}

static void
stop_workers(void)
{
	pthread_mutex_lock(&lock);
	workers_running = 0;
	pthread_cond_broadcast(&wake);
	pthread_mutex_unlock(&lock);
}

static int
queue_job_locked(struct entry *e, int bidx)
{
	unsigned bbit = 1u << bidx;

	if ((e->done_mask & bbit) || (e->queued_mask & bbit))
		return 0;
	if (njobs == cap_jobs) {
		size_t next = cap_jobs ? cap_jobs * 2 : 32;
		struct job *grown = realloc(jobs, next * sizeof(*grown));
		if (!grown)
			return 0;
		jobs = grown;
		cap_jobs = next;
	}
	if (!(jobs[njobs].path = strdup(e->path)))
		return 0;
	jobs[njobs].bucket_idx = bidx;
	jobs[njobs].gen = e->gen;
	njobs++;
	e->queued_mask |= bbit;
	return 1;
}

static int
bucket_for(id descriptor)
{
	CGSize sz = MSG(CGSize, descriptor, "size");
	double scale = MSG(double, descriptor, "scale");
	double px = (sz.width > sz.height ? sz.width : sz.height) * scale;

	for (int i = 0; i < NBUCKETS; i++)
		if (px <= buckets[i])
			return i;
	return NBUCKETS - 1;
}

static uint64_t
request_key(SEL cmd, id descriptor)
{
	CGSize sz = MSG(CGSize, descriptor, "size");
	double scale = MSG(double, descriptor, "scale");
	uint64_t qw = (uint64_t)llround(sz.width * 4.0) & 0xffffULL;
	uint64_t qh = (uint64_t)llround(sz.height * 4.0) & 0xffffULL;
	uint64_t qs = (uint64_t)llround(scale * 4.0) & 0xffffULL;

	return (qw << 32) | (qh << 16) | (qs << 1) |
	    (cmd == sel_registerName("imageForImageDescriptor:") ? 1ULL : 0ULL);
}

static id
find_resolved(const struct resolved_item *items, size_t count, uint64_t key)
{
	for (size_t i = 0; i < count; i++)
		if (items[i].key == key)
			return items[i].image;
	return nil;
}

static id
preview_image_call(id self, SEL cmd, id descriptor)
{
	id path_obj = objc_getAssociatedObject(self, &path_key);
	const char *path = path_obj ? MSG(const char *, path_obj, "UTF8String") : NULL;
	uint64_t rkey = request_key(cmd, descriptor);
	id bag = nil;

	if (path && __atomic_load_n(&enabled, __ATOMIC_ACQUIRE)) {
		pthread_mutex_lock(&lock);
		struct entry *e = entry_find(path);
		if (!e && (e = entry_get_or_add(path))) {
			e->icon = MSG(id, self, "retain");
			e->base = MSG(id, objc_getAssociatedObject(self, &base_key),
			    "retain");
			e->gen = ++generation;
			e->used = ++use_clock;
			trim_entries(path);
			e = entry_find(path);
		}
		if (e) {
			int bidx = bucket_for(descriptor);
			int ready = (e->done_mask & (1u << bidx)) != 0;
			e->used = ++use_clock;
			if (!ready && queue_job_locked(e, bidx)) {
				add_workers_locked();
				pthread_cond_signal(&wake);
			}
			if (e->bag && !(ready && !e->reps[bidx])) {
				id hit = find_resolved(e->resolved, e->nresolved, rkey);
				if (hit) {
					id ret = MSG(id, MSG(id, hit, "retain"),
					    "autorelease");
					pthread_mutex_unlock(&lock);
					return ret;
				}
				bag = MSG(id, MSG(id, e->bag, "retain"),
				    "autorelease");
			}
		}
		pthread_mutex_unlock(&lock);
	}
	if (bag) {
		id image = mak4_folder_image(MSG(id, bag, "images"), descriptor);
		if (image) {
			pthread_mutex_lock(&lock);
			struct entry *e = entry_find(path);
			if (e && e->bag == bag &&
			    !find_resolved(e->resolved, e->nresolved, rkey)) {
				if (e->nresolved >= RESOLVED_CAP) {
					cache_bytes -= e->resolved_bytes;
					e->resolved_bytes = 0;
					clear_resolved(e->resolved, &e->nresolved);
				}
				e->resolved[e->nresolved].key = rkey;
				e->resolved[e->nresolved].image =
				    MSG(id, image, "retain");
				e->nresolved++;
				size_t bytes = rep_bytes(
				    MSG(CGImageRef, image, "CGImage"));
				e->resolved_bytes += bytes;
				cache_bytes += bytes;
				evict_cache("");
			}
			pthread_mutex_unlock(&lock);
		}
		return image;
	}
	pthread_mutex_lock(&plain_lock);
	{
		id hit = find_resolved(plain_resolved, nplain_resolved, rkey);
		if (hit) {
			id ret = MSG(id, MSG(id, hit, "retain"), "autorelease");
			pthread_mutex_unlock(&plain_lock);
			return ret;
		}
	}
	pthread_mutex_unlock(&plain_lock);
	{
		id images = mak4_folder_artwork_images();
		id image = mak4_folder_image(
		    images ? images : MSG(id, self, "images"), descriptor);
		if (image) {
			pthread_mutex_lock(&plain_lock);
			if (!find_resolved(plain_resolved, nplain_resolved, rkey)) {
				if (nplain_resolved >= RESOLVED_CAP)
					clear_resolved(plain_resolved,
					    &nplain_resolved);
				plain_resolved[nplain_resolved].key = rkey;
				plain_resolved[nplain_resolved].image =
				    MSG(id, image, "retain");
				nplain_resolved++;
			}
			pthread_mutex_unlock(&plain_lock);
		}
		return image;
	}
}

static int
local_folder(const char *path)
{
	struct statfs fs;

	return path && *path && statfs(path, &fs) == 0 &&
	    (fs.f_flags & MNT_LOCAL);
}

static id
make_icon(const char *path, id base)
{
	id icon;

	if (!placeholder) {
		id images = MSG(id, CLS("NSMutableArray"), "array");
		for (int i = 0; i < NBUCKETS; i++) {
			CGImageRef cg = base_image(base, buckets[i]);
			id im;
			if (!cg)
				continue;
			im = MSG2(id, MSG(id, CLS("IFImage"), "alloc"),
			    "initWithCGImage:scale:", CGImageRef, cg,
			    double, 2.0);
			if (im) {
				MSG1(void, images, "addObject:", id, im);
				MSG(void, im, "release");
			}
			CGImageRelease(cg);
		}
		placeholder = MSG(id, images, "copy");
	}
	icon = MSG1(id, MSG(id, CLS("ISIcon"), "alloc"), "initWithImages:",
	    id, placeholder);
	if (!icon)
		return nil;
	object_setClass(icon, icon_class);
	objc_setAssociatedObject(icon, &path_key, STR(path),
	    OBJC_ASSOCIATION_RETAIN);
	objc_setAssociatedObject(icon, &base_key, base,
	    OBJC_ASSOCIATION_RETAIN);
	return icon;
}

static id
icon_for_url_call(id icon, id u)
{
	id p_obj = u ? MSG(id, u, "path") : nil;
	const char *path = p_obj ? MSG(const char *, p_obj, "UTF8String") : "";
	struct entry *e;
	id result;

	if (!local_folder(path))
		return icon;
	pthread_mutex_lock(&lock);
	e = entry_get_or_add(path);
	if (!e) {
		pthread_mutex_unlock(&lock);
		return icon;
	}
	if (!e->icon) {
		e->icon = make_icon(path, icon);
		if (!e->icon) {
			entry_unlink(e);
			free(e->path);
			free(e);
			pthread_mutex_unlock(&lock);
			return icon;
		}
		e->base = icon;
	} else {
		MSG(void, icon, "release");
	}
	e->used = ++use_clock;
	if (!e->gen)
		e->gen = ++generation;
	result = MSG(id, e->icon, "retain");
	trim_entries(path);
	pthread_mutex_unlock(&lock);
	return result;
}

static void
recheck_folder(const char *path)
{
	struct pick pick;
	uint64_t gen;
	char *sig;

	pthread_mutex_lock(&lock);
	{
		struct entry *e = entry_find(path);
		if (!e || !e->picked || !pick_copy(&pick, &e->pick)) {
			pthread_mutex_unlock(&lock);
			return;
		}
		gen = e->gen;
	}
	pthread_mutex_unlock(&lock);

	sig = build_signature(path, &pick);
	pick_free(&pick);

	pthread_mutex_lock(&lock);
	{
		struct entry *e = entry_find(path);
		if (!e || !e->picked || e->gen != gen ||
		    (e->sig && sig && strcmp(e->sig, sig) == 0)) {
			pthread_mutex_unlock(&lock);
			free(sig);
			return;
		}
		e->picked = 0;
		e->done_mask = 0;
		e->gen = ++generation;
		e->queued_mask = 0;
		drop_jobs_for(path);
		int any = 0;
		for (int i = 0; i < NBUCKETS; i++) {
			if (e->reps[i]) {
				queue_job_locked(e, i);
				any = 1;
			}
		}
		if (!any)
			queue_job_locked(e, 1);
		add_workers_locked();
		pthread_cond_signal(&wake);
	}
	pthread_mutex_unlock(&lock);
	free(sig);
}

static void
changed(ConstFSEventStreamRef stream, void *ctx, size_t n, void *paths,
    const FSEventStreamEventFlags *flags, const FSEventStreamEventId *ids)
{
	char **list = (char **)paths;

	(void)stream; (void)ctx; (void)flags; (void)ids;
	if (!__atomic_load_n(&enabled, __ATOMIC_ACQUIRE))
		return;
	for (size_t i = 0; i < n; i++) {
		char path[PATH_MAX];
		size_t len;
		snprintf(path, sizeof(path), "%s", list[i]);
		len = strlen(path);
		while (len > 1 && path[len - 1] == '/')
			path[--len] = '\0';
		recheck_folder(path);
	}
}

static void
drop_all(void)
{
	pthread_mutex_lock(&lock);
	for (size_t i = 0; i < njobs; i++)
		free(jobs[i].path);
	njobs = 0;
	for (size_t i = 0; i < entry_nbuckets; i++) {
		for (struct entry *e = entry_buckets[i]; e; e = e->next) {
			forget_entry(e);
			e->picked = 0;
			e->queued_mask = 0;
			e->gen = ++generation;
		}
	}
	pthread_mutex_unlock(&lock);
}

static void
format_stats(char *out, size_t cap)
{
	size_t with_preview = 0, seen, bytes, waiting;
	unsigned workers;
	unsigned long rend;

	pthread_mutex_lock(&lock);
	for (size_t i = 0; i < entry_nbuckets; i++)
		for (struct entry *e = entry_buckets[i]; e; e = e->next)
			if (e->bag)
				with_preview++;
	seen = entry_count;
	bytes = cache_bytes;
	waiting = njobs;
	workers = worker_count;
	pthread_mutex_unlock(&lock);
	rend = __atomic_load_n(&rendered_count, __ATOMIC_RELAXED);
	snprintf(out, cap,
	    "%zu folders seen, %zu with previews, %zu MiB cached, "
	    "%lu renders, %zu waiting, %u workers",
	    seen, with_preview, bytes >> 20, rend, waiting, workers);
}

static id
preview_image(id self, SEL cmd, id descriptor)
{
	id image;

	dispatch_group_enter(work);
	image = preview_image_call(self, cmd, descriptor);
	dispatch_group_leave(work);
	return image;
}

static int
install_hooks(void)
{
	Class bag = objc_getClass("ISImageBagIcon");
	static const char *const sels[2] = {
		"imageForDescriptor:", "imageForImageDescriptor:"
	};

	if (!objc_getClass("ISIconFactory") || !bag ||
	    !objc_getClass("IFImage"))
		return 0;
	if (!icon_class) {
		char name[64];
		snprintf(name, sizeof(name), "MAK4FolderPreviewIcon_%lx",
		    (unsigned long)(uintptr_t)&install_hooks);
		icon_class = objc_allocateClassPair(bag, name, 0);
		if (!icon_class)
			return 0;
		objc_registerClassPair(icon_class);
	}
	for (int i = 0; i < 2; i++)
		class_replaceMethod(icon_class, sel_registerName(sels[i]),
		    (IMP)preview_image, "@@:@");
	return mak4_folder_factory_install(icon_for_url_call, work);
}

__attribute__((constructor)) static void
init_preview(void)
{
	work = dispatch_group_create();
	installed = install_hooks();
}

__attribute__((destructor)) static void
fini_preview(void)
{
	for (size_t i = 0; i < entry_nbuckets; i++) {
		struct entry *e = entry_buckets[i];
		while (e) {
			struct entry *nxt = e->next;
			forget_entry(e);
			pick_free(&e->pick);
			free(e->sig);
			free(e->path);
			MSG(void, e->icon, "release");
			MSG(void, e->base, "release");
			free(e);
			e = nxt;
		}
	}
	free(entry_buckets);
	for (size_t i = 0; i < njobs; i++)
		free(jobs[i].path);
	free(jobs);
	clear_resolved(plain_resolved, &nplain_resolved);
	if (placeholder)
		MSG(void, placeholder, "release");
	for (int i = 0; i < UTI_CAP; i++)
		if (uti_cache[i].occupied && uti_cache[i].uti)
			CFRelease(uti_cache[i].uti);
	if (work)
		dispatch_release(work);
}

static int
ready_to_unload(void)
{
	static const char *const sels[2] = {
		"imageForDescriptor:", "imageForImageDescriptor:"
	};

	if (__atomic_load_n(&enabled, __ATOMIC_ACQUIRE) ||
	    mak4_folder_factory_attached())
		return 0;
	if (icon_class) {
		Class bag = class_getSuperclass(icon_class);
		for (int i = 0; i < 2; i++) {
			SEL sel = sel_registerName(sels[i]);
			Method own = class_getInstanceMethod(bag, sel);
			if (!own)
				return 0;
			class_replaceMethod(icon_class, sel,
			    method_getImplementation(own),
			    method_getTypeEncoding(own));
		}
	}
	return 1;
}

static void
runtime_release(void)
{
	__atomic_store_n(&enabled, 0, __ATOMIC_RELEASE);
	mak4_folder_images_restore();
	mak4_folder_watch_stop(&folder_watch, work);
	stop_workers();
	mak4_folder_factory_restore();
	drop_all();
	reload_views();
	if (mak4_folder_factory_attached())
		return;
	mak4_port_unload(work, ready_to_unload);
}

struct handle_ctx {
	int argc;
	const char *const *argv;
	struct mak4_port_buf *out;
	int rc;
};

static void
handle_work(void *raw)
{
	struct handle_ctx *c = raw;
	const char *cmd;
	char stats_buf[256];

	if (c->argc != 1 && !(c->argc == 2 && strcmp(c->argv[0], "set") == 0)) {
		mak4_port_buf_printf(c->out,
		    "ERROR: usage: set ROOT|restore|verify\n");
		c->rc = 1;
		return;
	}
	cmd = c->argv[0];
	if (strcmp(cmd, "set") == 0 && !mak4_folder_factory_active())
		installed = install_hooks();
	if (strcmp(cmd, "restore") != 0 &&
	    (!installed || !mak4_folder_factory_active())) {
		mak4_port_buf_printf(c->out,
		    "ERROR: Folder preview hook is not installed in this Finder\n");
		c->rc = 1;
		return;
	}
	if (strcmp(cmd, "set") == 0) {
		if (c->argc != 2 || !mak4_folder_artwork_configure(c->argv[1])) {
			mak4_port_buf_printf(c->out,
			    "ERROR: Cannot load selected folder artwork\n");
			c->rc = 1;
			return;
		}
		pthread_mutex_lock(&plain_lock);
		clear_resolved(plain_resolved, &nplain_resolved);
		pthread_mutex_unlock(&plain_lock);
		mak4_folder_images_migrate(icon_class, work);
		if (!__atomic_load_n(&enabled, __ATOMIC_ACQUIRE)) {
			if (!mak4_folder_watch_start(&folder_watch, CFSTR("/"),
			    changed)) {
				mak4_port_buf_printf(c->out,
				    "ERROR: Cannot watch folder changes\n");
				c->rc = 1;
				return;
			}
			start_workers();
			__atomic_store_n(&enabled, 1, __ATOMIC_RELEASE);
		}
		reload_views();
		format_stats(stats_buf, sizeof(stats_buf));
		mak4_port_buf_printf(c->out,
		    "PASS: Finder draws folder previews (%s).\n", stats_buf);
		c->rc = 0;
		return;
	}
	if (strcmp(cmd, "restore") == 0) {
		runtime_release();
		mak4_port_buf_printf(c->out,
		    "PASS: Finder folder previews off; folders show their own icons.\n");
		c->rc = 0;
		return;
	}
	if (strcmp(cmd, "verify") == 0) {
		if (!__atomic_load_n(&enabled, __ATOMIC_ACQUIRE)) {
			mak4_port_buf_printf(c->out,
			    "ERROR: Folder previews are off in this Finder\n");
			c->rc = 1;
			return;
		}
		format_stats(stats_buf, sizeof(stats_buf));
		mak4_port_buf_printf(c->out,
		    "PASS: Finder draws folder previews (%s).\n", stats_buf);
		c->rc = 0;
		return;
	}
	mak4_port_buf_printf(c->out, "ERROR: Unknown command: %s\n", cmd);
	c->rc = 1;
}

static int
runtime_handle(int argc, const char *const *argv, struct mak4_port_buf *out)
{
	struct handle_ctx ctx = { argc, argv, out, 1 };

	if (mak4_try(handle_work, &ctx) != 0) {
		mak4_port_buf_printf(out, "ERROR: unexpected exception\n");
		return 1;
	}
	return ctx.rc;
}
