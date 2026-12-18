#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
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
#define SV_REL(s) (mkd_rel((s)->l), mkd_rel((s)->p), *(s) = (struct sv){ 0 })
#define RO(r, p)                                                 \
        ((p) ? ((r)->objc_release_fn ? (r)->objc_release_fn(p) : \
                                       MV((id)(p), "release")) : \
               (void)0)
#define OPS struct mkd_floor_swift_ops
#define Z(c, e) ((c) ? (void)(e) : (void)0)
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
mkd_background_detached(void)
{
	int i;
	for (i = 0; i < 5; i++)
		if (sv[i].l && MID(sv[i].l, "superlayer"))
			return 0;
	return 1;
}
void
mkd_background_detach(unsigned slot, void *obj)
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
mkd_background_restore(void)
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
			n = (unsigned)mkd_count(MID(last->p, "sublayers"));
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
	for (i = 0, n = mkd_count(cp); i < n; i++)
		strip_layer(mkd_at(cp, i), 1);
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
mkd_background_dispose_sublayers(void *o)
{
	Z(o, (strip_layer(o, 0), MV1((id)o, "setFrame:", CGRect, CGRectZero)));
}
int
mkd_background_sublayers_empty(void *o)
{
	return o && !mkd_count(MID((id)o, "sublayers")) &&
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
	static OPS def_ops;
	static int def_init;
	static Class cached_gc, cached_vc;
	static size_t cached_o[5], cached_sub, cached_msk;
	Class c, vc;
	size_t isz, vsz, i, j;
	const char *p = cn;
	if (in) {
		*op = *in;
	} else {
		if (!def_init) {
			def_ops.empty_array =
				dlsym(RTLD_DEFAULT, "_swiftEmptyArrayStorage");
			def_ops.bridge_release = dlsym(
				RTLD_DEFAULT, "swift_bridgeObjectRelease");
			def_ops.objc_release_fn = 0;
			def_init = 1;
		}
		*op = def_ops;
	}
	if (!op->empty_array || !op->bridge_release || !gc)
		return F("Missing Swift hooks or glassController");
	c = object_getClass(gc);
	if (c == cached_gc) {
		memcpy(f->o, cached_o, sizeof(f->o));
	} else {
		isz = class_getInstanceSize(c);
		for (i = 0; i < 5; i++, p += strlen(p) + 1)
			if (!inb(c, p, cs[i], isz, &f->o[i]))
				return F("Unsupported "
				         "DLMaterialLayerController");
		for (i = 0; i < 5; i++)
			for (j = i + 1; j < 5; j++)
				if (f->o[i] < f->o[j] + cs[j] &&
				    f->o[j] < f->o[i] + cs[i])
					return F("Overlapping controller "
					         "fields");
		memcpy(cached_o, f->o, sizeof(cached_o));
		cached_gc = c;
	}
	f->view = (id)ldp((const char *)gc + f->o[4]);
	f->sub = f->msk = 0;
	if (!f->view)
		return 0;
	vc = object_getClass(f->view);
	if (vc == cached_vc) {
		f->sub = cached_sub;
		f->msk = cached_msk;
		return 0;
	}
	vsz = class_getInstanceSize(vc);
	if (!inb(vc, "subviews", 8, vsz, &f->sub) ||
	    !inb(vc, "mask", 8, vsz, &f->msk) || f->sub == f->msk)
		return F("Unsupported DLView layout");
	cached_sub = f->sub;
	cached_msk = f->msk;
	cached_vc = vc;
	return 0;
}
int
mkd_floor_producer_gate_site(uint32_t *s, uint32_t exp, char *e, size_t z)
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
	if ((pe = mkd_code_page_patch(s, &nop, 1, &ke)))
		return F("Cannot gate: %s (%d)", pe, ke);
	gsite = s;
	gorig = exp;
	gact = 1;
	return 0;
}
int
mkd_floor_producer_gate_dock(char *e, size_t z)
{
	static const char dock_pfx[] =
		"/System/Library/CoreServices/Dock.app/";
	Class fc = objc_getClass("_TtC8DockCore16ModernFloorLayer");
	Method *ml;
	unsigned nm = 0, i;
	const void *raw = 0;
	Dl_info di;
	const struct mach_header_64 *hdr;
	uint8_t *txt;
	unsigned long tsz = 0;
	uintptr_t tlo, thi, lo = 0, hi = 0;
	uint32_t *p, *end, *hit = 0;
	if (gact)
		return mkd_floor_producer_gate_site(gsite, gorig, e, z);
	if (!fc || !(ml = class_copyMethodList(fc, &nm)) || !nm)
		return F("Missing ModernFloorLayer methods");
	for (i = 0; i < nm; i++) {
		const void *imp =
			ptrauth_strip((void *)method_getImplementation(ml[i]),
			              ptrauth_key_function_pointer);
		if (imp && mkd_symbol_in_image(imp, dock_pfx)) {
			raw = imp;
			break;
		}
	}
	if (!raw || !dladdr(raw, &di) || !(hdr = di.dli_fbase) ||
	    !(txt = getsectiondata(hdr, "__TEXT", "__text", &tsz)) ||
	    tsz < 6 * sizeof(uint32_t)) {
		free(ml);
		return F("Unsupported Dock build");
	}
	tlo = (uintptr_t)txt;
	thi = tlo + tsz;
	for (i = 0; i < nm; i++) {
		uintptr_t imp = (uintptr_t)ptrauth_strip(
			(void *)method_getImplementation(ml[i]),
			ptrauth_key_function_pointer);
		if (imp < tlo || imp >= thi || (imp & 3))
			continue;
		if (!lo || imp < lo)
			lo = imp;
		if (imp > hi)
			hi = imp;
	}
	free(ml);
	if (!lo)
		return F("Missing ModernFloorLayer text span");
	hi = thi - hi > 4096u ? hi + 4096u : thi;
	p = (uint32_t *)lo + 3;
	end = (uint32_t *)hi - 2;
	for (; p < end; p++) {
		uint32_t rm;
		if ((p[-3] & 0xff8003ffu) != 0x910003e0u ||
		    (p[-2] & 0xff8003ffu) != 0x910003e1u ||
		    p[-1] != 0xd2800002u ||
		    (p[0] & 0xfc000000u) != 0x94000000u ||
		    (p[1] & 0xffe0ffffu) != 0xaa0003e0u ||
		    (p[2] & 0xfc000000u) != 0x94000000u)
			continue;
		rm = (p[1] >> 16) & 0x1fu;
		if (rm < 19u || rm > 28u)
			continue;
		if (hit)
			return F("Ambiguous floor producer gate site");
		hit = p;
	}
	if (!hit)
		return F("Floor producer gate signature not found");
	return mkd_floor_producer_gate_site(hit, *hit, e, z);
}
int
mkd_floor_producer_restore_gate(char *e, size_t z)
{
	const char *pe;
	int ke = 0;
	if (!gact)
		return 0;
	if (!gsite || *gsite != NOP)
		return F("Floor gate modified externally");
	if ((pe = mkd_code_page_patch(gsite, &gorig, 1, &ke)))
		return F("Cannot restore gate: %s (%d)", pe, ke);
	gsite = 0;
	gorig = 0;
	gact = 0;
	return 0;
}
int
mkd_floor_producer_gated(void)
{
	return gact && gsite && *gsite == NOP;
}
int
mkd_floor_controller_dispose(void *ctrl, void *rl, const OPS *op, char *e,
                              size_t z)
{
	OPS r;
	struct cf f;
	char *b = ctrl, *vb, *la, *ev;
	void *os, *om, *oe, *og, *oo, *one = (void *)(uintptr_t)1, *np = 0;
	if (!rl || prep((id)ctrl, op, &r, &f, e, z))
		return rl ? -1 : F("Missing rootLayer");
	if (mkd_background_dispose_sublayers(rl), (vb = (char *)f.view)) {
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
mkd_floor_controller_disposed(void *ctrl, void *rl, const OPS *op, char *e,
                               size_t z)
{
	OPS r;
	struct cf f;
	char *b = ctrl, *vb;
	if (!mkd_background_sublayers_empty(rl))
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
