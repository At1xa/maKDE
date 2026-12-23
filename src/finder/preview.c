#include <CommonCrypto/CommonDigest.h>
#include <CoreServices/CoreServices.h>
#include <ImageIO/ImageIO.h>
#include <ctype.h>
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
struct _malloc_zone_t;
extern size_t malloc_zone_pressure_relief(struct _malloc_zone_t *, size_t);
#include "../asset-path.h"
#include "../digest.h"
#include "../dock/asset-stamp.h"
#include "../image.h"
#include "../inject/unload.h"
#include "../objc-hook.h"
#include "../objc.h"
#define MKD_PORT_ASYNC 1
#include "../dock/port.h"
#include "preview.h"
#include "../util.h"
extern char ***_NSGetEnviron(void);
extern const CFStringRef kQLThumbnailOptionIconModeKey;
extern CGImageRef QLThumbnailImageCreate(CFAllocatorRef, CFURLRef, CGSize,
                                         CFDictionaryRef);
#define NB 6
#define EB 512
#define UTI_CAP 128
#define DEV_CAP 16
#define EK_PREV 1u
#define EK_IMG 2u
#define EK_AUD 4u
#define EK_MOV 8u
#define EK_VLIST 16u
#define SN(b, ...) snprintf((b), sizeof(b), __VA_ARGS__)
#define RBY(r) ((r) ? CGImageGetBytesPerRow(r) * CGImageGetHeight(r) : 0)
#define CG(f, ...) CGContext##f(c, __VA_ARGS__)
#define C0(f) CGContext##f(c)
#define FS(f, ...) FSEventStream##f(__VA_ARGS__)
#define path_url(p)                                                    \
        CFURLCreateFromFileSystemRepresentation(0, (const UInt8 *)(p), \
                                                (CFIndex)strlen(p), 0)
#define make_dict(k, v, n)                                             \
        CFDictionaryCreate(0, k, v, n, &kCFTypeDictionaryKeyCallBacks, \
                           &kCFTypeDictionaryValueCallBacks)
#define FO(i) mkd_hook_active(&fhooks[i])
#define HE(m) return (void)mkd_port_buf_printf(c->out, "ERROR: " m "\n")
#define Z(c, e) ((c) ? (void)(e) : (void)0)
#define EQ(a, b) (!strcmp((a), (b)))
#define RV(c, v) \
        if (c)   \
        return (v)
#define CT(c)  \
        if (c) \
        continue
#define FOR_E(i, e)                    \
        for ((i) = 0; (i) < EB; (i)++) \
                for ((e) = ebkts[i]; (e); (e) = (e)->next)
#define HOME() (pthread_once(&env_once, init_env), home_buf[0] ? home_buf : 0)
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
	unsigned kind;
	int occupied;
};
struct hctx {
	int argc, rc;
	const char *const *argv;
	struct mkd_port_buf *out;
};
struct entry {
	char *path, *sig;
	id icon;
	CGImageRef reps[NB];
	size_t bytes;
	unsigned done, queued, rmask;
	struct pick pick;
	int picked;
	uint64_t gen;
	struct entry *next, *lru_prev, *lru_next;
};
static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER,
		       uti_lock = PTHREAD_MUTEX_INITIALIZER,
		       art_lk = PTHREAD_MUTEX_INITIALIZER,
		       watch_lk = PTHREAD_MUTEX_INITIALIZER,
		       sleep_lk = PTHREAD_MUTEX_INITIALIZER;
static struct entry *ebkts[EB], *lru_head, *lru_tail;
static size_t ecnt, cbytes, wjobs, home_len;
static uint64_t gen, idle_gen, idle_armed;
enum {
	FP_SLEEP_SYS = 1U << 0,
	FP_SLEEP_SCR = 1U << 1,
	FP_SLEEP_SESS = 1U << 2,
	FP_SLEEP_LOCK = 1U << 3
};
static int enabled, rpend, inst, art_ready, wstart, sleep_dist_on;
static unsigned sleep_mask;
static Class sleep_cls;
static id sleep_obs;
static struct mkd_asset_stamp art_stamp;
static unsigned wbusy, dev_pos;
static unsigned long rcnt;
static dispatch_group_t wg, mg, fgrp;
static dispatch_semaphore_t wsem;
static dispatch_source_t mpsrc, idlesrc;
static Class icls, gfold_cls, type_cls;
static id phold, gbase, (*fcb)(id, id);
static struct uti_ent uti_cache[UTI_CAP];
static struct {
	dev_t dev;
	int local, valid;
} dev_cache[DEV_CAP];
static struct mkd_folder_watch fwatch;
static const char pkey;
static char ttool[PATH_MAX], art_dir[PATH_MAX], home_buf[PATH_MAX], *aroot;
static pthread_once_t env_once = PTHREAD_ONCE_INIT;
static CGImageRef art[NB];
static struct mkd_hook fhooks[3];
static void
init_env(void)
{
	const char *h = getenv("HOME"), *sl;
	Dl_info di;
	size_t l;
	if (h && h[0] == '/' &&
	    SN(home_buf, "%s", h) < (int)sizeof(home_buf)) {
		for (l = strlen(home_buf); l > 1 && home_buf[l - 1] == '/';
		     home_buf[--l] = 0)
			;
		home_len = l;
	}
	Z(dladdr((void *)&init_env, &di) && di.dli_fname &&
	          (sl = strrchr(di.dli_fname, '/')),
	  SN(ttool, "%.*s/mkd-thumbnail", (int)(sl - di.dli_fname),
	     di.dli_fname));
	Z(access(ttool, X_OK), (ttool[0] = 0));
}
static uint64_t
fnv1a(const char *s)
{
	uint64_t h = 14695981039346656037ULL;
	for (; *s; s++)
		h = (h ^ (unsigned char)*s) * 1099511628211ULL;
	return h;
}
int
mkd_folder_watch_active(const struct mkd_folder_watch *w)
{
	return __atomic_load_n(&w->stream, __ATOMIC_ACQUIRE) != 0;
}
static int
folder_watch_start(struct mkd_folder_watch *w, CFStringRef p,
                   FSEventStreamCallback cb, CFTimeInterval lat,
                   FSEventStreamCreateFlags fl, CFArrayRef excl)
{
	const void *v = p;
	CFArrayRef a;
	FSEventStreamRef s;
	dispatch_queue_t q;
	RV(__atomic_load_n(&w->stream, __ATOMIC_ACQUIRE), 1);
	if (!(a = CFArrayCreate(0, &v, 1, &kCFTypeArrayCallBacks)))
		return 0;
	s = FS(Create, 0, cb, 0, a, kFSEventStreamEventIdSinceNow, lat, fl);
	RV((CFRelease(a), !s), 0);
	Z(excl, FS(SetExclusionPaths, s, excl));
	if (!(q = dispatch_queue_create(
		      "org.makde.folderpreview.watch",
		      dispatch_queue_attr_make_with_qos_class(
			      DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0))))
		return FS(Release, s), 0;
	FS(SetDispatchQueue, s, q);
	RV(!FS(Start, s),
	   (FS(Invalidate, s), FS(Release, s), dispatch_release(q), 0));
	w->queue = q;
	__atomic_store_n(&w->stream, s, __ATOMIC_RELEASE);
	return 1;
}
void
mkd_folder_watch_stop(struct mkd_folder_watch *w, dispatch_group_t d)
{
	FSEventStreamRef s = __atomic_load_n(&w->stream, __ATOMIC_ACQUIRE);
	Z(s, (__atomic_store_n(&w->stream, 0, __ATOMIC_RELEASE), FS(Stop, s),
	      FS(Invalidate, s), FS(Release, s)));
	Z(w->queue, (Z(d, dispatch_group_async_f(d, w->queue, 0,
	                                         (dispatch_function_t)free)),
	             dispatch_release(w->queue), w->queue = 0));
}
int
mkd_folder_factory_generic(id ic)
{
	Class g, t;
	const char *n;
	if (!ic)
		return 0;
	g = __atomic_load_n(&gfold_cls, __ATOMIC_ACQUIRE);
	if (!g && (g = objc_getClass("ISGenericFolderIcon")))
		__atomic_store_n(&gfold_cls, g, __ATOMIC_RELEASE);
	t = __atomic_load_n(&type_cls, __ATOMIC_ACQUIRE);
	if (!t && (t = objc_getClass("ISTypeIcon")))
		__atomic_store_n(&type_cls, t, __ATOMIC_RELEASE);
	return (g && MSG1(BOOL, ic, "isKindOfClass:", Class, g)) ||
	       (t && object_getClass(ic) == t &&
	        (n = mkd_cstr(MID(ic, "type"))) &&
	        !strcmp(n, "public.folder"));
}
#define FH(nm, dl, fn, i, ...)                                      \
        static id nm dl                                             \
        {                                                           \
                id ic;                                              \
                dispatch_group_enter(fgrp),                         \
                        ic = ((fn)fhooks[i].original)(__VA_ARGS__); \
                if (u && MB(u, "isFileURL") &&                      \
                    mkd_folder_factory_generic(ic))                \
                        ic = fcb(ic, u);                            \
                return dispatch_group_leave(fgrp), ic;              \
        }
FH(f_p, (id s, SEL c, id u), id (*)(id, SEL, id), 0, s, c, u)
FH(f_o, (id s, SEL c, id u, uint64_t f), id (*)(id, SEL, id, uint64_t), 1, s,
   c, u, f)
FH(f_c, (id s, SEL c, id u, id g), id (*)(id, SEL, id, id), 2, s, c, u, g)
int
mkd_folder_factory_active(void)
{
	return FO(0) && FO(1) && FO(2);
}
static int
mkd_folder_factory_attached(void)
{
	return FO(0) || FO(1) || FO(2);
}
int
mkd_folder_factory_install(id (*cb)(id, id), dispatch_group_t g)
{
	static const struct mkd_hook_desc d[3] = {
		{ "ISIconFactory", "initWithURL:", "@24@0:8@16", 0, 0,
		  (IMP)f_p },
		{ "ISIconFactory", "initWithURL:options:", "@32@0:8@16Q24", 0,
		  0, (IMP)f_o },
		{ "ISIconFactory", "initWithURL:iconConfiguration:",
		  "@32@0:8@16@24", 0, 0, (IMP)f_c }
	};
	Class tc = objc_getClass("ISTypeIcon");
	__atomic_store_n(&gfold_cls, objc_getClass("ISGenericFolderIcon"),
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&type_cls, tc, __ATOMIC_RELEASE);
	return cb && g && mkd_method(tc, "type", "@16@0:8", 0) ?
	               (fcb = cb, fgrp = g,
	                mkd_hook_table_install(fhooks, d, 3)) :
	               0;
}
void
mkd_folder_factory_restore(void)
{
	mkd_hook_table_remove(fhooks, 3);
}
static CGImageRef
art_get(int bi)
{
	CGImageRef im;
	char p[PATH_MAX];
	RV(!__atomic_load_n(&art_ready, __ATOMIC_ACQUIRE) || bi < 0 ||
	           bi >= NB,
	   0);
	pthread_mutex_lock(&art_lk);
	Z(!art[bi] && art_dir[0] &&
	          SN(p, "%s/places/folder/%u.png", art_dir, bkts[bi]) <
	                  (int)sizeof(p),
	  art[bi] = mkd_image_load(p));
	return im = art[bi] ? CGImageRetain(art[bi]) : 0,
	       pthread_mutex_unlock(&art_lk), im;
}
static void
art_trim(int from)
{
	int j;
	Z(!from, __atomic_store_n(&art_ready, 0, __ATOMIC_RELEASE));
	pthread_mutex_lock(&art_lk);
	for (j = from; j < NB; j++) {
		mkd_rel((id)art[j]);
		art[j] = 0;
	}
	Z(!from, art_dir[0] = 0);
	pthread_mutex_unlock(&art_lk);
}
static id
mk_ifimg(CGImageRef cg, double sc)
{
	id o = cg ? MSG2(id, MC("IFImage", "alloc"),
	                 "initWithCGImage:scale:", CGImageRef, cg, double,
	                 sc) :
	            nil;
	mkd_rel((id)cg);
	return o;
}
static CGImageRef
render_isicon(id ic, double pt, double sc)
{
	id d = MSG2(id, MC("ISImageDescriptor", "alloc"),
	            "initWithSize:scale:", CGSize, CGSizeMake(pt, pt), double,
	            sc),
	   im = d ? MSG1(id, ic, "imageForDescriptor:", id, d) : nil;
	CGImageRef cg;
	Z(d && (!im || MB(im, "placeholder")),
	  im = MSG1(id, ic, "generateImageWithDescriptor:", id, d));
	cg = im ? MSG(CGImageRef, im, "CGImage") : 0;
	return MV(d, "release"), cg ? CGImageRetain(cg) : 0;
}
static CGImageRef
base_icon(id b, int i)
{
	CGImageRef g = art_get(i);
	return g ? g : (b ? render_isicon(b, bkts[i] / 2.0, 2) : 0);
}
static id
render_folder(const CGImageRef *im, id s, id d)
{
	CGSize sz = MSG(CGSize, d, "size");
	double sc = MD(d, "scale"), sw = sz.width * sc, sh = sz.height * sc,
	       br = 0, r;
	size_t w, h, i, n = NB;
	CGImageRef b = 0, res = 0, owned = 0, g;
	CGContextRef c;
	id a = nil;
	RV(!(sc > 0 && sw > 0 && sh > 0 && sw <= 4096 && sh <= 4096), nil);
	w = (size_t)ceil(sw);
	h = (size_t)ceil(sh);
	if (!im && __atomic_load_n(&art_ready, __ATOMIC_ACQUIRE)) {
		for (i = 0; i + 1 < NB && bkts[i] < (w > h ? w : h); i++)
			;
		b = owned = art_get((int)i);
	}
	if (!b) {
		Z(!im, n = mkd_count((a = MID(s, "images"))));
		for (i = 0; i < n; i++)
			Z((g = im ? im[i] :
			            MSG(CGImageRef, mkd_at(a, i),
			                "CGImage")) &&
			          CGImageGetWidth(g) && CGImageGetHeight(g) &&
			          (r = fmin((double)CGImageGetWidth(g) / w,
			                    (double)CGImageGetHeight(g) / h),
			           !b || (r >= 1 ? (br < 1 || r < br) :
			                           r > br)),
			  (b = g, br = r));
	}
	RV(!b, (mkd_rel((id)owned), nil));
	if (CGImageGetWidth(b) == w && CGImageGetHeight(b) == h)
		res = CGImageRetain(b);
	else if ((c = mkd_bitmap_ctx(w, h, 0, 0))) {
		CG(SetInterpolationQuality, kCGInterpolationHigh);
		CG(DrawImage, CGRectMake(0, 0, (CGFloat)w, (CGFloat)h), b);
		res = CGBitmapContextCreateImage(c);
		CGContextRelease(c);
	}
	mkd_rel((id)owned);
	return mkd_ar(mk_ifimg(res, sc));
}
static id
migrated(id s, SEL c, id d)
{
	id m;
	(void)c;
	dispatch_group_enter(mg);
	m = render_folder(0, s, d);
	dispatch_group_leave(mg);
	return m;
}
static void
bag_reg(Class bag, Class cls)
{
	const void *k = sel_registerName("mkd.folderPreview.classes");
	void *pl;
	id s;
	if (!bag || !cls)
		return;
	pl = objc_autoreleasePoolPush();
	if (!(s = mkd_assoc((id)bag, k))) {
		s = MC("NSMutableSet", "set");
		objc_setAssociatedObject((id)bag, k, s,
		                         OBJC_ASSOCIATION_RETAIN);
	}
	Z(s, mkd_add(s, (id)cls));
	objc_autoreleasePoolPop(pl);
}
static int
bag_upd(Class cls, Class bag, IMP imp, int sc)
{
	void *pl;
	id s, arr = nil;
	unsigned long n = 1, i;
	unsigned j;
	RV(!bag, 0);
	pl = objc_autoreleasePoolPush();
	if (sc)
		s = mkd_assoc((id)bag,
		               sel_registerName("mkd.folderPreview.classes")),
		arr = s ? MID(s, "allObjects") : nil, n = mkd_count(arr);
	for (i = 0; i < n; i++) {
		Class c = sc ? (Class)mkd_at(arr, i) : cls;
		CT(!c ||
		   (sc && (class_getSuperclass(c) != bag ||
		           (imp &&
		            (c == cls ||
		             strncmp(class_getName(c), "MKDFolderPreviewIcon_",
		                     sizeof("MKDFolderPreviewIcon_") - 1))))));
		for (j = 0; j < 2; j++) {
			SEL sl = sel_registerName(psels[j]);
			Method o = class_getInstanceMethod(bag, sl),
			       m = class_getInstanceMethod(c, sl);
			IMP oi = o ? method_getImplementation(o) : 0;
			RV(!o, (objc_autoreleasePoolPop(pl), 0));
			Z(!sc || (m && method_getImplementation(m) ==
			                       (imp ? oi : (IMP)migrated)),
			  class_replaceMethod(c, sl, imp ? imp : oi,
			                      method_getTypeEncoding(o)));
		}
	}
	objc_autoreleasePoolPop(pl);
	return 1;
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
	memset(d, 0, sizeof(*d));
	d->real = s->real;
	for (i = 0; i < s->count; i++, d->count++)
		if (!(d->files[i] = strdup(s->files[i]))) {
			pick_free(d);
			return 0;
		}
	return 1;
}
static const char *
file_ext(const char *p)
{
	const char *s = strrchr(p, '/'), *b = s ? s + 1 : p,
		   *d = strrchr(b, '.');
	return d && d != b ? d : "";
}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static unsigned
ext_kind(const char *e)
{
	static const CFStringRef ts[10] = {
		CFSTR("public.image"),
		CFSTR("public.audio"),
		CFSTR("public.movie"),
		CFSTR("public.audiovisual-content"),
		CFSTR("com.adobe.pdf"),
		CFSTR("com.adobe.postscript"),
		CFSTR("com.adobe.encapsulated-postscript"),
		CFSTR("public.font"),
		CFSTR("org.idpf.epub-container"),
		CFSTR("org.oasis-open.opendocument")
	};
	char b[20], low[32];
	size_t l = e ? strlen(e) : 0, i;
	unsigned k = 0, m = 0;
	int slot = -1;
	CFStringRef tag, u;
	if (l >= 2 && l < sizeof(uti_cache[0].ext)) {
		for (i = 0; i < l; i++)
			low[i] = (char)tolower((unsigned char)e[i]);
		low[l] = 0;
		slot = (int)(fnv1a(low) & (UTI_CAP - 1));
		pthread_mutex_lock(&uti_lock);
		if (uti_cache[slot].occupied &&
		    !strcmp(uti_cache[slot].ext, low)) {
			k = uti_cache[slot].kind;
			pthread_mutex_unlock(&uti_lock);
			return k;
		}
		pthread_mutex_unlock(&uti_lock);
	}
	if (l && l + 3 <= sizeof(b)) {
		for (b[0] = ' ', i = 0; i < l; i++)
			b[i + 1] = (char)tolower((unsigned char)e[i]);
		b[l + 1] = ' ';
		b[l + 2] = 0;
		if (strstr(" .mkv .webm .avi .flv .wmv .ogv .mpg .mpeg .ts "
		           ".m2ts .3gp .vob ",
		           b))
			k |= EK_VLIST | EK_PREV;
	}
	if (slot >= 0) {
		tag = CFStringCreateWithCString(0, low + 1,
		                                kCFStringEncodingUTF8);
		u = tag ? UTTypeCreatePreferredIdentifierForTag(
				  kUTTagClassFilenameExtension, tag, 0) :
		          0;
		if (tag)
			CFRelease(tag);
		if (u) {
			for (i = 0; i < 10; i++)
				if (UTTypeConformsTo(u, ts[i]))
					m |= 1u << i;
			if (m && !UTTypeConformsTo(u, CFSTR("public.text")) &&
			    !CFStringHasPrefix(u, CFSTR("dyn.")))
				k |= EK_PREV;
			k |= (m & 7u) << 1;
			CFRelease(u);
		}
		pthread_mutex_lock(&uti_lock);
		SN(uti_cache[slot].ext, "%s", low);
		uti_cache[slot].kind = k;
		uti_cache[slot].occupied = 1;
		pthread_mutex_unlock(&uti_lock);
	}
	return k;
}
#define ext_in_video_list(e) ((ext_kind(e) & EK_VLIST) != 0)
#define is_previewable(f) ((ext_kind(file_ext(f)) & EK_PREV) != 0)
static void
free_media_buf(void *info, const void *data, size_t size)
{
	(void)data, (void)size, free(info);
}
static CGImageRef
media_thumbnail(const char *file, int mx, int cov)
{
	char tool[PATH_MAX], mb[32], *av[5] = { tool, cov ? "-c" : (char *)file,
	                                        cov ? (char *)file : mb,
	                                        cov ? mb : 0, 0 };
	int hd = 0, p[2], rc, st = 0, fl = 0;
	unsigned w = 0, h = 0;
	size_t len = 0, cap = 0, nx;
	unsigned char *d = 0, *g;
	posix_spawn_file_actions_t fa;
	posix_spawnattr_t at;
	pid_t pid;
	void *pr, *cs, *im;
	pthread_once(&env_once, init_env);
	pthread_mutex_lock(&lk);
	SN(tool, "%s", ttool);
	pthread_mutex_unlock(&lk);
	RV(tool[0] != '/' || pipe(p), 0);
	SN(mb, "%d", mx);
	posix_spawn_file_actions_init(&fa);
	posix_spawn_file_actions_adddup2(&fa, p[1], 1);
	posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", 1, 0);
	posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", 0, 0);
	posix_spawnattr_init(&at);
	posix_spawnattr_setflags(&at, 0x4000);
	rc = posix_spawn(&pid, av[0], &fa, &at, av, *_NSGetEnviron());
	posix_spawnattr_destroy(&at);
	posix_spawn_file_actions_destroy(&fa);
	RV((close(p[1]), rc), (close(p[0]), (CGImageRef)0));
	{
		uint64_t dl = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) +
		              5000000000ULL;
		while (!fl) {
			struct pollfd pfd = { p[0], POLLIN, 0 };
			uint64_t now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
			int prc, to;
			ssize_t n;
			if (now >= dl) {
				fl = 1;
				break;
			}
			to = (int)((dl - now + 999999ULL) / 1000000ULL);
			prc = poll(&pfd, 1, to);
			if (prc < 0 && errno == EINTR)
				continue;
			if (prc <= 0) {
				fl = 1;
				break;
			}
			if (len == cap &&
			    ((nx = cap ? cap * 2 : 65536) > (64u << 20) ||
			     !(g = realloc(d, nx + 1)) ||
			     (d = g, cap = nx, 0))) {
				fl = 1;
				break;
			}
			n = read(p[0], d + len, cap - len);
			if (n > 0)
				len += (size_t)n;
			else if (!n || errno != EINTR) {
				fl = n < 0;
				break;
			}
		}
	}
	close(p[0]);
	Z(fl, kill(pid, SIGKILL));
	while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
		;
	RV(fl || !d || !WIFEXITED(st) || WEXITSTATUS(st),
	   (free(d), (CGImageRef)0));
	d[len] = 0;
	{
		unsigned char *nl = memchr(d, '\n', len < 64 ? len : 64);
		char ch = 0;
		hd = nl ? (int)(nl - d) + 1 : 0;
		RV(!hd ||
		           sscanf((char *)d, "mkd-thumbnail %u %u%c", &w, &h,
		                  &ch) != 3 ||
		           ch != '\n' || !w || !h || w > 16384 || h > 16384 ||
		           len != (size_t)hd + (size_t)w * h * 4 ||
		           !(pr = CGDataProviderCreateWithData(
				     d, d + hd, (size_t)w * h * 4,
				     free_media_buf)),
		   (free(d), (CGImageRef)0));
	}
	cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	im = cs ? CGImageCreate(w, h, 8, 32, (size_t)w * 4, cs, 0x2002u, pr, 0,
	                        0, 0) :
	          0;
	mkd_rel((id)cs);
	mkd_rel((id)pr);
	return im;
}
static CGImageRef
thumbnail(const char *file, int sz)
{
	struct stat src, hit;
	char cd[PATH_MAX], tmp[PATH_MAX], hex[65], d[PATH_MAX], *sl;
	const char *hm = HOME();
	CGImageRef im = 0;
	CFURLRef fu;
	unsigned ek;
	struct timespec ts[2];
	RV(stat(file, &src), 0);
	mkd_sha256_bytes(file, strlen(file), hex);
	hex[32] = 0;
	SN(cd, "%s/Library/Caches/makde/thumbnails/v2/%d/%s.png",
	   hm ? hm : "/tmp", sz, hex);
	RV(!stat(cd, &hit) && !memcmp(&hit.st_mtimespec, &src.st_mtimespec,
	                              sizeof(ts[0])),
	   hit.st_size ? mkd_image_load(cd) : 0);
	ek = ext_kind(file_ext(file));
	if ((ek & EK_AUD) && !(ek & EK_MOV))
		im = media_thumbnail(file, sz, 1);
	else {
		if ((fu = path_url(file)) && (ek & EK_IMG)) {
			CGImageSourceRef s = CGImageSourceCreateWithURL(fu, 0);
			CFNumberRef lm = s ? CFNumberCreate(0, 9, &sz) : 0;
			const void *ks[3] = {
				kCGImageSourceCreateThumbnailFromImageAlways,
				kCGImageSourceThumbnailMaxPixelSize,
				kCGImageSourceCreateThumbnailWithTransform
			};
			const void *vs[3] = { kCFBooleanTrue, lm,
			                      kCFBooleanTrue };
			CFDictionaryRef o = lm ? make_dict(ks, vs, 3) : 0;
			im = o ? CGImageSourceCreateThumbnailAtIndex(s, 0, o) :
			         0;
			mkd_rel((id)o);
			mkd_rel((id)lm);
			mkd_rel((id)s);
		}
		if (fu && !im) {
			const void *k = kQLThumbnailOptionIconModeKey,
				   *v = kCFBooleanFalse;
			CFDictionaryRef o = make_dict(&k, &v, 1);
			Z(o, (im = QLThumbnailImageCreate(
				      0, fu, CGSizeMake(sz, sz), o),
			      mkd_rel((id)o)));
		}
		Z((mkd_rel((id)fu), !im && (ek & (EK_MOV | EK_VLIST))),
		  im = media_thumbnail(file, sz, 0));
	}
	if (SN(tmp, "%s.%d.%lx", cd, (int)getpid(),
	       (unsigned long)(uintptr_t)pthread_self()) < (int)sizeof(tmp)) {
		int fd = -1, ok = 0, tr;
		for (tr = 0; tr < 2; tr++) {
			ok = im ? !mkd_image_write_png(im, tmp) :
			          (fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC,
			                     0600)) >= 0;
			if (ok || tr || (im && !access(cd, F_OK)))
				break;
			for (SN(d, "%s", cd), sl = d + 1; *sl; sl++)
				Z(*sl == '/',
				  (*sl = 0, mkdir(d, 0755), *sl = '/'));
		}
		Z(fd >= 0, close(fd));
		ts[0] = ts[1] = src.st_mtimespec;
		Z(!ok || (utimensat(AT_FDCWD, tmp, ts, 0), rename(tmp, cd)),
		  unlink(tmp));
	}
	return im;
}
#pragma clang diagnostic pop
static struct pick
scan_dir(const char *dir, int dep, uint64_t *onm, int hash_only,
         struct stat *ost)
{
	struct pick p = { 0 };
	struct stat pst[4], oth_st[4];
	char *oth[4] = { 0 }, *sub[64] = { 0 }, full[PATH_MAX];
	size_t no = 0, ns = 0, i;
	DIR *d = opendir(dir);
	struct dirent *e;
	struct stat st;
	int it = 0, sn = 0;
	uint64_t nm = 0;
	RV(!d, (Z(onm, *onm = 0), p));
	while ((e = readdir(d))) {
		Z(onm && sn < 500,
		  (nm ^= e->d_name[0] != '.' ? fnv1a(e->d_name) : 0, sn++));
		if (hash_only || p.count == 4) {
			CT(onm && sn < 500);
			break;
		}
		CT(!e->d_name[0] || e->d_name[0] == '.' ||
		   EQ(e->d_name, "Icon\r") ||
		   SN(full, "%s/%s", dir, e->d_name) >= (int)sizeof(full));
		if (e->d_type == DT_DIR) {
			Z(ns < 64 && EQ(e->d_name, "VIDEO_TS"),
			  sub[ns++] = strdup(full));
			continue;
		}
		CT(e->d_type == DT_LNK || stat(full, &st) ||
		   !S_ISREG(st.st_mode));
		if (++it > 500)
			break;
		CT(!st.st_size);
		if (!is_previewable(full)) {
			if (no < 4 && (oth[no] = strdup(full)))
				oth_st[no++] = st;
		} else if ((p.files[p.count] = strdup(full))) {
			pst[p.count++] = st;
		}
	}
	RV((closedir(d), Z(onm, *onm = nm), hash_only), p);
	for (i = 0; !p.count && dep < 2 && i < ns; i++) {
		struct pick in = scan_dir(sub[i], dep + 1, 0, 0, pst);
		if (in.real) {
			p = in;
			goto out;
		}
		pick_free(&in);
	}
	for (p.real = p.count, i = 0; i < no && p.count < 4; i++) {
		pst[p.count] = oth_st[i];
		p.files[p.count++] = oth[i];
		oth[i] = 0;
	}
out:
	if (ost && p.count)
		memcpy(ost, pst, p.count * sizeof(*ost));
	for (i = 0; i < ns; i++)
		free(sub[i]);
	for (i = 0; i < no; i++)
		free(oth[i]);
	return p;
}
#define choose_files(d, dep, onm) scan_dir((d), (dep), (onm), 0, 0)
static uint64_t
dir_names_hash(const char *dir)
{
	uint64_t nm = 0;
	scan_dir(dir, 0, &nm, 1, 0);
	return nm;
}
static int
corners_opaque(CGImageRef t)
{
	CGImageAlphaInfo ai = CGImageGetAlphaInfo(t);
	size_t w = CGImageGetWidth(t), h = CGImageGetHeight(t);
	unsigned char px[16] = { 0 };
	CGContextRef c;
	int i;
	RV(!w || !h, 0);
	RV(ai == kCGImageAlphaNone || ai == kCGImageAlphaNoneSkipLast ||
	           ai == kCGImageAlphaNoneSkipFirst,
	   1);
	RV(!(c = mkd_bitmap_ctx(2, 2, 0, px)), 0);
	for (i = 0; i < 4; i++) {
		CGImageRef cr = CGImageCreateWithImageInRect(
			t, CGRectMake((i & 1) ? w - 1 : 0, (i & 2) ? h - 1 : 0,
			              1, 1));
		Z(cr, (CG(DrawImage, CGRectMake(i & 1, i >> 1, 1, 1), cr),
		       CGImageRelease(cr)));
	}
	CGContextRelease(c);
	return px[3] == 255 && px[7] == 255 && px[11] == 255 && px[15] == 255;
}
static CGImageRef
render_preview(const struct pick *pk, CGImageRef fld, int sz)
{
	int top = sz * 30 / 100, bot = sz / 6, lft = sz / 13,
	    bdr = (int)lround(sz / 85.0), sw = (sz - 2 * lft + 1) / 2 - 1,
	    sh = (sz - top - bot + 1) / 2 - 1, drew = 0, one, tw, th, x, y,
	    tsz, rad = bdr > 1 ? bdr : 1;
	CGContextRef c = mkd_bitmap_ctx((size_t)sz, (size_t)sz, 0, 0);
	CGImageRef out = 0;
	CGColorRef cl;
	size_t i;
	if (!c)
		return 0;
	CG(SetInterpolationQuality, kCGInterpolationHigh);
	CG(DrawImage, CGRectMake(0, 0, sz, sz), fld);
	if (sw < 5 || sh < 5 || !pk->count) {
		CGContextRelease(c);
		return (CGImageRef)0;
	}
	one = pk->count == 1, tw = one ? sz - 2 * lft : sw;
	th = one ? sz - top - bot : sh, x = lft, y = top;
	for (tsz = 128; tsz < (tw > th ? tw : th) && tsz < 1024; tsz *= 2)
		;
	CG(TranslateCTM, 0, sz);
	CG(ScaleCTM, 1, -1);
	cl = CGColorCreateSRGB(0, 0, 0, 0.5);
	for (i = 0; i < pk->count; i++) {
		const char *f = pk->files[i];
		CGImageRef t = i >= pk->real ? 0 : thumbnail(f, tsz);
		double iw, ih, sc, fr, fw, fh, ds;
		uint64_t r;
		if (!t) {
			void *pl = objc_autoreleasePoolPush();
			id fu = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id,
			             STR(f)),
			   io = fu ? MSG1(id, MC("ISIcon", "alloc"),
			                  "initWithURL:", id, fu) :
			             nil;
			ds = tsz >= 32 ? 2.0 : 1.0,
			t = io ? render_isicon(io, tsz / ds, ds) : 0;
			MV(io, "release");
			objc_autoreleasePoolPop(pl);
		}
		CT(!t);
		iw = (double)CGImageGetWidth(t);
		ih = (double)CGImageGetHeight(t);
		sc = fmin(1.0, fmin(tw / iw, th / ih));
		fr = bdr / sc;
		fw = iw + 2 * fr;
		fh = ih + 2 * fr;
		r = fnv1a(f) * 6364136223846793005ULL + 1442695040888963407ULL;
		C0(SaveGState);
		CG(TranslateCTM, x + tw / 2.0, y + th / 2.0);
		CG(RotateCTM, (-8 + (int)((r >> 33) % 17)) * M_PI / 180.0);
		CG(ScaleCTM, sc, sc);
		CG(TranslateCTM, -fw / 2.0, -fh / 2.0);
		CG(SetShadowWithColor, CGSizeMake(rad / 2.0, rad / 2.0), rad,
		   cl);
		CG(BeginTransparencyLayer, 0);
		if (corners_opaque(t)) {
			CGPathRef pt = CGPathCreateWithRoundedRect(
				CGRectMake(0, 0, fw, fh), fr / 2, fr / 2, 0);
			CG(SetRGBFillColor, 1, 1, 1, 1);
			CG(AddPath, pt);
			C0(FillPath);
			CGPathRelease(pt);
		}
		C0(SaveGState);
		CG(TranslateCTM, fr, fr + ih);
		CG(ScaleCTM, 1, -1);
		CG(DrawImage, CGRectMake(0, 0, iw, ih), t);
		C0(RestoreGState);
		C0(EndTransparencyLayer);
		C0(RestoreGState);
		CGImageRelease(t);
		if (drew = 1, (x += sw + 1) > sz - lft - sw) {
			x = lft;
			y += sh + 1;
		}
	}
	CGColorRelease(cl);
	Z(drew, out = CGBitmapContextCreateImage(c));
	CGContextRelease(c);
	return out;
}
static void
lru_unlink(struct entry *e)
{
	if (e->lru_prev)
		e->lru_prev->lru_next = e->lru_next;
	else if (lru_head == e)
		lru_head = e->lru_next;
	if (e->lru_next)
		e->lru_next->lru_prev = e->lru_prev;
	else if (lru_tail == e)
		lru_tail = e->lru_prev;
	e->lru_prev = e->lru_next = 0;
}
static void
lru_push_front(struct entry *e)
{
	e->lru_prev = 0;
	e->lru_next = lru_head;
	if (lru_head)
		lru_head->lru_prev = e;
	else
		lru_tail = e;
	lru_head = e;
}
static void
lru_touch(struct entry *e)
{
	if (lru_head == e)
		return;
	lru_unlink(e);
	lru_push_front(e);
}
static struct entry *
efind(const char *p, int add)
{
	struct entry *e;
	uint64_t h;
	RV(!p, 0);
	for (e = ebkts[h = fnv1a(p) & (EB - 1)]; e; e = e->next)
		RV(!strcmp(e->path, p), e);
	RV(!add || !(e = calloc(1, sizeof(*e))) || !(e->path = strdup(p)),
	   (free(add ? e : 0), (struct entry *)0));
	e->next = ebkts[h];
	ebkts[h] = e;
	lru_push_front(e);
	__atomic_store_n(&ecnt, (ecnt + 1), __ATOMIC_RELEASE);
	return e;
}
struct cg_trash {
	CGImageRef *v;
	size_t n, cap;
	CGImageRef st[16];
};
static void
trash_init(struct cg_trash *t)
{
	t->v = t->st;
	t->n = 0;
	t->cap = 16;
}
static void
trash_push(struct cg_trash *t, CGImageRef im)
{
	if (!im)
		return;
	if (!t) {
		mkd_rel((id)im);
		return;
	}
	if (t->n == t->cap) {
		size_t nx = t->cap * 2;
		CGImageRef *g = t->v == t->st ? malloc(nx * sizeof(*g)) :
		                                realloc(t->v, nx * sizeof(*g));
		if (!g) {
			mkd_rel((id)im);
			return;
		}
		if (t->v == t->st)
			memcpy(g, t->st, t->n * sizeof(*g));
		t->v = g;
		t->cap = nx;
	}
	t->v[t->n++] = im;
}
static void
trash_drain(struct cg_trash *t)
{
	size_t i;
	for (i = 0; i < t->n; i++)
		mkd_rel((id)t->v[i]);
	if (t->v != t->st)
		free(t->v);
	t->v = t->st;
	t->n = 0;
	t->cap = 16;
}
static void
eforget_defer(struct entry *e, struct cg_trash *tr)
{
	int i;
	for (i = 0; i < NB; i++) {
		trash_push(tr, e->reps[i]);
		e->reps[i] = 0;
	}
	cbytes -= e->bytes;
	e->bytes = e->done = e->rmask = 0;
}
static void
efree(struct entry *e)
{
	eforget_defer(e, 0);
	pick_free(&e->pick);
	free(e->sig);
	free(e->path);
	MV(e->icon, "release");
	free(e);
}
static void
dead_drain(struct entry *dead)
{
	struct entry *nx;
	for (; dead; dead = nx) {
		nx = dead->next;
		efree(dead);
	}
}
static void
evict_defer(const char *keep, int by, struct cg_trash *tr, struct entry **dead)
{
	while (by ? cbytes > (4u << 20) : ecnt > 512) {
		struct entry *o = 0, *cur, **p;
		uint64_t h;
		for (cur = lru_tail; cur; cur = cur->lru_prev)
			if ((!by || cur->bytes) &&
			    (!keep || strcmp(cur->path, keep))) {
				o = cur;
				break;
			}
		if (!o)
			return;
		if (by) {
			eforget_defer(o, tr);
			o->picked = 0;
		} else {
			lru_unlink(o);
			h = fnv1a(o->path) & (EB - 1);
			for (p = &ebkts[h]; *p && *p != o; p = &(*p)->next)
				;
			if (*p == o)
				*p = o->next;
			__atomic_store_n(&ecnt, (ecnt - 1), __ATOMIC_RELEASE);
			o->next = *dead;
			*dead = o;
		}
	}
}
static void
src_done(void *ctx)
{
	(void)ctx, dispatch_group_leave(wg);
}
static dispatch_source_t
src_make(dispatch_source_type_t ty, unsigned long m, dispatch_function_t fn)
{
	dispatch_source_t s = dispatch_source_create(
		ty, 0, m, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
	Z(s, (dispatch_group_enter(wg),
	      dispatch_source_set_event_handler_f(s, fn),
	      dispatch_source_set_cancel_handler_f(s, src_done),
	      dispatch_resume(s)));
	return s;
}
static void
idle_relief(void *ctx)
{
	(void)ctx, Z(__atomic_load_n(&enabled, __ATOMIC_ACQUIRE) &&
	                     !__atomic_load_n(&wbusy, __ATOMIC_ACQUIRE) &&
	                     !__atomic_load_n(&wjobs, __ATOMIC_ACQUIRE) &&
	                     __atomic_load_n(&idle_gen, __ATOMIC_ACQUIRE) ==
	                             __atomic_load_n(&idle_armed,
	                                             __ATOMIC_ACQUIRE),
	             (art_trim(4), malloc_zone_pressure_relief(NULL, 0)));
}
static void
idle_arm(void)
{
	pthread_mutex_lock(&lk);
	if (__atomic_load_n(&enabled, __ATOMIC_ACQUIRE) &&
	    !__atomic_load_n(&wbusy, __ATOMIC_ACQUIRE) &&
	    !__atomic_load_n(&wjobs, __ATOMIC_ACQUIRE)) {
		__atomic_store_n(
			&idle_armed,
			__atomic_add_fetch(&idle_gen, 1, __ATOMIC_RELAXED),
			__ATOMIC_RELEASE);
		Z(!idlesrc, idlesrc = src_make(DISPATCH_SOURCE_TYPE_TIMER, 0,
		                               idle_relief));
		Z(idlesrc, dispatch_source_set_timer(
				   idlesrc, dispatch_time(0, 5000000000LL),
				   DISPATCH_TIME_FOREVER, 500000000ULL));
	}
	pthread_mutex_unlock(&lk);
}
static void
mp_evict(void *ctx)
{
	size_t i;
	struct entry *e;
	struct cg_trash tr;
	if ((void)ctx, !__atomic_load_n(&enabled, __ATOMIC_ACQUIRE))
		return;
	trash_init(&tr);
	pthread_mutex_lock(&lk);
	FOR_E(i, e) eforget_defer(e, &tr);
	pthread_mutex_unlock(&lk);
	trash_drain(&tr);
	art_trim(4);
	malloc_zone_pressure_relief(NULL, 0);
}
static int
fp_all_displays_asleep(void)
{
	CGDirectDisplayID ids[16];
	uint32_t i, n = 0;

	if (CGGetOnlineDisplayList(16, ids, &n) != kCGErrorSuccess || !n)
		return 0;
	for (i = 0; i < n; i++)
		if (!CGDisplayIsAsleep(ids[i]))
			return 0;
	return 1;
}
static void sched_reload(int);
static void start_root_watch_async(void *);
static void
fp_sleep_set(unsigned bit, int asleep)
{
	unsigned prev, next;
	int was, now;
	size_t i;
	struct entry *e;
	struct cg_trash tr;

	prev = __atomic_load_n(&sleep_mask, __ATOMIC_ACQUIRE);
	was = prev != 0;
	if (asleep) {
		next = prev | bit;
	} else {
		next = prev & ~bit;
		if (bit == FP_SLEEP_SYS && (prev & FP_SLEEP_SYS) &&
		    (next & FP_SLEEP_SCR) && !fp_all_displays_asleep())
			next &= ~FP_SLEEP_SCR;
	}
	__atomic_store_n(&sleep_mask, next, __ATOMIC_RELEASE);
	now = next != 0;
	if (!was && now) {
		__atomic_add_fetch(&idle_gen, 1, __ATOMIC_RELAXED);
		pthread_mutex_lock(&watch_lk);
		mkd_folder_watch_stop(&fwatch, wg);
		pthread_mutex_unlock(&watch_lk);
		trash_init(&tr);
		pthread_mutex_lock(&lk);
		mkd_cancel_source(&idlesrc);
		FOR_E(i, e) eforget_defer(e, &tr);
		pthread_mutex_unlock(&lk);
		trash_drain(&tr);
		art_trim(0);
		malloc_zone_pressure_relief(NULL, 0);
	} else if (was && !now &&
	           __atomic_load_n(&enabled, __ATOMIC_ACQUIRE)) {
		pthread_mutex_lock(&lk);
		FOR_E(i, e)
		{
			e->done = e->picked = e->queued = 0;
			e->gen = ++gen;
		}
		pthread_mutex_unlock(&lk);
		if (__atomic_load_n(&ecnt, __ATOMIC_ACQUIRE)) {
			if (!__atomic_load_n(&fwatch.stream,
			                     __ATOMIC_ACQUIRE) &&
			    !__atomic_exchange_n(&wstart, 1, __ATOMIC_ACQ_REL))
				dispatch_group_async_f(
					wg,
					dispatch_get_global_queue(
						QOS_CLASS_UTILITY, 0),
					0, start_root_watch_async);
			sched_reload(0);
		}
	}
}
static void
fp_sleep_note(id self, SEL cmd, id note)
{
	id nm = note ? MID(note, "name") : nil;
	const char *s = nm ? mkd_cstr(nm) : NULL;

	(void)self, (void)cmd;
	if (!s || !__atomic_load_n(&enabled, __ATOMIC_ACQUIRE))
		return;
	dispatch_group_enter(wg);
	if (EQ(s, "NSWorkspaceWillSleepNotification"))
		fp_sleep_set(FP_SLEEP_SYS, 1);
	else if (EQ(s, "NSWorkspaceDidWakeNotification"))
		fp_sleep_set(FP_SLEEP_SYS, 0);
	else if (EQ(s, "NSWorkspaceScreensDidSleepNotification"))
		fp_sleep_set(FP_SLEEP_SCR, 1);
	else if (EQ(s, "NSWorkspaceScreensDidWakeNotification"))
		fp_sleep_set(FP_SLEEP_SCR, 0);
	else if (EQ(s, "NSWorkspaceSessionDidResignActiveNotification"))
		fp_sleep_set(FP_SLEEP_SESS, 1);
	else if (EQ(s, "NSWorkspaceSessionDidBecomeActiveNotification"))
		fp_sleep_set(FP_SLEEP_SESS, 0);
	dispatch_group_leave(wg);
}
static void
fp_dist_sleep_cb(CFNotificationCenterRef ctr, void *obs, CFNotificationName nm,
                 const void *obj, CFDictionaryRef info)
{
	(void)ctr, (void)obs, (void)obj, (void)info;
	if (!nm || !__atomic_load_n(&enabled, __ATOMIC_ACQUIRE))
		return;
	dispatch_group_enter(wg);
	if (CFEqual(nm, CFSTR("com.apple.screenIsLocked")))
		fp_sleep_set(FP_SLEEP_LOCK, 1);
	else if (CFEqual(nm, CFSTR("com.apple.screenIsUnlocked")))
		fp_sleep_set(FP_SLEEP_LOCK, 0);
	dispatch_group_leave(wg);
}
static void
fp_sleep_install(void)
{
	static const char *const wnames[6] = {
		"NSWorkspaceWillSleepNotification",
		"NSWorkspaceDidWakeNotification",
		"NSWorkspaceScreensDidSleepNotification",
		"NSWorkspaceScreensDidWakeNotification",
		"NSWorkspaceSessionDidResignActiveNotification",
		"NSWorkspaceSessionDidBecomeActiveNotification",
	};
	static const struct mkd_method_desc sp[1] = {
		{ "sleepNote:", (IMP)fp_sleep_note, "v24@0:8@16" },
	};
	CFNotificationCenterRef dc;
	id ws, nc;
	size_t i;

	pthread_mutex_lock(&sleep_lk);
	if (!sleep_dist_on &&
	    (dc = CFNotificationCenterGetDistributedCenter())) {
		sleep_dist_on = 1;
		CFNotificationCenterAddObserver(
			dc, &sleep_dist_on, fp_dist_sleep_cb,
			CFSTR("com.apple.screenIsLocked"), NULL,
			CFNotificationSuspensionBehaviorDeliverImmediately);
		CFNotificationCenterAddObserver(
			dc, &sleep_dist_on, fp_dist_sleep_cb,
			CFSTR("com.apple.screenIsUnlocked"), NULL,
			CFNotificationSuspensionBehaviorDeliverImmediately);
	}
	if (sleep_obs || !objc_getClass("NSWorkspace")) {
		pthread_mutex_unlock(&sleep_lk);
		return;
	}
	if (!sleep_cls) {
		char nm[64];
		SN(nm, "MKDFolderPreviewSleep_%lx",
		   (unsigned long)(uintptr_t)&fp_sleep_install);
		if (!(sleep_cls =
		              mkd_define_class("NSObject", nm, 0, sp, 1, 0))) {
			pthread_mutex_unlock(&sleep_lk);
			return;
		}
	}
	if (!(sleep_obs = MID(MID((id)sleep_cls, "alloc"), "init"))) {
		pthread_mutex_unlock(&sleep_lk);
		return;
	}
	ws = MC("NSWorkspace", "sharedWorkspace");
	nc = ws ? MID(ws, "notificationCenter") : nil;
	if (!nc) {
		MV(sleep_obs, "release");
		sleep_obs = nil;
		pthread_mutex_unlock(&sleep_lk);
		return;
	}
	for (i = 0; i < LEN(wnames); i++)
		MSG4(void, nc, "addObserver:selector:name:object:", id,
		     sleep_obs, SEL, MKD_SEL("sleepNote:"), id, STR(wnames[i]),
		     id, nil);
	pthread_mutex_unlock(&sleep_lk);
}
static void
fp_sleep_remove(void)
{
	CFNotificationCenterRef dc;
	id ws, nc;

	pthread_mutex_lock(&sleep_lk);
	__atomic_store_n(&sleep_mask, 0, __ATOMIC_RELEASE);
	if (sleep_dist_on &&
	    (dc = CFNotificationCenterGetDistributedCenter())) {
		CFNotificationCenterRemoveEveryObserver(dc, &sleep_dist_on);
		sleep_dist_on = 0;
	}
	if (sleep_obs) {
		ws = objc_getClass("NSWorkspace") ?
		             MC("NSWorkspace", "sharedWorkspace") :
		             nil;
		nc = ws ? MID(ws, "notificationCenter") : nil;
		if (nc)
			MV1(nc, "removeObserver:", id, sleep_obs);
		MV(sleep_obs, "release");
		sleep_obs = nil;
	}
	if (sleep_cls) {
		objc_disposeClassPair(sleep_cls);
		sleep_cls = Nil;
	}
	pthread_mutex_unlock(&sleep_lk);
}
static char *
build_sig(uint64_t nm, const struct pick *pk, const struct stat *sts)
{
	char b[512];
	size_t i, n = (size_t)SN(b, "%llx", (unsigned long long)nm);
	for (i = 0; i < pk->count && n + 1 < sizeof(b); i++) {
		struct stat st;
		if (sts) {
			st = sts[i];
		} else {
			memset(&st, 0, sizeof(st));
			stat(pk->files[i], &st);
		}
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
	if (mkd_responds(r, "reloadIconsInView"))
		return Z(!mkd_has(seen, r),
		         (mkd_add(seen, r), MV(r, "reloadIconsInView")));
	for (s = MID(v, "subviews"), i = 0, n = mkd_count(s); i < n; i++)
		reload_tree(mkd_at(s, i), seen);
}
static void
reload_views(void *ctx)
{
	void *pl;
	id seen, ws, c;
	unsigned long i, n;
	__atomic_store_n(&rpend, 0, __ATOMIC_RELAXED);
	if (ctx && !__atomic_load_n(&enabled, __ATOMIC_ACQUIRE)) {
		dispatch_group_leave(wg);
		return;
	}
	pl = objc_autoreleasePoolPush();
	seen = MC("NSMutableSet", "set");
	ws = MID(MC("NSApplication", "sharedApplication"), "windows");
	for (i = 0, n = mkd_count(ws); i < n; i++)
		Z((c = MID(mkd_at(ws, i), "contentView")),
		  reload_tree(c, seen));
	objc_autoreleasePoolPop(pl);
	Z(ctx, dispatch_group_leave(wg));
}
static void
sched_reload(int now)
{
	dispatch_queue_t q = dispatch_get_main_queue();
	Z(__atomic_load_n(&enabled, __ATOMIC_ACQUIRE) &&
	          !__atomic_exchange_n(&rpend, 1, __ATOMIC_ACQ_REL),
	  (dispatch_group_enter(wg),
	   now ? dispatch_async_f(q, (void *)1, reload_views) :
	         dispatch_after_f(dispatch_time(0, 150000000), q, (void *)1,
	                          reload_views)));
}
static void
job_work(void *raw)
{
	struct job *j = raw;
	int bi = j->bidx, pkd = 0, chg = 0;
	unsigned bit = 1u << bi;
	id base;
	struct pick pk = { 0 }, old_pk = { 0 };
	uint64_t g = j->gen, nm = 0;
	char *sig = 0, *old_sig = 0;
	CGImageRef im = 0, fld;
	struct entry *e;
	struct cg_trash tr;
	trash_init(&tr);
	if (pthread_mutex_lock(&lk),
	    !(e = efind(j->path, 0)) || e->gen != g || (e->done & bit)) {
		Z(e && e->gen == g, e->queued &= ~bit);
		pthread_mutex_unlock(&lk);
		return;
	}
	if (base = MID(gbase, "retain"),
	    (pkd = e->picked) && !pick_copy(&pk, &e->pick)) {
		e->queued &= ~bit;
		pthread_mutex_unlock(&lk);
		return MV(base, "release");
	}
	if (pthread_mutex_unlock(&lk), !pkd) {
		struct stat sts[4];
		pk = scan_dir(j->path, 0, &nm, 0, sts);
		sig = build_sig(nm, &pk, sts);
	}
	Z(pk.count > 0 && (fld = base_icon(base, bi)),
	  (im = render_preview(&pk, fld, (int)bkts[bi]), CGImageRelease(fld)));
	if (MV(base, "release"), pthread_mutex_lock(&lk),
	    !(e = efind(j->path, 0)) || e->gen != g) {
		pthread_mutex_unlock(&lk);
		mkd_rel((id)im);
		pick_free(&pk);
		return free(sig);
	}
	if (!pkd) {
		if (!e->picked || !e->sig || !sig || strcmp(e->sig, sig)) {
			chg = e->rmask != 0;
			eforget_defer(e, &tr);
		}
		old_pk = e->pick;
		e->pick = pk;
		memset(&pk, 0, sizeof(pk));
		old_sig = e->sig;
		e->sig = sig;
		sig = 0;
		e->picked = 1;
		Z(!e->pick.count && (chg || e->rmask),
		  (eforget_defer(e, &tr), chg = 1));
	}
	cbytes += RBY(im) - RBY(e->reps[bi]);
	e->bytes += RBY(im) - RBY(e->reps[bi]);
	trash_push(&tr, e->reps[bi]);
	e->reps[bi] = im;
	e->rmask = im ? (e->rmask | bit) : (e->rmask & ~bit);
	e->done |= bit;
	e->queued &= ~bit;
	chg = chg || im != 0;
	evict_defer(j->path, 1, &tr, 0);
	pthread_mutex_unlock(&lk);
	trash_drain(&tr);
	pick_free(&old_pk);
	free(old_sig);
	pick_free(&pk);
	free(sig);
	__atomic_add_fetch(&rcnt, 1, __ATOMIC_RELAXED);
	Z(chg, sched_reload(0));
}
static void
job_run(void *raw)
{
	struct job *j = raw;
	dispatch_semaphore_wait(wsem, DISPATCH_TIME_FOREVER);
	__atomic_add_fetch(&wjobs, (-1), __ATOMIC_RELAXED);
	if (__atomic_load_n(&enabled, __ATOMIC_ACQUIRE)) {
		void *pl = objc_autoreleasePoolPush();
		__atomic_add_fetch(&wbusy, 1, __ATOMIC_RELAXED);
		if (mkd_try(job_work, j)) {
			struct entry *e;
			pthread_mutex_lock(&lk);
			e = efind(j->path, 0);
			Z(e && e->gen == j->gen,
			  e->queued &= ~(1u << j->bidx));
			pthread_mutex_unlock(&lk);
		}
		objc_autoreleasePoolPop(pl);
		__atomic_add_fetch(&wbusy, (-1), __ATOMIC_RELAXED);
		Z(!__atomic_load_n(&wbusy, __ATOMIC_ACQUIRE) &&
		          !__atomic_load_n(&wjobs, __ATOMIC_ACQUIRE),
		  idle_arm());
	}
	dispatch_semaphore_signal(wsem);
	free(j->path);
	free(j);
}
static void
changed(ConstFSEventStreamRef st, void *ctx, size_t n, void *paths,
        const FSEventStreamEventFlags *fl, const FSEventStreamEventId *ids)
{
	char **list = (char **)paths, p[PATH_MAX];
	size_t i, l;
	const char *hm = HOME();
	int inv = 0, ign;
	(void)st, (void)ctx, (void)fl, (void)ids;
	if (!__atomic_load_n(&enabled, __ATOMIC_ACQUIRE) ||
	    __atomic_load_n(&sleep_mask, __ATOMIC_ACQUIRE) ||
	    !__atomic_load_n(&ecnt, __ATOMIC_ACQUIRE))
		return;
	for (i = 0; __atomic_load_n(&enabled, __ATOMIC_ACQUIRE) && i < n;
	     i++) {
		struct pick pk;
		uint64_t g;
		char *sig;
		struct entry *e;
		SN(p, "%s", list[i]);
		for (l = strlen(p); l > 1 && p[l - 1] == '/'; p[--l] = 0)
			;
		ign = EQ(p, "/tmp") || !strncmp(p, "/tmp/", 5) ||
		      EQ(p, "/private") || !strncmp(p, "/private/", 9) ||
		      strstr(p, "/.") ||
		      (hm && !strncmp(p, hm, home_len) &&
		       !strncmp(p + home_len, "/Library", 8) &&
		       (!p[home_len + 8] || p[home_len + 8] == '/'));
		if (ign)
			continue;
		pthread_mutex_lock(&lk);
		e = efind(p, 0);
		if (!e || !e->picked || !pick_copy(&pk, &e->pick)) {
			Z(e && !e->picked && e->queued,
			  (e->queued = 0, e->gen = ++gen, inv = 1));
			pthread_mutex_unlock(&lk);
			continue;
		}
		g = e->gen;
		pthread_mutex_unlock(&lk);
		sig = build_sig(dir_names_hash(p), &pk, 0);
		pick_free(&pk);
		pthread_mutex_lock(&lk);
		e = efind(p, 0);
		Z(e && e->picked && e->gen == g &&
		          (!e->sig || !sig || strcmp(e->sig, sig)),
		  (pick_free(&e->pick), free(e->sig), e->sig = 0,
		   e->done = e->picked = e->queued = 0, e->gen = ++gen,
		   inv = 1));
		pthread_mutex_unlock(&lk);
		free(sig);
	}
	Z(inv, sched_reload(0));
}
static void
start_root_watch_async(void *ctx)
{
	char lp[PATH_MAX];
	CFStringRef ls = 0;
	const void *xs[4] = { CFSTR("/private"), CFSTR("/System"),
	                      CFSTR("/dev"), 0 };
	CFIndex nx = 3;
	CFArrayRef ex;
	const char *hm;
	(void)ctx, pthread_mutex_lock(&watch_lk),
		__atomic_store_n(&wstart, 0, __ATOMIC_RELEASE);
	if (__atomic_load_n(&enabled, __ATOMIC_ACQUIRE) &&
	    !__atomic_load_n(&sleep_mask, __ATOMIC_ACQUIRE) &&
	    !mkd_folder_watch_active(&fwatch)) {
		Z((hm = HOME()) &&
		          SN(lp, "%s/Library", home_len > 1 ? hm : "") <
		                  (int)sizeof(lp) &&
		          (ls = CFStringCreateWithCString(
				   0, lp, kCFStringEncodingUTF8)),
		  xs[nx++] = ls);
		Z((ex = CFArrayCreate(0, xs, nx, &kCFTypeArrayCallBacks)),
		  (folder_watch_start(&fwatch, CFSTR("/"), changed, 1.5, 0,
		                      ex),
		   CFRelease(ex)));
		mkd_rel((id)ls);
	}
	pthread_mutex_unlock(&watch_lk);
}
#define sched_root_watch()                                                \
        Z(__atomic_load_n(&enabled, __ATOMIC_ACQUIRE) &&                  \
                  !__atomic_load_n(&sleep_mask, __ATOMIC_ACQUIRE) &&      \
                  !__atomic_load_n(&fwatch.stream, __ATOMIC_ACQUIRE) &&   \
                  !__atomic_exchange_n(&wstart, 1, __ATOMIC_ACQ_REL),     \
          dispatch_group_async_f(                                         \
                  wg, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), 0, \
                  start_root_watch_async))
static id
preview_image(id self, SEL cmd, id desc)
{
	const char *p = mkd_cstr(mkd_assoc(self, &pkey));
	CGSize sz = MSG(CGSize, desc, "size");
	double sc = MD(desc, "scale"), px = fmax(sz.width, sz.height) * sc;
	CGImageRef sn[NB] = { 0 };
	int any = 0, added = 0, i;
	id im;
	if ((void)cmd, dispatch_group_enter(wg),
	    p && __atomic_load_n(&enabled, __ATOMIC_ACQUIRE) && px > 32.0) {
		struct entry *e, *dead = 0;
		pthread_mutex_lock(&lk);
		if ((e = efind(p, 1)) && !e->icon) {
			e->icon = MID(self, "retain");
			e->gen = ++gen;
			lru_touch(e);
			evict_defer(p, 0, 0, &dead);
			added = 1;
		}
		if (e) {
			int bi, rdy;
			unsigned bit;
			struct job *j;
			for (i = 0; i < NB && px > (double)bkts[i]; i++)
				;
			bi = i < NB ? i : NB - 1, bit = 1u << bi;
			lru_touch(e);
			rdy = (e->done & bit) != 0;
			if (!rdy && !(e->queued & bit) &&
			    (j = malloc(sizeof(*j))))
				(j->path = strdup(e->path)) ?
					(j->bidx = bi, j->gen = e->gen,
					 e->queued |= bit,
					 __atomic_add_fetch(&wjobs, 1,
					                    __ATOMIC_RELAXED),
					 __atomic_add_fetch(&idle_gen, 1,
					                    __ATOMIC_RELAXED),
					 dispatch_group_async_f(
						 wg,
						 dispatch_get_global_queue(
							 QOS_CLASS_UTILITY, 0),
						 j, job_run)) :
					free(j);
			if (e->rmask && !(rdy && !e->reps[bi]))
				for (i = 0; i < NB; i++)
					Z(e->reps[i],
					  (sn[i] = CGImageRetain(e->reps[i]),
					   any = 1));
		}
		pthread_mutex_unlock(&lk);
		dead_drain(dead);
		Z(added, sched_root_watch());
	}
	im = render_folder(any ? sn : 0, any ? nil : self, desc);
	for (i = 0; any && i < NB; i++)
		mkd_rel((id)sn[i]);
	dispatch_group_leave(wg);
	return im;
}
static id
icon_for_url(id icon, id u)
{
	const char *p = u ? mkd_utf8(MID(u, "path")) : "";
	struct entry *e, *dead = 0;
	struct stat st;
	struct statfs fs;
	id r, ic = nil, old_ph = nil;
	int added = 0, i, loc = -1;
	RV(!*p, icon);
	pthread_mutex_lock(&lk);
	if ((e = efind(p, 0))) {
		lru_touch(e);
		e->gen = e->gen ? e->gen : ++gen;
		r = MID(e->icon, "retain");
		pthread_mutex_unlock(&lk);
		MV(icon, "release");
		return r;
	}
	pthread_mutex_unlock(&lk);
	RV(stat(p, &st), icon);
	pthread_mutex_lock(&lk);
	for (i = 0; i < DEV_CAP && loc < 0; i++)
		Z(dev_cache[i].valid && dev_cache[i].dev == st.st_dev,
		  loc = dev_cache[i].local);
	if (loc < 0) {
		pthread_mutex_unlock(&lk);
		RV(statfs(p, &fs), icon);
		loc = (fs.f_flags & MNT_LOCAL) != 0;
		pthread_mutex_lock(&lk);
		for (i = 0; i < DEV_CAP && (!dev_cache[i].valid ||
		                            dev_cache[i].dev != st.st_dev);
		     i++)
			;
		Z(i == DEV_CAP, i = (int)(dev_pos++ % DEV_CAP));
		dev_cache[i].dev = st.st_dev;
		dev_cache[i].local = loc;
		dev_cache[i].valid = 1;
	}
	RV(!loc, (pthread_mutex_unlock(&lk), icon));
	if (!(e = efind(p, 0))) {
		if (!phold) {
			id imgs, im, ph;
			pthread_mutex_unlock(&lk);
			imgs = mkd_arr();
			im = mk_ifimg(base_icon(icon, 2), 2);
			Z(im, (mkd_add(imgs, im), MV(im, "release")));
			ph = MID(imgs, "copy");
			pthread_mutex_lock(&lk);
			if (!phold)
				phold = ph;
			else
				old_ph = ph;
		}
		if (!(e = efind(p, 0))) {
			ic = MSG1(id, MC("ISIcon", "alloc"),
			          "initWithImages:", id, phold);
			if (!ic || !(e = efind(p, 1))) {
				pthread_mutex_unlock(&lk);
				MV(ic, "release");
				MV(old_ph, "release");
				return icon;
			}
			Z(!gbase, gbase = MID(icon, "retain"));
			object_setClass(e->icon = ic, icls);
			objc_setAssociatedObject(ic, &pkey, STR(p), 1);
			added = 1;
		}
	}
	lru_touch(e);
	e->gen = e->gen ? e->gen : ++gen;
	r = MID(e->icon, "retain");
	evict_defer(p, 0, 0, &dead);
	pthread_mutex_unlock(&lk);
	MV(icon, "release");
	MV(old_ph, "release");
	dead_drain(dead);
	Z(added, sched_root_watch());
	return r;
}
static int
install_hooks(void)
{
	static const struct mkd_method_desc sp[] = {
		{ "imageForDescriptor:", (IMP)preview_image, NULL },
		{ "imageForImageDescriptor:", (IMP)preview_image, NULL },
	};
	Class bag = objc_getClass("ISImageBagIcon");
	RV(!objc_getClass("ISIconFactory") || !bag ||
	           !objc_getClass("IFImage"),
	   0);
	if (!icls) {
		char nm[64];
		SN(nm, "MKDFolderPreviewIcon_%lx",
		   (unsigned long)(uintptr_t)&install_hooks);
		RV(!(icls = mkd_define_class("ISImageBagIcon", nm, 0, sp,
		                              LEN(sp), 0)),
		   0);
	}
	bag_reg(bag, icls);
	bag_upd(icls, bag, (IMP)preview_image, 0);
	return mkd_folder_factory_install(icon_for_url, wg);
}
__attribute__((constructor)) static void
init_preview(void)
{
	wg = dispatch_group_create();
	wsem = dispatch_semaphore_create(4);
	inst = install_hooks();
}
__attribute__((destructor)) static void
fini_preview(void)
{
	size_t i;
	int j, live;
	struct entry *e, *nx;
	for (i = 0; i < EB; i++)
		for (e = ebkts[i]; e; e = nx) {
			nx = e->next;
			efree(e);
		}
	lru_head = lru_tail = 0;
	for (j = 0; j < UTI_CAP; j++)
		uti_cache[j].occupied = 0;
	MV(phold, "release");
	MV(gbase, "release");
	free(aroot);
	art_trim(0);
	Z(wsem, dispatch_release(wsem));
	live = (mpsrc != 0) + (idlesrc != 0);
	mkd_cancel_source(&mpsrc);
	mkd_cancel_source(&idlesrc);
	Z(!live && wg, dispatch_release(wg));
}
static int
ready_to_unload(void)
{
	return !__atomic_load_n(&enabled, __ATOMIC_ACQUIRE) && !sleep_obs &&
	       !sleep_cls && !sleep_dist_on &&
	       !mkd_folder_factory_attached() &&
	       (!icls || bag_upd(icls, class_getSuperclass(icls), 0, 0));
}
static void
runtime_release(void)
{
	size_t i;
	struct entry *e;
	struct cg_trash tr;
	id old_ph, old_gb;
	trash_init(&tr);
	__atomic_store_n(&enabled, 0, __ATOMIC_RELEASE);
	fp_sleep_remove();
	__atomic_add_fetch(&idle_gen, 1, __ATOMIC_RELAXED);
	mkd_cancel_source(&mpsrc);
	bag_upd(0, objc_getClass("ISImageBagIcon"), 0, 1);
	pthread_mutex_lock(&watch_lk);
	mkd_folder_watch_stop(&fwatch, wg);
	pthread_mutex_unlock(&watch_lk);
	art_trim(0);
	memset(&art_stamp, 0, sizeof(art_stamp));
	pthread_mutex_lock(&lk);
	mkd_cancel_source(&idlesrc);
	FOR_E(i, e)
	{
		eforget_defer(e, &tr);
		e->picked = e->queued = 0;
		e->gen = ++gen;
	}
	old_ph = phold;
	phold = nil;
	old_gb = gbase;
	gbase = nil;
	memset(dev_cache, 0, sizeof(dev_cache));
	pthread_mutex_unlock(&lk);
	trash_drain(&tr);
	MV(old_ph, "release");
	MV(old_gb, "release");
	mkd_folder_factory_restore();
	reload_views(0);
	Z(!mkd_folder_factory_attached(),
	  mkd_port_unload(wg, ready_to_unload));
}
static int
finder_icons_enabled(const char *cfg_dir)
{
	char p[PATH_MAX];
	id data, obj, icons;
	if (!cfg_dir || !*cfg_dir ||
	    snprintf(p, sizeof(p), "%s/config.json", cfg_dir) >=
	            (int)sizeof(p))
		return 0;
	data = MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id, STR(p));
	obj = mkd_json_decode(data, 0);
	icons = mkd_kind(obj, "NSDictionary") ? mkd_get(obj, "icons") : nil;
	return mkd_kind(icons, "NSDictionary") &&
	       mkd_flag(mkd_get(icons, "enabled"));
}
static int
folder_art_stamp(const char *root, int *en_out, char *d_out, size_t d_cap,
                 struct mkd_asset_stamp *out)
{
	char cfg[PATH_MAX], p[PATH_MAX], tag[32];
	struct stat lsb, sb;
	mkd_stamp_ctx ctx;
	unsigned char flag;
	size_t i;

	*en_out = 0;
	d_out[0] = 0;
	mkd_stamp_init(&ctx, out);
	if (mkd_config_dir(cfg, sizeof(cfg)) && finder_icons_enabled(cfg) &&
	    mkd_asset_dir(root, "icons", d_out, d_cap))
		*en_out = 1;
	flag = (unsigned char)(*en_out != 0);
	mkd_stamp_hash_bytes(&ctx, &flag, 1);
	if (*en_out) {
		if (lstat(d_out, &lsb) < 0 || stat(d_out, &sb) < 0 ||
		    !S_ISDIR(sb.st_mode))
			return -1;
		mkd_stamp_hash_stat(&ctx, &lsb, &sb);
		for (i = 0; i < NB; i++) {
			if (SN(p, "%s/places/folder/%u.png", d_out, bkts[i]) >=
			            (int)sizeof(p) ||
			    SN(tag, "folder/%u.png", bkts[i]) >=
			            (int)sizeof(tag) ||
			    mkd_stamp_hash_file(&ctx, tag, p,
			                        MKD_STAMP_IMG_MAX, 0, 0) < 0)
				return -1;
		}
	}
	mkd_stamp_final(&ctx, out);
	return 0;
}
static void
handle_work(void *raw)
{
	struct hctx *c = raw;
	const char *cmd = c->argc > 0 ? c->argv[0] : "";
	size_t wp = 0, sn, by, i;
	struct entry *e;
	if (c->argc != 1 && !(c->argc == 2 && EQ(cmd, "set")))
		HE("usage: set ROOT|restore|verify");
	if (EQ(cmd, "restore")) {
		runtime_release();
		c->rc = 0;
		mkd_port_buf_printf(c->out,
		                    "PASS: Finder folder previews off; "
		                    "folders show their own icons.\n");
		return;
	}
	Z(EQ(cmd, "set") && !mkd_folder_factory_active(),
	  inst = install_hooks());
	if (!inst || !mkd_folder_factory_active())
		HE("Folder preview hook is not installed in this Finder");
	if (EQ(cmd, "set")) {
		const char *root = c->argv[1];
		char d[PATH_MAX], *nr;
		struct mkd_asset_stamp st;
		int chg, icons_en = 0, art_chg;
		if (c->argc != 2 || !root || root[0] != '/' ||
		    strlen(root) >= PATH_MAX)
			HE("Cannot load selected folder artwork");
		if (folder_art_stamp(root, &icons_en, d, sizeof(d), &st) < 0)
			HE("Cannot load folder artwork");
		chg = !aroot || strcmp(aroot, root) != 0;
		art_chg = chg || !mkd_stamp_eq(&art_stamp, &st);
		if (chg) {
			if (!(nr = strdup(root)))
				HE("Cannot load selected folder artwork");
			free(aroot);
			aroot = nr;
		}
		if (art_chg) {
			struct cg_trash tr;
			id old_ph;
			char cand[PATH_MAX];
			trash_init(&tr);
			art_trim(0);
			pthread_mutex_lock(&lk);
			old_ph = phold;
			phold = nil;
			if (SN(cand, "%s/build/mkd-thumbnail", aroot) <
			            (int)sizeof(cand) &&
			    !access(cand, X_OK))
				SN(ttool, "%s", cand);
			FOR_E(i, e)
			{
				eforget_defer(e, &tr);
				e->picked = e->queued = 0;
				e->gen = ++gen;
			}
			pthread_mutex_unlock(&lk);
			trash_drain(&tr);
			MV(old_ph, "release");
			if (icons_en) {
				pthread_mutex_lock(&art_lk);
				SN(art_dir, "%s", d);
				pthread_mutex_unlock(&art_lk);
				__atomic_store_n(&art_ready, 1,
				                 __ATOMIC_RELEASE);
			}
			art_stamp = st;
		}
		mg = wg;
		bag_upd(icls, objc_getClass("ISImageBagIcon"), (IMP)migrated,
		        1);
		if (!__atomic_load_n(&enabled, __ATOMIC_ACQUIRE)) {
			__atomic_store_n(&enabled, 1, __ATOMIC_RELEASE);
			fp_sleep_install();
			Z(!mpsrc,
			  mpsrc = src_make(
				  DISPATCH_SOURCE_TYPE_MEMORYPRESSURE,
				  DISPATCH_MEMORYPRESSURE_WARN |
					  DISPATCH_MEMORYPRESSURE_CRITICAL,
				  mp_evict));
			Z(__atomic_load_n(&ecnt, __ATOMIC_ACQUIRE),
			  sched_root_watch());
		}
		sched_reload(1);
		idle_arm();
	} else if (EQ(cmd, "verify")) {
		if (!__atomic_load_n(&enabled, __ATOMIC_ACQUIRE))
			HE("Folder previews are off in this Finder");
	} else {
		mkd_port_buf_printf(c->out, "ERROR: Unknown command: %s\n",
		                     cmd);
		return;
	}
	pthread_mutex_lock(&lk);
	FOR_E(i, e) wp += e->rmask != 0;
	sn = ecnt;
	by = cbytes;
	pthread_mutex_unlock(&lk);
	c->rc = 0;
	mkd_port_buf_printf(c->out,
	                     "PASS: Finder draws folder previews (%zu folders "
	                     "seen, %zu with previews, %zu MiB cached, %lu "
	                     "renders, %zu waiting, %u workers).\n",
	                     sn, wp, by >> 20,
	                     __atomic_load_n(&rcnt, __ATOMIC_RELAXED),
	                     __atomic_load_n(&wjobs, __ATOMIC_ACQUIRE),
	                     __atomic_load_n(&wbusy, __ATOMIC_ACQUIRE));
}
static void
runtime_try_work(void *raw)
{
	struct hctx *c = raw;
	if (mkd_try(handle_work, c))
		c->rc = mkd_port_reply(c->out, 1,
		                       "ERROR: unexpected exception\n");
}
static int
runtime_handle(int argc, const char *const *argv, struct mkd_port_buf *out)
{
	struct hctx c = { argc, 1, argv, out };
	if (argc > 0 && EQ(argv[0], "set") && !pthread_main_np())
		dispatch_sync_f(dispatch_get_main_queue(), &c,
		                runtime_try_work);
	else
		runtime_try_work(&c);
	return c.rc;
}
