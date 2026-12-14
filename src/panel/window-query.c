#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <stdio.h>

#include "../menubar/skylight-build.h"
#include "window-query.h"

#define IF(c, a) ((c) ? (void)(a) : (void)0)
#define RET(c, v) \
        if (c)    \
        return (v)
#define FN(r, n, a, ...)    \
        r n a               \
        {                   \
                __VA_ARGS__ \
        }
#define REL(p) IF(p, CFRelease(p))
#define SYM(s) mak4_skylight_sym(s)
#define ACB &kCFTypeArrayCallBacks
#define LACK(s) \
        (fputs("window-spaces: SkyLight lacks " s "\n", stderr), (CFArrayRef)0)
static struct {
	int in;
	CFArrayRef (*sp)(int, uint32_t, CFArrayRef),
		(*wn)(int, uint32_t, CFArrayRef, uint32_t, uint64_t *,
		      uint64_t *);
	int (*bounds)(int, uint32_t, CGRect *);
	int (*rg)(const CGRect *, CFTypeRef *);
	void (*sh)(int, uint32_t, CFTypeRef);
} sky;
FN(static int, sconn, (void),
   IF(!sky.in, (sky.in = 1, sky.sp = SYM("SLSCopySpacesForWindows"),
                sky.wn = SYM("SLSCopyWindowsWithOptionsAndTags"),
                sky.bounds = SYM("SLSGetWindowBounds"),
                sky.rg = dlsym(RTLD_DEFAULT, "CGSNewRegionWithRect"),
                sky.sh = SYM("SLSSetWindowEventShape")));
   return mak4_skylight_conn();)
FN(static CFArrayRef, one, (CFNumberType t, const void *v),
   CFNumberRef n = CFNumberCreate(0, t, v);
   CFArrayRef a = n ? CFArrayCreate(0, (const void **)&n, 1, ACB) : 0;
   return REL(n), a;)
CFArrayRef
mak4_window_descriptions(CFArrayRef ns)
{
	CFMutableArrayRef ids;
	CFArrayRef res;
	CFIndex i, n;
	int64_t v;
	RET(!ns, 0);
	RET(!(n = CFArrayGetCount(ns)), CFArrayCreate(0, 0, 0, ACB));
	RET(!(ids = CFArrayCreateMutable(0, n, 0)), 0);
	for (i = 0; i < n; i++) {
		CFTypeRef num = CFArrayGetValueAtIndex(ns, i);
		RET(CFGetTypeID(num) != CFNumberGetTypeID() ||
		            !CFNumberGetValue(num, kCFNumberSInt64Type, &v) ||
		            v <= 0 || v > UINT32_MAX,
		    (CFRelease(ids), (CFArrayRef)0));
		CFArrayAppendValue(ids, (const void *)(uintptr_t)v);
	}
	return res = CGWindowListCreateDescriptionFromArray(ids),
	       CFRelease(ids), res;
}
FN(CFArrayRef, mak4_window_spaces, (uint32_t w), CFArrayRef q, r;
   int c = sconn(); RET(!sky.sp || !c, LACK("SLSCopySpacesForWindows"));
   q = one(kCFNumberSInt32Type, &w), r = q ? sky.sp(c, 7, q) : 0, REL(q);
   IF(!r, fprintf(stderr, "window-spaces: no Spaces for window %u\n", w));
   return r;)
FN(CFArrayRef, mak4_space_window_ids, (uint64_t sp), CFArrayRef q, r;
   uint64_t s = 0, cl = 0; int c = sconn();
   RET(!sky.wn || !c, LACK("SLSCopyWindowsWithOptionsAndTags")); RET(!sp, 0);
   q = one(kCFNumberSInt64Type, &sp), r = q ? sky.wn(c, 0, q, 2, &s, &cl) : 0;
   return REL(q), r;)
FN(int, mak4_panel_input_region, (uint32_t w, CGRect b), CFTypeRef rgn = 0;
   int c = sconn();
   RET(!w || !sky.rg || !sky.sh || !c || sky.rg(&b, &rgn) || !rgn, -1);
   return sky.sh(c, w, rgn), CFRelease(rgn), 0;)
int
mak4_window_bounds(uint32_t w, CGRect *bounds)
{
	int c = sconn();

	return c && sky.bounds && !sky.bounds(c, w, bounds);
}
