#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>

#include "../menubar/skylight-build.h"
#include "app-windows.h"
#include "window-spaces.h"

#define O(f) offsetof(struct sls_api, f)
#define ISCF(x, T) ((x) && CFGetTypeID(x) == CF##T##GetTypeID())
#define AT(a, i) CFArrayGetValueAtIndex((CFArrayRef)(a), (i))
#define GET(d, k) CFDictionaryGetValue((d), (k))

static struct sls_api {
	int (*cid)(void), (*cprop)(int, uint32_t, CFStringRef, CFTypeRef *),
		(*setsp)(int, CFStringRef, uint64_t),
		(*front)(const ProcessSerialNumber *, uint32_t, uint32_t),
		(*post)(const ProcessSerialNumber *, const uint8_t *),
		(*unresp)(int, const ProcessSerialNumber *);
	CFArrayRef (*dsp)(int);
	int loaded;
} sls;

static void
sls_load(void)
{
	static const struct {
		const char *n;
		size_t o;
	} s[7] = { { "SLSMainConnectionID", O(cid) },
	           { "SLSCopyWindowProperty", O(cprop) },
	           { "SLSCopyManagedDisplaySpaces", O(dsp) },
	           { "SLSManagedDisplaySetCurrentSpace", O(setsp) },
	           { "_SLPSSetFrontProcessWithOptions", O(front) },
	           { "SLPSPostEventRecordTo", O(post) },
	           { "SLSEventIsAppUnresponsive", O(unresp) } };
	size_t i;

	if (sls.loaded)
		return;
	sls.loaded = 1;
	for (i = 0; i < 7; i++) {
		void *p = dlsym(RTLD_DEFAULT, s[i].n);

		if (mak4_skylight_build(p))
			memcpy((char *)&sls + s[i].o, &p, sizeof(p));
	}
}

static void
cf_utf8(CFTypeRef r, char *dst, size_t cap)
{
	if (!dst || !cap)
		return;
	dst[0] = '\0';
	if (ISCF(r, String))
		CFStringGetCString((CFStringRef)r, dst, (CFIndex)cap,
		                   kCFStringEncodingUTF8);
}

static void
fill_title_alt(uint32_t wid, CFStringRef (*fn)(uint32_t, void *), void *ctx,
               char *dst, size_t cap)
{
	CFStringRef alt;

	if (!dst[0] && fn && (alt = fn(wid, ctx))) {
		cf_utf8(alt, dst, cap);
		CFRelease(alt);
	}
}

static int
dnum(CFDictionaryRef d, CFStringRef k, CFNumberType t, void *out)
{
	CFTypeRef v = d ? GET(d, k) : NULL;

	return ISCF(v, Number) && CFNumberGetValue((CFNumberRef)v, t, out);
}

static uint64_t
win_space(uint32_t wid, void *ctx)
{
	CFArrayRef sp;
	CFTypeRef r;
	int64_t v = 0;
	uint64_t sid = 0;

	(void)ctx;
	if (!wid || !(sp = mak4_window_spaces(wid)))
		return 0;
	if (CFArrayGetCount(sp) > 0 && (r = AT(sp, 0)) && ISCF(r, Number) &&
	    CFNumberGetValue((CFNumberRef)r, kCFNumberSInt64Type, &v) && v > 0)
		sid = (uint64_t)v;
	CFRelease(sp);
	return sid;
}

static CFStringRef
sls_title(uint32_t wid, void *ctx)
{
	int cid = ctx ? *(int *)ctx : 0;
	CFTypeRef r = NULL;

	sls_load();
	if (!sls.cprop || !cid || !wid ||
	    sls.cprop(cid, wid, CFSTR("kCGSWindowTitle"), &r) || !r)
		return NULL;
	if (CFGetTypeID(r) == CFStringGetTypeID())
		return (CFStringRef)r;
	CFRelease(r);
	return NULL;
}

size_t
mak4_app_windows_from_cg(pid_t pid, CFArrayRef cgw,
                         CFStringRef (*copy_title)(uint32_t, void *),
                         uint64_t (*space_fn)(uint32_t, void *), void *ctx,
                         struct mak4_app_window *out, size_t cap)
{
	CFIndex i, tot;
	size_t n = 0;

	if (pid <= 0 || !cgw)
		return 0;
	for (i = 0, tot = CFArrayGetCount(cgw); i < tot; i++) {
		CFDictionaryRef d = (CFDictionaryRef)AT(cgw, i);
		CFTypeRef br, onr;
		CGRect b;
		double al = 1.0;
		int own = 0, lyr = -1, wid = 0, on;
		struct mak4_app_window e;

		if (!ISCF(d, Dictionary) ||
		    !dnum(d, kCGWindowOwnerPID, kCFNumberIntType, &own) ||
		    own != (int)pid ||
		    !dnum(d, kCGWindowLayer, kCFNumberIntType, &lyr) || lyr ||
		    (dnum(d, kCGWindowAlpha, kCFNumberDoubleType, &al) &&
		     al <= 0.0))
			continue;
		br = GET(d, kCGWindowBounds);
		if (!ISCF(br, Dictionary) ||
		    !CGRectMakeWithDictionaryRepresentation(br, &b) ||
		    b.size.width < 1.0 || b.size.height < 1.0 ||
		    !dnum(d, kCGWindowNumber, kCFNumberIntType, &wid) ||
		    wid <= 0)
			continue;
		e = (struct mak4_app_window){ .wid = (uint32_t)wid };
		cf_utf8(GET(d, kCGWindowName), e.title, sizeof(e.title));
		fill_title_alt(e.wid, copy_title, ctx, e.title,
		               sizeof(e.title));
		if (!e.title[0])
			continue;
		e.space_id = space_fn ? space_fn(e.wid, ctx) : 0;
		onr = GET(d, kCGWindowIsOnscreen);
		on = ISCF(onr, Boolean) &&
		     CFBooleanGetValue((CFBooleanRef)onr);
		e.minimized = (!on && !e.space_id) ? 1 : 0;
		e.active = on ? 1 : 0;
		if (n < cap)
			out[n] = e;
		n++;
	}
	return n;
}

static int
ax_copy(AXUIElementRef el, CFStringRef attr, CFTypeID t, CFTypeRef *out)
{
	CFTypeRef v = NULL;

	if (AXUIElementCopyAttributeValue(el, attr, &v) || !v)
		return 0;
	if (t && CFGetTypeID(v) != t) {
		CFRelease(v);
		return 0;
	}
	*out = v;
	return 1;
}

static int
ax_bool(AXUIElementRef el, CFStringRef attr)
{
	CFTypeRef r = NULL;
	int v = 0;

	if (ax_copy(el, attr, CFBooleanGetTypeID(), &r)) {
		v = CFBooleanGetValue((CFBooleanRef)r) != 0;
		CFRelease(r);
	}
	return v;
}

static uint32_t
ax_wid(AXUIElementRef w)
{
	static AXError (*fn)(AXUIElementRef, CGWindowID *);
	static int got;
	CGWindowID wid = 0;

	if (!got) {
		fn = dlsym(RTLD_DEFAULT, "_AXUIElementGetWindow");
		got = 1;
	}
	return fn && w && !fn(w, &wid) ? (uint32_t)wid : 0;
}

static int
skip_ax(AXUIElementRef w)
{
	CFTypeRef sub = NULL;
	int skip;

	if (!ax_copy(w, kAXSubroleAttribute, CFStringGetTypeID(), &sub))
		return 0;
	skip = CFEqual(sub, CFSTR("AXDesktop")) ||
	       CFEqual(sub, kAXSystemDialogSubrole) ||
	       CFEqual(sub, kAXFloatingWindowSubrole);
	CFRelease(sub);
	return skip;
}

size_t
mak4_app_window_list(pid_t pid, int front, struct mak4_app_window *out,
                     size_t cap)
{
	int cid, act = 0;
	AXUIElementRef ax;
	CFTypeRef wins = NULL, tr;
	CFArrayRef cg;
	struct mak4_app_window buf[64], cb[64];
	size_t n = 0, cn, i, k;
	CFIndex an, j;

	(void)front;
	if (pid <= 0)
		return 0;
	sls_load();
	cid = sls.cid ? sls.cid() : 0;
	if ((ax = AXUIElementCreateApplication(pid))) {
		AXUIElementSetMessagingTimeout(ax, 0.25f);
		if (ax_copy(ax, kAXWindowsAttribute, CFArrayGetTypeID(),
		            &wins)) {
			for (j = 0, an = CFArrayGetCount((CFArrayRef)wins);
			     j < an && n < 64; j++) {
				AXUIElementRef w = (AXUIElementRef)AT(wins, j);
				struct mak4_app_window e = { 0 };
				int mn, mnw;

				if (skip_ax(w))
					continue;
				e.wid = ax_wid(w);
				if (ax_copy(w, kAXTitleAttribute,
				            CFStringGetTypeID(), &tr)) {
					cf_utf8(tr, e.title, sizeof(e.title));
					CFRelease(tr);
				}
				if (e.wid)
					fill_title_alt(e.wid, sls_title, &cid,
					               e.title,
					               sizeof(e.title));
				if (!e.title[0] && !e.wid)
					continue;
				mn = ax_bool(w, kAXMinimizedAttribute);
				mnw = ax_bool(w, kAXMainAttribute) ||
				      ax_bool(w, kAXFocusedAttribute);
				e.minimized = mn;
				e.active = (mnw && !mn) ? 1 : 0;
				act |= e.active;
				e.space_id =
					e.wid ? win_space(e.wid, NULL) : 0;
				buf[n++] = e;
			}
			CFRelease(wins);
		}
		CFRelease(ax);
	}
	if ((cg = CGWindowListCopyWindowInfo(
		     kCGWindowListOptionAll |
			     kCGWindowListExcludeDesktopElements,
		     kCGNullWindowID))) {
		cn = mak4_app_windows_from_cg(pid, cg, sls_title, win_space,
		                              &cid, cb, 64);
		if (cn > 64)
			cn = 64;
		for (i = 0; i < cn && n < 64; i++) {
			for (k = 0;
			     cb[i].wid && k < n && buf[k].wid != cb[i].wid;
			     k++)
				;
			if (cb[i].wid && k < n)
				continue;
			if (act || !cb[i].active)
				cb[i].active = 0;
			else
				act = 1;
			buf[n++] = cb[i];
		}
		CFRelease(cg);
	}
	if (out && cap)
		memcpy(out, buf, (n < cap ? n : cap) * sizeof(*out));
	return n;
}

static uint64_t
dict_id64(CFTypeRef d)
{
	int64_t v = 0;

	return ISCF(d, Dictionary) &&
	                       dnum((CFDictionaryRef)d, CFSTR("id64"),
	                            kCFNumberSInt64Type, &v) &&
	                       v > 0 ?
	               (uint64_t)v :
	               0;
}

static void
switch_space(int cid, uint64_t tgt)
{
	CFArrayRef ds, sps;
	CFIndex i, dc, j, sc;

	sls_load();
	if (!cid || !tgt || !sls.dsp || !sls.setsp || !(ds = sls.dsp(cid)))
		return;
	for (i = 0, dc = CFArrayGetCount(ds); i < dc; i++) {
		CFDictionaryRef d = (CFDictionaryRef)AT(ds, i);
		CFTypeRef cur, did;
		int found = 0;

		if (!ISCF(d, Dictionary) ||
		    !ISCF((sps = GET(d, CFSTR("Spaces"))), Array))
			continue;
		for (j = 0, sc = CFArrayGetCount(sps); j < sc && !found; j++)
			if (dict_id64(AT(sps, j)) == tgt)
				found = 1;
		if (!found)
			continue;
		cur = GET(d, CFSTR("Current Space"));
		did = GET(d, CFSTR("Display Identifier"));
		if (dict_id64(cur) != tgt && ISCF(did, String))
			sls.setsp(cid, (CFStringRef)did, tgt);
		break;
	}
	CFRelease(ds);
}

static int
pid_psn(pid_t pid, ProcessSerialNumber *psn)
{
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	return GetProcessForPID(pid, psn) == noErr;
#pragma clang diagnostic pop
}

static void
activate_win(pid_t pid, uint32_t wid)
{
	ProcessSerialNumber psn = { 0, 0 };
	uint8_t b[0xf8];

	sls_load();
	if (!pid_psn(pid, &psn))
		return;
	if (sls.front)
		sls.front(&psn, wid, 0x200u);
	if (sls.post && wid) {
		memset(b, 0, sizeof(b));
		b[0x04] = 0xf8;
		b[0x3a] = 0x10;
		memcpy(b + 0x3c, &wid, sizeof(wid));
		memset(b + 0x20, 0xff, 0x10);
		b[0x08] = 0x01;
		sls.post(&psn, b);
		b[0x08] = 0x02;
		sls.post(&psn, b);
	}
}

int
mak4_app_focus_window(pid_t pid, uint32_t wid)
{
	AXUIElementRef ax;
	CFTypeRef wins = NULL;
	CFIndex i, n;
	uint64_t sid = 0;
	int cid, raised = 0;

	if (pid <= 0)
		return 0;
	sls_load();
	cid = sls.cid ? sls.cid() : 0;
	if (wid && (sid = win_space(wid, NULL)) && cid)
		switch_space(cid, sid);
	if ((ax = AXUIElementCreateApplication(pid))) {
		AXUIElementSetMessagingTimeout(ax, 0.35f);
		if (ax_copy(ax, kAXWindowsAttribute, CFArrayGetTypeID(),
		            &wins)) {
			for (i = 0, n = CFArrayGetCount((CFArrayRef)wins);
			     i < n; i++) {
				AXUIElementRef w = (AXUIElementRef)AT(wins, i);
				uint32_t id = ax_wid(w);

				if ((wid && id != wid) || (!wid && i > 0))
					continue;
				if (ax_bool(w, kAXMinimizedAttribute))
					AXUIElementSetAttributeValue(
						w, kAXMinimizedAttribute,
						kCFBooleanFalse);
				AXUIElementSetAttributeValue(
					w, kAXMainAttribute, kCFBooleanTrue);
				AXUIElementPerformAction(w, kAXRaiseAction);
				raised = 1;
				break;
			}
			CFRelease(wins);
		}
		CFRelease(ax);
	}
	activate_win(pid, wid);
	return raised || wid;
}

int
mak4_app_focus_window_by_title(pid_t pid, const char *title)
{
	struct mak4_app_window l[64];
	size_t n, i;

	if (pid <= 0 || !title || !*title)
		return 0;
	sls_load();
	n = mak4_app_window_list(pid, 1, l, 64);
	if (n > 64)
		n = 64;
	for (i = 0; i < n; i++)
		if (!strcmp(l[i].title, title)) {
			if (l[i].space_id && sls.cid)
				switch_space(sls.cid(), l[i].space_id);
			activate_win(pid, l[i].wid);
			return 1;
		}
	return 0;
}

int
mak4_app_is_unresponsive(pid_t pid)
{
	ProcessSerialNumber psn = { 0, 0 };

	if (pid <= 0)
		return 0;
	sls_load();
	return sls.cid && sls.unresp && pid_psn(pid, &psn) &&
	       sls.unresp(sls.cid(), &psn);
}

int
mak4_app_trigger_expose_hotkey(void)
{
	int (*en)(int) = dlsym(RTLD_DEFAULT, "CGSIsSymbolicHotKeyEnabled");
	int (*val)(int, uint16_t *, uint16_t *, uint32_t *) =
		dlsym(RTLD_DEFAULT, "CGSGetSymbolicHotKeyValue");
	uint16_t ch = 0, vk = 0;
	uint32_t mod = 0;
	CGEventSourceRef src;
	CGEventRef dn, up;

	if (!en || !val || !en(33) || val(33, &ch, &vk, &mod) || vk == 0xFFFF)
		return 0;
	src = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
	dn = CGEventCreateKeyboardEvent(src, (CGKeyCode)vk, 1);
	up = CGEventCreateKeyboardEvent(src, (CGKeyCode)vk, 0);
	if (dn && up) {
		CGEventSetFlags(dn, (CGEventFlags)mod);
		CGEventSetFlags(up, (CGEventFlags)mod);
		CGEventPost(kCGHIDEventTap, dn);
		CGEventPost(kCGHIDEventTap, up);
	}
	if (dn)
		CFRelease(dn);
	if (up)
		CFRelease(up);
	if (src)
		CFRelease(src);
	return dn && up;
}
