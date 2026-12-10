#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../objc.h"
#include "status-ax.h"

#define TARGETS 256
#define BND(c) ((c) == ' ' || !(c))
#define FINR(r)                                              \
        (isfinite((r).origin.x) && isfinite((r).origin.y) && \
         isfinite((r).size.width) && isfinite((r).size.height))
#define S(x) sel_registerName(x)
#define K(o, c) mak4_kind((o), (c))
#define R(o, s) mak4_responds((o), (s))
#define G(d, k) mak4_get((d), k)
#define P(d, k, v) mak4_put((d), k, (v))
#define N(x) mak4_number(x)
#define PF(t, s) (R((t), (s)) && MB((t), (s)))
#define ARR(v, n)                                                      \
        MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *, (v), \
             unsigned long, (n))
extern id NSApp, NSAccessibilityButtonRole;

struct ax_walk {
	id seen[TARGETS], targets[TARGETS];
	unsigned visited, count;
};
struct ev_r {
	void (^set_ev)(id);
	id prev;
};

static int
tu64(const char **p, uint64_t lim, uint64_t *o, int sp)
{
	const char *s = *p;
	char *e;
	unsigned long long v;
	if (sp && (*s++ != ' ' || !*s))
		return 0;
	if (*s < '0' || *s > '9')
		return 0;
	errno = 0, v = strtoull(s, &e, 10);
	return e == s || errno || v > lim || !BND(*e) ? 0 :
	                                                (*p = e, *o = v, 1);
}

static int
tdbl(const char **p, double *o)
{
	const char *s = *p;
	char *e;
	double v;
	if (*s++ != ' ' ||
	    !((*s >= '0' && *s <= '9') || *s == '-' || *s == '+' || *s == '.'))
		return 0;
	errno = 0, v = strtod(s, &e);
	return e == s || errno || !isfinite(v) || !BND(*e) ?
	               0 :
	               (*p = e, *o = v, 1);
}

int
mak4_status_input_parse(const char *tx, struct mak4_status_input *out)
{
	struct mak4_status_input in = { .clicks = 1 };
	const char *s = tx;
	uint64_t n;
	double x, y;
	size_t l;
	if (!tx || !out || !tu64(&s, INT64_MAX, &in.identity, 0) ||
	    !in.identity || !tu64(&s, ULONG_MAX, &n, 1) ||
	    (in.type = (unsigned long)n) > 27 ||
	    !((0x0e401ffeu >> in.type) & 1u) || !tdbl(&s, &x) ||
	    !tdbl(&s, &y) || !tdbl(&s, &in.time) || in.time < 0 ||
	    !tdbl(&s, &in.deltaY))
		return 0;
	in.point = CGPointMake(x, y);
	if (!*s)
		return *out = in, 1;
	if (!tdbl(&s, &in.deltaX) || !tu64(&s, LONG_MAX, &n, 1))
		return 0;
	in.clicks = (long)n;
	if (!tu64(&s, LONG_MAX, &n, 1))
		return 0;
	in.button = (long)n;
	if (!tu64(&s, ULONG_MAX, &n, 1))
		return 0;
	in.flags = (unsigned long)n, in.hasflags = 1;
	if (!tu64(&s, USHRT_MAX, &n, 1) || *s++ != ' ' || !*s || *s == ' ')
		return 0;
	in.keycode = (unsigned)n, in.charshex = s;
	if (strcmp(s, "-") && (!(l = strspn(s, "0123456789abcdefABCDEF")) ||
	                       l > 128 || l % 2 || s[l]))
		return 0;
	return *out = in, 1;
}

static int
ax_en(id it)
{
	if (!it)
		return 0;
	if (R(it, "isEnabled") && !MB(it, "isEnabled"))
		return 0;
	return K(it, "NSView") || !R(it, "isAccessibilityEnabled") ||
	       MB(it, "isAccessibilityEnabled");
}

static int
ax_find(id v, unsigned d, struct ax_walk *w)
{
	static CFStringRef const rs[9] = {
		CFSTR("AXButton"),      CFSTR("AXCheckBox"),
		CFSTR("AXMenuButton"),  CFSTR("AXPopUpButton"),
		CFSTR("AXRadioButton"), CFSTR("AXSwitch"),
		CFSTR("AXLink"),        CFSTR("AXSlider"),
		CFSTR("AXIncrementor"),
	};
	static const char *const as[5] = {
		"accessibilityPerformPress",
		"accessibilityPerformShowMenu",
		"accessibilityPerformIncrement",
		"accessibilityPerformDecrement",
		"accessibilityPerformConfirm",
	};
	CFArrayRef ks;
	CFIndex i;
	unsigned j;
	int act = 0, any = 0;
	Class cls, base;
	id rl;
	if (!v || w->visited == TARGETS || d > 16)
		return 0;
	for (j = 0; j < w->visited; j++)
		if (w->seen[j] == v)
			return 0;
	w->seen[w->visited++] = v;
	if (R(v, "action")) {
		act = MID(v, "action") != nil;
	} else {
		for (j = 0; j < 5 && !any; j++)
			any = R(v, as[j]);
		if (any && R(v, "accessibilityRole") &&
		    (rl = MID(v, "accessibilityRole")))
			for (j = 0; j < 9 && !act; j++)
				act = MSG1(BOOL, rl, "isEqualToString:", id,
				           (id)rs[j]);
		if (any && !act && K(v, "NSView"))
			for (cls = object_getClass(v),
			    base = objc_getClass("NSView"), j = 0;
			     j < 5 && !act; j++)
				act = class_getMethodImplementation(
					      cls, S(as[j])) !=
				      class_getMethodImplementation(base,
				                                    S(as[j]));
	}
	if (act)
		return w->targets[w->count++] = v, 1;
	if (!R(v, "accessibilityChildren"))
		return 1;
	ks = (CFArrayRef)MID(v, "accessibilityChildren");
	for (i = 0; ks && i < CFArrayGetCount(ks); i++)
		if (!ax_find((id)CFArrayGetValueAtIndex(ks, i), d + 1, w))
			return 0;
	return 1;
}

static id
ctls(id v)
{
	const void *k = S("mak4StatusAccessibilityControls");
	id st = mak4_assoc(v, k);
	if (!st)
		st = mak4_dict(), P(st, "targets", mak4_weakmap()),
		P(st, "next", mak4_u64(1)), mak4_setassoc(v, k, st);
	return st;
}

static id
descs(id v, id *tgts, int cnt)
{
	id st = ctls(v), mp = G(st, "targets"), res = mak4_arr();
	id old, idt, ks = MID(MID(mp, "keyEnumerator"), "allObjects");
	CGRect f, rt = CGRectZero, bnd = mak4_bounds(v);
	int ms = 0, en = ax_en(v), i, kp;
	unsigned long long nx;
	unsigned long k, n = mak4_count(ks);
	for (k = 0; k < n; k++) {
		old = mak4_at(ks, k);
		for (kp = 0, i = 0; !kp && i < cnt; i++)
			kp = tgts[i] == old;
		if (!kp)
			mak4_del(mp, old);
	}
	for (i = 0; i < cnt; i++) {
		id t = tgts[i], d, rl, vl, tx, vs[4];
		if (!(idt = MSG1(id, mp, "objectForKey:", id, t))) {
			if ((nx = mak4_u64v(G(st, "next"))) == ULLONG_MAX)
				return MC("NSArray", "array");
			idt = MID(mak4_u64(nx), "stringValue");
			P(st, "next", mak4_u64(nx + 1)), mak4_set(mp, t, idt);
		}
		if (K(t, "NSView")) {
			f = MSG2(CGRect, t, "convertRect:toView:", CGRect,
			         mak4_bounds(t), id, v);
			if (MB(v, "isFlipped"))
				f.origin.y =
					bnd.size.height - CGRectGetMaxY(f);
		} else {
			if (!ms)
				rt = MSG1(CGRect, MID(v, "window"),
				          "convertRectToScreen:", CGRect,
				          MSG2(CGRect, v,
				               "convertRect:toView:", CGRect,
				               bnd, id, 0)),
				ms = 1;
			f = MRECT(t, "accessibilityFrame");
			f.origin.x -= CGRectGetMinX(rt);
			f.origin.y -= CGRectGetMinY(rt);
		}
		if (!FINR(f))
			continue;
		d = mak4_dict(), rl = MID(t, "accessibilityRole");
		vl = R(t, "accessibilityValue") ?
		             MID(t, "accessibilityValue") :
		             0;
		tx = MID(t, "accessibilityLabel");
		if (!mak4_length(tx) && K(t, "NSButton"))
			tx = MID(t, "title");
		if (!mak4_length(tx) && K(t, "NSView"))
			tx = MID(t, "toolTip");
		if (!mak4_length(tx))
			tx = MID(v, "accessibilityLabel");
		if (!K(vl, "NSString") && !K(vl, "NSNumber"))
			vl = MC("NSNull", "null");
		P(d, "id", idt), P(d, "label", tx ? tx : STR(""));
		P(d, "role",
		  K(rl, "NSString") ? rl : NSAccessibilityButtonRole);
		P(d, "value", vl),
			P(d, "enabled", mak4_boolean(en && ax_en(t)));
		vs[0] = N(CGRectGetMinX(f)), vs[1] = N(CGRectGetMinY(f));
		vs[2] = N(f.size.width), vs[3] = N(f.size.height);
		P(d, "frame", ARR(vs, 4));
		vs[0] = N(bnd.size.width), vs[1] = N(bnd.size.height);
		P(d, "size", ARR(vs, 2)), mak4_add(res, d);
	}
	return res;
}

id
mak4_status_accessibility(id v, int menu)
{
	__block id res = 0;
	if (mak4_try_block(
		    ^{
		      struct ax_walk w = { 0 };
		      int cnt = ax_find(v, 0, &w) ? (int)w.count : -1, en;
		      id t = cnt == 1 ? w.targets[0] : 0;
		      id rl = t ? MID(t, "accessibilityRole") : 0, ks, tx;
		      ks = !menu && (cnt > 1 || mak4_eqs(rl, "AXSlider") ||
		                     mak4_eqs(rl, "AXIncrementor")) ?
		                   descs(v, w.targets, cnt) :
		                   MC("NSArray", "array");
		      tx = MID(v, "accessibilityLabel");
		      if (!mak4_length(tx) && t)
			      tx = MID(t, "accessibilityLabel");
		      if (!mak4_length(tx) && K(v, "NSButton"))
			      tx = MID(v, "title");
		      if (!mak4_length(tx))
			      tx = MID(v, "toolTip");
		      if (!mak4_length(tx))
			      tx = MID(MC("NSProcessInfo", "processInfo"),
			               "processName");
		      en = ax_en(v) &&
		           (menu || mak4_count(ks) || (t && ax_en(t)));
		      res = mak4_dict(), P(res, "axLabel", tx ? tx : STR(""));
		      P(res, "axControls", ks),
			      P(res, "axEnabled", mak4_boolean(en));
		    },
		    NULL))
		res = mak4_dict(), P(res, "axLabel", STR("")),
		P(res, "axEnabled", mak4_boolean(0));
	return res;
}

static int
press_t(id t)
{
	SEL a;
	id c;
	if (!ax_en(t))
		return 0;
	if (K(t, "NSButton"))
		return (a = MSG(SEL, t, "action")) &&
		       MSG2(BOOL, t, "sendAction:to:", SEL, a, id,
		            MID(t, "target"));
	if (K(t, "NSActionCell") && (c = MID(t, "controlView")) &&
	    (a = MSG(SEL, t, "action")))
		return MSG2(BOOL, c, "sendAction:to:", SEL, a, id,
		            MID(t, "target"));
	return PF(t, "accessibilityPerformPress") ||
	       PF(t, "accessibilityPerformShowMenu");
}

static void
ev_done(struct ev_r *r)
{
	if (r->set_ev)
		r->set_ev(r->prev);
	mak4_rel(r->prev);
}

static int
ev_ctx(id v, long win, void (^sev)(id), BOOL (^fn)(void))
{
	struct ev_r r __attribute__((cleanup(ev_done))) = { NULL, 0 };
	CGRect b;
	id ev, pv;
	if (!v || !sev)
		return 0;
	pv = MID(NSApp, "currentEvent");
	r.set_ev = sev, r.prev = pv ? (id)CFRetain(pv) : 0, b = mak4_bounds(v);
	ev = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double,
	              long, id, long, long, float))objc_msgSend)(
		CLS("NSEvent"),
		S("mouseEventWithType:location:modifierFlags:timestamp:"
		  "windowNumber:context:eventNumber:clickCount:pressure:"),
		1UL, CGPointMake(CGRectGetMidX(b), CGRectGetMidY(b)), 0UL,
		mak4_uptime(), win, 0, 0L, 1L, 1.0f);
	return sev(ev), fn();
}

static int
run_ctl(id v, id idt, id act, long win, void (^sev)(id), BOOL (^prs)(void),
        int menu, int mode)
{
	__block int res = 0;
	return !mak4_try_block(
		       ^{
			 struct ax_walk w = { 0 };
			 id mp, t;
			 int i, cnt;
			 if (!ax_en(v))
				 return;
			 if (!mode) {
				 res = (menu && prs && prs()) ||
				       (ax_find(v, 0, &w) && w.count == 1 &&
				        press_t(w.targets[0]));
				 return;
			 }
			 if (!mak4_length(idt) || !ax_find(v, 0, &w))
				 return;
			 cnt = (int)w.count, mp = G(ctls(v), "targets");
			 for (i = 0; i < cnt; i++) {
				 t = w.targets[i];
				 if (!mak4_eq(MSG1(id, mp, "objectForKey:", id,
				                   t),
				              idt))
					 continue;
				 res = ev_ctx(v, win, sev, ^BOOL {
				   int inc;
				   if (!act)
					   return press_t(t);
				   inc = mak4_eqs(act, "increment");
				   if (!inc && !mak4_eqs(act, "decrement"))
					   return 0;
				   return ax_en(t) &&
				          PF(t, inc ? "accessibilityPerformInc"
				                      "rement" :
				                      "accessibilityPerformDec"
				                      "rement");
				 });
				 return;
			 }
		       },
		       NULL) &&
	       res;
}

id
mak4_status_accessibility_request(const char *req)
{
	id ps;
	unsigned long n;
	if (!req)
		return 0;
	ps = MSG1(id, STR(req), "componentsSeparatedByString:", id, STR(" "));
	n = mak4_count(ps);
	if (!n || n > 3 || !mak4_length(mak4_at(ps, 0)) ||
	    (n >= 2 && !mak4_length(mak4_at(ps, 1))) ||
	    (n == 3 && !mak4_eqs(mak4_at(ps, 2), "increment") &&
	     !mak4_eqs(mak4_at(ps, 2), "decrement")))
		return 0;
	return ps;
}

int
mak4_status_accessibility_request_context(id v, int menu, id req, long win,
                                          void (^sev)(ARG(NSEvent)),
                                          BOOL (^prs)(void))
{
	unsigned long n = req ? mak4_count(req) : 0;
	if (n == 2 || n == 3)
		return !menu && run_ctl(v, mak4_at(req, 1),
		                        n == 3 ? mak4_at(req, 2) : 0, win, sev,
		                        NULL, 0, 1);
	return ev_ctx(v, win, sev, ^BOOL {
	  return run_ctl(v, 0, 0, win, sev, prs, menu, 0);
	});
}

int
mak4_status_navigate(id rt, unsigned long ty, unsigned kc, unsigned long fl,
                     long win, void (^sev)(ARG(NSEvent)))
{
	const void *k = S("mak4StatusFocusedControlIdentity");
	id ls, foc, it;
	unsigned long cnt, i, idx = 0;
	int bk, fd = 0;
	if (ty != 10 ||
	    (kc != 48 && kc != 123 && kc != 124 && kc != 49 && kc != 36))
		return 0;
	ls = G(mak4_status_accessibility(rt, 0), "axControls");
	if ((cnt = mak4_count(ls)) <= 1)
		return 0;
	foc = mak4_assoc(rt, k);
	for (i = 0; i < cnt; i++)
		if (mak4_eq(G(mak4_at(ls, i), "id"), foc)) {
			idx = i, fd = 1;
			break;
		}
	if (kc == 49 || kc == 36)
		return fd && run_ctl(rt, foc, 0, win, sev, NULL, 0, 1);
	bk = kc == 123 || (kc == 48 && (fl & (1UL << 17)));
	idx = fd ? (idx + (bk ? cnt - 1 : 1)) % cnt : (bk ? cnt - 1 : 0);
	for (i = 0; i < cnt; i++) {
		it = mak4_at(ls, idx);
		if (mak4_flag(G(it, "enabled")))
			return mak4_setassoc(rt, k, G(it, "id")), 1;
		idx = (idx + (bk ? cnt - 1 : 1)) % cnt;
	}
	return mak4_setassoc(rt, k, 0), 0;
}
