#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../menubar/code-page.h"
#include "../menubar/image-uuid.h"
#include "../objc.h"
#include "floor.h"
#define NOP 0xd503201fu
#define F(...) (e && z ? (snprintf(e, z, __VA_ARGS__), -1) : -1)
#define SV_REL(s) (mak4_rel((s)->l), mak4_rel((s)->p), *(s) = (struct sv){ 0 })
#define RO(r, p)                                                 \
        ((p) ? ((r)->objc_release_fn ? (r)->objc_release_fn(p) : \
                                       MV((id)(p), "release")) : \
               (void)0)
#define OPS struct mak4_floor_swift_ops
#define Z(c, e) ((c) ? (void)(e) : (void)0)
static const uint8_t uuid[16] = { 0xc5, 0x39, 0x75, 0xb1, 0x29, 0x56,
                                  0x3e, 0xd4, 0xb6, 0x99, 0xd4, 0xce,
                                  0x2e, 0x6a, 0x60, 0x2c };
static struct sv {
	id l, p;
	unsigned idx, ord;
} sv[5];
static unsigned seq;
static uint32_t *gsite, gorig;
static int gact;
struct cf {
	size_t o[5], sub, msk;
	id view;
};
static void *
ldp(const void *p)
{
	void *v;
	memcpy(&v, p, 8);
	return v;
}
static int
inb(Class c, const char *n, size_t sz, size_t isz, size_t *out)
{
	Ivar iv = class_getInstanceVariable(c, n);
	ptrdiff_t o = iv ? ivar_getOffset(iv) : -1;
	return o >= 8 && (size_t)o <= isz && sz <= isz - (size_t)o ?
	               (*out = (size_t)o, 1) :
	               0;
}
int
mak4_background_detached(void)
{
	int i;
	for (i = 0; i < 5; i++)
		if (sv[i].l && MID(sv[i].l, "superlayer"))
			return 0;
	return 1;
}
void
mak4_background_detach(unsigned slot, void *obj)
{
	struct sv *s;
	id l = obj, p;
	if (slot >= 5)
		abort();
	if (s = &sv[slot], !(p = MID(l, "superlayer")))
		return Z(s->l != l, SV_REL(s));
	SV_REL(s);
	s->l = (id)CFRetain(l);
	s->p = (id)CFRetain(p);
	s->ord = ++seq;
	s->idx = (unsigned)MSG1(unsigned long, MID(p, "sublayers"),
	                        "indexOfObjectIdenticalTo:", id, l);
	MV(l, "removeFromSuperlayer");
}
void
mak4_background_restore(void)
{
	unsigned i, n;
	struct sv *last;
	for (;;) {
		for (last = 0, i = 0; i < 5; i++)
			if (sv[i].l && (!last || sv[i].ord > last->ord))
				last = &sv[i];
		if (!last)
			break;
		if (!MID(last->l, "superlayer")) {
			n = (unsigned)mak4_count(MID(last->p, "sublayers"));
			MV2(last->p, "insertSublayer:atIndex:", id, last->l,
			    unsigned, last->idx < n ? last->idx : n);
		}
		SV_REL(last);
	}
	seq = 0;
}
static void
strip_layer(id l, int del)
{
	id s, cp, m;
	unsigned long i, n;
	if (!l)
		return;
	s = MID(l, "sublayers"), cp = s ? MID(s, "copy") : nil;
	MV1(l, "setSublayers:", id, nil);
	for (i = 0, n = mak4_count(cp); i < n; i++)
		strip_layer(mak4_at(cp, i), 1);
	MV(cp, "release");
	if ((m = MID(l, "mask"))) {
		strip_layer(m, 1);
		MV1(l, "setMask:", id, nil);
	}
	MV1(l, "setFilters:", id, nil);
	MV1(l, "setBackgroundFilters:", id, nil);
	Z(del, MV1(l, "setDelegate:", id, nil));
}
void
mak4_background_dispose_sublayers(void *o)
{
	Z(o, (strip_layer(o, 0), MV1((id)o, "setFrame:", CGRect, CGRectZero)));
}
int
mak4_background_sublayers_empty(void *o)
{
	return o && !mak4_count(MID((id)o, "sublayers")) &&
	       !MID((id)o, "mask") &&
	       CGRectEqualToRect(MSG(CGRect, (id)o, "frame"), CGRectZero);
}
static int
prep(id gc, const OPS *in, OPS *op, struct cf *f, char *e, size_t z)
{
	static const char cn[] =
		"rootLayer\0backdropLuma\0layoutConfiguration\0environment\0"
		"rootView\0";
	static const uint8_t cs[5] = { 8, 5, 0x30, 0x39, 8 };
	Class c, vc;
	size_t isz, vsz, i, j;
	const char *p = cn;
	*op = in ? *in :
	           (OPS){ dlsym(RTLD_DEFAULT, "_swiftEmptyArrayStorage"),
	                  dlsym(RTLD_DEFAULT, "swift_bridgeObjectRelease"),
	                  0 };
	if (!op->empty_array || !op->bridge_release || !gc)
		return F("Missing Swift hooks or glassController");
	c = object_getClass(gc);
	isz = class_getInstanceSize(c);
	for (i = 0; i < 5; i++, p += strlen(p) + 1)
		if (!inb(c, p, cs[i], isz, &f->o[i]))
			return F("Unsupported DLMaterialLayerController");
	for (i = 0; i < 5; i++)
		for (j = i + 1; j < 5; j++)
			if (f->o[i] < f->o[j] + cs[j] &&
			    f->o[j] < f->o[i] + cs[i])
				return F("Overlapping controller fields");
	f->view = (id)ldp((const char *)gc + f->o[4]);
	f->sub = f->msk = 0;
	if (!f->view)
		return 0;
	vc = object_getClass(f->view);
	vsz = class_getInstanceSize(vc);
	return !inb(vc, "subviews", 8, vsz, &f->sub) ||
	                       !inb(vc, "mask", 8, vsz, &f->msk) ||
	                       f->sub == f->msk ?
	               F("Unsupported DLView layout") :
	               0;
}
int
mak4_floor_producer_gate_site(uint32_t *s, uint32_t exp, char *e, size_t z)
{
	uint32_t nop = NOP;
	const char *pe;
	int ke = 0;
	if (!s || exp == NOP)
		return F("Invalid gate address");
	if (gact)
		return gsite == s && *s == NOP ? 0 :
		                                 F("Gate active elsewhere");
	if (*s != exp)
		return F("Unexpected insn 0x%08x != 0x%08x", *s, exp);
	if ((pe = mak4_code_page_patch(s, &nop, 1, &ke)))
		return F("Cannot gate: %s (%d)", pe, ke);
	gsite = s;
	gorig = exp;
	gact = 1;
	return 0;
}
int
mak4_floor_producer_gate_dock(char *e, size_t z)
{
	Class fc = objc_getClass("_TtC8DockCore16ModernFloorLayer");
	Method ic = fc ? class_getInstanceMethod(
				 fc, sel_registerName("initWithCoder:")) :
	                 0;
	const void *raw;
	Dl_info di;
	uint32_t *s;
	if (!ic)
		return F("Missing initWithCoder:");
	raw = ptrauth_strip((void *)method_getImplementation(ic),
	                    ptrauth_key_function_pointer);
	if (!raw || !dladdr(raw, &di) || !di.dli_fbase ||
	    !mak4_symbol_uuid(raw, uuid) ||
	    (uintptr_t)raw - (uintptr_t)di.dli_fbase != 0x000ea1b4u)
		return F("Unsupported Dock build");
	s = (uint32_t *)((uintptr_t)di.dli_fbase + 0x000ea4a4u);
	if (s[-3] != 0x910183e0u || s[-2] != 0x910283e1u ||
	    s[-1] != 0xd2800002u || s[1] != 0xaa1603e0u || s[2] != 0x94053b5cu)
		return F("Prologue signature mismatch");
	return mak4_floor_producer_gate_site(s, 0x97ff42a3u, e, z);
}
int
mak4_floor_producer_restore_gate(char *e, size_t z)
{
	const char *pe;
	int ke = 0;
	if (!gact)
		return 0;
	if (!gsite || *gsite != NOP)
		return F("Floor gate modified externally");
	if ((pe = mak4_code_page_patch(gsite, &gorig, 1, &ke)))
		return F("Cannot restore gate: %s (%d)", pe, ke);
	gsite = 0;
	gorig = 0;
	gact = 0;
	return 0;
}
int
mak4_floor_producer_gated(void)
{
	return gact && gsite && *gsite == NOP;
}
int
mak4_floor_controller_dispose(void *ctrl, void *rl, const OPS *op, char *e,
                              size_t z)
{
	OPS r;
	struct cf f;
	char *b = ctrl, *vb, *la, *ev;
	void *os, *om, *oe, *og, *oo, *one = (void *)(uintptr_t)1, *np = 0;
	if (!rl || prep((id)ctrl, op, &r, &f, e, z))
		return rl ? -1 : F("Missing rootLayer");
	if (mak4_background_dispose_sublayers(rl), (vb = (char *)f.view)) {
		os = ldp(vb + f.sub);
		memcpy(vb + f.sub, &r.empty_array, 8);
		Z(os && os != r.empty_array, r.bridge_release(os));
		om = ldp(vb + f.msk);
		memcpy(vb + f.msk, &np, 8);
		RO(&r, om);
	}
	memset(b + f.o[1], 0, 4);
	b[f.o[1] + 4] = 1;
	la = b + f.o[2];
	oe = ldp(la + 0x28);
	memset(la, 0, 0x30);
	Z(oe, r.bridge_release(oe));
	ev = b + f.o[3];
	og = ldp(ev + 0x18);
	oo = ldp(ev + 0x28);
	memset(ev, 0, 0x39);
	memcpy(ev + 0x18, &one, 8);
	Z(og != one, (Z(og, r.bridge_release(og)), RO(&r, oo)));
	return 0;
}
int
mak4_floor_controller_disposed(void *ctrl, void *rl, const OPS *op, char *e,
                               size_t z)
{
	OPS r;
	struct cf f;
	char *b = ctrl, *vb;
	if (!mak4_background_sublayers_empty(rl))
		return F("Native sublayers still present");
	if (prep((id)ctrl, op, &r, &f, e, z))
		return -1;
	if ((vb = (char *)f.view) &&
	    (ldp(vb + f.sub) != r.empty_array || ldp(vb + f.msk)))
		return F("DLView subviews not disposed");
	return (unsigned char)b[f.o[1] + 4] != 1 || ldp(b + f.o[2] + 0x28) ||
	                       (uintptr_t)ldp(b + f.o[3] + 0x18) != 1 ?
	               F("Floor controller layout/env active") :
	               0;
}
