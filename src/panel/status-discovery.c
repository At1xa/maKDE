#include <ApplicationServices/ApplicationServices.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <libproc.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../menubar/notification-owner.h"
#include "status-discovery.h"

extern void mkd_status_image_owners(CFMutableSetRef owners);

static inline int
cf_int(CFTypeRef n, int *out)
{
	return n && CFNumberGetValue((CFNumberRef)n, kCFNumberIntType, out);
}

static inline CFStringRef
sym_cfstr(void *h, const char *name)
{
	CFStringRef *kp = dlsym(h, name);
	return kp ? *kp : NULL;
}

static struct {
	CFArrayRef (*apps)(int);
	CFDictionaryRef (*info)(int, CFTypeRef, CFArrayRef);
	CFStringRef k_pid, k_type, k_fg, k_ui;
	CFArrayRef fk;
	int init, ok;
} ls;
static struct {
	Boolean (*trusted)(void);
	AXUIElementRef (*app)(pid_t);
	AXError (*to)(AXUIElementRef, float);
	AXError (*attr)(AXUIElementRef, CFStringRef, CFTypeRef *);
	CFTypeID (*tid)(void);
	AXError (*pid)(AXUIElementRef, pid_t *);
	AXError (*cnt)(AXUIElementRef, CFStringRef, CFIndex *);
	int init, ok;
} ax;
struct cand {
	pid_t pid;
	unsigned char hit;
};

static int
ls_init(void)
{
	const void *fk[3];
	void *h;
	if (ls.init)
		return ls.ok;
	ls.init = 1;
	h = dlopen("/System/Library/Frameworks/CoreServices.framework/"
	           "Frameworks/LaunchServices.framework/LaunchServices",
	           RTLD_LAZY);
	if (!h)
		return 0;
	ls.apps = dlsym(h, "_LSCopyRunningApplicationArray");
	ls.info = dlsym(h, "_LSCopyApplicationInformation");
	ls.k_pid = sym_cfstr(h, "_kLSPIDKey");
	ls.k_type = sym_cfstr(h, "_kLSApplicationTypeKey");
	ls.k_fg = sym_cfstr(h, "_kLSApplicationForegroundTypeKey");
	ls.k_ui = sym_cfstr(h, "_kLSApplicationUIElementTypeKey");
	if (!ls.apps || !ls.info || !ls.k_pid || !ls.k_type || !ls.k_fg ||
	    !ls.k_ui)
		return 0;
	fk[0] = ls.k_pid;
	fk[1] = ls.k_type;
	fk[2] = kCFBundleIdentifierKey;
	ls.fk = CFArrayCreate(NULL, fk, 3, &kCFTypeArrayCallBacks);
	return ls.ok = (ls.fk != NULL);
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
	ax.trusted = dlsym(h, "AXIsProcessTrusted");
	ax.app = dlsym(h, "AXUIElementCreateApplication");
	ax.to = dlsym(h, "AXUIElementSetMessagingTimeout");
	ax.attr = dlsym(h, "AXUIElementCopyAttributeValue");
	ax.tid = dlsym(h, "AXUIElementGetTypeID");
	ax.pid = dlsym(h, "AXUIElementGetPid");
	ax.cnt = dlsym(h, "AXUIElementGetAttributeValueCount");
	if (!ax.trusted || !ax.app || !ax.to || !ax.attr || !ax.tid ||
	    !ax.pid || !ax.cnt)
		return 0;
	return ax.ok = 1;
}
static int
elig(pid_t pid, char *p, size_t sz)
{
	char b[PROC_PIDPATHINFO_MAXSIZE];
	const char *n;
	if (!p) {
		p = b;
		sz = sizeof(b);
	}
	if (pid <= 0 || proc_pidpath(pid, p, (uint32_t)sz) <= 0)
		return 0;
	n = (n = strrchr(p, '/')) ? n + 1 : p;
	return strcmp(n, "WindowServer") && strcmp(n, "panel-items") &&
	       !strstr(p, ".appex/");
}
static int
extras(pid_t pid)
{
	AXUIElementRef ap = ax.app(pid);
	CFTypeRef bar = NULL;
	CFIndex cnt = 0;
	pid_t own = 0;
	if (!ap)
		return 0;
	ax.to(ap, 0.02f);
	if (!ax.attr(ap, CFSTR("AXExtrasMenuBar"), &bar) && bar &&
	    CFGetTypeID(bar) == ax.tid() &&
	    !ax.pid((AXUIElementRef)bar, &own) && own == pid)
		ax.cnt((AXUIElementRef)bar, kAXChildrenAttribute, &cnt);
	if (bar)
		CFRelease(bar);
	CFRelease(ap);
	return cnt > 0;
}
static void
extras_work(void *ctx, size_t idx)
{
	struct cand *cs = ctx;
	cs[idx].hit = (unsigned char)extras(cs[idx].pid);
}
static int
scan_wins(pid_t match, CFMutableSetRef out)
{
	CFArrayRef ws = CGWindowListCopyWindowInfo(kCGWindowListOptionAll, 0);
	CFIndex i, n;
	int found = 0;
	if (!ws)
		return 0;
	for (i = 0, n = CFArrayGetCount(ws); i < n; i++) {
		CFDictionaryRef w = CFArrayGetValueAtIndex(ws, i);
		CFNumberRef pn = CFDictionaryGetValue(w, kCGWindowOwnerPID);
		int lay = 0, own = 0;
		if (!cf_int(CFDictionaryGetValue(w, kCGWindowLayer), &lay) ||
		    lay != 25 || !cf_int(pn, &own))
			continue;
		if (out) {
			if (elig(own, NULL, 0))
				CFSetAddValue(out, pn);
		} else if (own == (int)match) {
			found = 1;
			break;
		}
	}
	CFRelease(ws);
	return found;
}
static int
pid_set(CFMutableSetRef ow, CFSetRef hosted, int pid, int add)
{
	CFNumberRef num = CFNumberCreate(0, kCFNumberIntType, &pid);
	int r;
	if (!num)
		return 0;
	r = add ? (CFSetAddValue(ow, num), 1) :
	          !CFSetContainsValue(ow, num) &&
	                    (!hosted || !CFSetContainsValue(hosted, num));
	CFRelease(num);
	return r;
}
int
mkd_status_probe_pid(pid_t pid)
{
	char p[PROC_PIDPATHINFO_MAXSIZE];
	if (!elig(pid, p, sizeof(p)))
		return 0;
	return mkd_notification_owner_image(p) ||
	       mkd_status_client_image(p) || scan_wins(pid, NULL) ||
	       (ax_init() && ax.trusted() && extras(pid));
}
CFSetRef
mkd_status_discover(CFSetRef hosted)
{
	CFMutableSetRef ow = CFSetCreateMutable(0, 0, &kCFTypeSetCallBacks);
	CFMutableSetRef win_ow =
		CFSetCreateMutable(0, 0, &kCFTypeSetCallBacks);
	dispatch_group_t grp = NULL;
	CFArrayRef apps;
	CFIndex i, n;
	const void **vs;
	if (!ow) {
		if (win_ow)
			CFRelease(win_ow);
		return NULL;
	}
	if (win_ow && (grp = dispatch_group_create())) {
		dispatch_group_async(
			grp,
			dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
			^{
			  scan_wins(0, win_ow);
			});
	} else {
		scan_wins(0, ow);
	}
	mkd_status_image_owners(ow);
	if ((n = CFSetGetCount(ow)) > 0 &&
	    (vs = calloc((size_t)n, sizeof(*vs)))) {
		CFSetGetValues(ow, vs);
		for (i = 0; i < n; i++) {
			int pid = 0;
			if (!cf_int(vs[i], &pid) || !elig(pid, NULL, 0))
				CFSetRemoveValue(ow, vs[i]);
		}
		free(vs);
	}
	if (ax_init() && ax.trusted() && ls_init() && (apps = ls.apps(-2))) {
		CFIndex ac = CFArrayGetCount(apps);
		pid_t self = getpid();
		struct cand *cs =
			ac > 0 ? calloc((size_t)ac, sizeof(*cs)) : NULL;
		size_t ncand = 0, k;
		for (i = 0; cs && i < ac; i++) {
			CFTypeRef asn = CFArrayGetValueAtIndex(apps, i), ty,
				  bid;
			CFDictionaryRef d = ls.info(-2, asn, ls.fk);
			int pid = 0, ok;
			if (!d && !(d = ls.info(-2, asn, NULL)))
				continue;
			ty = CFDictionaryGetValue(d, ls.k_type);
			bid = CFDictionaryGetValue(d, kCFBundleIdentifierKey);
			ok = cf_int(CFDictionaryGetValue(d, ls.k_pid), &pid) &&
			     pid > 0 && pid != self && ty &&
			     (CFEqual(ty, ls.k_fg) || CFEqual(ty, ls.k_ui)) &&
			     (!bid ||
			      CFGetTypeID(bid) != CFStringGetTypeID() ||
			      !CFEqual(bid, CFSTR("com.apple.dock")));
			CFRelease(d);
			if (!ok || !pid_set(ow, hosted, pid, 0) ||
			    !elig(pid, NULL, 0))
				continue;
			cs[ncand++].pid = (pid_t)pid;
		}
		CFRelease(apps);
		if (ncand > 0) {
			dispatch_group_t axg = dispatch_group_create();
			dispatch_queue_t axq = dispatch_get_global_queue(
				QOS_CLASS_USER_INITIATED, 0);
			if (axg) {
				for (k = 0; k < ncand; k++) {
					size_t idx = k;
					dispatch_group_async(axg, axq, ^{
					  extras_work(cs, idx);
					});
				}
				dispatch_group_wait(axg,
				                    DISPATCH_TIME_FOREVER);
				dispatch_release(axg);
			} else {
				dispatch_apply_f(ncand, axq, cs, extras_work);
			}
		}
		for (k = 0; k < ncand; k++)
			if (cs[k].hit)
				pid_set(ow, NULL, (int)cs[k].pid, 1);
		free(cs);
	}
	if (grp) {
		dispatch_group_wait(grp, DISPATCH_TIME_FOREVER);
		dispatch_release(grp);
		if ((n = CFSetGetCount(win_ow)) > 0 &&
		    (vs = calloc((size_t)n, sizeof(*vs)))) {
			CFSetGetValues(win_ow, vs);
			for (i = 0; i < n; i++)
				CFSetAddValue(ow, vs[i]);
			free(vs);
		}
	}
	if (win_ow)
		CFRelease(win_ow);
	return ow;
}
