#include <CommonCrypto/CommonDigest.h>
#include <CoreServices/CoreServices.h>
#include <ImageIO/ImageIO.h>
#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include "../asset-path.h"
#include "../digest.h"
#include "../image.h"
#include "../inject/unload.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../dock/port.h"
#include "preview.h"
extern char ***_NSGetEnviron(void);
extern const CFStringRef kQLThumbnailOptionIconModeKey;
extern CGImageRef QLThumbnailImageCreate(CFAllocatorRef, CFURLRef, CGSize,
                                         CFDictionaryRef);
#define NB 6
#define EB 512
#define UTI_CAP 128
#define DEV_CAP 16
#define LK(m) pthread_mutex_lock(&(m))
#define ULK(m) pthread_mutex_unlock(&(m))
#define LD(x) __atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define ST(x, v) __atomic_store_n(&(x), (v), __ATOMIC_RELEASE)
#define AA(x, v) __atomic_add_fetch(&(x), (v), __ATOMIC_RELAXED)
#define SN(b, ...) snprintf((b), sizeof(b), __VA_ARGS__)
#define CR(x) mak4_rel((id)(x))
#define MR(o) MV((o), "release")
#define MT(o) MID((o), "retain")
#define SR(s) sel_registerName(s)
#define GC(s) objc_getClass(s)
#define MI method_getImplementation
#define CFS(s) CFStringCreateWithCString(0, s, kCFStringEncodingUTF8)
#define GW(i) CGImageGetWidth(i)
#define GH(i) CGImageGetHeight(i)
#define GR(i) CGImageRetain(i)
#define RBY(r) ((r) ? CGImageGetBytesPerRow(r) * GH(r) : 0)
#define CG(f, ...) CGContext##f(c, __VA_ARGS__)
#define C0(f) CGContext##f(c)
#define CS(w, h) CGSizeMake(w, h)
#define CD(w, h, i) CG(DrawImage, CGRectMake(0, 0, w, h), i)
#define FS(f, ...) FSEventStream##f(__VA_ARGS__)
#define GE(g) dispatch_group_enter(g)
#define GL(g) dispatch_group_leave(g)
#define GA(g, q, x, f) dispatch_group_async_f(g, q, x, f)
#define AS(o, k, v) objc_setAssociatedObject(o, k, v, 1)
#define CFURL CFURLCreateFromFileSystemRepresentation
#define path_url(p) CFURL(0, (const UInt8 *)(p), (CFIndex)strlen(p), 0)
#define DK &kCFTypeDictionaryKeyCallBacks
#define DV &kCFTypeDictionaryValueCallBacks
#define make_dict(k, v, n) CFDictionaryCreate(0, k, v, n, DK, DV)
#define UC(u, t) ((u) && UTTypeConformsTo(u, CFSTR(t)))
#define FO(i) \
        (fhooks[i].method && MI(fhooks[i].method) == fhooks[i].replacement)
#define HE(m) return (void)mak4_port_buf_printf(c->out, "ERROR: " m "\n")
#define K(x) kCGImageSource##x
#define SFA(f, ...) posix_spawn_file_actions_##f(&fa, __VA_ARGS__)
#define Z(c, e) ((c) ? (void)(e) : (void)0)
static const unsigned bkts[NB] = { 32, 64, 128, 256, 512, 1024 };
static const char *const psels[2] = { "imageForDescriptor:",
                                      "imageForImageDescriptor:" };
struct pick {
	char *files[4];
	size_t count, real;
};
struct job {
	char *path;
	int bidx;
	uint64_t gen;
};
struct uti_ent {
	char ext[32];
	CFStringRef uti;
	int occupied;
};
struct hctx {
	int argc, rc;
	const char *const *argv;
	struct mak4_port_buf *out;
};
struct entry {
	char *path, *sig;
	id icon, base;
	CGImageRef reps[NB];
	size_t bytes;
	unsigned done, queued, rmask;
	struct pick pick;
	int picked;
	uint64_t gen, used;
	struct entry *next;
};
static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER,
		       uti_lock = PTHREAD_MUTEX_INITIALIZER,
		       art_lk = PTHREAD_MUTEX_INITIALIZER,
		       watch_lk = PTHREAD_MUTEX_INITIALIZER;
static struct entry *ebkts[EB];
static size_t ecnt, cbytes, wjobs, home_len;
static uint64_t uclk, gen;
static int enabled, rpend, inst, art_ready;
static unsigned wbusy, dev_pos;
static unsigned long rcnt;
static dispatch_group_t wg, mg, fgrp;
static dispatch_semaphore_t wsem;
static dispatch_source_t mpsrc;
static Class icls;
static id phold, (*fcb)(id, id);
static struct uti_ent uti_cache[UTI_CAP];
static struct {
	dev_t dev;
	int local, valid;
} dev_cache[DEV_CAP];
static struct mak4_folder_watch fwatch;
static const char pkey, bkey;
static char ttool[PATH_MAX], art_dir[PATH_MAX], home_buf[PATH_MAX], *aroot;
static pthread_once_t ttool_once = PTHREAD_ONCE_INIT,
		      home_once = PTHREAD_ONCE_INIT;
static CGImageRef art[NB];
static struct mak4_hook fhooks[3];
static void
init_home(void)
{
	const char *h = getenv("HOME");
	size_t l;
	if (!h || h[0] != '/' ||
	    SN(home_buf, "%s", h) >= (int)sizeof(home_buf)) {
		home_buf[0] = 0, home_len = 0;
		return;
	}
	for (l = strlen(home_buf); l > 1 && home_buf[l - 1] == '/';
	     home_buf[--l] = 0)
		;
	home_len = l;
}
static const char *
cached_home(size_t *olen)
{
	pthread_once(&home_once, init_home);
	if (olen)
		*olen = home_len;
	return home_buf[0] ? home_buf : 0;
}
static uint64_t
fnv1a(const char *s)
{
	uint64_t h = 1469598103934665603ULL;
	for (; *s; s++)
		h = (h ^ (unsigned char)*s) * 1099511628211ULL;
	return h;
}
int
mak4_folder_watch_active(const struct mak4_folder_watch *w)
{
	return LD(w->stream) != 0;
}
static int
folder_watch_start(struct mak4_folder_watch *w, CFStringRef p,
                   FSEventStreamCallback cb, CFTimeInterval lat,
                   FSEventStreamCreateFlags fl, CFArrayRef excl)
{
	const void *v = p;
	CFArrayRef a;
	FSEventStreamRef s;
	dispatch_queue_t q;
	if (LD(w->stream))
		return 1;
	a = CFArrayCreate(0, &v, 1, &kCFTypeArrayCallBacks);
	s = FS(Create, 0, cb, 0, a, kFSEventStreamEventIdSinceNow, lat, fl);
	if (CFRelease(a), !s)
		return 0;
	if (excl)
		FS(SetExclusionPaths, s, excl);
	q = dispatch_queue_create("org.mak4.folderpreview.watch", 0);
	FS(SetDispatchQueue, s, q);
	if (!FS(Start, s))
		return FS(Invalidate, s), FS(Release, s), dispatch_release(q),
		       0;
	w->queue = q, ST(w->stream, s);
	return 1;
}
int
mak4_folder_watch_start(struct mak4_folder_watch *w, CFStringRef p,
                        FSEventStreamCallback cb)
{
	return folder_watch_start(w, p, cb, 0.3, 0, 0);
}
void
mak4_folder_watch_stop(struct mak4_folder_watch *w, dispatch_group_t d)
{
	FSEventStreamRef s = LD(w->stream);
	if (s)
		ST(w->stream, 0), FS(Stop, s), FS(Invalidate, s),
			FS(Release, s);
	if (w->queue)
		Z(d, GA(d, w->queue, 0, (dispatch_function_t)free)),
			dispatch_release(w->queue), w->queue = 0;
}
int
mak4_folder_factory_generic(id ic)
{
	Class g = GC("ISGenericFolderIcon"), t = GC("ISTypeIcon");
	const char *n;
	return ic && ((g && MSG1(BOOL, ic, "isKindOfClass:", Class, g)) ||
	              (t && object_getClass(ic) == t &&
	               (n = mak4_cstr(MID(ic, "type"))) &&
	               !strcmp(n, "public.folder")));
}
#define FH(nm, dl, fn, i, ...)                                        \
        static id nm dl                                               \
        {                                                             \
                id ic;                                                \
                GE(fgrp), ic = ((fn)fhooks[i].original)(__VA_ARGS__); \
                if (u && MB(u, "isFileURL") &&                        \
                    mak4_folder_factory_generic(ic))                  \
                        ic = fcb(ic, u);                              \
                return GL(fgrp), ic;                                  \
        }
FH(f_p, (id s, SEL c, id u), id (*)(id, SEL, id), 0, s, c, u)
FH(f_o, (id s, SEL c, id u, uint64_t f), id (*)(id, SEL, id, uint64_t), 1, s,
   c, u, f)
FH(f_c, (id s, SEL c, id u, id g), id (*)(id, SEL, id, id), 2, s, c, u, g)
int
mak4_folder_factory_active(void)
{
	return FO(0) && FO(1) && FO(2);
}
int
mak4_folder_factory_attached(void)
{
	return FO(0) || FO(1) || FO(2);
}
int
mak4_folder_factory_install(id (*cb)(id, id), dispatch_group_t g)
{
	static const char sp[] =
		"initWithURL:\0@24@0:8@16\0initWithURL:options:\0@32@0:8@16Q24"
		"\0initWithURL:iconConfiguration:\0@32@0:8@16@24\0";
	IMP im[3] = { (IMP)f_p, (IMP)f_o, (IMP)f_c };
	struct mak4_hook_desc d[3] = { { 0 } };
	const char *p = sp;
	int i;
	if (!cb || !g || !mak4_method(GC("ISTypeIcon"), "type", "@16@0:8", 0))
		return 0;
	for (i = 0; i < 3; i++, p += strlen(p) + 1)
		d[i].cls = "ISIconFactory", d[i].name = p, p += strlen(p) + 1,
		d[i].encoding = p, d[i].imp = im[i];
	return fcb = cb, fgrp = g, mak4_hook_table_install(fhooks, d, 3);
}
void
mak4_folder_factory_restore(void)
{
	mak4_hook_table_remove(fhooks, 3);
}
static CGImageRef
art_get(int bi)
{
	CGImageRef im;
	char p[PATH_MAX];
	if (!LD(art_ready) || bi < 0 || bi >= NB)
		return 0;
	LK(art_lk);
	if (!art[bi] && art_dir[0] &&
	    SN(p, "%s/places/folder/%u.png", art_dir, bkts[bi]) <
	            (int)sizeof(p))
		art[bi] = mak4_image_load(p);
	im = art[bi] ? GR(art[bi]) : 0;
	ULK(art_lk);
	return im;
}
static void
art_clear(void)
{
	int j;
	ST(art_ready, 0);
	LK(art_lk);
	for (j = 0; j < NB; j++)
		CR(art[j]), art[j] = 0;
	art_dir[0] = 0;
	ULK(art_lk);
}
static CGImageRef
render_isicon(id ic, double pt, double sc)
{
	id d = MSG2(id, MC("ISImageDescriptor", "alloc"),
	            "initWithSize:scale:", CGSize, CS(pt, pt), double, sc);
	id im = d ? MSG1(id, ic, "imageForDescriptor:", id, d) : nil;
	CGImageRef cg;
	if (d && (!im || MB(im, "placeholder")))
		im = MSG1(id, ic, "generateImageWithDescriptor:", id, d);
	cg = im ? MSG(CGImageRef, im, "CGImage") : 0;
	return MR(d), cg ? GR(cg) : 0;
}
static CGImageRef
base_icon(id b, int i)
{
	CGImageRef g = art_get(i);
	return g ? g : render_isicon(b, bkts[i] / 2.0, 2);
}
static id
render_folder(const CGImageRef *im, id s, id d)
{
	CGSize sz = MSG(CGSize, d, "size");
	double sc = MD(d, "scale"), sw = sz.width * sc, sh = sz.height * sc;
	double br = 0, r;
	size_t w, h, i, n = NB;
	CGImageRef b = 0, res = 0, owned = 0, g;
	CGContextRef c;
	id a = nil, o;
	if (!(sc > 0 && sw > 0 && sh > 0 && sw <= 4096 && sh <= 4096))
		return nil;
	w = (size_t)ceil(sw), h = (size_t)ceil(sh);
	if (!im && LD(art_ready)) {
		size_t px = w > h ? w : h;
		for (i = 0; i + 1 < NB && bkts[i] < px; i++)
			;
		b = owned = art_get((int)i);
	}
	if (!b) {
		if (!im)
			n = mak4_count((a = MID(s, "images")));
		for (i = 0; i < n; i++)
			if ((g = im ? im[i] :
			              MSG(CGImageRef, mak4_at(a, i),
			                  "CGImage")) &&
			    GW(g) && GH(g)) {
				r = fmin((double)GW(g) / w, (double)GH(g) / h);
				if (!b ||
				    (r >= 1 ? (br < 1 || r < br) : r > br))
					b = g, br = r;
			}
	}
	if (!b)
		return CR(owned), nil;
	if (GW(b) == w && GH(b) == h)
		res = GR(b);
	else if ((c = mak4_image_rgba_ctx(0, w, h)))
		CG(SetInterpolationQuality, kCGInterpolationHigh),
			CD((CGFloat)w, (CGFloat)h, b),
			res = CGBitmapContextCreateImage(c),
			CGContextRelease(c);
	CR(owned);
	if (!res)
		return nil;
	o = MSG2(id, MC("IFImage", "alloc"),
	         "initWithCGImage:scale:", CGImageRef, res, double, sc);
	return CGImageRelease(res), mak4_ar(o);
}
static id
migrated(id s, SEL c, id d)
{
	id m;
	return (void)c, GE(mg), m = render_folder(0, s, d), GL(mg), m;
}
static id
bag_set(Class bag, int create)
{
	const void *k = SR("mak4.folderPreview.classes");
	id s = bag ? mak4_assoc((id)bag, k) : nil;
	if (!s && bag && create)
		s = MC("NSMutableSet", "set"),
		objc_setAssociatedObject((id)bag, k, s,
		                         OBJC_ASSOCIATION_RETAIN);
	return s;
}
static void
bag_reg(Class bag, Class cls)
{
	void *pl;
	id s;
	if (!bag || !cls)
		return;
	pl = objc_autoreleasePoolPush();
	if ((s = bag_set(bag, 1)))
		mak4_add(s, (id)cls);
	objc_autoreleasePoolPop(pl);
}
static int
bag_upd(Class cls, Class bag, IMP imp, int sc)
{
	void *pl;
	id s, arr = nil;
	unsigned long n = 1, i;
	unsigned j;
	if (!bag)
		return 0;
	pl = objc_autoreleasePoolPush();
	if (sc) {
		s = bag_set(bag, 0);
		arr = s ? MID(s, "allObjects") : nil;
		n = mak4_count(arr);
	}
	for (i = 0; i < n; i++) {
		Class c = sc ? (Class)mak4_at(arr, i) : cls;
		if (!c)
			continue;
		if (sc && (class_getSuperclass(c) != bag ||
		           (imp && (c == cls ||
		                    strncmp(class_getName(c),
		                            "MAK4FolderPreviewIcon_", 22)))))
			continue;
		for (j = 0; j < 2; j++) {
			SEL sl = SR(psels[j]);
			Method o = class_getInstanceMethod(bag, sl),
			       m = class_getInstanceMethod(c, sl);
			IMP oi = o ? MI(o) : 0;
			if (!o)
				return objc_autoreleasePoolPop(pl), 0;
			if (!sc || (m && MI(m) == (imp ? oi : (IMP)migrated)))
				class_replaceMethod(c, sl, imp ? imp : oi,
				                    method_getTypeEncoding(o));
		}
	}
	return objc_autoreleasePoolPop(pl), 1;
}
static void
pick_free(struct pick *p)
{
	int i;
	for (i = 0; i < 4; i++)
		free(p->files[i]);
	memset(p, 0, sizeof(*p));
}
static int
pick_copy(struct pick *d, const struct pick *s)
{
	size_t i;
	memset(d, 0, sizeof(*d)), d->real = s->real;
	for (i = 0; i < s->count; i++, d->count++)
		if (!(d->files[i] = strdup(s->files[i])))
			return pick_free(d), 0;
	return 1;
}
static const char *
file_ext(const char *p)
{
	const char *s = strrchr(p, '/'), *b = s ? s + 1 : p;
	const char *d = strrchr(b, '.');
	return d && d != b ? d : "";
}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static CFStringRef
uti_for_ext(const char *e)
{
	CFStringRef r, tag, u;
	size_t l = e ? strlen(e) : 0;
	int s;
	if (l < 2 || l >= sizeof(uti_cache[0].ext))
		return 0;
	s = (int)(fnv1a(e) & (UTI_CAP - 1)), LK(uti_lock);
	if (uti_cache[s].occupied && !strcmp(uti_cache[s].ext, e))
		return r = uti_cache[s].uti ? CFRetain(uti_cache[s].uti) : 0,
		       ULK(uti_lock), r;
	tag = CFS(e + 1);
	u = tag ? UTTypeCreatePreferredIdentifierForTag(
			  kUTTagClassFilenameExtension, tag, 0) :
	          0;
	CR(tag), Z(uti_cache[s].occupied, CR(uti_cache[s].uti));
	SN(uti_cache[s].ext, "%s", e), uti_cache[s].uti = u;
	uti_cache[s].occupied = 1, r = u ? CFRetain(u) : 0;
	return ULK(uti_lock), r;
}
static int
ext_in_video_list(const char *e)
{
	char b[20];
	size_t l = strlen(e), i;
	if (!l || l + 3 > sizeof(b))
		return 0;
	for (b[0] = ' ', i = 0; i < l; i++)
		b[i + 1] = (char)tolower((unsigned char)e[i]);
	b[l + 1] = ' ', b[l + 2] = 0;
	return strstr(" .mkv .webm .avi .flv .wmv .ogv .mpg .mpeg .ts .m2ts "
	              ".3gp .vob ",
	              b) != 0;
}
static int
is_previewable(const char *file)
{
	static const CFStringRef ts[9] = {
		CFSTR("public.image"),
		CFSTR("public.audiovisual-content"),
		CFSTR("public.audio"),
		CFSTR("com.adobe.pdf"),
		CFSTR("com.adobe.postscript"),
		CFSTR("com.adobe.encapsulated-postscript"),
		CFSTR("public.font"),
		CFSTR("org.idpf.epub-container"),
		CFSTR("org.oasis-open.opendocument")
	};
	const char *ext = file_ext(file);
	CFStringRef u = uti_for_ext(ext);
	int ok = 0, i;
	if (!u)
		return 0;
	for (i = 0; i < 9 && !ok; i++)
		ok = UTTypeConformsTo(u, ts[i]);
	if (ok &&
	    (UC(u, "public.text") || CFStringHasPrefix(u, CFSTR("dyn."))))
		ok = 0;
	return CFRelease(u), ok || ext_in_video_list(ext);
}
static void
init_ttool(void)
{
	static const char *const pf[2] = { "/opt/homebrew", "/usr/local" };
	Dl_info di;
	const char *sl;
	int rc;
	if (dladdr((void *)&init_ttool, &di) && di.dli_fname &&
	    (sl = strrchr(di.dli_fname, '/')))
		SN(ttool, "%.*s/mak4-thumbnail", (int)(sl - di.dli_fname),
		   di.dli_fname);
	for (rc = 0; rc < 2 && access(ttool, X_OK); rc++)
		SN(ttool, "%s/libexec/mak4/build/mak4-thumbnail", pf[rc]);
	Z(access(ttool, X_OK), (ttool[0] = 1, ttool[1] = 0));
}
static void
free_media_buf(void *info, const void *data, size_t size)
{
	(void)data, (void)size;
	free(info);
}
static CGImageRef
media_thumbnail(const char *file, int mx, int cov)
{
	char mb[32], *av[5];
	int ac = 0, hd = 0, p[2], rc, st = 0, fl = 0;
	unsigned w = 0, h = 0;
	size_t len = 0, cap = 0, nx;
	unsigned char *d = 0, *g;
	posix_spawn_file_actions_t fa;
	posix_spawnattr_t at;
	pid_t pid;
	void *pr, *cs, *im;
	pthread_once(&ttool_once, init_ttool);
	if (ttool[0] != '/' || pipe(p))
		return 0;
	SN(mb, "%d", mx), av[ac++] = ttool, Z(cov, av[ac++] = "-c");
	av[ac++] = (char *)file, av[ac++] = mb, av[ac] = 0;
	posix_spawn_file_actions_init(&fa), SFA(adddup2, p[1], 1);
	SFA(addopen, 2, "/dev/null", 1, 0), SFA(addopen, 0, "/dev/null", 0, 0);
	posix_spawnattr_init(&at), posix_spawnattr_setflags(&at, 0x4000);
	rc = posix_spawn(&pid, av[0], &fa, &at, av, *_NSGetEnviron());
	posix_spawnattr_destroy(&at), posix_spawn_file_actions_destroy(&fa);
	if (close(p[1]), rc)
		return close(p[0]), (CGImageRef)0;
	while (!fl) {
		ssize_t n;
		if (len == cap &&
		    ((nx = cap ? cap * 2 : 65536) > (64u << 20) ||
		     !(g = realloc(d, nx + 1)) || (d = g, cap = nx, 0)))
			fl = 1;
		else if ((n = read(p[0], d + len, cap - len)) > 0)
			len += (size_t)n;
		else if (!n || errno != EINTR) {
			fl = n < 0;
			break;
		}
	}
	close(p[0]), Z(fl, kill(pid, SIGKILL));
	while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
		;
	if (fl || !d || !WIFEXITED(st) || WEXITSTATUS(st))
		return free(d), (CGImageRef)0;
	d[len] = 0;
	if (sscanf((char *)d, "mak4-thumbnail %u %u\n%n", &w, &h, &hd) != 2 ||
	    !hd || !w || !h || w > 16384 || h > 16384 ||
	    len != (size_t)hd + (size_t)w * h * 4)
		return free(d), (CGImageRef)0;
	pr = CGDataProviderCreateWithData(d, d + hd, (size_t)w * h * 4,
	                                  free_media_buf);
	if (!pr)
		return free(d), (CGImageRef)0;
	cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	im = cs ? CGImageCreate(w, h, 8, 32, (size_t)w * 4, cs, 0x2002u, pr, 0,
	                        0, 0) :
	          0;
	return CR(cs), CR(pr), im;
}
static void
mk_parents(const char *path)
{
	char d[PATH_MAX], *sl;
	if (SN(d, "%s", path) >= (int)sizeof(d))
		return;
	for (sl = d + 1; *sl; sl++)
		if (*sl == '/')
			*sl = 0, mkdir(d, 0755), *sl = '/';
}
static CGImageRef
thumbnail(const char *file, int sz)
{
	struct stat src, hit;
	char cd[PATH_MAX], tmp[PATH_MAX], hex[65];
	const char *hm = cached_home(0), *ext;
	CGImageRef im = 0;
	CFStringRef u;
	CFURLRef fu;
	struct timespec ts[2];
	if (stat(file, &src))
		return 0;
	mak4_sha256_bytes(file, strlen(file), hex), hex[32] = 0;
	SN(cd, "%s/Library/Caches/mak4/thumbnails/v2/%d/%s.png",
	   hm ? hm : "/tmp", sz, hex);
	if (!stat(cd, &hit) &&
	    !memcmp(&hit.st_mtimespec, &src.st_mtimespec, sizeof(ts[0]))) {
		if (!hit.st_size)
			return 0;
		if ((im = mak4_image_load(cd)))
			return im;
	}
	ext = file_ext(file), u = uti_for_ext(ext);
	if (UC(u, "public.audio") && !UC(u, "public.movie"))
		im = media_thumbnail(file, sz, 1);
	else {
		if ((fu = path_url(file)) && UC(u, "public.image")) {
			CGImageSourceRef s = CGImageSourceCreateWithURL(fu, 0);
			CFNumberRef lm = s ? CFNumberCreate(0, 9, &sz) : 0;
			const void *ks[3] = {
				K(CreateThumbnailFromImageAlways),
				K(ThumbnailMaxPixelSize),
				K(CreateThumbnailWithTransform)
			};
			const void *vs[3] = { kCFBooleanTrue, lm,
			                      kCFBooleanTrue };
			CFDictionaryRef o = lm ? make_dict(ks, vs, 3) : 0;
			im = o ? CGImageSourceCreateThumbnailAtIndex(s, 0, o) :
			         0;
			CR(o), CR(lm), CR(s);
		}
		if (fu && !im) {
			const void *k = kQLThumbnailOptionIconModeKey,
				   *v = kCFBooleanFalse;
			CFDictionaryRef o = make_dict(&k, &v, 1);
			im = o ? QLThumbnailImageCreate(0, fu, CS(sz, sz), o) :
			         0;
			CR(o);
		}
		if (CR(fu),
		    !im && (UC(u, "public.movie") || ext_in_video_list(ext)))
			im = media_thumbnail(file, sz, 0);
	}
	CR(u);
	if (SN(tmp, "%s.%d.%lx", cd, (int)getpid(),
	       (unsigned long)(uintptr_t)pthread_self()) < (int)sizeof(tmp)) {
		int fd = -1, ok;
		ok = im ? !mak4_image_write_png(im, tmp) :
		          (fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC,
		                     0600)) >= 0;
		if (!ok && (im ? (access(cd, F_OK) && errno == ENOENT) :
		                 errno == ENOENT)) {
			mk_parents(cd);
			ok = im ? !mak4_image_write_png(im, tmp) :
			          (fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC,
			                     0600)) >= 0;
		}
		Z(fd >= 0, close(fd)), ts[0] = ts[1] = src.st_mtimespec;
		Z(!ok || (utimensat(AT_FDCWD, tmp, ts, 0), rename(tmp, cd)),
		  unlink(tmp));
	}
	return im;
}
#pragma clang diagnostic pop
static struct pick
choose_files(const char *dir, int dep, uint64_t *onm)
{
	struct pick p = { 0 };
	char *oth[4] = { 0 }, *sub[64] = { 0 }, full[PATH_MAX];
	size_t no = 0, ns = 0, i;
	DIR *d = opendir(dir);
	struct dirent *e;
	struct stat st;
	int it = 0, sn = 0;
	uint64_t nm = 0;
	if (!d)
		return Z(onm, *onm = 0), p;
	while ((e = readdir(d))) {
		Z(onm && sn < 500,
		  (nm ^= e->d_name[0] != '.' ? fnv1a(e->d_name) : 0, sn++));
		if (p.count == 4) {
			if (onm && sn < 500)
				continue;
			break;
		}
		if (!e->d_name[0] || e->d_name[0] == '.' ||
		    !strcmp(e->d_name, "Icon\r") ||
		    SN(full, "%s/%s", dir, e->d_name) >= (int)sizeof(full))
			continue;
		if (e->d_type == DT_DIR) {
			Z(ns < 64 && !strcmp(e->d_name, "VIDEO_TS"),
			  sub[ns++] = strdup(full));
			continue;
		}
		if (e->d_type == DT_LNK || stat(full, &st) ||
		    !S_ISREG(st.st_mode))
			continue;
		if (++it > 500)
			break;
		if (!st.st_size)
			continue;
		if (!is_previewable(full))
			Z(no < 4, oth[no++] = strdup(full));
		else if ((p.files[p.count] = strdup(full)))
			p.count++;
	}
	closedir(d), Z(onm, *onm = nm);
	for (i = 0; !p.count && dep < 2 && i < ns; i++) {
		struct pick in = choose_files(sub[i], dep + 1, 0);
		if (in.real) {
			p = in;
			goto out;
		}
		pick_free(&in);
	}
	for (p.real = p.count, i = 0; i < no && p.count < 4; i++)
		p.files[p.count++] = oth[i], oth[i] = 0;
out:
	for (i = 0; i < ns; i++)
		free(sub[i]);
	for (i = 0; i < no; i++)
		free(oth[i]);
	return p;
}
static int
corners_opaque(CGImageRef t)
{
	CGImageAlphaInfo ai = CGImageGetAlphaInfo(t);
	CGBitmapInfo bi = CGImageGetBitmapInfo(t);
	size_t w = GW(t), h = GH(t), bpr;
	int last, first, lit, big, ao;
	if (!w || !h)
		return 0;
	if (ai == kCGImageAlphaNone || ai == kCGImageAlphaNoneSkipLast ||
	    ai == kCGImageAlphaNoneSkipFirst)
		return 1;
	last = ai == kCGImageAlphaPremultipliedLast || ai == kCGImageAlphaLast;
	first = ai == kCGImageAlphaPremultipliedFirst ||
	        ai == kCGImageAlphaFirst;
	lit = (bi & kCGBitmapByteOrderMask) == kCGBitmapByteOrder32Little;
	big = !(bi & kCGBitmapByteOrderMask) ||
	      (bi & kCGBitmapByteOrderMask) == kCGBitmapByteOrder32Big;
	if (CGImageGetBitsPerComponent(t) == 8 &&
	    CGImageGetBitsPerPixel(t) == 32 &&
	    !(bi & kCGBitmapFloatComponents) && (last || first) &&
	    (lit || big)) {
		CGDataProviderRef pr = CGImageGetDataProvider(t);
		CFDataRef d = pr ? CGDataProviderCopyData(pr) : 0;
		bpr = CGImageGetBytesPerRow(t);
		if (d) {
			const UInt8 *p = CFDataGetBytePtr(d);
			int ok = 0;
			if (p && bpr >= w * 4 &&
			    (size_t)CFDataGetLength(d) >=
			            (h - 1) * bpr + w * 4) {
				ao = (last ^ lit) ? 3 : 0;
				ok = p[ao] == 255 &&
				     p[(w - 1) * 4 + ao] == 255 &&
				     p[(h - 1) * bpr + ao] == 255 &&
				     p[(h - 1) * bpr + (w - 1) * 4 + ao] ==
				             255;
			}
			return CFRelease(d), ok;
		}
	}
	{
		unsigned char px[16] = { 0 };
		CGContextRef c = mak4_image_rgba_ctx(px, 2, 2);
		size_t xs[2], ys[2];
		int xi, yi;
		if (!c)
			return 0;
		xs[0] = 0, xs[1] = w - 1, ys[0] = 0, ys[1] = h - 1;
		for (yi = 0; yi < 2; yi++)
			for (xi = 0; xi < 2; xi++) {
				CGImageRef cr = CGImageCreateWithImageInRect(
					t, CGRectMake((CGFloat)xs[xi],
					              (CGFloat)ys[yi], 1, 1));
				if (cr)
					CGContextDrawImage(
						c,
						CGRectMake((CGFloat)xi,
						           (CGFloat)yi, 1, 1),
						cr),
						CGImageRelease(cr);
			}
		CGContextRelease(c);
		return px[3] == 255 && px[7] == 255 && px[11] == 255 &&
		       px[15] == 255;
	}
}
static CGImageRef
render_preview(const struct pick *pk, CGImageRef fld, int sz)
{
	int top = sz * 30 / 100, bot = sz / 6, lft = sz / 13;
	int bdr = (int)lround(sz / 85.0), sw = (sz - 2 * lft + 1) / 2 - 1;
	int sh = (sz - top - bot + 1) / 2 - 1, drew = 0, one, tw, th, x, y;
	int tsz, rad = bdr > 1 ? bdr : 1;
	CGContextRef c = mak4_image_rgba_ctx(0, (size_t)sz, (size_t)sz);
	CGImageRef out = 0;
	CGColorRef cl;
	size_t i;
	if (!c)
		return 0;
	CG(SetInterpolationQuality, kCGInterpolationHigh), CD(sz, sz, fld);
	if (sw < 5 || sh < 5 || !pk->count)
		return CGContextRelease(c), (CGImageRef)0;
	one = pk->count == 1, tw = one ? sz - 2 * lft : sw;
	th = one ? sz - top - bot : sh, x = lft, y = top;
	for (tsz = 128; tsz < (tw > th ? tw : th) && tsz < 1024; tsz *= 2)
		;
	CG(TranslateCTM, 0, sz), CG(ScaleCTM, 1, -1);
	cl = CGColorCreateSRGB(0, 0, 0, 0.5);
	for (i = 0; i < pk->count; i++) {
		const char *f = pk->files[i];
		int ic = i >= pk->real;
		CGImageRef t = ic ? 0 : thumbnail(f, tsz);
		double iw, ih, sc, fr, fw, fh, ds;
		uint64_t r;
		if (!t) {
			void *pl = objc_autoreleasePoolPush();
			id fu = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id,
			             STR(f));
			id io = fu ? MSG1(id, MC("ISIcon", "alloc"),
			                  "initWithURL:", id, fu) :
			             nil;
			ds = tsz >= 32 ? 2.0 : 1.0;
			t = io ? render_isicon(io, tsz / ds, ds) : 0;
			MR(io), objc_autoreleasePoolPop(pl);
		}
		if (!t)
			continue;
		iw = (double)GW(t), ih = (double)GH(t);
		sc = fmin(1.0, fmin(tw / iw, th / ih)), fr = bdr / sc;
		fw = iw + 2 * fr, fh = ih + 2 * fr;
		r = fnv1a(f) * 6364136223846793005ULL + 1442695040888963407ULL;
		C0(SaveGState), CG(TranslateCTM, x + tw / 2.0, y + th / 2.0);
		CG(RotateCTM, (-8 + (int)((r >> 33) % 17)) * M_PI / 180.0);
		CG(ScaleCTM, sc, sc), CG(TranslateCTM, -fw / 2.0, -fh / 2.0);
		CG(SetShadowWithColor, CS(rad / 2.0, rad / 2.0), rad, cl);
		CG(BeginTransparencyLayer, 0);
		if (corners_opaque(t)) {
			CGPathRef pt = CGPathCreateWithRoundedRect(
				CGRectMake(0, 0, fw, fh), fr / 2, fr / 2, 0);
			CG(SetRGBFillColor, 1, 1, 1, 1), CG(AddPath, pt);
			C0(FillPath), CGPathRelease(pt);
		}
		C0(SaveGState), CG(TranslateCTM, fr, fr + ih);
		CG(ScaleCTM, 1, -1), CD(iw, ih, t), C0(RestoreGState);
		C0(EndTransparencyLayer), C0(RestoreGState), CGImageRelease(t);
		if (drew = 1, (x += sw + 1) > sz - lft - sw)
			x = lft, y += sh + 1;
	}
	CGColorRelease(cl), Z(drew, out = CGBitmapContextCreateImage(c));
	return CGContextRelease(c), out;
}
static struct entry *
efind(const char *p, int add)
{
	struct entry *e;
	uint64_t h;
	if (!p)
		return 0;
	for (e = ebkts[h = fnv1a(p) & (EB - 1)]; e; e = e->next)
		if (!strcmp(e->path, p))
			return e;
	if (!add || !(e = calloc(1, sizeof(*e))) || !(e->path = strdup(p)))
		return free(add ? e : 0), (struct entry *)0;
	return e->next = ebkts[h], ebkts[h] = e, ST(ecnt, ecnt + 1), e;
}
static void
eforget(struct entry *e)
{
	int i;
	for (i = 0; i < NB; i++)
		CR(e->reps[i]), e->reps[i] = 0;
	cbytes -= e->bytes, e->bytes = e->done = e->rmask = 0;
}
static void
evict(const char *keep, int by)
{
	while (by ? cbytes > (12u << 20) : ecnt > 4096) {
		struct entry *o = 0, *e, **l;
		size_t i;
		for (i = 0; i < EB; i++)
			for (e = ebkts[i]; e; e = e->next)
				if ((!by || e->bytes) &&
				    (!keep || strcmp(e->path, keep)) &&
				    (!o || e->used < o->used))
					o = e;
		if (!o)
			return;
		if (by)
			eforget(o), o->picked = 0;
		else {
			for (l = &ebkts[fnv1a(o->path) & (EB - 1)];
			     *l && *l != o; l = &(*l)->next)
				;
			Z(*l == o, (*l = o->next, ST(ecnt, ecnt - 1))),
				eforget(o);
			pick_free(&o->pick), free(o->sig), free(o->path);
			MR(o->icon), MR(o->base), free(o);
		}
	}
}
static void
mp_evict(void *ctx)
{
	size_t i;
	struct entry *e;
	(void)ctx;
	if (!LD(enabled))
		return;
	LK(lk);
	for (i = 0; i < EB; i++)
		for (e = ebkts[i]; e; e = e->next)
			eforget(e);
	ULK(lk);
}
static void
mp_done(void *ctx)
{
	dispatch_release((dispatch_source_t)ctx);
	GL(wg);
}
static void
mp_start(void)
{
	dispatch_source_t s;
	if (mpsrc)
		return;
	s = dispatch_source_create(
		DISPATCH_SOURCE_TYPE_MEMORYPRESSURE, 0,
		DISPATCH_MEMORYPRESSURE_WARN |
			DISPATCH_MEMORYPRESSURE_CRITICAL,
		dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
	if (!s)
		return;
	GE(wg);
	dispatch_set_context(s, s);
	dispatch_source_set_event_handler_f(s, mp_evict);
	dispatch_source_set_cancel_handler_f(s, mp_done);
	mpsrc = s;
	dispatch_resume(s);
}
static void
mp_stop(void)
{
	dispatch_source_t s = mpsrc;
	if (!s)
		return;
	mpsrc = 0;
	dispatch_source_cancel(s);
}
static uint64_t
dir_names_hash(const char *dir)
{
	uint64_t nm = 0;
	DIR *d = opendir(dir);
	struct dirent *e;
	int n = 0;
	if (!d)
		return 0;
	while ((e = readdir(d)) && n++ < 500)
		nm ^= e->d_name[0] != '.' ? fnv1a(e->d_name) : 0;
	return closedir(d), nm;
}
static char *
build_sig(uint64_t nm, const struct pick *pk)
{
	char b[512];
	size_t i, n = (size_t)SN(b, "%llx", (unsigned long long)nm);
	for (i = 0; i < pk->count && n + 1 < sizeof(b); i++) {
		struct stat st = { 0 };
		stat(pk->files[i], &st);
		n += (size_t)snprintf(b + n, sizeof(b) - n, " %lld.%ld.%ld",
		                      (long long)st.st_size,
		                      (long)st.st_mtimespec.tv_sec,
		                      (long)st.st_mtimespec.tv_nsec);
	}
	return strdup(b);
}
static void
reload_tree(id v, id seen)
{
	id r = MID(v, "nextResponder"), s;
	unsigned long i, n;
	if (mak4_responds(r, "reloadIconsInView"))
		return Z(!mak4_has(seen, r),
		         (mak4_add(seen, r), MV(r, "reloadIconsInView")));
	for (s = MID(v, "subviews"), i = 0, n = mak4_count(s); i < n; i++)
		reload_tree(mak4_at(s, i), seen);
}
static void
reload_views(void *ctx)
{
	void *pl;
	id seen, ws, c;
	unsigned long i, n;
	__atomic_store_n(&rpend, 0, __ATOMIC_RELAXED);
	if (ctx && !LD(enabled))
		return (void)GL(wg);
	pl = objc_autoreleasePoolPush();
	seen = MC("NSMutableSet", "set");
	ws = MID(MC("NSApplication", "sharedApplication"), "windows");
	for (i = 0, n = mak4_count(ws); i < n; i++)
		if ((c = MID(mak4_at(ws, i), "contentView")))
			reload_tree(c, seen);
	objc_autoreleasePoolPop(pl), Z(ctx, GL(wg));
}
static void
sched_reload(void)
{
	if (LD(enabled) && !__atomic_exchange_n(&rpend, 1, __ATOMIC_ACQ_REL))
		GE(wg), dispatch_after_f(dispatch_time(0, 150000000),
		                         dispatch_get_main_queue(), (void *)1,
		                         reload_views);
}
static void
job_work(void *raw)
{
	struct job *j = raw;
	int bi = j->bidx, pkd = 0, chg = 0;
	unsigned bit = 1u << bi;
	id base;
	struct pick pk = { 0 };
	uint64_t g = j->gen, nm = 0;
	char *sig = 0;
	CGImageRef im = 0, fld;
	struct entry *e;
	if (LK(lk), !(e = efind(j->path, 0)) || e->gen != g || (e->done & bit))
		return Z(e && e->gen == g, e->queued &= ~bit), (void)ULK(lk);
	if (base = MT(e->base), (pkd = e->picked) && !pick_copy(&pk, &e->pick))
		return e->queued &= ~bit, ULK(lk), MR(base);
	if (ULK(lk), !pkd)
		pk = choose_files(j->path, 0, &nm), sig = build_sig(nm, &pk);
	if (pk.count > 0 && (fld = base_icon(base, bi)))
		im = render_preview(&pk, fld, (int)bkts[bi]),
		CGImageRelease(fld);
	if (MR(base), LK(lk), !(e = efind(j->path, 0)) || e->gen != g)
		return CR(im), ULK(lk), pick_free(&pk), free(sig);
	if (!pkd) {
		if (!e->picked || !e->sig || !sig || strcmp(e->sig, sig))
			chg = e->rmask != 0, eforget(e);
		pick_free(&e->pick), e->pick = pk, memset(&pk, 0, sizeof(pk));
		free(e->sig), e->sig = sig, sig = 0, e->picked = 1;
		Z(!e->pick.count && (chg || e->rmask), (eforget(e), chg = 1));
	}
	cbytes += RBY(im) - RBY(e->reps[bi]);
	e->bytes += RBY(im) - RBY(e->reps[bi]);
	CR(e->reps[bi]), e->reps[bi] = im;
	e->rmask = im ? (e->rmask | bit) : (e->rmask & ~bit);
	e->done |= bit, e->queued &= ~bit, chg = chg || im != 0;
	evict(j->path, 1), ULK(lk), pick_free(&pk), free(sig), AA(rcnt, 1);
	Z(chg, sched_reload());
}
static void
job_run(void *raw)
{
	struct job *j = raw;
	void *pl;
	dispatch_semaphore_wait(wsem, DISPATCH_TIME_FOREVER), AA(wjobs, -1);
	if (LD(enabled)) {
		AA(wbusy, 1), pl = objc_autoreleasePoolPush();
		if (mak4_try(job_work, j)) {
			struct entry *e;
			LK(lk), e = efind(j->path, 0);
			Z(e && e->gen == j->gen,
			  e->queued &= ~(1u << j->bidx));
			ULK(lk);
		}
		objc_autoreleasePoolPop(pl), AA(wbusy, -1);
	}
	dispatch_semaphore_signal(wsem), free(j->path), free(j);
}
static void
qjob(struct entry *e, int bi)
{
	unsigned bit = 1u << bi;
	struct job *j;
	if ((e->done & bit) || (e->queued & bit) || !(j = malloc(sizeof(*j))))
		return;
	if (!(j->path = strdup(e->path)))
		return free(j);
	j->bidx = bi, j->gen = e->gen, e->queued |= bit, AA(wjobs, 1);
	GA(wg, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), j, job_run);
}
static int
watch_ignored(const char *p)
{
	size_t hl = 0;
	const char *hm = cached_home(&hl);
	if (!strcmp(p, "/tmp") || !strncmp(p, "/tmp/", 5) ||
	    !strcmp(p, "/private") || !strncmp(p, "/private/", 9) ||
	    strstr(p, "/."))
		return 1;
	if (hm && !strncmp(p, hm, hl) && !strncmp(p + hl, "/Library", 8) &&
	    (p[hl + 8] == '\0' || p[hl + 8] == '/'))
		return 1;
	return 0;
}
static void
changed(ConstFSEventStreamRef st, void *ctx, size_t n, void *paths,
        const FSEventStreamEventFlags *fl, const FSEventStreamEventId *ids)
{
	char **list = (char **)paths, p[PATH_MAX];
	size_t i, l;
	int inv = 0;
	(void)st, (void)ctx, (void)fl, (void)ids;
	if (!LD(enabled) || !LD(ecnt))
		return;
	for (i = 0; LD(enabled) && i < n; i++) {
		struct pick pk;
		uint64_t g;
		char *sig;
		struct entry *e;
		SN(p, "%s", list[i]);
		for (l = strlen(p); l > 1 && p[l - 1] == '/'; p[--l] = 0)
			;
		LK(lk), e = efind(p, 0);
		if (!e || watch_ignored(p)) {
			ULK(lk);
			continue;
		}
		if (!e->picked) {
			if (e->queued)
				e->queued = 0, e->gen = ++gen, inv = 1;
			ULK(lk);
			continue;
		}
		if (!pick_copy(&pk, &e->pick)) {
			ULK(lk);
			continue;
		}
		g = e->gen, ULK(lk), sig = build_sig(dir_names_hash(p), &pk);
		pick_free(&pk), LK(lk), e = efind(p, 0);
		if (e && e->picked && e->gen == g &&
		    (!e->sig || !sig || strcmp(e->sig, sig))) {
			pick_free(&e->pick);
			free(e->sig), e->sig = 0;
			e->done = e->picked = e->queued = 0;
			e->gen = ++gen, inv = 1;
		}
		ULK(lk), free(sig);
	}
	Z(inv, sched_reload());
}
static int
start_root_watch(void)
{
	char lp[PATH_MAX];
	CFStringRef ls = 0;
	const void *xs[4] = { CFSTR("/private"), CFSTR("/System"),
	                      CFSTR("/dev"), 0 };
	CFIndex nx = 3;
	CFArrayRef ex;
	const char *hm;
	size_t hl = 0;
	int ok = 1;
	LK(watch_lk);
	if (LD(enabled) && !mak4_folder_watch_active(&fwatch)) {
		hm = cached_home(&hl);
		if (hm &&
		    SN(lp, "%s/Library", hl > 1 ? hm : "") < (int)sizeof(lp) &&
		    (ls = CFS(lp)))
			xs[nx++] = ls;
		ex = CFArrayCreate(0, xs, nx, &kCFTypeArrayCallBacks);
		ok = ex && folder_watch_start(&fwatch, CFSTR("/"), changed,
		                              1.5, 0, ex);
		CR(ex), CR(ls);
	}
	ULK(watch_lk);
	return ok;
}
static int
is_local_path(const char *p)
{
	struct stat st;
	struct statfs fs;
	int i, loc;
	if (!p || !*p || stat(p, &st))
		return 0;
	LK(lk);
	for (i = 0; i < DEV_CAP; i++)
		if (dev_cache[i].valid && dev_cache[i].dev == st.st_dev)
			return loc = dev_cache[i].local, ULK(lk), loc;
	ULK(lk);
	if (statfs(p, &fs))
		return 0;
	loc = (fs.f_flags & MNT_LOCAL) != 0;
	LK(lk);
	for (i = 0; i < DEV_CAP; i++)
		if (dev_cache[i].valid && dev_cache[i].dev == st.st_dev)
			return dev_cache[i].local = loc, ULK(lk), loc;
	i = (int)(dev_pos++ % DEV_CAP);
	dev_cache[i].dev = st.st_dev, dev_cache[i].local = loc;
	dev_cache[i].valid = 1;
	return ULK(lk), loc;
}
static id
preview_image(id self, SEL cmd, id desc)
{
	const char *p = mak4_cstr(mak4_assoc(self, &pkey));
	CGSize sz = MSG(CGSize, desc, "size");
	double sc = MD(desc, "scale");
	CGImageRef sn[NB] = { 0 };
	int any = 0, added = 0, i;
	id im;
	if ((void)cmd, GE(wg), p && LD(enabled)) {
		struct entry *e;
		LK(lk);
		if (!(e = efind(p, 0)) && (e = efind(p, 1)))
			e->icon = MT(self), e->gen = ++gen, e->used = ++uclk,
			e->base = MT(mak4_assoc(self, &bkey)), evict(p, 0),
			e = efind(p, 0), added = e != 0;
		if (e) {
			double px = fmax(sz.width, sz.height) * sc;
			int bi, rdy;
			for (i = 0; i < NB && px > (double)bkts[i]; i++)
				;
			bi = i < NB ? i : NB - 1, e->used = ++uclk;
			Z(!(rdy = (e->done & (1u << bi)) != 0), qjob(e, bi));
			if (e->rmask && !(rdy && !e->reps[bi]))
				for (i = 0; i < NB; i++)
					Z(e->reps[i],
					  (sn[i] = GR(e->reps[i]), any = 1));
		}
		ULK(lk);
		Z(added && LD(enabled) && !LD(fwatch.stream),
		  start_root_watch());
	}
	im = render_folder(any ? sn : 0, any ? nil : self, desc);
	for (i = 0; any && i < NB; i++)
		CR(sn[i]);
	return GL(wg), im;
}
static id
icon_for_url(id icon, id u)
{
	const char *p = u ? mak4_utf8(MID(u, "path")) : "";
	struct entry *e;
	id r, ic;
	int added = 0;
	if (!*p)
		return icon;
	LK(lk);
	if ((e = efind(p, 0))) {
		MR(icon), e->used = ++uclk, e->gen = e->gen ? e->gen : ++gen;
		return r = MT(e->icon), ULK(lk), r;
	}
	ULK(lk);
	if (!is_local_path(p))
		return icon;
	LK(lk);
	if (!(e = efind(p, 0))) {
		if (!phold) {
			id imgs = mak4_arr();
			CGImageRef cg = base_icon(icon, 3);
			id im = cg ? MSG2(id, MC("IFImage", "alloc"),
			                  "initWithCGImage:scale:", CGImageRef,
			                  cg, double, 2) :
			             nil;
			Z(im, (mak4_add(imgs, im), MR(im))), CR(cg);
			phold = MID(imgs, "copy");
		}
		ic = MSG1(id, MC("ISIcon", "alloc"), "initWithImages:", id,
		          phold);
		if (!ic || !(e = efind(p, 1)))
			return MR(ic), ULK(lk), icon;
		object_setClass(e->icon = ic, icls), e->base = icon;
		AS(ic, &pkey, STR(p)), AS(ic, &bkey, icon), added = 1;
	} else
		MR(icon);
	e->used = ++uclk, e->gen = e->gen ? e->gen : ++gen;
	r = MT(e->icon), evict(p, 0), ULK(lk);
	Z(added && LD(enabled) && !LD(fwatch.stream), start_root_watch());
	return r;
}
static int
install_hooks(void)
{
	Class bag = GC("ISImageBagIcon");
	if (!GC("ISIconFactory") || !bag || !GC("IFImage"))
		return 0;
	if (!icls) {
		char nm[64];
		SN(nm, "MAK4FolderPreviewIcon_%lx",
		   (unsigned long)(uintptr_t)&install_hooks);
		if (!(icls = objc_allocateClassPair(bag, nm, 0)))
			return 0;
		objc_registerClassPair(icls);
	}
	bag_reg(bag, icls);
	bag_upd(icls, bag, (IMP)preview_image, 0);
	return mak4_folder_factory_install(icon_for_url, wg);
}
__attribute__((constructor)) static void
init_preview(void)
{
	wg = dispatch_group_create(), wsem = dispatch_semaphore_create(4);
	inst = install_hooks();
}
__attribute__((destructor)) static void
fini_preview(void)
{
	size_t i;
	int j;
	for (i = 0; i < EB; i++) {
		struct entry *e, *nx;
		for (e = ebkts[i]; e; e = nx)
			nx = e->next, eforget(e), pick_free(&e->pick),
			free(e->sig), free(e->path), MR(e->icon), MR(e->base),
			free(e);
	}
	for (MR(phold), free(aroot), j = 0; j < UTI_CAP; j++)
		Z(uti_cache[j].occupied, CR(uti_cache[j].uti));
	art_clear();
	Z(wsem, dispatch_release(wsem));
	if (mpsrc)
		dispatch_source_cancel(mpsrc), mpsrc = 0;
	else
		Z(wg, dispatch_release(wg));
}
static int
ready_to_unload(void)
{
	return !LD(enabled) && !mak4_folder_factory_attached() &&
	       (!icls || bag_upd(icls, class_getSuperclass(icls), 0, 0));
}
static void
runtime_release(void)
{
	size_t i;
	struct entry *e;
	ST(enabled, 0), mp_stop(), bag_upd(0, GC("ISImageBagIcon"), 0, 1);
	LK(watch_lk), mak4_folder_watch_stop(&fwatch, wg), ULK(watch_lk);
	art_clear(), LK(lk);
	for (i = 0; i < EB; i++)
		for (e = ebkts[i]; e; e = e->next)
			eforget(e), e->picked = e->queued = 0, e->gen = ++gen;
	MR(phold), phold = nil, memset(dev_cache, 0, sizeof(dev_cache));
	ULK(lk), mak4_folder_factory_restore(), reload_views(0);
	Z(!mak4_folder_factory_attached(),
	  mak4_port_unload(wg, ready_to_unload));
}
static void
handle_work(void *raw)
{
	struct hctx *c = raw;
	const char *cmd = c->argc > 0 ? c->argv[0] : "";
	size_t wp = 0, sn, by, i;
	struct entry *e;
	if (c->argc != 1 && !(c->argc == 2 && !strcmp(cmd, "set")))
		HE("usage: set ROOT|restore|verify");
	Z(!strcmp(cmd, "set") && !mak4_folder_factory_active(),
	  inst = install_hooks());
	if (strcmp(cmd, "restore") && (!inst || !mak4_folder_factory_active()))
		HE("Folder preview hook is not installed in this Finder");
	if (!strcmp(cmd, "restore"))
		return runtime_release(),
		       c->rc = 0,
		       (void)mak4_port_buf_printf(
			       c->out, "PASS: Finder folder previews off; "
				       "folders show their own icons.\n");
	if (!strcmp(cmd, "set")) {
		const char *root = c->argv[1], *hm = cached_home(0);
		char p[PATH_MAX], d[PATH_MAX];
		if (c->argc != 2 || !root || root[0] != '/' ||
		    strlen(root) >= PATH_MAX ||
		    (aroot ? strcmp(aroot, root) : !(aroot = strdup(root))))
			HE("Cannot load selected folder artwork");
		if (!LD(art_ready) && hm &&
		    SN(p, "%s/Library/Application Support/mak4/on/icon-theme",
		       hm) < (int)sizeof(p) &&
		    !access(p, F_OK) &&
		    mak4_asset_dir(aroot, "icons", d, sizeof(d))) {
			for (i = 0; i < NB; i++)
				if (SN(p, "%s/places/folder/%u.png", d,
				       bkts[i]) >= (int)sizeof(p) ||
				    access(p, R_OK))
					HE("Cannot load folder artwork");
			LK(art_lk), SN(art_dir, "%s", d), ULK(art_lk);
			ST(art_ready, 1);
		}
		mg = wg, bag_upd(icls, GC("ISImageBagIcon"), (IMP)migrated, 1);
		if (!LD(enabled)) {
			ST(enabled, 1), mp_start();
			if (LD(ecnt) && !start_root_watch()) {
				ST(enabled, 0), mp_stop();
				HE("Cannot watch folder changes");
			}
		}
		reload_views(0);
	} else if (!strcmp(cmd, "verify")) {
		if (!LD(enabled))
			HE("Folder previews are off in this Finder");
	} else
		return (void)mak4_port_buf_printf(
			c->out, "ERROR: Unknown command: %s\n", cmd);
	for (LK(lk), i = 0; i < EB; i++)
		for (e = ebkts[i]; e; e = e->next)
			wp += e->rmask != 0;
	sn = ecnt, by = cbytes, ULK(lk), c->rc = 0;
	mak4_port_buf_printf(c->out,
	                     "PASS: Finder draws folder previews (%zu folders "
	                     "seen, %zu with previews, %zu MiB cached, %lu "
	                     "renders, %zu waiting, %u workers).\n",
	                     sn, wp, by >> 20,
	                     __atomic_load_n(&rcnt, __ATOMIC_RELAXED),
	                     LD(wjobs), LD(wbusy));
}
static int
runtime_handle(int argc, const char *const *argv, struct mak4_port_buf *out)
{
	struct hctx c = { argc, 1, argv, out };
	return mak4_try(handle_work, &c) ?
	               mak4_port_reply(out, 1,
	                               "ERROR: unexpected exception\n") :
	               c.rc;
}
