#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

#include "../menubar/skylight-build.h"
#include "dock-spaces.h"

#define O(f) offsetof(struct sls_api, f)
#define ISCF(x, T) ((x) && CFGetTypeID(x) == CF##T##GetTypeID())
#define AT(a, i) CFArrayGetValueAtIndex((CFArrayRef)(a), (i))
#define GET(d, k) CFDictionaryGetValue((d), (k))

static struct sls_api {
	int (*cid)(void), (*bind)(int, CFDictionaryRef),
		(*asgn)(int, int32_t, uint64_t), (*all)(int, int32_t);
	CFArrayRef (*dsp)(int);
	int loaded;
} sls;

static void
sls_load(void)
{
	static const struct {
		const char *n;
		size_t o;
	} s[5] = { { "SLSMainConnectionID", O(cid) },
	           { "SLSCopyManagedDisplaySpaces", O(dsp) },
	           { "SLSSessionSetCurrentSessionWorkspaceApplicationBindings",
		     O(bind) },
	           { "SLSProcessAssignToSpace", O(asgn) },
	           { "SLSProcessAssignToAllSpaces", O(all) } };
	size_t i;

	if (sls.loaded)
		return;
	sls.loaded = 1;
	for (i = 0; i < 5; i++) {
		void *p = dlsym(RTLD_DEFAULT, s[i].n);

		if (mak4_skylight_build(p))
			memcpy((char *)&sls + s[i].o, &p, sizeof(p));
	}
}

CFArrayRef
mak4_dock_copy_display_spaces(void)
{
	int cid;

	sls_load();
	cid = sls.cid ? sls.cid() : 0;
	return sls.dsp && cid ? sls.dsp(cid) : NULL;
}

static int
sp_num(CFDictionaryRef d, CFStringRef k, CFNumberType t, void *out)
{
	CFTypeRef r = GET(d, k);

	return ISCF(r, Number) && CFNumberGetValue((CFNumberRef)r, t, out);
}

static uint64_t
sp_id64(CFDictionaryRef d)
{
	int64_t v = 0;

	return sp_num(d, CFSTR("id64"), kCFNumberSInt64Type, &v) && v > 0 ?
	               (uint64_t)v :
	               0;
}

static int
sp_type(CFDictionaryRef d)
{
	int v = 0;

	return sp_num(d, CFSTR("type"), kCFNumberIntType, &v) ? v : 0;
}

static CFStringRef
sp_uuid(CFDictionaryRef d)
{
	CFTypeRef r = GET(d, CFSTR("uuid"));

	return ISCF(r, String) ? (CFStringRef)r : NULL;
}

static CFArrayRef
disp_spaces(CFArrayRef a, CFIndex i, CFDictionaryRef *out)
{
	CFDictionaryRef d = (CFDictionaryRef)AT(a, i);
	CFTypeRef s;

	if (!ISCF(d, Dictionary) ||
	    !ISCF((s = GET(d, CFSTR("Spaces"))), Array))
		return NULL;
	if (out)
		*out = d;
	return (CFArrayRef)s;
}

static int
same_ci(CFStringRef a, CFStringRef b)
{
	return a && b && !CFStringCompare(a, b, kCFCompareCaseInsensitive);
}

uint64_t
mak4_dock_space_id_for_uuid(CFArrayRef ds, CFStringRef suuid)
{
	CFIndex i, dc, j, sc;

	if (!ds || !suuid || !CFStringGetLength(suuid))
		return 0;
	for (i = 0, dc = CFArrayGetCount(ds); i < dc; i++) {
		CFArrayRef sps = disp_spaces(ds, i, NULL);

		if (!sps)
			continue;
		for (j = 0, sc = CFArrayGetCount(sps); j < sc; j++) {
			CFDictionaryRef s = (CFDictionaryRef)AT(sps, j);

			if (ISCF(s, Dictionary) && same_ci(sp_uuid(s), suuid))
				return sp_id64(s);
		}
	}
	return 0;
}

static size_t
count_user(CFArrayRef sps)
{
	CFIndex j, sc = CFArrayGetCount(sps);
	size_t n = 0;

	for (j = 0; j < sc; j++) {
		CFDictionaryRef s = (CFDictionaryRef)AT(sps, j);

		if (ISCF(s, Dictionary) && !sp_type(s) && sp_uuid(s))
			n++;
	}
	return n;
}

static void
push_choice(struct mak4_space_choice *out, size_t cap, size_t *cnt, int kind,
            int chk, int disp, int desk, uint64_t sid, CFStringRef uuid)
{
	struct mak4_space_choice it = { .kind = kind,
	                                .checked = chk,
	                                .display_index = disp,
	                                .desktop_index = desk,
	                                .space_id = sid };

	if (uuid)
		CFStringGetCString(uuid, it.space_uuid, sizeof(it.space_uuid),
		                   kCFStringEncodingUTF8);
	if (kind == MAK4_SPACE_CHOICE_ALL)
		snprintf(it.title, sizeof(it.title), "All Desktops");
	else if (kind == MAK4_SPACE_CHOICE_THIS_DESKTOP)
		snprintf(it.title, sizeof(it.title), "This Desktop");
	else if (kind == MAK4_SPACE_CHOICE_DISPLAY_DESKTOP)
		snprintf(it.title, sizeof(it.title), "Desktop on Display %d",
		         disp);
	else if (kind == MAK4_SPACE_CHOICE_OTHER_DESKTOP)
		snprintf(it.title, sizeof(it.title),
		         disp > 0 ? "Desktop %d on Display %d" : "Desktop %d",
		         desk, disp);
	else
		snprintf(it.title, sizeof(it.title), "None");
	if (*cnt < cap && out)
		out[*cnt] = it;
	(*cnt)++;
}

size_t
mak4_dock_space_menu_build(CFArrayRef ds, CFStringRef buuid,
                           struct mak4_space_choice *out, size_t cap,
                           int *vis_out)
{
	CFIndex i, dc, j, sc;
	size_t vd = 0, tu = 0, cnt = 0;
	int any = 0, base = 0, dn = 0;

	if (vis_out)
		*vis_out = 0;
	if (!ds)
		return 0;
	dc = CFArrayGetCount(ds);
	for (i = 0; i < dc; i++) {
		CFArrayRef sps = disp_spaces(ds, i, NULL);

		if (sps) {
			vd++;
			tu += count_user(sps);
		}
	}
	if (!vd || (vd == 1 && tu <= 1))
		return 0;
	if (vis_out)
		*vis_out = 1;
	any = same_ci(buuid, CFSTR("AllSpaces"));
	push_choice(out, cap, &cnt, MAK4_SPACE_CHOICE_ALL, any, 0, 0, 0,
	            CFSTR("AllSpaces"));
	for (i = 0; i < dc; i++) {
		CFDictionaryRef d, cur;
		CFArrayRef sps = disp_spaces(ds, i, &d);
		CFStringRef cu = NULL, u;
		int idx, chk;

		if (!sps)
			continue;
		dn++;
		cur = (CFDictionaryRef)GET(d, CFSTR("Current Space"));
		if (ISCF(cur, Dictionary) && !sp_type(cur))
			cu = sp_uuid(cur);
		if (cu) {
			chk = same_ci(buuid, cu);
			any |= chk;
			push_choice(out, cap, &cnt,
			            vd == 1 ?
			                    MAK4_SPACE_CHOICE_THIS_DESKTOP :
			                    MAK4_SPACE_CHOICE_DISPLAY_DESKTOP,
			            chk, dn, 0, sp_id64(cur), cu);
		}
		for (j = 0, idx = base, sc = CFArrayGetCount(sps);
		     buuid && j < sc; j++) {
			CFDictionaryRef s = (CFDictionaryRef)AT(sps, j);

			if (!ISCF(s, Dictionary) || sp_type(s) ||
			    !(u = sp_uuid(s)))
				continue;
			idx++;
			if (same_ci(u, buuid) && !same_ci(u, cu)) {
				push_choice(out, cap, &cnt,
				            MAK4_SPACE_CHOICE_OTHER_DESKTOP, 1,
				            vd == 1 ? 0 : dn, idx, sp_id64(s),
				            u);
				any = 1;
				break;
			}
		}
		base += (int)count_user(sps);
	}
	push_choice(out, cap, &cnt, MAK4_SPACE_CHOICE_NONE, !any, 0, 0, 0,
	            NULL);
	return cnt;
}

struct ws_ctx {
	CFArrayRef sps;
	CFMutableDictionaryRef out;
};

static void
collect_ws(const void *k, const void *v, void *raw)
{
	struct ws_ctx *c = raw;
	uint64_t sid;
	int64_t rv;
	CFNumberRef num;

	if (!ISCF(k, String) || !ISCF(v, String))
		return;
	if (same_ci(v, CFSTR("AllSpaces"))) {
		CFDictionarySetValue(c->out, k, CFSTR("Sticky"));
		return;
	}
	if ((sid = mak4_dock_space_id_for_uuid(c->sps, v)) > 0) {
		rv = (int64_t)sid;
		if ((num = CFNumberCreate(NULL, kCFNumberSInt64Type, &rv))) {
			CFDictionarySetValue(c->out, k, num);
			CFRelease(num);
		}
	}
}

CFDictionaryRef
mak4_dock_ws_bindings_build(CFDictionaryRef ab, CFArrayRef ds)
{
	struct ws_ctx c = { ds,
	                    CFDictionaryCreateMutable(
				    NULL, 0, &kCFTypeDictionaryKeyCallBacks,
				    &kCFTypeDictionaryValueCallBacks) };

	if (!c.out)
		return NULL;
	if (ISCF(ab, Dictionary) && ds)
		CFDictionaryApplyFunction(ab, collect_ws, &c);
	return c.out;
}

int
mak4_dock_spaces_push_live(CFDictionaryRef ab, CFStringRef nv,
                           const pid_t *pids, size_t npid)
{
	int cid, all = 0;
	CFArrayRef ds;
	CFDictionaryRef ws;
	uint64_t sid = 0;
	size_t i;

	sls_load();
	cid = sls.cid ? sls.cid() : 0;
	ds = mak4_dock_copy_display_spaces();
	if (!cid || !ds) {
		if (ds)
			CFRelease(ds);
		return 0;
	}
	if (sls.bind && (ws = mak4_dock_ws_bindings_build(ab, ds))) {
		sls.bind(cid, ws);
		CFRelease(ws);
	}
	if (nv) {
		if (same_ci(nv, CFSTR("AllSpaces")))
			all = 1;
		else
			sid = mak4_dock_space_id_for_uuid(ds, nv);
	}
	for (i = 0; i < npid; i++) {
		if (!pids || pids[i] <= 0)
			continue;
		if (all && sls.all)
			sls.all(cid, (int32_t)pids[i]);
		else if (sls.asgn)
			sls.asgn(cid, (int32_t)pids[i], sid);
	}
	CFRelease(ds);
	return sls.bind || sls.asgn || sls.all;
}
