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
#include <sys/sysctl.h>
#include <unistd.h>
#include "../asset-path.h"
#include "../config.h"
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
char *argv0 __attribute__((weak)) = "mkd";
static struct {
	CFArrayRef (*apps)(int);
	CFDictionaryRef (*info)(int, CFTypeRef, CFArrayRef);
	const void *(*sched)(int, ls_cb_fn, void *, CFTypeRef, CFRunLoopRef,
	                     CFStringRef);
	OSStatus (*mod)(const void *, uint32_t, const uint32_t *, uint32_t,
	                const uint32_t *, CFTypeRef, CFTypeRef);
	OSStatus (*unsched)(const void *);
	CFStringRef k_type, k_fg, k_ui, k_name, k_pid, k_exe;
	CFArrayRef ak;
	int ok;
} ls;
static dispatch_once_t ls_once;
static struct {
	Boolean (*trusted)(void);
	AxEl (*app)(pid_t);
	AXError (*to)(AxEl, float);
	AXError (*attr)(AxEl, CFStringRef, CFTypeRef *);
	CFTypeID (*tid)(void);
	int ok;
} ax;
static dispatch_once_t ax_once;
static dispatch_source_t relief_tm;
#define FAIL(...) return ferr(err, ec, __VA_ARGS__)
#define SOK(b, c, ...) (snprintf((b), (c), __VA_ARGS__) < (int)(c))
#define CFR(p) ((p) ? (CFRelease(p), 0) : 0)
#define LV(a, b, k)                               \
        ((a) && CFDictionaryGetValue((a), (k)) ?  \
                 CFDictionaryGetValue((a), (k)) : \
                 ((b) ? CFDictionaryGetValue((b), (k)) : NULL))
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
	return mkd_copy_atomic(s, d, m, 0);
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
ls_init_impl(void)
{
	void *h;
	const void *ak[5];
	h = dlopen("/System/Library/Frameworks/CoreServices.framework/"
	           "Frameworks/LaunchServices.framework/LaunchServices",
	           RTLD_LAZY);
	if (!h)
		return 0;
	DS(h, ls.apps, "_LSCopyRunningApplicationArray");
	DS(h, ls.info, "_LSCopyApplicationInformation");
	ls.sched = dlsym(h, "_LSScheduleNotificationFunction");
	ls.mod = dlsym(h, "_LSModifyNotification");
	ls.unsched = dlsym(h, "_LSUnscheduleNotificationFunction");
	KS(h, ls.k_type, "_kLSApplicationTypeKey");
	KS(h, ls.k_fg, "_kLSApplicationForegroundTypeKey");
	KS(h, ls.k_ui, "_kLSApplicationUIElementTypeKey");
	KS(h, ls.k_name, "_kLSDisplayNameKey");
	KS(h, ls.k_pid, "_kLSPIDKey");
	KS(h, ls.k_exe, "_kLSExecutablePathKey");
	ak[0] = ls.k_pid;
	ak[1] = ls.k_type;
	ak[2] = ls.k_name;
	ak[3] = kCFBundleIdentifierKey;
	ak[4] = ls.k_exe;
	ls.ak = CFArrayCreate(NULL, ak, 5, &kCFTypeArrayCallBacks);
	return ls.ak != NULL;
}
static void
ls_init_once(void *ctx)
{
	(void)ctx;
	ls.ok = ls_init_impl();
}
static int
ls_init(void)
{
	dispatch_once_f(&ls_once, NULL, ls_init_once);
	return ls.ok;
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
ls_data_has_all(CFDictionaryRef data)
{
	return data && CFDictionaryGetValue(data, ls.k_pid) &&
	       CFDictionaryGetValue(data, ls.k_type) &&
	       CFDictionaryGetValue(data, ls.k_name) &&
	       CFDictionaryGetValue(data, ls.k_exe);
}
static int
ls_query_app(CFTypeRef asn, CFDictionaryRef data, mkd_owner_eligible_fn elig,
             struct mkd_owner_app *out, int trust_data)
{
	CFDictionaryRef d;
	int ok;
	if (trust_data && data && CFDictionaryGetValue(data, ls.k_pid) &&
	    CFDictionaryGetValue(data, ls.k_type) &&
	    ls_fill_app(data, NULL, out)) {
		if (elig && !elig(out))
			return 0;
		if (ls_data_has_all(data))
			return 1;
	}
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
	int trust;
	(void)ts, (void)sid, (void)nid;
	if (code == 0x102 || code == 0x103) {
		CFDictionaryRef info = NULL;
		if (!ls_fill_app(data, NULL, &app) &&
		    (info = ls_info(asn, ls.ak)))
			ls_fill_app(info, data, &app);
		if (CFR(info), app.pid > 0 && w->on_exit)
			w->on_exit(app.pid);
		return;
	}
	trust = (code == 0x100 || code == 0x110);
	if (ls_query_app(asn, data, w->elig, &app, trust) && w->on_app)
		w->on_app(&app, 0);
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
	const char *skip_env = !nn ? getenv("MKD_SKIP_PID") : NULL;
	const char *cap_env = !nn ? getenv("MKD_OWNER_CAP") : NULL;
	pid_t skip_pid = skip_env && *skip_env ? (pid_t)atoi(skip_env) : 0;
	int rev = !nn && getenv("MKD_OWNER_REVERSE") != NULL;
	size_t cap = 8;
	if (cap_env && *cap_env) {
		int cv = atoi(cap_env);
		if (cv >= 1 && cv <= 8)
			cap = (size_t)cv;
	}
	if (!ls_init() || !(apps = ls.apps(-2)))
		return cnt ? (*cnt = 0) : 0, rep ? (*rep = NULL, 0) : 0;
	tot = CFArrayGetCount(apps);
	v = tot ? ecalloc((size_t)tot, sizeof(*v)) : NULL;
	for (i = 0; i < tot; i++) {
		struct mkd_owner_app a;
		int m = !nn;
		if (!ls_query_app(CFArrayGetValueAtIndex(apps, i), NULL, elig,
		                  &a, 0))
			continue;
		if (skip_pid > 0 && a.pid == skip_pid)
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
	run_pool(n, cap, ^(size_t k) {
	  size_t idx = rev ? n - 1 - k : k;
	  v[idx].ok = fn(v[idx].pid, v[idx].nm, &v[idx].rep);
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
		if (nid && ls.unsched)
			ls.unsched(nid);
		if (w->on_app)
			Block_release(w->on_app);
		if (w->on_exit)
			Block_release(w->on_exit);
		free(w);
		return -1;
	}
	if (scan_existing == 2) {
		dispatch_async(dispatch_get_main_queue(), ^{
		  CFArrayRef cur = ls.apps(-2);
		  CFIndex k, cnt;
		  if (!cur)
			  return;
		  for (k = 0, cnt = CFArrayGetCount(cur); k < cnt; k++) {
			  struct mkd_owner_app a;
			  if (ls_query_app(CFArrayGetValueAtIndex(cur, k),
				           NULL, w->elig, &a, 0) &&
			      w->on_app)
				  w->on_app(&a, 1);
		  }
		  CFRelease(cur);
		  mkd_owner_relief_sched();
		});
	} else if (scan_existing && (apps = ls.apps(-2))) {
		for (i = 0, tot = CFArrayGetCount(apps); i < tot; i++) {
			struct mkd_owner_app a;
			if (ls_query_app(CFArrayGetValueAtIndex(apps, i), NULL,
			                 elig, &a, 0) &&
			    w->on_app)
				w->on_app(&a, 1);
		}
		CFRelease(apps);
		mkd_owner_relief_sched();
	}
	return 0;
}
int
mkd_owner_translated(int pid)
{
	struct kinfo_proc kp;
	int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, pid };
	size_t sz = sizeof(kp);
	if (pid <= 0 || sysctl(mib, 4, &kp, &sz, NULL, 0) != 0 ||
	    sz < sizeof(kp))
		return 0;
	return (kp.kp_proc.p_flag & P_TRANSLATED) != 0;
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
ax_init_body(void)
{
	void *h = dlopen(
		"/System/Library/Frameworks/ApplicationServices.framework/"
		"Versions/A/Frameworks/HIServices.framework/HIServices",
		RTLD_LAZY);
	if (!h)
		return 0;
	DS(h, ax.trusted, "AXIsProcessTrusted");
	DS(h, ax.app, "AXUIElementCreateApplication");
	DS(h, ax.to, "AXUIElementSetMessagingTimeout");
	DS(h, ax.attr, "AXUIElementCopyAttributeValue");
	DS(h, ax.tid, "AXUIElementGetTypeID");
	return 1;
}
static void
ax_init_once(void *ctx)
{
	(void)ctx;
	ax.ok = ax_init_body();
}
static int
ax_init(void)
{
	dispatch_once_f(&ax_once, NULL, ax_init_once);
	return ax.ok;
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
enum mkd_owner_verdict
mkd_owner_unsent(struct mkd_owner *o, const char *cmd, int unl)
{
	int un;
	if (o->state == MKD_OWNER_EXITED)
		return MKD_OWNER_GONE;
	un = o->state == MKD_OWNER_UNRECORDED || o->state == MKD_OWNER_STALE;
	if (!strcmp(cmd, "restore"))
		return un || unl ? MKD_OWNER_NATIVE : MKD_OWNER_FAIL;
	return MKD_OWNER_FAIL;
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
	run_pool((size_t)ac, 8, ^(size_t k) {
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
int
mkd_title_copy_style(const char *rt, const char *od, const char *st,
                     const char *sf, char *err, size_t ec)
{
	const char *sel = getenv("MKD_MENU_CONFIG"), *rel, *sl;
	char src[PATH_MAX], dst[PATH_MAX], ad[PATH_MAX], rn[64];
	CFMutableDictionaryRef dict = NULL;
	struct mkd_sb out = { 0 };
	int n, rc = 0, isbar = !strcmp(sf, "bar.json");
	size_t rl;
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
	if (!isbar || mkd_json_load_dict(src, &dict, NULL, 0) <= 0 || !dict) {
		CFR(dict);
		return cpat(src, dst, 0644) ?
		               ferr(err, ec,
		                    isbar ? "cannot copy bar configuration" :
		                            "cannot copy style file: %s",
		                    strerror(errno)) :
		               0;
	}
	dict = mkd_config_resolve_panel(dict, src, rt);
	CFDictionaryRemoveValue(dict, CFSTR("panelAssets"));
	mkd_json_encode(dict, &out, 0);
	if (!out.data || mkd_write_atomic(dst, out.data, out.len, 0644))
		rc = ferr(err, ec, "cannot write bar configuration");
	CFR(dict);
	mkd_sb_free(&out);
	return rc;
}
