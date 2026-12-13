#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CGGeometry.h>
#include <dlfcn.h>
#include <limits.h>
#include <mach-o/loader.h>
#include <math.h>
#include <pthread.h>
#include <string.h>
#include "../menubar/skylight-build.h"
#include "native-state.h"
#define CFPD                                                     \
        kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, \
                kCFPreferencesAnyHost
#define IST(v, t) ((v) && CFGetTypeID(v) == CF##t##GetTypeID())
#define DV(d, k) CFDictionaryGetValue(d, CFSTR(k))
#define DI64(d, k, v) \
        (IST(DV(d, k), Number) && CFNumberGetValue(DV(d, k), 4, v))
#define Z(c, e) ((c) ? (void)(e) : (void)0)
static uint32_t (*cg_main_disp)(void);
static uint32_t (*sls_conn)(void);
static void (*sls_rect)(uint32_t, CGRect *, int32_t *, int32_t *);
static CFArrayRef (*sls_spaces)(uint32_t);
static pthread_once_t sls_once = PTHREAD_ONCE_INIT;
static void *
sl_sym(void *h, const char *n)
{
	void *sym = dlsym(h ? h : RTLD_DEFAULT, n);
	return mak4_skylight_build(sym) ? sym : 0;
}
static void
res_sls(void)
{
	void *cg = dlopen("/System/Library/Frameworks/CoreGraphics.framework/"
	                  "CoreGraphics",
	                  RTLD_LAZY);
	void *sl = dlopen("/System/Library/PrivateFrameworks/"
	                  "SkyLight.framework/SkyLight",
	                  RTLD_LAZY);
	cg_main_disp = cg ? dlsym(cg, "CGMainDisplayID") :
	                    dlsym(RTLD_DEFAULT, "CGMainDisplayID");
	sls_conn = sl_sym(sl, "SLSMainConnectionID");
	sls_rect = sl_sym(sl, "SLSGetDockRectWithOrientation");
	sls_spaces = sl_sym(sl, "SLSCopyManagedDisplaySpaces");
}
static uint32_t
cid_get(void)
{
	return pthread_once(&sls_once, res_sls),
	       sls_conn ? (Z(cg_main_disp, (void)cg_main_disp()), sls_conn()) :
	                  0;
}
int
mak4_dock_geometry_read(struct mak4_dock_geometry *g)
{
	struct mak4_dock_geometry r = { { { INFINITY, INFINITY }, { 0, 0 } },
	                                INT32_MIN,
	                                INT32_MIN };
	uint32_t c = cid_get();
	if (!c || !sls_rect)
		return 0;
	sls_rect(c, &r.frame, &r.reason, &r.orientation);
	if (!isfinite(r.frame.origin.x) || !isfinite(r.frame.origin.y) ||
	    !isfinite(r.frame.size.width) || !isfinite(r.frame.size.height) ||
	    r.frame.size.width < 0 || r.frame.size.height < 0 ||
	    r.reason == INT32_MIN || r.orientation == INT32_MIN)
		return 0;
	return *g = r, 1;
}
int
mak4_dock_workspace_count(CFArrayRef ds, int32_t *cnt)
{
	CFMutableSetRef ids;
	CFIndex i, j, nd, ns;
	int ok = 0;
	if (*cnt = 0,
	    !IST(ds, Array) || !(nd = CFArrayGetCount(ds)) ||
	            !(ids = CFSetCreateMutable(0, 0, &kCFTypeSetCallBacks)))
		return 0;
	for (i = 0; i < nd; i++) {
		CFDictionaryRef d = CFArrayGetValueAtIndex(ds, i);
		CFArrayRef sp;
		if (!IST(d, Dictionary) || !(sp = DV(d, "Spaces")) ||
		    !IST(sp, Array) || !(ns = CFArrayGetCount(sp)))
			goto done;
		for (j = 0; j < ns; j++) {
			CFDictionaryRef s = CFArrayGetValueAtIndex(sp, j);
			int64_t k, num;
			CFNumberRef idn;
			if (!IST(s, Dictionary) || !DI64(s, "type", &k) ||
			    k < 0 || !DI64(s, "id64", &num) || num <= 0)
				goto done;
			if (k)
				continue;
			idn = DV(s, "id64");
			if (CFSetContainsValue(ids, idn) ||
			    (CFSetAddValue(ids, idn),
			     CFSetGetCount(ids) > INT32_MAX))
				goto done;
		}
	}
	if (CFSetGetCount(ids))
		*cnt = (int32_t)CFSetGetCount(ids), ok = 1;
done:
	return CFRelease(ids), ok;
}
int
mak4_dock_workspace_read(int32_t *cnt)
{
	CFArrayRef ds;
	uint32_t c = cid_get();
	int ok;
	if (*cnt = 0, !c || !sls_spaces)
		return 0;
	ds = sls_spaces(c), ok = mak4_dock_workspace_count(ds, cnt);
	return Z(ds, CFRelease(ds)), ok;
}
void
mak4_spring_init(struct mak4_spring_preferences *s)
{
	memset(s, 0, sizeof(*s)), s->enabled = 1, s->delay = 0.668f;
}
void
mak4_spring_update(struct mak4_spring_preferences *s, CFTypeRef en,
                   CFTypeRef dl)
{
	float v = 0;
	Z(IST(en, Boolean), s->enabled = CFBooleanGetValue(en));
	s->delay = 0.668f;
	if (IST(dl, Number))
		CFNumberGetValue(dl, kCFNumberFloat32Type, &v),
			s->delay = (double)(v + v) < 0.2 ? 0.2f : v + v;
}
int
mak4_spring_refresh(struct mak4_spring_preferences *s)
{
	CFTypeRef en, dl;
	if (!CFPreferencesSynchronize(CFPD))
		return s->available = 0, 0;
	en = CFPreferencesCopyValue(CFSTR("com.apple.springing.enabled"),
	                            CFPD);
	dl = CFPreferencesCopyValue(CFSTR("com.apple.springing.delay"), CFPD);
	mak4_spring_update(s, en, dl), Z(en, CFRelease(en));
	return Z(dl, CFRelease(dl)), s->available = 1, 1;
}
static void
spr_chg(CFNotificationCenterRef c, void *o, CFStringRef n, const void *ob,
        CFDictionaryRef i)
{
	(void)c, (void)n, (void)ob, (void)i, mak4_spring_refresh(o);
}
int
mak4_spring_start(struct mak4_spring_preferences *s, CFStringRef note)
{
	mak4_spring_stop(s);
	if (!(s->center = CFNotificationCenterGetDistributedCenter()))
		return 0;
	if (!(s->notification = CFStringCreateCopy(0, note)))
		return s->center = 0, 0;
	CFNotificationCenterAddObserver(s->center, s, spr_chg, s->notification,
	                                0, 4);
	return mak4_spring_refresh(s);
}
void
mak4_spring_stop(struct mak4_spring_preferences *s)
{
	Z(s->center && s->notification,
	  CFNotificationCenterRemoveObserver(s->center, s, s->notification,
	                                     0));
	Z(s->notification, CFRelease(s->notification));
	s->notification = 0, s->center = 0, s->available = 0;
}
