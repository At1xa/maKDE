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
struct tgt {
	pid_t pid;
	char *nm, *rep;
	int ok;
};
typedef void (*ls_cb_fn)(uint32_t, double, CFDictionaryRef, CFTypeRef, void *,
                         int, const void *);
struct ls_api {
	CFArrayRef (*copy_apps)(int);
	CFDictionaryRef (*copy_info)(int, CFTypeRef, CFArrayRef);
	const void *(*sched)(int, ls_cb_fn, void *, CFTypeRef, CFRunLoopRef,
	                     CFStringRef);
	OSStatus (*mod)(const void *, uint32_t, const uint32_t *, uint32_t,
	                const uint32_t *, CFTypeRef, CFTypeRef);
	CFStringRef k_type, k_fg, k_ui, k_name, k_pid, k_exe;
	int init, ok;
};
struct watch_ctx {
	mak4_owner_eligible_fn elig;
	void (^on_app)(const struct mak4_owner_app *, int);
	void (^on_exit)(pid_t);
};
struct jhit {
	const char *ms, *me, *vs, *ve, *pcom, *ncom, *end;
	int found, total;
};
extern char *sandbox_extension_issue_file(const char *, const char *,
                                          unsigned);
char *argv0 = "mak4";
static struct ls_api ls;
#define FAIL(...) return ferr(err, ec, __VA_ARGS__)
#define VMF(p, n) \
        vm_deallocate(mach_task_self(), (vm_address_t)(p), (n) * sizeof(*(p)))
#define DE(p) mach_port_deallocate(mach_task_self(), (p))
#define GQ dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0)
#define SOK(b, c, ...) (snprintf((b), (c), __VA_ARGS__) < (int)(c))
#define CFR(p) ((p) ? (CFRelease(p), 0) : 0)
static int
ferr(char *e, size_t n, const char *fmt, ...)
{
	va_list ap;
	if (e && n)
		va_start(ap, fmt), vsnprintf(e, n, fmt, ap), va_end(ap);
	return -1;
}
static int
cpat(const char *s, const char *d, unsigned m)
{
	char *t = pathf("%s.tmp.%d", d, (int)getpid());
	int r = mak4_copy_file(s, t, m) || rename(t, d);
	return r ? (unlink(t), free(t), -1) : (free(t), 0);
}
static CFStringRef
ls_key(void *h, const char *sym)
{
	CFStringRef *p = dlsym(h, sym);
	return p ? *p : NULL;
}
static int
ls_init(void)
{
	void *h;
	if (ls.init)
		return ls.ok;
	ls.init = 1;
	h = dlopen("/System/Library/Frameworks/CoreServices.framework/"
	           "Frameworks/LaunchServices.framework/LaunchServices",
	           RTLD_LAZY);
	if (!h)
		return 0;
	ls.copy_apps = dlsym(h, "_LSCopyRunningApplicationArray");
	ls.copy_info = dlsym(h, "_LSCopyApplicationInformation");
	ls.sched = dlsym(h, "_LSScheduleNotificationFunction");
	ls.mod = dlsym(h, "_LSModifyNotification");
	ls.k_type = ls_key(h, "_kLSApplicationTypeKey");
	ls.k_fg = ls_key(h, "_kLSApplicationForegroundTypeKey");
	ls.k_ui = ls_key(h, "_kLSApplicationUIElementTypeKey");
	ls.k_name = ls_key(h, "_kLSDisplayNameKey");
	ls.k_pid = ls_key(h, "_kLSPIDKey");
	ls.k_exe = ls_key(h, "_kLSExecutablePathKey");
	return ls.ok = ls.copy_apps && ls.copy_info && ls.k_type && ls.k_fg &&
	               ls.k_ui && ls.k_name && ls.k_pid && ls.k_exe;
}
static const void *
ls_val(CFDictionaryRef a, CFDictionaryRef b, CFStringRef k)
{
	const void *v = a ? CFDictionaryGetValue(a, k) : NULL;
	return v ? v : (b ? CFDictionaryGetValue(b, k) : NULL);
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
ls_fill_app(CFDictionaryRef a, CFDictionaryRef b, struct mak4_owner_app *out)
{
	CFTypeRef pn, ty;
	char path[PATH_MAX];
	const char *sl;
	int pid = 0;
	memset(out, 0, sizeof(*out));
	pn = ls_val(a, b, ls.k_pid);
	if (!pn || CFGetTypeID(pn) != CFNumberGetTypeID() ||
	    !CFNumberGetValue((CFNumberRef)pn, kCFNumberIntType, &pid) ||
	    pid <= 0)
		return 0;
	out->pid = (pid_t)pid;
	ty = ls_val(a, b, ls.k_type);
	out->policy = (ty && CFEqual(ty, ls.k_fg)) ? 0 :
	              (ty && CFEqual(ty, ls.k_ui)) ? 1 :
	                                             2;
	cf_str_buf(ls_val(a, b, ls.k_name), out->name, sizeof(out->name),
	           "App");
	cf_str_buf(ls_val(a, b, kCFBundleIdentifierKey), out->bundle_id,
	           sizeof(out->bundle_id), "");
	cf_str_buf(ls_val(a, b, ls.k_exe), path, sizeof(path), "");
	if (*path)
		sl = strrchr(path, '/'),
		snprintf(out->exe, sizeof(out->exe), "%s", sl ? sl + 1 : path);
	return 1;
}
static void
ls_watch_cb(uint32_t code, double ts, CFDictionaryRef data, CFTypeRef asn,
            void *ctx, int sid, const void *nid)
{
	struct watch_ctx *w = ctx;
	struct mak4_owner_app app;
	CFDictionaryRef info = NULL;
	(void)ts, (void)sid, (void)nid;
	if (code == 0x102 || code == 0x103) {
		if (!ls_fill_app(data, NULL, &app) && asn &&
		    (info = ls.copy_info(-2, asn, NULL)))
			ls_fill_app(info, data, &app);
		if (CFR(info), app.pid > 0 && w->on_exit)
			w->on_exit(app.pid);
		return;
	}
	if (asn)
		info = ls.copy_info(-2, asn, NULL);
	if (ls_fill_app(info, data, &app) && w->elig(&app) && w->on_app)
		w->on_app(&app, 0);
	CFR(info);
}
dispatch_queue_t
mak4_owner_workq(const char *nm)
{
	return dispatch_queue_create(
		nm, dispatch_queue_attr_make_with_qos_class(
			    DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
}
int
mak4_owner_stage_dylib(const char *rt, const char *sub, const char *lib,
                       const char *pfx, char *sd, size_t sc, char *so,
                       size_t soc, char *dst, size_t dc, char *st, size_t stc,
                       char *err, size_t ec)
{
	char src[PATH_MAX], hex[65], sb[256], tb[PATH_MAX];
	if (!SOK(sd, sc, "%s/mak4/%s", mak4_tmpdir(tb, sizeof(tb)), sub))
		FAIL("cannot create state directory");
	mkdir_p(sd);
	if (!SOK(src, sizeof(src), "%s/build/%s.dylib", rt, lib) ||
	    mak4_file_digest(src, MAK4_SHA256, hex))
		FAIL("%s.dylib is missing; run make", lib);
	if ((so && soc && !SOK(so, soc, "%s", src)) ||
	    !SOK(sb, sizeof(sb), "%s-%s", pfx, hex) ||
	    (st && stc && !SOK(st, stc, "%s", sb)) ||
	    !SOK(dst, dc, "%s/%s.dylib", sd, sb))
		FAIL("runtime path too long");
	if (!mak4_stat_is(dst, S_IFREG) && cpat(src, dst, 0755))
		FAIL("cannot stage %s: %s", dst, strerror(errno));
	return 0;
}
char *
mak4_owner_sandbox_read(const char *p, char *err, size_t ec)
{
	char *t = sandbox_extension_issue_file("com.apple.app-sandbox.read", p,
	                                       0);
	return t ? t :
	           (ferr(err, ec, "cannot issue sandbox read extension"),
	            (char *)NULL);
}
unsigned
mak4_owner_run_apps(mak4_owner_eligible_fn elig, const char *const *ns,
                    size_t nn, int (^fn)(pid_t, const char *, char **),
                    size_t *cnt, char **rep)
{
	CFArrayRef apps;
	CFIndex i, tot;
	struct tgt *v;
	struct mak4_sb sb = { 0 };
	size_t n = 0, j;
	unsigned fail = 0;
	if (!ls_init() || !(apps = ls.copy_apps(-2)))
		return cnt ? (*cnt = 0) : 0, rep ? (*rep = NULL, 0) : 0;
	tot = CFArrayGetCount(apps);
	v = tot ? ecalloc((size_t)tot, sizeof(*v)) : NULL;
	for (i = 0; i < tot; i++) {
		CFDictionaryRef info = ls.copy_info(
			-2, CFArrayGetValueAtIndex(apps, i), NULL);
		struct mak4_owner_app a;
		int m = !nn;
		if (!info)
			continue;
		if (ls_fill_app(info, NULL, &a) && elig(&a)) {
			for (j = 0; !m && j < nn; j++)
				m = !strcmp(a.name, ns[j]) ||
				    (*a.exe && !strcmp(a.exe, ns[j]));
			if (m)
				v[n].pid = a.pid,
				v[n++].nm = copy_string(a.name);
		}
		CFRelease(info);
	}
	CFRelease(apps);
	if (cnt)
		*cnt = n;
	if (n == 1) {
		v[0].ok = fn(v[0].pid, v[0].nm, &v[0].rep);
	} else if (n > 1) {
		__block size_t next = 0;
		dispatch_apply(n < 8 ? n : 8, GQ, ^(size_t w) {
		  size_t k;
		  (void)w;
		  while ((k = __atomic_fetch_add(&next, 1, __ATOMIC_RELAXED)) <
			 n)
			  v[k].ok = fn(v[k].pid, v[k].nm, &v[k].rep);
		});
	}
	for (j = 0; j < n; j++) {
		fail += !v[j].ok;
		if (v[j].rep)
			rep ? (void)mak4_sb_adds(&sb, v[j].rep) :
			      (void)fputs(v[j].rep, v[j].ok ? stdout : stderr),
				free(v[j].rep);
		free(v[j].nm);
	}
	return free(v),
	       rep ? (*rep = sb.data, fail) : (n ? fflush(stdout) : 0, fail);
}
int
mak4_owner_watch(mak4_owner_eligible_fn elig, int scan_existing,
                 void (^on_app)(const struct mak4_owner_app *, int),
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
	w = ecalloc(1, sizeof(*w)), w->elig = elig;
	w->on_app = on_app ? Block_copy(on_app) : NULL;
	w->on_exit = on_exit ? Block_copy(on_exit) : NULL;
	nid = ls.sched(-2, ls_watch_cb, w, NULL, CFRunLoopGetMain(),
	               kCFRunLoopCommonModes);
	if (!nid || ls.mod(nid, 6, codes, 0, NULL, NULL, NULL) != noErr) {
		if (w->on_app)
			Block_release(w->on_app);
		if (w->on_exit)
			Block_release(w->on_exit);
		return free(w), -1;
	}
	if (scan_existing && (apps = ls.copy_apps(-2))) {
		for (i = 0, tot = CFArrayGetCount(apps); i < tot; i++) {
			CFDictionaryRef info = ls.copy_info(
				-2, CFArrayGetValueAtIndex(apps, i), NULL);
			struct mak4_owner_app a;
			if (!info)
				continue;
			if (ls_fill_app(info, NULL, &a) && elig(&a) &&
			    w->on_app)
				w->on_app(&a, 1);
			CFRelease(info);
		}
		CFRelease(apps);
	}
	return 0;
}
int
mak4_owner_wait_exit(int pid)
{
	struct kevent chg, ev;
	struct timespec to = { 1, 0 };
	int q = kqueue(), r, e;
	if (q < 0)
		return 0;
	EV_SET(&chg, pid, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0,
	       NULL);
	r = kevent(q, &chg, 1, &ev, 1, &to), e = errno, close(q);
	return r < 0 ? e == ESRCH :
	               r == 1 && ((ev.flags & EV_ERROR) ?
	                                  ev.data == ESRCH :
	                                  (ev.fflags & NOTE_EXIT) != 0);
}
int
mak4_owner_write(const char *d, const struct mak4_owner *o, const char *lib)
{
	char p[PATH_MAX], b[PATH_MAX + 64];
	int n;
	if (!d || !*d || !o || o->pid <= 0 || !o->birth || !lib || !*lib ||
	    strchr(lib, '\n') || strchr(lib, '\r'))
		return (errno = EINVAL), -1;
	if (strlen(lib) >= PATH_MAX ||
	    !SOK(p, sizeof(p), "%s/%d.loaded", d, o->pid))
		return (errno = ENAMETOOLONG), -1;
	n = snprintf(b, sizeof(b), "%llu.%llu\n%s\n",
	             (unsigned long long)(o->birth / 1000000),
	             (unsigned long long)(o->birth % 1000000), lib);
	return n < 0 || (size_t)n >= sizeof(b) ?
	               ((errno = ENAMETOOLONG), -1) :
	               mak4_write_atomic(p, b, (size_t)n, 0644);
}
int
mak4_owner_read(const char *d, const char *nm, int pid, struct mak4_owner *o)
{
	char p[PATH_MAX], r[128], ln[PATH_MAX + 2], *e;
	unsigned long long s, u;
	uint64_t b;
	FILE *fp;
	int ok;
	size_t dl, nl, l;
	const char *bs;
	o->pid = pid, o->state = MAK4_OWNER_INVALID, o->runtime[0] = '\0';
	if (!(o->birth = mak4_process_birth(pid, 1)))
		return (!kill(pid, 0) || errno == ESRCH) ?
		               (o->state = MAK4_OWNER_EXITED) :
		               o->state;
	if (!SOK(p, sizeof(p), "%s/%d.loaded", d, pid))
		return o->state;
	if (!(fp = fopen(p, "r")))
		return errno == ENOENT ? (o->state = MAK4_OWNER_UNRECORDED) :
		                         o->state;
	ok = fgets(r, sizeof(r), fp) != NULL;
	if (!ok || !fgets(ln, sizeof(ln), fp))
		ln[0] = '\0';
	if (fclose(fp) || !ok || !strchr(r, '\n') || r[0] < '0' || r[0] > '9')
		return o->state;
	errno = 0, s = strtoull(r, &e, 10);
	if (errno || *e++ != '.' || *e < '0' || *e > '9')
		return o->state;
	u = strtoull(e, &e, 10);
	if (errno || strcmp(e, "\n") || u >= 1000000 ||
	    s > (UINT64_MAX - u) / 1000000 || !(b = s * 1000000 + u))
		return o->state;
	o->state = b == o->birth ? MAK4_OWNER_LOADED : MAK4_OWNER_STALE;
	if (o->state == MAK4_OWNER_LOADED) {
		dl = strlen(d), nl = strlen(nm), l = strcspn(ln, "\n");
		bs = ln + dl + 1;
		if (l < sizeof(o->runtime) && l > dl + 1 &&
		    !strncmp(ln, d, dl) && ln[dl] == '/' &&
		    !memchr(bs, '/', l - dl - 1) && !strncmp(bs, nm, nl) &&
		    bs[nl] == '-') {
			memcpy(o->runtime, ln, l), o->runtime[l] = '\0';
			if (!mak4_stat_is(o->runtime, S_IFREG))
				o->runtime[0] = '\0';
		}
	}
	return o->state;
}
static CFTypeRef
axat(AXUIElementRef el, CFStringRef a, CFTypeID t)
{
	CFTypeRef v = NULL;
	if (AXUIElementCopyAttributeValue(el, a, &v) != kAXErrorSuccess || !v)
		return NULL;
	return CFGetTypeID(v) == t ? v : (CFRelease(v), (CFTypeRef)NULL);
}
enum mak4_owner_verdict
mak4_owner_unsent(struct mak4_owner *o, const char *cmd, int unl, int ax)
{
	AXUIElementRef app;
	CFTypeRef bar, kd = NULL, t;
	CFIndex i, n;
	int un, fd = 0;
	if (o->state == MAK4_OWNER_EXITED)
		return MAK4_OWNER_GONE;
	un = o->state == MAK4_OWNER_UNRECORDED ||
	     o->state == MAK4_OWNER_STALE || o->state == MAK4_OWNER_ACCESSIBLE;
	if (!strcmp(cmd, "restore"))
		return un || unl ? MAK4_OWNER_NATIVE : MAK4_OWNER_FAIL;
	if (strcmp(cmd, "set") || !ax || !un)
		return MAK4_OWNER_FAIL;
	if (o->state != MAK4_OWNER_ACCESSIBLE) {
		app = AXUIElementCreateApplication(o->pid);
		AXUIElementSetMessagingTimeout(app, .5);
		if ((bar = axat(app, kAXMenuBarAttribute,
		                AXUIElementGetTypeID())))
			AXUIElementSetMessagingTimeout((AXUIElementRef)bar,
			                               .5),
				kd = axat((AXUIElementRef)bar,
				          kAXChildrenAttribute,
				          CFArrayGetTypeID());
		for (i = 0, n = kd ? CFArrayGetCount(kd) : 0; i < n && !fd;
		     i++)
			t = axat((AXUIElementRef)CFArrayGetValueAtIndex(kd, i),
			         kAXTitleAttribute, CFStringGetTypeID()),
			fd = t && CFStringGetLength(t) &&
			     !CFEqual(t, CFSTR("Apple")),
			CFR(t);
		CFR(kd), CFR(bar), CFRelease(app);
		if (fd)
			o->state = MAK4_OWNER_ACCESSIBLE;
	}
	return o->state == MAK4_OWNER_ACCESSIBLE ? MAK4_OWNER_AX :
	                                           MAK4_OWNER_FAIL;
}
int
mak4_owner_set_seen(struct mak4_owner_set *s, int pid)
{
	size_t i;
	for (i = 0; i < s->count; i++)
		if (s->pids[i] == pid)
			return 0;
	if (s->count == s->capacity)
		s->capacity = s->capacity ? s->capacity * 2 : 16,
		s->pids = erealloc(s->pids, s->capacity * sizeof(*s->pids));
	return (s->pids[s->count++] = pid), 1;
}
int
mak4_owner_set_remove(struct mak4_owner_set *s, int pid)
{
	size_t i;
	for (i = 0; i < s->count; i++)
		if (s->pids[i] == pid)
			return (s->pids[i] = s->pids[--s->count]), 1;
	return 0;
}
int
mak4_owner_batch(int ac, const char *const *av, int (^fn)(int))
{
	int *ps, *rs, i, j, fl = 0;
	long v;
	if (ac <= 0 || !av || !fn)
		return -1;
	ps = ecalloc((size_t)ac, sizeof(*ps)),
	rs = ecalloc((size_t)ac, sizeof(*rs));
	for (i = 0; i < ac; i++) {
		if (!av[i] || !*av[i] ||
		    strspn(av[i], "0123456789") != strlen(av[i]) ||
		    (errno = 0, v = strtol(av[i], NULL, 10),
		     errno || v <= 0 || v > INT_MAX))
			return free(rs), free(ps), -1;
		for (ps[i] = (int)v, j = 0; j < i; j++)
			if (ps[j] == ps[i])
				return free(rs), free(ps), -1;
	}
	if (ac == 1)
		rs[0] = !fn(ps[0]);
	else {
		__block size_t next = 0;
		dispatch_apply((size_t)ac < 8 ? (size_t)ac : 8, GQ,
		               ^(size_t w) {
				 size_t k;
				 (void)w;
				 while ((k = __atomic_fetch_add(
						 &next, 1, __ATOMIC_RELAXED)) <
				        (size_t)ac)
					 rs[k] = !fn(ps[k]);
			       });
	}
	for (i = 0; i < ac; i++)
		fl += rs[i];
	return free(rs), free(ps), fl;
}
static kern_return_t
ptab(task_t t, ipc_info_name_array_t *na, mach_msg_type_number_t *nc)
{
	ipc_info_space_t info;
	ipc_info_tree_name_array_t tr;
	mach_msg_type_number_t tc;
	kern_return_t kr = mach_port_space_info(t, &info, na, nc, &tr, &tc);
	return kr == KERN_SUCCESS && tc ? (VMF(tr, tc), kr) : kr;
}
static kern_return_t
fright(task_t t, mach_port_t h, int add, mach_port_t *rem)
{
	ipc_info_name_array_t nm;
	mach_msg_type_number_t nc, i;
	mach_msg_type_name_t dp;
	mach_port_t ext;
	natural_t obj = 0;
	kern_return_t kr;
	if ((kr = ptab(mach_task_self(), &nm, &nc)) != KERN_SUCCESS)
		return kr;
	for (i = 0; i < nc && !obj; i++)
		if (nm[i].iin_name == h &&
		    (nm[i].iin_type & MACH_PORT_TYPE_SEND))
			obj = nm[i].iin_object;
	VMF(nm, nc);
	if (!obj || (kr = ptab(t, &nm, &nc)) != KERN_SUCCESS)
		return obj ? kr : KERN_INVALID_NAME;
	for (kr = KERN_INVALID_NAME, i = 0; i < nc && kr != KERN_SUCCESS;
	     i++) {
		if (!(nm[i].iin_type & MACH_PORT_TYPE_SEND) ||
		    nm[i].iin_object != obj ||
		    mach_port_extract_right(t, nm[i].iin_name,
		                            MACH_MSG_TYPE_COPY_SEND, &ext,
		                            &dp) != KERN_SUCCESS)
			continue;
		if (ext == h && dp == MACH_MSG_TYPE_PORT_SEND) {
			kr = add ? mach_port_mod_refs(t, nm[i].iin_name,
			                              MACH_PORT_RIGHT_SEND,
			                              1) :
			           KERN_SUCCESS;
			if (kr == KERN_SUCCESS && rem)
				*rem = nm[i].iin_name;
		}
		DE(ext);
	}
	return VMF(nm, nc), kr;
}
int
mak4_status_has_host_right(pid_t pid, const char *svc)
{
	mach_port_t h = MACH_PORT_NULL, t = MACH_PORT_NULL;
	kern_return_t kr;
	int fd = 0;
	if (pid <= 0 || pid == getpid())
		return 0;
	if ((kr = bootstrap_look_up(bootstrap_port, svc, &h)) != KERN_SUCCESS)
		return kr == BOOTSTRAP_UNKNOWN_SERVICE ? -1 : 0;
	if (mak4_task_for_pid(pid, &t) == KERN_SUCCESS)
		fd = fright(t, h, 0, NULL) == KERN_SUCCESS, DE(t);
	return DE(h), fd;
}
kern_return_t
mak4_status_offer(pid_t pid, const char *svc,
                  int (^bind)(mach_port_t, mach_port_t, int *))
{
	mach_port_t t = MACH_PORT_NULL, h = MACH_PORT_NULL, rem, ext;
	mach_msg_type_name_t ty;
	kern_return_t kr;
	unsigned i;
	int bd, ow = 0;
	if (!bind || pid <= 0)
		return KERN_INVALID_ARGUMENT;
	if ((kr = bootstrap_look_up(bootstrap_port, svc, &h)) != KERN_SUCCESS)
		return kr;
	if ((kr = mak4_task_for_pid(pid, &t)) != KERN_SUCCESS)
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
		if (kr != KERN_NAME_EXISTS)
			break;
	}
	if (kr != KERN_SUCCESS)
		goto done;
	bd = bind(rem, t, &ow), kr = bd > 0 ? KERN_SUCCESS : KERN_FAILURE;
	if (!ow && bd >= 0 &&
	    mach_port_extract_right(t, rem, MACH_MSG_TYPE_COPY_SEND, &ext,
	                            &ty) == KERN_SUCCESS) {
		if (ext == h && ty == MACH_MSG_TYPE_PORT_SEND)
			mach_port_deallocate(t, rem);
		DE(ext);
	}
done:
	if (MACH_PORT_VALID(t))
		DE(t);
	return DE(h), kr;
}
/* Minimal JSON object scanner for bar.json panelAssets rewriting. */
static const char *
jws(const char *p)
{
	return p + strspn(p, " \t\n\r");
}
static const char *
jstr(const char *p, struct mak4_sb *out)
{
	if (*p++ != '"')
		return NULL;
	while (*p && *p != '"') {
		unsigned char ch = (unsigned char)*p++;
		if (ch < 0x20)
			return NULL;
		if (ch == '\\') {
			char e = *p++;
			if (!e)
				return NULL;
			if (e == 'u') {
				unsigned v = 0;
				int k;
				for (k = 0; k < 4; k++) {
					unsigned char hx = (unsigned char)p[k];
					if (!isxdigit(hx))
						return NULL;
					v = (v << 4) |
					    (unsigned)(isdigit(hx) ?
					                       hx - '0' :
					                       tolower(hx) -
					                               'a' +
					                               10);
				}
				p += 4;
				if (out)
					mak4_sb_addc(out,
					             v < 0x80 ? (char)v : '?');
				continue;
			}
			ch = (unsigned char)(e == 'n' ? '\n' :
			                     e == 'r' ? '\r' :
			                     e == 't' ? '\t' :
			                     e == 'b' ? '\b' :
			                     e == 'f' ? '\f' :
			                                e);
		}
		if (out)
			mak4_sb_addc(out, (char)ch);
	}
	return *p == '"' ? p + 1 : NULL;
}
static const char *
jval(const char *p, int dep)
{
	char cl, *end;
	if (dep > 32)
		return NULL;
	p = jws(p);
	if (*p == '"')
		return jstr(p, NULL);
	if (*p == '{' || *p == '[') {
		cl = *p == '{' ? '}' : ']';
		if (*(p = jws(p + 1)) == cl)
			return p + 1;
		for (;;) {
			if (cl == '}' && (!(p = jstr(p, NULL)) ||
			                  *(p = jws(p)) != ':' || !(p++)))
				return NULL;
			if (!(p = jval(p, dep + 1)))
				return NULL;
			if (*(p = jws(p)) == cl)
				return p + 1;
			if (*p != ',')
				return NULL;
			p = jws(p + 1);
		}
	}
	if (!strncmp(p, "true", 4) || !strncmp(p, "null", 4))
		return p + 4;
	if (!strncmp(p, "false", 5))
		return p + 5;
	if (*p == '-' || isdigit((unsigned char)*p))
		return strtod(p, &end), end > p ? end : NULL;
	return NULL;
}
static int
jfind_key(const char *src, const char *key, struct jhit *h)
{
	const char *p = jws(src), *lc = NULL;
	memset(h, 0, sizeof(*h));
	if (*p != '{')
		return 0;
	if (*(p = jws(p + 1)) == '}')
		return h->end = p, !*jws(p + 1);
	for (;;) {
		struct mak4_sb kb = { 0 };
		const char *ms = p, *vs, *ve, *nx;
		int match;
		if (!(p = jstr(p, &kb)))
			return mak4_sb_free(&kb), 0;
		match = kb.data && !strcmp(kb.data, key), mak4_sb_free(&kb);
		if (*(p = jws(p)) != ':')
			return 0;
		if (!(ve = jval(vs = jws(p + 1), 1)))
			return 0;
		nx = jws(ve), h->total++;
		if (match)
			h->found = 1, h->ms = ms, h->me = ve, h->vs = vs,
			h->ve = ve, h->pcom = lc,
			h->ncom = *nx == ',' ? nx : NULL;
		if (*nx == '}')
			return h->end = nx, !*jws(nx + 1);
		if (*nx != ',')
			return 0;
		lc = nx, p = jws(nx + 1);
	}
}
static void
jappend_esc(struct mak4_sb *sb, const char *s)
{
	for (mak4_sb_addc(sb, '"'); *s; s++) {
		if (*s == '"' || *s == '\\')
			mak4_sb_addc(sb, '\\');
		mak4_sb_addc(sb, *s);
	}
	mak4_sb_addc(sb, '"');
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
	ul = strlen(rel), CC_SHA256_Update(fp, &ul, 8),
	CC_SHA256_Update(fp, rel, (CC_LONG)ul);
	ul = (uint64_t)st.st_size, CC_SHA256_Update(fp, &ul, 8);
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
static int
count_pieces(const char *root, int is_dst)
{
	static const char *const ds[3] = { NULL, "solid", "menu" };
	int di, total = 0;
	for (di = 0; di < 3; di++) {
		char *p = ds[di] ? pathf("%s/%s", root, ds[di]) :
		                   copy_string(root);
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
			if (is_dst)
				total += di || (strcmp(nm, ".stamp") &&
				                strcmp(nm, "solid") &&
				                strcmp(nm, "menu"));
			else
				total += pfilt(de) != 0;
		}
		closedir(dp);
	}
	return total;
}
static int
stamp_hit(const char *dir, const char *od, const char *cand)
{
	char sp[PATH_MAX], ln[PATH_MAX + 256], p[PATH_MAX], rel[PATH_MAX];
	struct stat ss, ds;
	FILE *fp;
	size_t odlen = strlen(od);
	int want = 0;
	if (!cand || strncmp(cand, od, odlen) ||
	    strncmp(cand + odlen, "/panel-", 7) ||
	    !SOK(sp, sizeof(sp), "%s/.stamp", cand) || !(fp = fopen(sp, "r")))
		return 0;
	if (!fgets(ln, sizeof(ln), fp) || (mak4_chomp(ln), strcmp(ln, dir)))
		return fclose(fp), 0;
	while (fgets(ln, sizeof(ln), fp)) {
		long long v[8];
		unsigned long long dino;
		if (sscanf(ln,
		           "%lld %lld %lld %lld %lld %lld %lld %lld %llu "
		           "%[^\n]",
		           v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7,
		           &dino, rel) != 10 ||
		    !SOK(p, sizeof(p), "%s/%s", dir, rel) || stat(p, &ss) ||
		    !S_ISREG(ss.st_mode) || ss.st_size != v[0] ||
		    ss.st_mtimespec.tv_sec != v[1] ||
		    ss.st_mtimespec.tv_nsec != v[2] ||
		    !SOK(p, sizeof(p), "%s/%s", cand, rel) || stat(p, &ds) ||
		    !S_ISREG(ds.st_mode) || ds.st_size != v[3] ||
		    ds.st_mtimespec.tv_sec != v[4] ||
		    ds.st_mtimespec.tv_nsec != v[5] ||
		    ds.st_ctimespec.tv_sec != v[6] ||
		    ds.st_ctimespec.tv_nsec != v[7] ||
		    (unsigned long long)ds.st_ino != dino)
			return fclose(fp), 0;
		want++;
	}
	return fclose(fp), want > 0 && count_pieces(dir, 0) == want &&
	                           count_pieces(cand, 1) == want;
}
static void
write_stamp(const char *dir, const char *stg, const struct vec *ks)
{
	struct mak4_sb sb = { 0 };
	struct stat ss, ds;
	char sp[PATH_MAX], dp[PATH_MAX];
	size_t i;
	mak4_sb_addf(&sb, "%s\n", dir);
	for (i = 0; i < ks->n; i++) {
		if (!SOK(sp, sizeof(sp), "%s/%s", dir, ks->v[i]) ||
		    !SOK(dp, sizeof(dp), "%s/%s", stg, ks->v[i]) ||
		    stat(sp, &ss) || stat(dp, &ds))
			return mak4_sb_free(&sb);
		mak4_sb_addf(&sb,
		             "%lld %lld %lld %lld %lld %lld %lld %lld %llu "
		             "%s\n",
		             (long long)ss.st_size,
		             (long long)ss.st_mtimespec.tv_sec,
		             (long long)ss.st_mtimespec.tv_nsec,
		             (long long)ds.st_size,
		             (long long)ds.st_mtimespec.tv_sec,
		             (long long)ds.st_mtimespec.tv_nsec,
		             (long long)ds.st_ctimespec.tv_sec,
		             (long long)ds.st_ctimespec.tv_nsec,
		             (unsigned long long)ds.st_ino, ks->v[i]);
	}
	if (SOK(dp, sizeof(dp), "%s/.stamp", stg))
		(void)mak4_write_atomic(dp, sb.data, sb.len, 0644);
	mak4_sb_free(&sb);
}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static int
cpanel(const char *rt, const char *slib, const char *od, const char *cfg,
       const char *prev, char *out, size_t oc, char *err, size_t ec)
{
	static const char *const ds[3] = { NULL, "solid", "menu" };
	char leg[PATH_MAX], dir[PATH_MAX], tmp[PATH_MAX], hex[65];
	char *stg = NULL, *p, *c, *sp;
	struct vec ks = { 0 };
	struct dirent **nl;
	CC_SHA256_CTX fp;
	unsigned char dig[CC_SHA256_DIGEST_LENGTH];
	size_t i;
	int di, j, cnt, hm = 0, ok = 1, rc = -1;
	if (cfg) {
		const char *m = mak4_asset_path(cfg, leg, sizeof(leg));
		snprintf(dir, sizeof(dir), m[0] == '/' ? "%s" : "%s/%s",
		         m[0] == '/' ? m : rt, m);
	} else {
		if (!mak4_asset_dir(rt, "panel", dir, sizeof(dir)))
			snprintf(dir, sizeof(dir), "%s/assets/panel", rt);
		p = pathf("%s/pieces.tsv", dir);
		if (!mak4_stat_is(p, S_IFREG) && slib && realpath(slib, tmp))
			snprintf(dir, sizeof(dir), "%s/assets/panel",
			         dirname(dirname(tmp)));
		free(p);
	}
	if (prev && stamp_hit(dir, od, prev) && SOK(out, oc, "%s", prev))
		return 0;
	CC_SHA256_Init(&fp);
	for (di = 0; di < 3; di++) {
		p = ds[di] ? pathf("%s/%s", dir, ds[di]) : copy_string(dir);
		if (di == 2 && !mak4_dir_exists(p)) {
			free(p);
			continue;
		}
		if ((cnt = scandir(p, &nl, pfilt, alphasort)) < 0) {
			ferr(err, ec, "cannot read panel piece directory: %s",
			     p),
				free(p);
			goto out;
		}
		for (j = 0; j < cnt; j++) {
			char *rel = ds[di] ? pathf("%s/%s", ds[di],
			                           nl[j]->d_name) :
			                     copy_string(nl[j]->d_name);
			int sr = (c = pathf("%s/%s", p, nl[j]->d_name),
			          stream_hash(&fp, c, rel, &hm));
			free(c), free(nl[j]);
			if (sr) {
				free(rel);
				while (++j < cnt)
					free(nl[j]);
				free(nl), free(p);
				ferr(err, ec, "cannot read panel piece");
				goto out;
			}
			vpush_owned(&ks, rel);
		}
		free(nl), free(p);
	}
	if (!hm) {
		ferr(err, ec, "missing panel assets; run make assets");
		goto out;
	}
	CC_SHA256_Final(dig, &fp), mak4_digest_hex(dig, 32, hex);
	if (!SOK(out, oc, "%s/panel-%s", od, hex)) {
		ferr(err, ec, "cached artwork path too long");
		goto out;
	}
	for (i = 0; i < ks.n && ok; i++)
		sp = pathf("%s/%s", dir, ks.v[i]),
		p = pathf("%s/%s", out, ks.v[i]), ok = same_file(sp, p),
		free(sp), free(p);
	if (ok && count_pieces(out, 1) == (int)ks.n) {
		write_stamp(dir, out, &ks), rc = 0;
		goto out;
	}
	if (!SOK(tmp, sizeof(tmp), "%s.retired.XXXXXX", out) ||
	    !(stg = mkdtemp(tmp))) {
		ferr(err, ec, "cannot create panel artwork cache directory");
		goto out;
	}
	for (i = 0; i < ks.n; i++) {
		sp = pathf("%s/%s", dir, ks.v[i]),
		p = pathf("%s/%s", stg, ks.v[i]);
		c = copy_string(p), mkdir_p(dirname(c)), free(c);
		if (cpat(sp, p, 0644)) {
			free(sp), free(p),
				ferr(err, ec, "cannot cache panel piece");
			goto out;
		}
		free(sp), free(p);
	}
	write_stamp(dir, stg, &ks);
	if (cache_publish(stg, out) < 0) {
		ferr(err, ec, "publish panel artwork: %s", strerror(errno));
		goto out;
	}
	stg = NULL, rc = 0;
out:
	vfree(&ks);
	if (stg)
		mak4_remove_tree(stg, 0);
	return rc;
}
#pragma clang diagnostic pop
int
mak4_title_copy_style(const char *rt, const char *slib, const char *od,
                      const char *st, const char *sf, char *err, size_t ec)
{
	const char *sel = getenv("MAK4_MENU_CONFIG"), *rel, *sl;
	char src[PATH_MAX], dst[PATH_MAX], cac[PATH_MAX], ad[PATH_MAX], rn[64];
	char *raw, *prev_raw;
	struct jhit h, ph;
	struct mak4_sb out = { 0 }, cfgv = { 0 }, prevv = { 0 };
	int n, rc = 0;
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
			memcpy(rn, rel + 7, rl), rn[rl] = '\0';
			if (mak4_asset_dir(rt, rn, ad, sizeof(ad)))
				n = snprintf(src, sizeof(src), "%s%s", ad, sl);
		}
	}
	if (n >= (int)sizeof(src))
		FAIL("config path too long");
	if (!SOK(dst, sizeof(dst), "%s/%s", od, sf))
		FAIL("target style path too long");
	if (strcmp(sf, "bar.json"))
		return cpat(src, dst, 0644) ?
		               ferr(err, ec, "cannot copy style file: %s",
		                    strerror(errno)) :
		               0;
	if (!(raw = read_text(src)) || !jfind_key(raw, "panelAssets", &h))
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
		mak4_sb_add(&out, raw, (size_t)(ds0 - raw));
		mak4_sb_adds(&out, de0);
	} else if (h.found && (*h.vs != '"' || !jstr(h.vs, &cfgv)))
		rc = ferr(err, ec, "panelAssets must be a path");
	else if (!(rc = cpanel(rt, slib, od,
	                       h.found ? (cfgv.data ? cfgv.data : "") : NULL,
	                       prevv.data, cac, sizeof(cac), err, ec))) {
		if (h.found)
			mak4_sb_add(&out, raw, (size_t)(h.vs - raw)),
				jappend_esc(&out, cac),
				mak4_sb_adds(&out, h.ve);
		else
			mak4_sb_add(&out, raw, (size_t)(h.end - raw)),
				h.total ? mak4_sb_addc(&out, ',') : (void)0,
				mak4_sb_adds(&out, "\"panelAssets\":"),
				jappend_esc(&out, cac),
				mak4_sb_adds(&out, h.end);
	}
	if (!rc && mak4_write_atomic(dst, out.data, out.len, 0644))
		rc = ferr(err, ec, "cannot write bar configuration");
	return free(raw), mak4_sb_free(&out), mak4_sb_free(&cfgv),
	       mak4_sb_free(&prevv), rc;
}
