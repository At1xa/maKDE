#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../menubar/code-page.h"
#include "../menubar/image-uuid.h"
#include "../objc.h"
#include "background-layers.h"
#include "floor-producer.h"

/*
 * Exact-build contract for Dock.app arm64e (macOS 27.2.1 build 26B131):
 * LC_UUID C53975B1-2956-3ED4-B699-D4CE2E6A602C.
 * ModernFloorLayer.initWithCoder: +0x000ea1b4; DLMaterialLayerController
 * call site +0x000ea4a4.
 */
enum {
	INIT_OFF = 0x000ea1b4u,
	CALL_OFF = 0x000ea4a4u,
	ARM64_NOP = 0xd503201fu,
	CALL_WORD = 0x97ff42a3u,
	LUMA_SZ = 5,
	LUMA_TAG = 4,
	LAY_SZ = 0x30,
	LAY_EL = 0x28,
	ENV_SZ = 0x39,
	ENV_GRP = 0x18,
	ENV_OBJ = 0x28
};

struct ctrl_fields {
	size_t root, luma, lay, env, rview, subviews, mask;
	id view;
};

#define F(...) set_err(err, esz, __VA_ARGS__)
#define REL_OBJ(r, p)                                          \
        do {                                                   \
                if ((p)) {                                     \
                        if ((r)->objc_release_fn)              \
                                (r)->objc_release_fn(p);       \
                        else                                   \
                                MSG(void, (id)(p), "release"); \
                }                                              \
        } while (0)

static const uint8_t dock_uuid[16] = { 0xc5, 0x39, 0x75, 0xb1, 0x29, 0x56,
                                       0x3e, 0xd4, 0xb6, 0x99, 0xd4, 0xce,
                                       0x2e, 0x6a, 0x60, 0x2c };
static uint32_t *gsite, gorig;
static int gact;

static int
set_err(char *err, size_t esz, const char *fmt, ...)
{
	va_list ap;

	if (!err || !esz)
		return -1;
	va_start(ap, fmt);
	vsnprintf(err, esz, fmt, ap);
	va_end(ap);
	if (!err[0])
		snprintf(err, esz, "Floor producer failure");
	return -1;
}

static void *
ldp(const void *p)
{
	void *v;

	memcpy(&v, p, sizeof(v));
	return v;
}

static int
in_bounds(Class c, const char *n, size_t sz, size_t isz, size_t *out)
{
	Ivar iv = class_getInstanceVariable(c, n);
	ptrdiff_t o = iv ? ivar_getOffset(iv) : -1;

	if (o < (ptrdiff_t)sizeof(void *) || (size_t)o > isz ||
	    sz > isz - (size_t)o)
		return 0;
	*out = (size_t)o;
	return 1;
}

static int
prep(id gc, const struct mak4_floor_swift_ops *in,
     struct mak4_floor_swift_ops *ops, struct ctrl_fields *f, char *err,
     size_t esz)
{
	static const struct {
		const char *n;
		size_t sz, at;
	} cf[5] = { { "rootLayer", sizeof(void *),
	              offsetof(struct ctrl_fields, root) },
	            { "backdropLuma", LUMA_SZ,
		      offsetof(struct ctrl_fields, luma) },
	            { "layoutConfiguration", LAY_SZ,
		      offsetof(struct ctrl_fields, lay) },
	            { "environment", ENV_SZ,
		      offsetof(struct ctrl_fields, env) },
	            { "rootView", sizeof(void *),
		      offsetof(struct ctrl_fields, rview) } };
	Class c, vc;
	size_t isz, vsz, i, j, *oi, *oj;

	if (in) {
		*ops = *in;
		if (!ops->empty_array || !ops->bridge_release)
			return F("Incomplete Swift runtime hooks");
	} else {
		*ops = (struct mak4_floor_swift_ops){
			dlsym(RTLD_DEFAULT, "_swiftEmptyArrayStorage"),
			(void (*)(void *))dlsym(RTLD_DEFAULT,
			                        "swift_bridgeObjectRelease"),
			NULL
		};
		if (!ops->empty_array || !ops->bridge_release)
			return F("Missing Swift runtime symbols for floor "
			         "disposal");
	}
	if (!gc)
		return F("Missing Dock floor glassController");
	c = object_getClass(gc);
	isz = class_getInstanceSize(c);
	for (i = 0; i < 5; i++)
		if (!in_bounds(c, cf[i].n, cf[i].sz, isz,
		               (size_t *)((char *)f + cf[i].at)))
			return F("Unsupported DLMaterialLayerController field "
			         "layout");
	for (i = 0; i < 5; i++)
		for (j = i + 1; j < 5; j++) {
			oi = (size_t *)((char *)f + cf[i].at);
			oj = (size_t *)((char *)f + cf[j].at);
			if (*oi < *oj + cf[j].sz && *oj < *oi + cf[i].sz)
				return F("Overlapping "
				         "DLMaterialLayerController field "
				         "offsets");
		}
	f->view = (id)ldp((const char *)gc + f->rview);
	f->subviews = f->mask = 0;
	if (!f->view)
		return 0;
	vc = object_getClass(f->view);
	vsz = class_getInstanceSize(vc);
	if (!in_bounds(vc, "subviews", sizeof(void *), vsz, &f->subviews) ||
	    !in_bounds(vc, "mask", sizeof(void *), vsz, &f->mask) ||
	    f->subviews == f->mask)
		return F("Unsupported Dock DLView field layout");
	return 0;
}

int
mak4_floor_producer_gate_site(uint32_t *site, uint32_t exp, char *err,
                              size_t esz)
{
	uint32_t nop = ARM64_NOP;
	const char *pe;
	int ke = 0;

	if (!site || exp == ARM64_NOP)
		return F("Invalid floor producer gate address");
	if (gact)
		return (gsite == site && *site == ARM64_NOP) ?
		               0 :
		               F("Floor producer gate already active at "
		                 "another site");
	if (*site != exp)
		return F("Unexpected instruction at Dock floor producer site "
		         "(got 0x%08x, expected 0x%08x)",
		         *site, exp);
	if ((pe = mak4_code_page_patch(site, &nop, 1, &ke)))
		return F("Cannot gate Dock floor producer: %s (%d)", pe, ke);
	gsite = site;
	gorig = exp;
	gact = 1;
	return 0;
}

int
mak4_floor_producer_gate_dock(char *err, size_t esz)
{
	Class fc = objc_getClass("_TtC8DockCore16ModernFloorLayer");
	Method ic = fc ? class_getInstanceMethod(
				 fc, sel_registerName("initWithCoder:")) :
	                 NULL;
	const void *raw;
	Dl_info info;
	uint32_t *site;

	if (!ic)
		return F("Missing ModernFloorLayer initWithCoder: method");
	raw = ptrauth_strip((void *)method_getImplementation(ic),
	                    ptrauth_key_function_pointer);
	if (!raw || !dladdr(raw, &info) || !info.dli_fbase ||
	    !mak4_symbol_uuid(raw, dock_uuid))
		return F("Unsupported Dock build for floor producer "
		         "retirement");
	if ((uintptr_t)raw - (uintptr_t)info.dli_fbase != INIT_OFF)
		return F("ModernFloorLayer offset mismatch (0x%lx)",
		         (unsigned long)((uintptr_t)raw -
		                         (uintptr_t)info.dli_fbase));
	site = (uint32_t *)((uintptr_t)info.dli_fbase + CALL_OFF);
	if (site[-3] != 0x910183e0u || site[-2] != 0x910283e1u ||
	    site[-1] != 0xd2800002u || site[1] != 0xaa1603e0u ||
	    site[2] != 0x94053b5cu)
		return F(
			"ModernFloorLayer layout prologue signature mismatch");
	return mak4_floor_producer_gate_site(site, CALL_WORD, err, esz);
}

int
mak4_floor_producer_restore_gate(char *err, size_t esz)
{
	const char *pe;
	int ke = 0;

	if (!gact)
		return 0;
	if (!gsite || *gsite != ARM64_NOP)
		return F("Another plug-in modified the Dock floor producer "
		         "site");
	if ((pe = mak4_code_page_patch(gsite, &gorig, 1, &ke)))
		return F("Cannot restore Dock floor producer: %s (%d)", pe,
		         ke);
	gsite = NULL;
	gorig = 0;
	gact = 0;
	return 0;
}

int
mak4_floor_producer_gated(void)
{
	return gact && gsite && *gsite == ARM64_NOP;
}

int
mak4_floor_controller_dispose(void *ctrl, void *rl,
                              const struct mak4_floor_swift_ops *ops,
                              char *err, size_t esz)
{
	struct mak4_floor_swift_ops r;
	struct ctrl_fields f;
	char *b = ctrl, *vb, *la, *ev;
	void *os, *om, *oe, *og, *oo, *one = (void *)(uintptr_t)1, *np = NULL;

	if (!rl)
		return F("Missing Dock floor rootLayer");
	if (prep((id)ctrl, ops, &r, &f, err, esz))
		return -1;
	mak4_background_dispose_sublayers(rl);
	if (f.view) {
		vb = (char *)f.view;
		os = ldp(vb + f.subviews);
		memcpy(vb + f.subviews, &r.empty_array, sizeof(void *));
		if (os && os != r.empty_array)
			r.bridge_release(os);
		om = ldp(vb + f.mask);
		memcpy(vb + f.mask, &np, sizeof(void *));
		REL_OBJ(&r, om);
	}
	memset(b + f.luma, 0, LUMA_TAG);
	b[f.luma + LUMA_TAG] = 1;
	la = b + f.lay;
	oe = ldp(la + LAY_EL);
	memset(la, 0, LAY_SZ);
	if (oe)
		r.bridge_release(oe);
	ev = b + f.env;
	og = ldp(ev + ENV_GRP);
	oo = ldp(ev + ENV_OBJ);
	memset(ev, 0, ENV_SZ);
	memcpy(ev + ENV_GRP, &one, sizeof(void *));
	if (og != one) {
		if (og)
			r.bridge_release(og);
		REL_OBJ(&r, oo);
	}
	return 0;
}

int
mak4_floor_controller_disposed(void *ctrl, void *rl,
                               const struct mak4_floor_swift_ops *ops,
                               char *err, size_t esz)
{
	struct mak4_floor_swift_ops r;
	struct ctrl_fields f;
	char *b = ctrl, *vb;

	if (!mak4_background_sublayers_empty(rl))
		return F("Native floor background sublayers are still "
		         "present");
	if (prep((id)ctrl, ops, &r, &f, err, esz))
		return -1;
	if (f.view) {
		vb = (char *)f.view;
		if (ldp(vb + f.subviews) != r.empty_array || ldp(vb + f.mask))
			return F("Native floor DLView subviews were not "
			         "disposed");
	}
	if ((unsigned char)b[f.luma + LUMA_TAG] != 1 ||
	    ldp(b + f.lay + LAY_EL) ||
	    (uintptr_t)ldp(b + f.env + ENV_GRP) != 1)
		return F("Native floor controller cached layout/environment "
		         "is active");
	return 0;
}
