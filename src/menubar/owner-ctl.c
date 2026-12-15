#include <ApplicationServices/ApplicationServices.h>
#include <Block.h>
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <ctype.h>
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <libproc.h>
#include <limits.h>
#include <mach/mach.h>
#include <mach/vm_purgable.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/event.h>
#include <sys/proc.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../asset-path.h"
#include "../cache-publish.h"
#include "../digest.h"
#include "../inject/task-port.h"
#include "../process.h"
#include "../util.h"
#include "owner-ctl.h"
struct _malloc_zone_t;
extern size_t malloc_zone_pressure_relief(struct _malloc_zone_t *, size_t);
extern char *sandbox_extension_issue_file(const char *, const char *,
                                          unsigned);
typedef AXUIElementRef AxEl;
typedef void (*ls_cb_fn)(uint32_t, double, CFDictionaryRef, CFTypeRef, void *,
                         int, const void *);
struct tgt {
	pid_t pid;
	char *nm, *rep;
	int ok;
};
struct watch_ctx {
	mkd_owner_eligible_fn elig;
	void (^on_app)(const struct mkd_owner_app *, int);
	void (^on_exit)(pid_t);
};
struct jhit {
	const char *ms, *me, *vs, *ve, *pcom, *ncom, *end;
	int found, total;
};
char *argv0 = "mkd";
static const char *const pdirs[3] = { NULL, "solid", "menu" };
static struct {
	CFArrayRef (*apps)(int);
	CFDictionaryRef (*info)(int, CFTypeRef, CFArrayRef);
	const void *(*sched)(int, ls_cb_fn, void *, CFTypeRef, CFRunLoopRef,
	                     CFStringRef);
	OSStatus (*mod)(const void *, uint32_t, const uint32_t *, uint32_t,
	                const uint32_t *, CFTypeRef, CFTypeRef);
	CFStringRef k_type, k_fg, k_ui, k_name, k_pid, k_exe;
	CFArrayRef fk, ak;
	int init, ok;
} ls;
static struct {
	Boolean (*trusted)(void);
	AxEl (*app)(pid_t);
	AXError (*to)(AxEl, float);
	AXError (*attr)(AxEl, CFStringRef, CFTypeRef *);
	CFTypeID (*tid)(void);
	int init, ok;
} ax;
static dispatch_source_t relief_tm;
#define FAIL(...) return ferr(err, ec, __VA_ARGS__)
#define CFAIL(...)                          \
        do {                                \
                ferr(err, ec, __VA_ARGS__); \
                goto out;                   \
        } while (0)
#define SOK(b, c, ...) (snprintf((b), (c), __VA_ARGS__) < (int)(c))
#define CFR(p) ((p) ? (CFRelease(p), 0) : 0)
#define LV(a, b, k)                               \
        ((a) && CFDictionaryGetValue((a), (k)) ?  \
                 CFDictionaryGetValue((a), (k)) : \
                 ((b) ? CFDictionaryGetValue((b), (k)) : NULL))
#define JWS(p) ((p) + strspn((p), " \t\n\r"))
#define SFMT "%lld %lld %lld %lld %lld %lld %lld %lld %lld "
#define DS(h, f, s)                 \
        if (!((f) = dlsym(h, (s)))) \
        return 0
#define KS(h, f, s)                            \
        do {                                   \
                CFStringRef *kp = dlsym(h, s); \
                if (!kp || !((f) = *kp))       \
                        return 0;              \
        } while (0)

static int
ferr(char *e, size_t n, const char *fmt, ...)
{
	va_list ap;
	if (e && n) {
		va_start(ap, fmt);
		vsnprintf(e, n, fmt, ap);
		va_end(ap);
	}
	return -1;
}
static int
cpat(const char *s, const char *d, unsigned m)
{
	char *t = pathf("%s.tmp.%d", d, (int)getpid());
	int r = mkd_copy_file(s, t, m) || rename(t, d);
	return r ? (unlink(t), free(t), -1) : (free(t), 0);
}
static void
relief_run(void *ctx)
{
	int st = 0;
	(void)ctx;
	if (relief_tm) {
		dispatch_source_cancel(relief_tm);
		dispatch_release(relief_tm);
		relief_tm = NULL;
	}
	vm_purgable_control(mach_task_self(), 0, VM_PURGABLE_PURGE_ALL, &st);
	malloc_zone_pressure_relief(NULL, 0);
}
void
mkd_owner_relief_sched(void)
{
	dispatch_async(dispatch_get_main_queue(), ^{
	  int fresh = !relief_tm;
	  if (fresh && !(relief_tm = dispatch_source_create(
				 DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
				 dispatch_get_main_queue())))
		  return;
	  if (fresh)
		  dispatch_source_set_event_handler_f(relief_tm, relief_run);
	  dispatch_source_set_timer(
		  relief_tm,
		  dispatch_time(DISPATCH_TIME_NOW, 250 * NSEC_PER_MSEC),
		  DISPATCH_TIME_FOREVER, 50 * NSEC_PER_MSEC);
	  if (fresh)
		  dispatch_resume(relief_tm);
	});
}
static void
run_pool(size_t n, size_t cap, void (^work)(size_t))
{
	if (n == 1) {
		work(0);
	} else if (n > 1) {
		__block size_t next = 0;
		dispatch_apply(
			n < cap ? n : cap,
			dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
			^(size_t w) {
			  size_t k;
			  (void)w;
			  while ((k = __atomic_fetch_add(
					  &next, 1, __ATOMIC_RELAXED)) < n)
				  work(k);
			});
	}
}
static int
ls_init(void)
{
	void *h;
	const void *fk[2], *ak[5];
	if (ls.init)
		return ls.ok;
	ls.init = 1;
	h = dlopen("/System/Library/Frameworks/CoreServices.framework/"
	           "Frameworks/LaunchServices.framework/LaunchServices",
	           RTLD_LAZY);
	if (!h)
		return 0;
	DS(h, ls.apps, "_LSCopyRunningApplicationArray");
	DS(h, ls.info, "_LSCopyApplicationInformation");
	ls.sched = dlsym(h, "_LSScheduleNotificationFunction");
	ls.mod = dlsym(h, "_LSModifyNotification");
	KS(h, ls.k_type, "_kLSApplicationTypeKey");
	KS(h, ls.k_fg, "_kLSApplicationForegroundTypeKey");
	KS(h, ls.k_ui, "_kLSApplicationUIElementTypeKey");
	KS(h, ls.k_name, "_kLSDisplayNameKey");
	KS(h, ls.k_pid, "_kLSPIDKey");
	KS(h, ls.k_exe, "_kLSExecutablePathKey");
	fk[0] = ls.k_pid;
	fk[1] = ls.k_type;
	ak[0] = ls.k_pid;
	ak[1] = ls.k_type;
	ak[2] = ls.k_name;
	ak[3] = kCFBundleIdentifierKey;
	ak[4] = ls.k_exe;
	ls.fk = CFArrayCreate(NULL, fk, 2, &kCFTypeArrayCallBacks);
	ls.ak = CFArrayCreate(NULL, ak, 5, &kCFTypeArrayCallBacks);
	return ls.ok = (ls.fk != NULL && ls.ak != NULL);
}
static void
cf_str_buf(CFTypeRef v, char *dst, size_t cap, const char *fb)
{
	if (!v || CFGetTypeID(v) != CFStringGetTypeID() ||
	    !CFStringGetCString((CFStringRef)v, dst, (CFIndex)cap,
	                        kCFStringEncodingUTF8) ||
	    !*dst)
		snprintf(dst, cap, "%s", fb ? fb : "");
}
static int
ls_fill_app(CFDictionaryRef a, CFDictionaryRef b, struct mkd_owner_app *out)
{
	CFTypeRef pn = LV(a, b, ls.k_pid), ty;
	char path[PATH_MAX];
	const char *sl;
	int pid = 0;
	memset(out, 0, sizeof(*out));
	if (!pn || CFGetTypeID(pn) != CFNumberGetTypeID() ||
	    !CFNumberGetValue((CFNumberRef)pn, kCFNumberIntType, &pid) ||
	    pid <= 0)
		return 0;
	out->pid = (pid_t)pid;
	ty = LV(a, b, ls.k_type);
	out->policy = (ty && CFEqual(ty, ls.k_fg)) ? 0 :
	              (ty && CFEqual(ty, ls.k_ui)) ? 1 :
	                                             2;
	cf_str_buf(LV(a, b, ls.k_name), out->name, sizeof(out->name), "App");
	cf_str_buf(LV(a, b, kCFBundleIdentifierKey), out->bundle_id,
	           sizeof(out->bundle_id), "");
	cf_str_buf(LV(a, b, ls.k_exe), path, sizeof(path), "");
	if (*path) {
		sl = strrchr(path, '/');
		snprintf(out->exe, sizeof(out->exe), "%s", sl ? sl + 1 : path);
	}
	return 1;
}
static CFDictionaryRef
ls_info(CFTypeRef asn, CFArrayRef keys)
{
	CFDictionaryRef d = asn ? ls.info(-2, asn, keys) : NULL;
	return d ? d : (asn && keys ? ls.info(-2, asn, NULL) : NULL);
}
static int
ls_query_app(CFTypeRef asn, CFDictionaryRef data, mkd_owner_eligible_fn elig,
             struct mkd_owner_app *out)
{
	CFDictionaryRef d = ls_info(asn, ls.fk);
	int ok = ls_fill_app(d, data, out) && (!elig || elig(out));
	CFR(d);
	if (!ok)
		return 0;
	d = ls_info(asn, ls.ak);
	ok = ls_fill_app(d, data, out) && (!elig || elig(out));
	CFR(d);
	return ok;
}
static void
ls_watch_cb(uint32_t code, double ts, CFDictionaryRef data, CFTypeRef asn,
            void *ctx, int sid, const void *nid)
{
	struct watch_ctx *w = ctx;
	struct mkd_owner_app app;
	(void)ts, (void)sid, (void)nid;
	if (code == 0x102 || code == 0x103) {
		CFDictionaryRef info = NULL;
		if (!ls_fill_app(data, NULL, &app) &&
		    (info = ls_info(asn, ls.fk)))
			ls_fill_app(info, data, &app);
		if (CFR(info), app.pid > 0 && w->on_exit)
			w->on_exit(app.pid);
	} else if (ls_query_app(asn, data, w->elig, &app) && w->on_app) {
		w->on_app(&app, 0);
	}
	mkd_owner_relief_sched();
}
dispatch_queue_t
mkd_owner_workq(const char *nm)
{
	return dispatch_queue_create(
		nm, dispatch_queue_attr_make_with_qos_class(
			    DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
}
int
mkd_owner_stage_dylib(const char *rt, const char *sub, const char *lib,
                       const char *pfx, char *sd, size_t sc, char *so,
                       size_t soc, char *dst, size_t dc, char *st, size_t stc,
                       char *err, size_t ec)
{
	char src[PATH_MAX], hex[65], sb[256], tb[PATH_MAX];
	if (!SOK(sd, sc, "%s/makde/%s", mkd_tmpdir(tb, sizeof(tb)), sub))
		FAIL("cannot create state directory");
	mkdir_p(sd);
	if (!SOK(src, sizeof(src), "%s/build/%s.dylib", rt, lib) ||
	    mkd_file_digest(src, MKD_SHA256, hex))
		FAIL("%s.dylib is missing; run make", lib);
	if ((so && soc && !SOK(so, soc, "%s", src)) ||
	    !SOK(sb, sizeof(sb), "%s-%s", pfx, hex) ||
	    (st && stc && !SOK(st, stc, "%s", sb)) ||
	    !SOK(dst, dc, "%s/%s.dylib", sd, sb))
		FAIL("runtime path too long");
	if (!mkd_stat_is(dst, S_IFREG) && cpat(src, dst, 0755))
		FAIL("cannot stage %s: %s", dst, strerror(errno));
	return 0;
}
char *
mkd_owner_sandbox_read(const char *p, char *err, size_t ec)
{
	char *t = sandbox_extension_issue_file("com.apple.app-sandbox.read", p,
	                                       0);
	return t ? t :
	           (ferr(err, ec, "cannot issue sandbox read extension"),
	            (char *)NULL);
}
unsigned
mkd_owner_run_apps(mkd_owner_eligible_fn elig, const char *const *ns,
                    size_t nn, int (^fn)(pid_t, const char *, char **),
                    size_t *cnt, char **rep)
{
	CFArrayRef apps;
	CFIndex i, tot;
	struct tgt *v;
	struct mkd_sb sb = { 0 };
	size_t n = 0, j;
	unsigned fail = 0;
	if (!ls_init() || !(apps = ls.apps(-2)))
		return cnt ? (*cnt = 0) : 0, rep ? (*rep = NULL, 0) : 0;
	tot = CFArrayGetCount(apps);
	v = tot ? ecalloc((size_t)tot, sizeof(*v)) : NULL;
	for (i = 0; i < tot; i++) {
		struct mkd_owner_app a;
		int m = !nn;
		if (!ls_query_app(CFArrayGetValueAtIndex(apps, i), NULL, elig,
		                  &a))
			continue;
		for (j = 0; !m && j < nn; j++)
			m = !strcmp(a.name, ns[j]) ||
			    (*a.exe && !strcmp(a.exe, ns[j]));
		if (m) {
			v[n].pid = a.pid;
			v[n++].nm = copy_string(a.name);
		}
	}
	CFRelease(apps);
	if (cnt)
		*cnt = n;
	run_pool(n, 3, ^(size_t k) {
	  v[k].ok = fn(v[k].pid, v[k].nm, &v[k].rep);
	});
	for (j = 0; j < n; j++) {
		fail += !v[j].ok;
		if (v[j].rep)
			rep ? (void)mkd_sb_adds(&sb, v[j].rep) :
			      (void)fputs(v[j].rep, v[j].ok ? stdout : stderr),
				free(v[j].rep);
		free(v[j].nm);
	}
	return free(v),
	       rep ? (*rep = sb.data, fail) : (n ? fflush(stdout) : 0, fail);
}
int
mkd_owner_watch(mkd_owner_eligible_fn elig, int scan_existing,
                 void (^on_app)(const struct mkd_owner_app *, int),
                 void (^on_exit)(pid_t))
{
	static const uint32_t codes[6] = { 0x100, 0x102, 0x103,
	                                   0x110, 0x120, 0x231 };
	struct watch_ctx *w;
	const void *nid;
	CFArrayRef apps;
	CFIndex i, tot;
	if (!ls_init() || !ls.sched || !ls.mod)
		return -1;
	w = ecalloc(1, sizeof(*w));
	w->elig = elig;
	w->on_app = on_app ? Block_copy(on_app) : NULL;
	w->on_exit = on_exit ? Block_copy(on_exit) : NULL;
	nid = ls.sched(-2, ls_watch_cb, w, NULL, CFRunLoopGetMain(),
	               kCFRunLoopCommonModes);
	if (!nid || ls.mod(nid, 6, codes, 0, NULL, NULL, NULL) != noErr) {
		if (w->on_app)
			Block_release(w->on_app);
		if (w->on_exit)
			Block_release(w->on_exit);
		free(w);
		return -1;
	}
	if (scan_existing && (apps = ls.apps(-2))) {
		for (i = 0, tot = CFArrayGetCount(apps); i < tot; i++) {
			struct mkd_owner_app a;
			if (ls_query_app(CFArrayGetValueAtIndex(apps, i), NULL,
			                 elig, &a) &&
			    w->on_app)
				w->on_app(&a, 1);
		}
		CFRelease(apps);
		mkd_owner_relief_sched();
	}
	return 0;
}
int
mkd_owner_wait_exit(int pid)
{
	struct kevent chg, ev;
	struct timespec to = { 1, 0 };
	int q = kqueue(), r, e;
	if (q < 0)
		return 0;
	EV_SET(&chg, pid, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0,
	       NULL);
	r = kevent(q, &chg, 1, &ev, 1, &to);
	e = errno;
	close(q);
	return r < 0 ? e == ESRCH :
	               r == 1 && ((ev.flags & EV_ERROR) ?
	                                  ev.data == ESRCH :
	                                  (ev.fflags & NOTE_EXIT) != 0);
}
int
mkd_owner_write(const char *d, const struct mkd_owner *o, const char *lib)
{
	char p[PATH_MAX], b[PATH_MAX + 64];
	int n;
	if (!d || !*d || !o || o->pid <= 0 || !o->birth || !lib || !*lib ||
	    strchr(lib, '\n') || strchr(lib, '\r')) {
		(errno = EINVAL);
		return -1;
	}
	if (strlen(lib) >= PATH_MAX ||
	    !SOK(p, sizeof(p), "%s/%d.loaded", d, o->pid)) {
		(errno = ENAMETOOLONG);
		return -1;
	}
	n = snprintf(b, sizeof(b), "%llu.%llu\n%s\n",
	             (unsigned long long)(o->birth / 1000000),
	             (unsigned long long)(o->birth % 1000000), lib);
	return n < 0 || (size_t)n >= sizeof(b) ?
	               ((errno = ENAMETOOLONG), -1) :
	               mkd_write_atomic(p, b, (size_t)n, 0644);
}
int
mkd_owner_read(const char *d, const char *nm, int pid, struct mkd_owner *o)
{
	char p[PATH_MAX], r[128], ln[PATH_MAX + 2], *e;
	unsigned long long s, u;
	uint64_t b;
	FILE *fp;
	int ok;
	size_t dl, nl, l;
	const char *bs;
	o->pid = pid;
	o->state = MKD_OWNER_INVALID;
	o->runtime[0] = '\0';
	if (!(o->birth = mkd_process_birth(pid, 1)))
		return (!kill(pid, 0) || errno == ESRCH) ?
		               (o->state = MKD_OWNER_EXITED) :
		               o->state;
	if (!SOK(p, sizeof(p), "%s/%d.loaded", d, pid))
		return o->state;
	if (!(fp = fopen(p, "r")))
		return errno == ENOENT ? (o->state = MKD_OWNER_UNRECORDED) :
		                         o->state;
	ok = fgets(r, sizeof(r), fp) != NULL;
	if (!ok || !fgets(ln, sizeof(ln), fp))
		ln[0] = '\0';
	if (fclose(fp) || !ok || !strchr(r, '\n') ||
	    !isdigit((unsigned char)r[0]) ||
	    (errno = 0, s = strtoull(r, &e, 10),
	     errno || *e++ != '.' || !isdigit((unsigned char)*e)) ||
	    (u = strtoull(e, &e, 10),
	     errno || strcmp(e, "\n") || u >= 1000000 ||
	             s > (UINT64_MAX - u) / 1000000 || !(b = s * 1000000 + u)))
		return o->state;
	o->state = b == o->birth ? MKD_OWNER_LOADED : MKD_OWNER_STALE;
	if (o->state != MKD_OWNER_LOADED)
		return o->state;
	dl = strlen(d);
	nl = strlen(nm);
	l = strcspn(ln, "\n");
	bs = ln + dl + 1;
	if (l < sizeof(o->runtime) && l > dl + 1 && !strncmp(ln, d, dl) &&
	    ln[dl] == '/' && !memchr(bs, '/', l - dl - 1) &&
	    !strncmp(bs, nm, nl) && bs[nl] == '-') {
		memcpy(o->runtime, ln, l);
		o->runtime[l] = '\0';
		if (!mkd_stat_is(o->runtime, S_IFREG))
			o->runtime[0] = '\0';
	}
	return o->state;
}
static int
ax_init(void)
{
	void *h;
	if (ax.init)
		return ax.ok;
	ax.init = 1;
	h = dlopen("/System/Library/Frameworks/ApplicationServices.framework/"
	           "Versions/A/Frameworks/HIServices.framework/HIServices",
	           RTLD_LAZY);
	if (!h)
		return 0;
	DS(h, ax.trusted, "AXIsProcessTrusted");
	DS(h, ax.app, "AXUIElementCreateApplication");
	DS(h, ax.to, "AXUIElementSetMessagingTimeout");
	DS(h, ax.attr, "AXUIElementCopyAttributeValue");
	DS(h, ax.tid, "AXUIElementGetTypeID");
	return ax.ok = 1;
}
void
mkd_owner_ax_poke(pid_t pid)
{
	AxEl ap;
	CFTypeRef kd = NULL;
	if (!ax_init() || !ax.trusted() || !(ap = ax.app(pid)))
		return;
	ax.to(ap, .05f);
	if (ax.attr(ap, kAXChildrenAttribute, &kd) == kAXErrorSuccess)
		CFR(kd);
	CFRelease(ap);
}
static CFTypeRef
axat(AxEl el, CFStringRef a, CFTypeID t)
{
	CFTypeRef v = NULL;
	if (ax.attr(el, a, &v) != kAXErrorSuccess || !v)
		return NULL;
	return CFGetTypeID(v) == t ? v : (CFRelease(v), (CFTypeRef)NULL);
}
enum mkd_owner_verdict
mkd_owner_unsent(struct mkd_owner *o, const char *cmd, int unl, int axok)
{
	AxEl ap;
	CFTypeRef bar, kd = NULL, t;
	CFIndex i, n;
	int un, fd = 0;
	if (o->state == MKD_OWNER_EXITED)
		return MKD_OWNER_GONE;
	un = o->state == MKD_OWNER_UNRECORDED ||
	     o->state == MKD_OWNER_STALE || o->state == MKD_OWNER_ACCESSIBLE;
	if (!strcmp(cmd, "restore"))
		return un || unl ? MKD_OWNER_NATIVE : MKD_OWNER_FAIL;
	if (strcmp(cmd, "set") || !axok || !un)
		return MKD_OWNER_FAIL;
	if (o->state != MKD_OWNER_ACCESSIBLE && ax_init() &&
	    (ap = ax.app(o->pid))) {
		ax.to(ap, .5f);
		if ((bar = axat(ap, kAXMenuBarAttribute, ax.tid()))) {
			ax.to((AxEl)bar, .5f);
			kd = axat((AxEl)bar, kAXChildrenAttribute,
			          CFArrayGetTypeID());
		}
		for (i = 0, n = kd ? CFArrayGetCount(kd) : 0; i < n && !fd;
		     i++) {
			t = axat((AxEl)CFArrayGetValueAtIndex(kd, i),
			         kAXTitleAttribute, CFStringGetTypeID());
			fd = t && CFStringGetLength(t) &&
			     !CFEqual(t, CFSTR("Apple"));
			CFR(t);
		}
		CFR(kd);
		CFR(bar);
		CFRelease(ap);
		if (fd)
			o->state = MKD_OWNER_ACCESSIBLE;
	}
	return o->state == MKD_OWNER_ACCESSIBLE ? MKD_OWNER_AX :
	                                           MKD_OWNER_FAIL;
}
int
mkd_owner_set_seen(struct mkd_owner_set *s, int pid)
{
	size_t i;
	for (i = 0; i < s->count; i++)
		if (s->pids[i] == pid)
			return 0;
	if (s->count == s->capacity)
		s->capacity = s->capacity ? s->capacity * 2 : 16,
		s->pids = erealloc(s->pids, s->capacity * sizeof(*s->pids));
	(s->pids[s->count++] = pid);
	return 1;
}
int
mkd_owner_set_remove(struct mkd_owner_set *s, int pid)
{
	size_t i;
	for (i = 0; i < s->count; i++)
		if (s->pids[i] == pid) {
			(s->pids[i] = s->pids[--s->count]);
			return 1;
		}
	return 0;
}
int
mkd_owner_batch(int ac, const char *const *av, int (^fn)(int))
{
	int *ps, *rs, i, j, fl = 0;
	long v;
	if (ac <= 0 || !av || !fn)
		return -1;
	ps = ecalloc((size_t)ac, sizeof(*ps));
	rs = ecalloc((size_t)ac, sizeof(*rs));
	for (i = 0; i < ac; i++) {
		if (!av[i] || !*av[i] ||
		    strspn(av[i], "0123456789") != strlen(av[i]) ||
		    (errno = 0, v = strtol(av[i], NULL, 10),
		     errno || v <= 0 || v > INT_MAX)) {
			free(rs);
			free(ps);
			return -1;
		}
		for (ps[i] = (int)v, j = 0; j < i; j++)
			if (ps[j] == ps[i]) {
				free(rs);
				free(ps);
				return -1;
			}
	}
	run_pool((size_t)ac, 3, ^(size_t k) {
	  rs[k] = !fn(ps[k]);
	});
	for (i = 0; i < ac; i++)
		fl += rs[i];
	free(rs);
	free(ps);
	return fl;
}
static kern_return_t
ptab(task_t t, ipc_info_name_array_t *na, mach_msg_type_number_t *nc)
{
	ipc_info_space_t info;
	ipc_info_tree_name_array_t tr;
	mach_msg_type_number_t tc;
	kern_return_t kr = mach_port_space_info(t, &info, na, nc, &tr, &tc);
	return kr == KERN_SUCCESS && tc ?
	               (vm_deallocate(mach_task_self(), (vm_address_t)tr,
	                              tc * sizeof(*tr)),
	                kr) :
	               kr;
}
static int
same_right(task_t t, mach_port_t rem, mach_port_t h)
{
	mach_msg_type_name_t dp;
	mach_port_t ext;
	if (mach_port_extract_right(t, rem, MACH_MSG_TYPE_COPY_SEND, &ext,
	                            &dp) != KERN_SUCCESS)
		return 0;
	mach_port_deallocate(mach_task_self(), ext);
	return ext == h && dp == MACH_MSG_TYPE_PORT_SEND;
}
static kern_return_t
fright(task_t t, mach_port_t h, int add, mach_port_t *rem)
{
	ipc_info_name_array_t nm;
	mach_msg_type_number_t nc, i;
	natural_t obj = 0;
	kern_return_t kr;
	if ((kr = ptab(mach_task_self(), &nm, &nc)) != KERN_SUCCESS)
		return kr;
	for (i = 0; i < nc && !obj; i++)
		if (nm[i].iin_name == h &&
		    (nm[i].iin_type & MACH_PORT_TYPE_SEND))
			obj = nm[i].iin_object;
	vm_deallocate(mach_task_self(), (vm_address_t)nm, nc * sizeof(*nm));
	if (!obj || (kr = ptab(t, &nm, &nc)) != KERN_SUCCESS)
		return obj ? kr : KERN_INVALID_NAME;
	for (kr = KERN_INVALID_NAME, i = 0; i < nc && kr != KERN_SUCCESS; i++)
		if ((nm[i].iin_type & MACH_PORT_TYPE_SEND) &&
		    nm[i].iin_object == obj &&
		    same_right(t, nm[i].iin_name, h)) {
			kr = add ? mach_port_mod_refs(t, nm[i].iin_name,
			                              MACH_PORT_RIGHT_SEND,
			                              1) :
			           KERN_SUCCESS;
			if (kr == KERN_SUCCESS && rem)
				*rem = nm[i].iin_name;
		}
	vm_deallocate(mach_task_self(), (vm_address_t)nm, nc * sizeof(*nm));
	return kr;
}
int
mkd_status_has_host_right(pid_t pid, const char *svc)
{
	mach_port_t h = 0, t = 0;
	kern_return_t kr;
	int fd = 0;
	if (pid <= 0 || pid == getpid())
		return 0;
	if ((kr = bootstrap_look_up(bootstrap_port, svc, &h)) != KERN_SUCCESS)
		return kr == BOOTSTRAP_UNKNOWN_SERVICE ? -1 : 0;
	if (mkd_task_for_pid(pid, &t) == KERN_SUCCESS) {
		fd = fright(t, h, 0, NULL) == KERN_SUCCESS;
		mach_port_deallocate(mach_task_self(), t);
	}
	mach_port_deallocate(mach_task_self(), h);
	return fd;
}
kern_return_t
mkd_status_offer(pid_t pid, const char *svc,
                  int (^bind)(mach_port_t, mach_port_t, int *))
{
	mach_port_t t = 0, h = 0, rem;
	kern_return_t kr;
	unsigned i;
	int bd, ow = 0;
	if (!bind || pid <= 0)
		return KERN_INVALID_ARGUMENT;
	if ((kr = bootstrap_look_up(bootstrap_port, svc, &h)) != KERN_SUCCESS)
		return kr;
	if ((kr = mkd_task_for_pid(pid, &t)) != KERN_SUCCESS)
		goto done;
	for (i = 0; i < 128; i++) {
		if ((kr = mach_port_allocate(t, MACH_PORT_RIGHT_DEAD_NAME,
		                             &rem)) != KERN_SUCCESS)
			break;
		mach_port_deallocate(t, rem);
		kr = mach_port_insert_right(t, rem, h,
		                            MACH_MSG_TYPE_COPY_SEND);
		if (kr == KERN_RIGHT_EXISTS) {
			kr = pid == getpid() ?
			             mach_port_mod_refs(t, rem = h,
			                                MACH_PORT_RIGHT_SEND,
			                                1) :
			             fright(t, h, 1, &rem);
			break;
		}
		if (kr != KERN_NAME_EXISTS && kr != KERN_FAILURE)
			break;
	}
	if (kr != KERN_SUCCESS)
		goto done;
	bd = bind(rem, t, &ow), kr = bd > 0 ? KERN_SUCCESS : KERN_FAILURE;
	if (!ow && bd >= 0 && same_right(t, rem, h))
		mach_port_deallocate(t, rem);
done:
	if (MACH_PORT_VALID(t))
		mach_port_deallocate(mach_task_self(), t);
	mach_port_deallocate(mach_task_self(), h);
	return kr;
}
/* Minimal JSON object scanner for bar.json panelAssets rewriting. */
static const char *
jstr(const char *p, struct mkd_sb *out)
{
	static const char ek[] = "nrtbf", ev[] = "\n\r\t\b\f";
	if (*p++ != '"')
		return NULL;
	while (*p && *p != '"') {
		unsigned char ch = (unsigned char)*p++;
		if (ch < 0x20)
			return NULL;
		if (ch == '\\') {
			char e = *p++;
			const char *ep;
			if (!e)
				return NULL;
			if (e == 'u') {
				unsigned v = 0;
				int k;
				for (k = 0; k < 4; k++) {
					unsigned char x = (unsigned char)p[k];
					if (!isxdigit(x))
						return NULL;
					v = (v << 4) |
					    (unsigned)((x & 15) +
					               (x >= 'A' ? 9 : 0));
				}
				p += 4, ch = v < 0x80 ? (unsigned char)v : '?';
			} else {
				ch = (unsigned char)((ep = strchr(ek, e)) ?
				                             ev[ep - ek] :
				                             e);
			}
		}
		if (out)
			mkd_sb_addc(out, (char)ch);
	}
	return *p == '"' ? p + 1 : NULL;
}
static const char *
jval(const char *p, int dep)
{
	char cl, *end;
	if (dep > 32)
		return NULL;
	p = JWS(p);
	if (*p == '"')
		return jstr(p, NULL);
	if (*p == '{' || *p == '[') {
		cl = *p == '{' ? '}' : ']';
		if (*(p = JWS(p + 1)) == cl)
			return p + 1;
		for (;;) {
			if ((cl == '}' && (!(p = jstr(p, NULL)) ||
			                   *(p = JWS(p)) != ':' || !(p++))) ||
			    !(p = jval(p, dep + 1)))
				return NULL;
			if (*(p = JWS(p)) == cl)
				return p + 1;
			if (*p != ',')
				return NULL;
			p = JWS(p + 1);
		}
	}
	if (!strncmp(p, "true", 4) || !strncmp(p, "null", 4))
		return p + 4;
	if (!strncmp(p, "false", 5))
		return p + 5;
	return *p == '-' || isdigit((unsigned char)*p) ?
	               (strtod(p, &end), end > p ? end : NULL) :
	               NULL;
}
static int
jfind_key(const char *src, const char *key, struct jhit *h)
{
	const char *p = JWS(src), *lc = NULL;
	memset(h, 0, sizeof(*h));
	if (*p != '{')
		return 0;
	if (*(p = JWS(p + 1)) == '}') {
		h->end = p;
		return !*JWS(p + 1);
	}
	for (;;) {
		struct mkd_sb kb = { 0 };
		const char *ms = p, *vs, *ve, *nx;
		int match;
		if (!(p = jstr(p, &kb))) {
			mkd_sb_free(&kb);
			return 0;
		}
		match = kb.data && !strcmp(kb.data, key);
		mkd_sb_free(&kb);
		if (*(p = JWS(p)) != ':' || !(ve = jval(vs = JWS(p + 1), 1)))
			return 0;
		nx = JWS(ve);
		h->total++;
		if (match)
			*h = (struct jhit){ ms,     ve, vs,
			                    ve,     lc, *nx == ',' ? nx : NULL,
			                    h->end, 1,  h->total };
		if (*nx == '}') {
			h->end = nx;
			return !*JWS(nx + 1);
		}
		if (*nx != ',')
			return 0;
		lc = nx;
		p = JWS(nx + 1);
	}
}
static int
pfilt(const struct dirent *e)
{
	const char *d = strrchr(e->d_name, '.');
	return !strcmp(e->d_name, "pieces.tsv") || (d && !strcmp(d, ".png"));
}
static ssize_t
rchunk(int fd, unsigned char *buf, size_t cap)
{
	ssize_t n;
	do {
		n = read(fd, buf, cap);
	} while (n < 0 && errno == EINTR);
	return n;
}
static int
stream_hash(CC_SHA256_CTX *fp, const char *path, const char *rel, int *hm)
{
	unsigned char buf[16384];
	struct stat st;
	uint64_t ul;
	ssize_t n;
	int fd = open(path, O_RDONLY);
	if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode))
		return fd >= 0 ? close(fd) : 0, -1;
	*hm |= !strcmp(rel, "pieces.tsv");
	ul = strlen(rel);
	CC_SHA256_Update(fp, &ul, 8);
	CC_SHA256_Update(fp, rel, (CC_LONG)ul);
	ul = (uint64_t)st.st_size;
	CC_SHA256_Update(fp, &ul, 8);
	while ((n = rchunk(fd, buf, sizeof(buf))) > 0)
		CC_SHA256_Update(fp, buf, (CC_LONG)n);
	return close(fd), n < 0 ? -1 : 0;
}
static int
same_file(const char *a, const char *b)
{
	unsigned char ba[8192], bb[8192];
	struct stat sa, sb;
	size_t off;
	ssize_t na, nb;
	int fa = open(a, O_RDONLY), fb = -1, eq = 0;
	if (fa < 0 || (fb = open(b, O_RDONLY)) < 0 || fstat(fa, &sa) ||
	    fstat(fb, &sb) || !S_ISREG(sa.st_mode) || !S_ISREG(sb.st_mode) ||
	    sa.st_size != sb.st_size)
		goto out;
	while ((na = rchunk(fa, ba, sizeof(ba))) > 0)
		for (off = 0; off < (size_t)na; off += (size_t)nb)
			if ((nb = rchunk(fb, bb, (size_t)na - off)) <= 0 ||
			    memcmp(ba + off, bb, (size_t)nb))
				goto out;
	eq = !na && rchunk(fb, bb, 1) == 0;
out:
	return fb >= 0 ? close(fb) : 0, fa >= 0 ? close(fa) : 0, eq;
}
static char *
subpath(const char *a, const char *b)
{
	return a && b ? pathf("%s/%s", a, b) : copy_string(a ? a : b);
}
static int
count_pieces(const char *root, int is_dst)
{
	int di, total = 0;
	for (di = 0; di < 3; di++) {
		char *p = subpath(root, pdirs[di]);
		DIR *dp = opendir(p);
		struct dirent *de;
		free(p);
		if (!dp) {
			if (di == 2)
				continue;
			return -1;
		}
		while ((de = readdir(dp))) {
			const char *nm = de->d_name;
			if (!strcmp(nm, ".") || !strcmp(nm, ".."))
				continue;
			total += is_dst ? (di || (strcmp(nm, ".stamp") &&
			                          strcmp(nm, "solid") &&
			                          strcmp(nm, "menu"))) :
			                  (pfilt(de) != 0);
		}
		closedir(dp);
	}
	return total;
}
static int
stat_pair(const char *dir, const char *dst, const char *rel, long long v[9])
{
	char sp[PATH_MAX], dp[PATH_MAX];
	struct stat ss, ds;
	if (!SOK(sp, sizeof(sp), "%s/%s", dir, rel) || stat(sp, &ss) ||
	    !S_ISREG(ss.st_mode) || !SOK(dp, sizeof(dp), "%s/%s", dst, rel) ||
	    stat(dp, &ds) || !S_ISREG(ds.st_mode))
		return 0;
	v[0] = ss.st_size;
	v[1] = ss.st_mtimespec.tv_sec;
	v[2] = ss.st_mtimespec.tv_nsec;
	v[3] = ds.st_size;
	v[4] = ds.st_mtimespec.tv_sec;
	v[5] = ds.st_mtimespec.tv_nsec;
	v[6] = ds.st_ctimespec.tv_sec;
	v[7] = ds.st_ctimespec.tv_nsec;
	v[8] = (long long)ds.st_ino;
	return 1;
}
static int
stamp_hit(const char *dir, const char *od, const char *cand)
{
	char sp[PATH_MAX], ln[PATH_MAX + 256], rel[PATH_MAX];
	FILE *fp;
	size_t odlen = strlen(od);
	int want = 0;
	if (!cand || strncmp(cand, od, odlen) ||
	    strncmp(cand + odlen, "/panel-", 7) ||
	    !SOK(sp, sizeof(sp), "%s/.stamp", cand) || !(fp = fopen(sp, "r")))
		return 0;
	if (!fgets(ln, sizeof(ln), fp) || (mkd_chomp(ln), strcmp(ln, dir))) {
		fclose(fp);
		return 0;
	}
	while (fgets(ln, sizeof(ln), fp)) {
		long long v[9], cur[9];
		if (sscanf(ln, SFMT "%[^\n]", v, v + 1, v + 2, v + 3, v + 4,
		           v + 5, v + 6, v + 7, v + 8, rel) != 10 ||
		    !stat_pair(dir, cand, rel, cur) ||
		    memcmp(cur, v, sizeof(cur))) {
			fclose(fp);
			return 0;
		}
		want++;
	}
	fclose(fp);
	return want > 0 && count_pieces(dir, 0) == want &&
	       count_pieces(cand, 1) == want;
}
static void
write_stamp(const char *dir, const char *stg, const struct vec *ks)
{
	struct mkd_sb sb = { 0 };
	char dp[PATH_MAX];
	long long v[9];
	size_t i;
	mkd_sb_addf(&sb, "%s\n", dir);
	for (i = 0; i < ks->n; i++) {
		if (!stat_pair(dir, stg, ks->v[i], v))
			return mkd_sb_free(&sb);
		mkd_sb_addf(&sb, SFMT "%s\n", v[0], v[1], v[2], v[3], v[4],
		             v[5], v[6], v[7], v[8], ks->v[i]);
	}
	if (SOK(dp, sizeof(dp), "%s/.stamp", stg))
		(void)mkd_write_atomic(dp, sb.data, sb.len, 0644);
	mkd_sb_free(&sb);
}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static int
cpanel(const char *rt, const char *slib, const char *od, const char *cfg,
       const char *prev, char *out, size_t oc, char *err, size_t ec)
{
	char leg[PATH_MAX], dir[PATH_MAX], tmp[PATH_MAX], hex[65];
	char *stg = NULL, *p, *c, *sp;
	struct vec ks = { 0 };
	struct dirent **nl;
	CC_SHA256_CTX fp;
	unsigned char dig[CC_SHA256_DIGEST_LENGTH];
	size_t i;
	int di, j, cnt, hm = 0, ok = 1, rc = -1, sr;
	if (cfg) {
		const char *m = mkd_asset_path(cfg, leg, sizeof(leg));
		snprintf(dir, sizeof(dir), m[0] == '/' ? "%s" : "%s/%s",
		         m[0] == '/' ? m : rt, m);
	} else {
		if (!mkd_asset_dir(rt, "panel", dir, sizeof(dir)))
			snprintf(dir, sizeof(dir), "%s/build/assets/panel",
			         rt);
		p = pathf("%s/pieces.tsv", dir);
		if (!mkd_stat_is(p, S_IFREG) && slib && realpath(slib, tmp)) {
			const char *sr = dirname(dirname(tmp));
			if (!mkd_asset_dir(sr, "panel", dir, sizeof(dir)))
				snprintf(dir, sizeof(dir),
				         "%s/build/assets/panel", sr);
		}
		free(p);
	}
	if (prev && stamp_hit(dir, od, prev) && SOK(out, oc, "%s", prev))
		return 0;
	CC_SHA256_Init(&fp);
	for (di = 0; di < 3; di++) {
		p = subpath(dir, pdirs[di]);
		if (di == 2 && !mkd_dir_exists(p)) {
			free(p);
			continue;
		}
		if ((cnt = scandir(p, &nl, pfilt, alphasort)) < 0) {
			ferr(err, ec, "cannot read panel piece directory: %s",
			     p);
			free(p);
			vfree(&ks);
			return -1;
		}
		for (sr = 0, j = 0; j < cnt; j++) {
			if (!sr) {
				char *rel = subpath(pdirs[di], nl[j]->d_name);
				c = pathf("%s/%s", p, nl[j]->d_name);
				sr = stream_hash(&fp, c, rel, &hm);
				free(c);
				sr ? free(rel) : vpush_owned(&ks, rel);
			}
			free(nl[j]);
		}
		free(nl);
		free(p);
		if (sr)
			CFAIL("cannot read panel piece");
	}
	if (!hm)
		CFAIL("missing panel assets; run make assets");
	CC_SHA256_Final(dig, &fp);
	mkd_digest_hex(dig, 32, hex);
	if (!SOK(out, oc, "%s/panel-%s", od, hex))
		CFAIL("cached artwork path too long");
	for (i = 0; i < ks.n && ok; i++) {
		sp = pathf("%s/%s", dir, ks.v[i]);
		p = pathf("%s/%s", out, ks.v[i]);
		ok = same_file(sp, p);
		free(sp);
		free(p);
	}
	if (ok && count_pieces(out, 1) == (int)ks.n) {
		write_stamp(dir, out, &ks);
		rc = 0;
		goto out;
	}
	if (!SOK(tmp, sizeof(tmp), "%s.retired.XXXXXX", out) ||
	    !(stg = mkdtemp(tmp)))
		CFAIL("cannot create panel artwork cache directory");
	for (i = 0; i < ks.n; i++) {
		sp = pathf("%s/%s", dir, ks.v[i]);
		p = pathf("%s/%s", stg, ks.v[i]);
		c = copy_string(p);
		mkdir_p(dirname(c));
		free(c);
		sr = cpat(sp, p, 0644);
		free(sp);
		free(p);
		if (sr)
			CFAIL("cannot cache panel piece");
	}
	write_stamp(dir, stg, &ks);
	if (cache_publish(stg, out) < 0)
		CFAIL("publish panel artwork: %s", strerror(errno));
	stg = NULL;
	rc = 0;
out:
	vfree(&ks);
	if (stg)
		mkd_remove_tree(stg, 0);
	return rc;
}
#pragma clang diagnostic pop
/* Merge JSON object over onto defaults in base; keys in over win. */
static char *
jmerge_objects(const char *base, const char *over)
{
	struct mkd_sb out = { 0 };
	const char *p = JWS(base);
	int count = 0;

	if (*p != '{')
		return NULL;
	mkd_sb_addc(&out, '{');
	p = JWS(p + 1);
	while (*p && *p != '}') {
		struct mkd_sb kb = { 0 };
		struct jhit oh;
		const char *ms = p, *ve;

		if (!(p = jstr(p, &kb)) || *(p = JWS(p)) != ':' ||
		    !(ve = jval(p + 1, 1))) {
			mkd_sb_free(&kb);
			mkd_sb_free(&out);
			return NULL;
		}
		if (!kb.data || !jfind_key(over, kb.data, &oh) || !oh.found) {
			if (count++)
				mkd_sb_addc(&out, ',');
			mkd_sb_add(&out, ms, (size_t)(ve - ms));
		}
		mkd_sb_free(&kb);
		p = JWS(ve);
		if (*p == ',')
			p = JWS(p + 1);
	}
	p = JWS(over);
	if (*p != '{') {
		mkd_sb_free(&out);
		return NULL;
	}
	p = JWS(p + 1);
	while (*p && *p != '}') {
		const char *ms = p, *ve;

		if (!(p = jstr(p, NULL)) || *(p = JWS(p)) != ':' ||
		    !(ve = jval(p + 1, 1))) {
			mkd_sb_free(&out);
			return NULL;
		}
		if (count++)
			mkd_sb_addc(&out, ',');
		mkd_sb_add(&out, ms, (size_t)(ve - ms));
		p = JWS(ve);
		if (*p == ',')
			p = JWS(p + 1);
	}
	mkd_sb_addc(&out, '}');
	return out.data;
}

int
mkd_title_copy_style(const char *rt, const char *slib, const char *od,
                     const char *st, const char *sf, char *err, size_t ec)
{
	const char *sel = getenv("MKD_MENU_CONFIG"), *rel, *sl, *cp;
	char src[PATH_MAX], dst[PATH_MAX], cac[PATH_MAX], ad[PATH_MAX], rn[64];
	char def_src[PATH_MAX];
	char *raw = NULL, *prev_raw;
	struct jhit h, ph;
	struct mkd_sb out = { 0 }, cfgv = { 0 }, prevv = { 0 };
	int n, rc = 0, isbar = !strcmp(sf, "bar.json"), is_unified = 0;
	size_t rl, slen;
	if (sel && *sel)
		n = snprintf(src, sizeof(src), sel[0] == '/' ? "%s" : "%s/%s",
		             sel[0] == '/' ? sel : rt, sel);
	else {
		rel = st[0] == '/' ? st + 1 : st;
		n = snprintf(src, sizeof(src), "%s/%s", rt, rel);
		if (!strncmp(rel, "assets/", 7) &&
		    (sl = strchr(rel + 7, '/')) && sl > rel + 7 &&
		    (rl = (size_t)(sl - (rel + 7))) < sizeof(rn)) {
			memcpy(rn, rel + 7, rl);
			rn[rl] = '\0';
			if (mkd_asset_dir(rt, rn, ad, sizeof(ad)))
				n = snprintf(src, sizeof(src), "%s%s", ad, sl);
		}
	}
	if (n >= (int)sizeof(src))
		FAIL("config path too long");
	if (!SOK(dst, sizeof(dst), "%s/%s", od, sf))
		FAIL("target style path too long");
	if (!isbar || !(raw = read_text(src)))
		return free(raw),
		       cpat(src, dst, 0644) ?
		               ferr(err, ec,
		                    isbar ? "cannot copy bar configuration" :
		                            "cannot copy style file: %s",
		                    strerror(errno)) :
		               0;
	slen = strlen(src);
	is_unified = slen >= 12 && !strcmp(src + slen - 12, "/config.json");
	if (jfind_key(raw, "panel", &ph) && ph.found && *ph.vs == '{') {
		size_t plen = (size_t)(ph.ve - ph.vs);
		char *sub = emalloc(plen + 1), *base = NULL, *merged = NULL;
		memcpy(sub, ph.vs, plen);
		sub[plen] = '\0';
		if (is_unified &&
		    SOK(def_src, sizeof(def_src), "%s/config/panel.json",
		        rt) &&
		    (base = read_text(def_src))) {
			merged = jmerge_objects(base, sub);
			free(base);
		}
		free(raw);
		if (merged) {
			free(sub);
			raw = merged;
		} else {
			raw = sub;
		}
	} else if (is_unified &&
	           ((jfind_key(raw, "modules", &ph) && ph.found) ||
	            (jfind_key(raw, "theme", &ph) && ph.found) ||
	            (jfind_key(raw, "icons", &ph) && ph.found) ||
	            (jfind_key(raw, "menubar", &ph) && ph.found) ||
	            (jfind_key(raw, "integrated", &ph) && !ph.found)) &&
	           SOK(def_src, sizeof(def_src), "%s/config/panel.json", rt)) {
		char *base = read_text(def_src);
		if (base) {
			free(raw);
			raw = base;
		}
	}
	if (!jfind_key(raw, "panelAssets", &h))
		return free(raw),
		       cpat(src, dst, 0644) ?
		               ferr(err, ec, "cannot copy bar configuration") :
		               0;
	if ((prev_raw = read_text(dst)) &&
	    jfind_key(prev_raw, "panelAssets", &ph) && ph.found &&
	    *ph.vs == '"')
		(void)jstr(ph.vs, &prevv);
	free(prev_raw);
	if (h.found && h.ve - h.vs == 5 && !strncmp(h.vs, "false", 5)) {
		const char *ds0 = h.pcom ? h.pcom : h.ms;
		const char *de0 = h.pcom ? h.me : (h.ncom ? h.ncom + 1 : h.me);
		mkd_sb_add(&out, raw, (size_t)(ds0 - raw));
		mkd_sb_adds(&out, de0);
	} else if (h.found && (*h.vs != '"' || !jstr(h.vs, &cfgv)))
		rc = ferr(err, ec, "panelAssets must be a path");
	else if (!(rc = cpanel(rt, slib, od,
	                       h.found ? (cfgv.data ? cfgv.data : "") : NULL,
	                       prevv.data, cac, sizeof(cac), err, ec))) {
		mkd_sb_add(&out, raw,
		            (size_t)((h.found ? h.vs : h.end) - raw));
		if (!h.found)
			h.total ? mkd_sb_addc(&out, ',') : (void)0,
				mkd_sb_adds(&out, "\"panelAssets\":");
		for (mkd_sb_addc(&out, '"'), cp = cac; *cp; cp++) {
			if (*cp == '"' || *cp == '\\')
				mkd_sb_addc(&out, '\\');
			mkd_sb_addc(&out, *cp);
		}
		mkd_sb_addc(&out, '"');
		mkd_sb_adds(&out, h.found ? h.ve : h.end);
	}
	if (!rc && mkd_write_atomic(dst, out.data, out.len, 0644))
		rc = ferr(err, ec, "cannot write bar configuration");
	free(raw);
	mkd_sb_free(&out);
	mkd_sb_free(&cfgv);
	mkd_sb_free(&prevv);
	return rc;
}
