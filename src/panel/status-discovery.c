#include <ApplicationServices/ApplicationServices.h>
#include <libproc.h>
#include <objc/message.h>
#include <stdlib.h>
#include <string.h>

#include "../menubar/notification-owner.h"
#include "../objc.h"
#include "status-discovery.h"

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
#define GI(n, o) ((n) && CFNumberGetValue((n), kCFNumberIntType, &(o)))
#define DG(d, k) CFDictionaryGetValue(d, k)
#define SADD CFSetAddValue
#define SHAS CFSetContainsValue
#define AXA AXUIElementCopyAttributeValue
#define AXC AXUIElementGetAttributeValueCount

FN(static int, elig, (pid_t pid), char p[PROC_PIDPATHINFO_MAXSIZE];
   const char *n; RET(pid <= 0 || proc_pidpath(pid, p, sizeof(p)) <= 0, 0);
   n = strrchr(p, '/'), n = n ? n + 1 : p;
   return strcmp(n, "WindowServer") && strcmp(n, "panel-items") &&
          !strstr(p, ".appex/");)
FN(static int, extras, (pid_t pid),
   AXUIElementRef app = AXUIElementCreateApplication(pid);
   CFTypeRef bar = 0; CFIndex cnt = 0; pid_t own = 0; RET(!app, 0);
   AXUIElementSetMessagingTimeout(app, 0.1f);
   IF(!AXA(app, CFSTR("AXExtrasMenuBar"), &bar) &&
              CFGetTypeID(bar) == AXUIElementGetTypeID() &&
              !AXUIElementGetPid(bar, &own) && own == pid,
      AXC(bar, kAXChildrenAttribute, &cnt));
   return REL(bar), CFRelease(app), cnt > 0;)
CFSetRef
mak4_status_discover(CFSetRef hosted)
{
	void *pool = objc_autoreleasePoolPush();
	CFMutableSetRef ow = CFSetCreateMutable(0, 0, &kCFTypeSetCallBacks);
	CFArrayRef ws;
	CFIndex i, n;
	const void **vs;
	unsigned long j, ac;
	RET(!ow, (objc_autoreleasePoolPop(pool), (CFSetRef)0));
	mak4_notification_owners(ow), mak4_status_client_owners(ow);
	if ((n = CFSetGetCount(ow)) > 0 &&
	    (vs = calloc((size_t)n, sizeof(*vs)))) {
		CFSetGetValues(ow, vs);
		for (i = 0; i < n; i++) {
			int pid = 0;
			IF(!GI(vs[i], pid) || !elig(pid),
			   CFSetRemoveValue(ow, vs[i]));
		}
		free(vs);
	}
	if ((ws = CGWindowListCopyWindowInfo(kCGWindowListOptionAll, 0))) {
		for (i = 0, n = CFArrayGetCount(ws); i < n; i++) {
			CFDictionaryRef w = CFArrayGetValueAtIndex(ws, i);
			CFNumberRef pn = DG(w, kCGWindowOwnerPID);
			int lay = 0, pid = 0;
			IF(GI(DG(w, kCGWindowLayer), lay) && lay == 25 &&
			           GI(pn, pid) && elig(pid),
			   SADD(ow, pn));
		}
		CFRelease(ws);
	}
	if (AXIsProcessTrusted()) {
		id apps = MID(mak4_ws(), "runningApplications");
		for (j = 0, ac = mak4_count(apps); j < ac; j++) {
			int pid = MSG(int, mak4_at(apps, j),
			              "processIdentifier");
			CFNumberRef num =
				CFNumberCreate(0, kCFNumberIntType, &pid);
			if (!num)
				continue;
			IF(!SHAS(ow, num) && (!hosted || !SHAS(hosted, num)) &&
			           elig(pid) && extras(pid),
			   SADD(ow, num));
			CFRelease(num);
		}
	}
	return objc_autoreleasePoolPop(pool), ow;
}
