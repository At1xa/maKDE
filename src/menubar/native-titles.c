#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <string.h>
#include "../objc-hook.h"
#include "../objc.h"
#include "image-uuid.h"
#include "native-titles.h"
extern id NSApp;
struct MkdNativeTitles mkd_nt;
static int rem, adm_remote;
static struct mkd_hook hk[3];
static id hs;
#define LDW "NSMenuBarLocalDisplayWindow"
#define RMB "NSRemoteMenuBarImpl"
#define LMB "layoutAllMenuBarsImmediately:"
#define RW "replicantWindows"
#define HK(i)            \
        (hk[i].method && \
         method_getImplementation(hk[i].method) == hk[i].replacement)
#define PBI "NSMenuBarPresentationInstance"
#define IMPL()                                                            \
        (mkd_appkit_method(objc_getClass(PBI), "menuBarImpl", "@16@0:8", \
                            1) ?                                          \
                 MC(PBI, "menuBarImpl") :                                 \
                 0)
#define PUSH()                                                           \
        (NSApp && MID(NSApp, "mainMenu") &&                              \
                         mkd_appkit_method(objc_getClass("NSMenu"),     \
                                            "_agent_pushMenuBarItems",   \
                                            "v16@0:8", 0) ?              \
                 MV(MID(NSApp, "mainMenu"), "_agent_pushMenuBarItems") : \
                 (void)0)
static id
allhosts(void)
{
	id r = MC("NSMutableSet", "set"), o, v;
	Class g = objc_getClass("NSMenuBarWindowManager");
	Ivar f;
	hs ? MV1(r, "addObjectsFromArray:", id, MID(hs, "allObjects")) :
	     (void)0;
	if (!mkd_appkit_method(g, "shared", "@16@0:8", 1))
		return MID(r, "allObjects");
	if (!mkd_kind((o = MID(g, "shared")), "NSMenuBarWindowManager"))
		return 0;
	if ((f = class_getInstanceVariable(g, "_windowsByDisplay")) &&
	    !strcmp(ivar_getTypeEncoding(f), "@\"NSMutableDictionary\"") &&
	    mkd_kind((v = object_getIvar(o, f)), "NSDictionary"))
		MV1(r, "addObjectsFromArray:", id, MID(v, "allValues"));
	if ((f = class_getInstanceVariable(g, "_mainWindow")) &&
	    !strcmp(ivar_getTypeEncoding(f), "@\"NSMenuBarDisplayWindow\"") &&
	    (v = object_getIvar(o, f)))
		mkd_add(r, v);
	return MID(r, "allObjects");
}
static void
on_void(id o, SEL s)
{
	int m = s == sel_registerName("setAsMainMenuBar");
	if (mkd_nt.act)
		!m ? mkd_add(hs, o) : (void)0, mkd_nt.blk++;
	else if (hk[m * 2].original)
		((void (*)(id, SEL))hk[m * 2].original)(o, s);
}
static Method
agentm(void)
{
	Class c = objc_getClass("MBMenuBarItemManager");
	Method m;
	if (!c) {
		dlopen("/System/Library/PrivateFrameworks/MenuBarClientCore."
		       "framework/MenuBarClientCore",
		       RTLD_LAZY);
		c = objc_getClass("MBMenuBarItemManager");
	}
	m = c ? class_getInstanceMethod(
			c, sel_registerName("setItems:completionHandler:")) :
	        0;
	return m && !strcmp(method_getTypeEncoding(m), "v32@0:8@16@?24") ? m :
	                                                                   0;
}
static void
setritems(id o, SEL s, id it, id h)
{
	mkd_nt.act ? (mkd_nt.pub += mkd_count(it) != 0, mkd_nt.blk++,
	               it = MC("NSArray", "array")) :
		      0;
	hk[1].original ?
		((void (*)(id, SEL, id, id))hk[1].original)(o, s, it, h) :
		(void)0;
}
void
mkd_native_titles_retire(id h)
{
	id w;
	if (mkd_kind(h, RMB)) {
		MV(h, "clearAsMainMenuBar");
		return PUSH();
	}
	if (!mkd_kind(h, LDW))
		return;
	hs ? mkd_add(hs, h) : (void)0;
	mkd_kind((w = MID(h, RW)), "NSArray") ?
		(mkd_nt.ret += mkd_count(w)) :
		0;
	MV(h, "_removeAllReplicants");
}
int
mkd_native_titles_admitted(int hok)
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
	size_t i, isr = mkd_kind(im, RMB);
	if (mkd_nt.act && hok) {
		if (isr || !HK(0))
			return isr && HK(1) && HK(2);
	} else {
		if (isr && adm_remote)
			return 1;
		if (isr && !agentm())
			return 0;
		for (i = 0; i < (isr ? 4UL : 12UL); i++, p += strlen(p) + 1)
			if ((isr || i >= 4) &&
			    !mkd_appkit_method(objc_getClass(cs[ci[i] - '0']),
			                       p, es[ei[i] - '0'], i >= 10))
				return 0;
		if (isr) {
			adm_remote = 1;
			return 1;
		}
	}
	if (!(ls = allhosts()) ||
	    (im && !mkd_appkit_method(object_getClass(im), LMB, es[1], 0)))
		return 0;
	for (i = 0; i < mkd_count(ls); i++)
		if (!mkd_kind(mkd_at(ls, i), LDW))
			return 0;
	return 1;
}
static int
start_remote(id im)
{
	Method a = agentm(), m = 0;
	if (!a ||
	    (!hk[2].method &&
	     !(m = mkd_appkit_method(objc_getClass(RMB), "setAsMainMenuBar",
	                              "v16@0:8", 0))))
		return 0;
	!hk[2].method ? mkd_hook_install(&hk[2], m, (IMP)on_void) : (void)0;
	rem = mkd_nt.act = 1;
	mkd_hook_install(&hk[1], a, (IMP)setritems);
	MV(im, "clearAsMainMenuBar");
	PUSH();
	return 1;
}
int
mkd_native_titles_start(void)
{
	Method m;
	id im, ls, h, w;
	size_t i;
	int was = mkd_nt.act;
	if (was && rem && HK(1) && HK(2))
		return 1;
	im = IMPL();
	if (!was && !mkd_native_titles_admitted(0))
		return 0;
	if ((!was || !rem) && mkd_kind(im, RMB))
		return start_remote(im) || was;
	if (!was) {
		m = mkd_appkit_method(objc_getClass(LDW),
		                       "_ensureReplicantWindows", "v16@0:8",
		                       0);
		hs = (id)CFRetain(mkd_weakset());
		rem = 0;
		mkd_nt.act = 1;
		mkd_hook_install(&hk[0], m, (IMP)on_void);
	}
	if (!HK(1) && (m = agentm()))
		mkd_hook_install(&hk[1], m, (IMP)setritems);
	if (rem)
		return 1;
	for (ls = allhosts(), i = 0; i < mkd_count(ls); i++)
		if (!was ||
		    (mkd_kind((h = mkd_at(ls, i)), LDW) &&
		     mkd_kind((w = MID(h, RW)), "NSArray") && mkd_count(w)))
			mkd_native_titles_retire(mkd_at(ls, i));
	return !was ? PUSH() : (void)0, 1;
}
unsigned long
mkd_native_titles_windows(void)
{
	size_t n = 0, i;
	id ls, h, w;
	for (ls = rem ? 0 : allhosts(), i = 0; i < mkd_count(ls); i++)
		if (mkd_kind((h = mkd_at(ls, i)), LDW) &&
		    mkd_kind((w = MID(h, RW)), "NSArray"))
			n += mkd_count(w);
	return n;
}
void
mkd_native_titles_restore(void)
{
	id im, ls, h;
	size_t i;
	int wr = rem;
	if (!mkd_nt.act)
		return;
	mkd_nt.act = rem = 0;
	mkd_hook_table_remove(hk, 3);
	for (ls = wr ? 0 : allhosts(), i = 0; i < mkd_count(ls); i++)
		if (mkd_kind((h = mkd_at(ls, i)), LDW)) {
			MV(h, "_reconfigDisplay");
			MV(h, "_ensureReplicantWindows");
			MV(h, "_applyFrameToReplicants");
		}
	PUSH();
	im = IMPL();
	if (wr && NSApp && MB(NSApp, "isActive") && mkd_kind(im, RMB)) {
		MV(im, "setAsMainMenuBar");
		MV1(im, LMB, BOOL, YES);
	} else if (!wr && mkd_appkit_method(object_getClass(im), LMB,
	                                     "v20@0:8B16", 0))
		MV1(im, LMB, BOOL, YES);
	mkd_assign(&hs, 0);
}
int
mkd_native_titles_clear(void)
{
	if (mkd_nt.act)
		return 0;
	return mkd_hook_table_remove(hk, 3) && !hs;
}
