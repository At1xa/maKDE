#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <string.h>
#include "../objc-hook.h"
#include "../objc.h"
#include "image-uuid.h"
#include "native-titles.h"
extern id NSApp;
struct Mak4NativeTitles mak4_nt;
static int rem;
static struct mak4_hook hk[3];
static id hs;
#define NT mak4_nt
#define LDW "NSMenuBarLocalDisplayWindow"
#define RMB "NSRemoteMenuBarImpl"
#define LMB "layoutAllMenuBarsImmediately:"
#define RW "replicantWindows"
#define OC objc_getClass
#define K mak4_kind
#define CNT mak4_count
#define AT mak4_at
#define AK mak4_appkit_method
#define AM(c, s, e, k) AK(OC(c), s, e, k)
#define HK(i)            \
        (hk[i].method && \
         method_getImplementation(hk[i].method) == hk[i].replacement)
#define PBI "NSMenuBarPresentationInstance"
#define IMPL() \
        (AM(PBI, "menuBarImpl", "@16@0:8", 1) ? MC(PBI, "menuBarImpl") : 0)
#define PUSH()                                                              \
        (NSApp && MID(NSApp, "mainMenu") &&                                 \
                         AM("NSMenu", "_agent_pushMenuBarItems", "v16@0:8", \
                            0) ?                                            \
                 MV(MID(NSApp, "mainMenu"), "_agent_pushMenuBarItems") :    \
                 (void)0)
static id
allhosts(void)
{
	id r = MC("NSMutableSet", "set"), o, v;
	Class g = OC("NSMenuBarWindowManager");
	Ivar f;
	hs ? MV1(r, "addObjectsFromArray:", id, MID(hs, "allObjects")) :
	     (void)0;
	if (!AK(g, "shared", "@16@0:8", 1))
		return MID(r, "allObjects");
	if (!K((o = MID(g, "shared")), "NSMenuBarWindowManager"))
		return 0;
	if ((f = class_getInstanceVariable(g, "_windowsByDisplay")) &&
	    !strcmp(ivar_getTypeEncoding(f), "@\"NSMutableDictionary\"") &&
	    K((v = object_getIvar(o, f)), "NSDictionary"))
		MV1(r, "addObjectsFromArray:", id, MID(v, "allValues"));
	if ((f = class_getInstanceVariable(g, "_mainWindow")) &&
	    !strcmp(ivar_getTypeEncoding(f), "@\"NSMenuBarDisplayWindow\"") &&
	    (v = object_getIvar(o, f)))
		mak4_add(r, v);
	return MID(r, "allObjects");
}
static void
on_void(id o, SEL s)
{
	int m = s == sel_registerName("setAsMainMenuBar");
	if (NT.act)
		!m ? mak4_add(hs, o) : (void)0, NT.blk++;
	else if (hk[m * 2].original)
		((void (*)(id, SEL))hk[m * 2].original)(o, s);
}
static Method
agentm(void)
{
	Class c = OC("MBMenuBarItemManager");
	Method m;
	if (!c)
		dlopen("/System/Library/PrivateFrameworks/MenuBarClientCore."
		       "framework/MenuBarClientCore",
		       RTLD_LAZY),
			c = OC("MBMenuBarItemManager");
	m = c ? class_getInstanceMethod(
			c, sel_registerName("setItems:completionHandler:")) :
	        0;
	return m && !strcmp(method_getTypeEncoding(m), "v32@0:8@16@?24") ? m :
	                                                                   0;
}
static void
setritems(id o, SEL s, id it, id h)
{
	NT.act ? (NT.pub += CNT(it) != 0, NT.blk++,
	          it = MC("NSArray", "array")) :
		 0;
	hk[1].original ?
		((void (*)(id, SEL, id, id))hk[1].original)(o, s, it, h) :
		(void)0;
}
void
mak4_native_titles_retire(id h)
{
	id w;
	if (K(h, RMB))
		return MV(h, "clearAsMainMenuBar"), PUSH();
	if (!K(h, LDW))
		return;
	hs ? mak4_add(hs, h) : (void)0;
	K((w = MID(h, RW)), "NSArray") ? (NT.ret += CNT(w)) : 0;
	MV(h, "_removeAllReplicants");
}
int
mak4_native_titles_admitted(int hok)
{
	static const char *const cs[5] = { RMB, "NSMenu", LDW, PBI,
	                                   "NSMenuBarWindowManager" };
	static const char *const es[3] = { "v16@0:8", "v20@0:8B16",
	                                   "@16@0:8" };
	static const char ss[] =
		"setAsMainMenuBar\0clearAsMainMenuBar\0" LMB
		"\0_agent_pushMenuBarItems\0_ensureReplicantWindows\0"
		"_removeAllReplicants\0_reconfigDisplay\0"
		"_applyFrameToReplicants\0" RW "\0presentationSettings\0"
		"menuBarImpl\0shared\0";
	const char *ci = "000122222234", *ei = "001000002222", *p = ss;
	id im = IMPL(), ls;
	size_t i, isr = K(im, RMB);
	if (NT.act && hok) {
		if (isr || !HK(0))
			return isr && HK(1) && HK(2);
	} else {
		if (isr && !agentm())
			return 0;
		for (i = 0; i < (isr ? 4UL : 12UL); i++, p += strlen(p) + 1)
			if ((isr || i >= 4) &&
			    !AM(cs[ci[i] - '0'], p, es[ei[i] - '0'], i >= 10))
				return 0;
		if (isr)
			return 1;
	}
	if (!(ls = allhosts()) ||
	    (im && !AK(object_getClass(im), LMB, es[1], 0)))
		return 0;
	for (i = 0; i < CNT(ls); i++)
		if (!K(AT(ls, i), LDW))
			return 0;
	return 1;
}
static int
start_remote(id im)
{
	Method a = agentm(), m = 0;
	if (!a || (!hk[2].method &&
	           !(m = AM(RMB, "setAsMainMenuBar", "v16@0:8", 0))))
		return 0;
	!hk[2].method ? mak4_hook_install(&hk[2], m, (IMP)on_void) : (void)0;
	rem = NT.act = 1, mak4_hook_install(&hk[1], a, (IMP)setritems);
	return MV(im, "clearAsMainMenuBar"), PUSH(), 1;
}
int
mak4_native_titles_start(void)
{
	Method m;
	id im, ls, h, w;
	size_t i;
	int was = NT.act;
	if (was && rem && HK(1) && HK(2))
		return 1;
	im = IMPL();
	if (!was && !mak4_native_titles_admitted(0))
		return 0;
	if ((!was || !rem) && K(im, RMB))
		return start_remote(im) || was;
	if (!was)
		m = AM(LDW, "_ensureReplicantWindows", "v16@0:8", 0),
		hs = (id)CFRetain(mak4_weakset()), rem = 0, NT.act = 1,
		mak4_hook_install(&hk[0], m, (IMP)on_void);
	if (!HK(1) && (m = agentm()))
		mak4_hook_install(&hk[1], m, (IMP)setritems);
	if (rem)
		return 1;
	for (ls = allhosts(), i = 0; i < CNT(ls); i++)
		if (!was || (K((h = AT(ls, i)), LDW) &&
		             K((w = MID(h, RW)), "NSArray") && CNT(w)))
			mak4_native_titles_retire(AT(ls, i));
	return !was ? PUSH() : (void)0, 1;
}
unsigned long
mak4_native_titles_windows(void)
{
	size_t n = 0, i;
	id ls, h, w;
	for (ls = rem ? 0 : allhosts(), i = 0; i < CNT(ls); i++)
		if (K((h = AT(ls, i)), LDW) && K((w = MID(h, RW)), "NSArray"))
			n += CNT(w);
	return n;
}
void
mak4_native_titles_restore(void)
{
	id im, ls, h;
	size_t i;
	int wr = rem;
	if (!NT.act)
		return;
	NT.act = rem = 0, mak4_hook_table_remove(hk, 3);
	for (ls = wr ? 0 : allhosts(), i = 0; i < CNT(ls); i++)
		if (K((h = AT(ls, i)), LDW))
			MV(h, "_reconfigDisplay"),
				MV(h, "_ensureReplicantWindows"),
				MV(h, "_applyFrameToReplicants");
	PUSH(), im = IMPL();
	if (wr && NSApp && MB(NSApp, "isActive") && K(im, RMB))
		MV(im, "setAsMainMenuBar"), MV1(im, LMB, BOOL, YES);
	else if (!wr && AK(object_getClass(im), LMB, "v20@0:8B16", 0))
		MV1(im, LMB, BOOL, YES);
	mak4_assign(&hs, 0);
}
int
mak4_native_titles_clear(void)
{
	if (NT.act)
		return 0;
	return mak4_hook_table_remove(hk, 3) && !hs;
}
