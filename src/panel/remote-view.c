#include <ApplicationServices/ApplicationServices.h>
#include <Block.h>
#include <IOSurface/IOSurface.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../image.h"
#include "../lru.h"
#include "../menubar/popup-anchor.h"
#include "../menubar/popup-place.h"
#include "../menubar/remote.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "ax-menu-view.h"
#include "composition-cache.h"
#include "fade-sources.h"
#include "menu-query.h"
#include "remote-view.h"
#include "retired-keys.h"
#include "source-layout-state.h"
#include "source-layout.h"
#include "tray-accessibility.h"
#include "tray-applets.h"
#include "tray-expander.h"

typedef struct __TISInputSource *TISRef;
typedef unsigned long UL;
typedef struct mak4_menu_query MQY;
typedef CFDictionaryRef CD;
typedef CFArrayRef CA;
typedef AXUIElementRef AXE;
extern const CFStringRef kTISPropertyInputSourceCategory,
	kTISCategoryKeyboardInputSource,
	kTISPropertyInputSourceIsSelectCapable, kTISPropertyLocalizedName,
	kTISNotifyEnabledKeyboardInputSourcesChanged;
extern CA TISCreateInputSourceList(CD, Boolean);
extern TISRef TISCopyCurrentKeyboardInputSource(void);
extern void *TISGetInputSourceProperty(TISRef, CFStringRef);
extern OSStatus TISSelectInputSource(TISRef);
extern id NSFontAttributeName, NSStringFromRect(CGRect),
	NSStringFromSize(CGSize);
extern const id kCAGravityCenter, kCAGravityResize;

struct fade_window {
	uint32_t window;
	pid_t pid;
};
struct fade_sources {
	struct fade_window *declared, *accepted;
	size_t declared_count, accepted_count;
	int retry, pending;
};
struct ld {
	id sent;
	uint64_t gen;
};
struct cc {
	id ch, tray, col;
	double edge, sp;
	CGRect area;
};
struct mak4_menu_query {
	int stop, refs;
	void (^fin)(CA);
};
struct mact {
	pthread_mutex_t lk;
	dispatch_queue_t q;
	dispatch_group_t grp;
	AXE pr;
	uint64_t gen;
	int sent;
};
struct ax_it {
	CFStringRef ttl;
	AXE el;
	CGRect r;
	double th;
	long idx;
	int en;
	id l;
	CGImageRef img[2];
};
struct axd {
	struct mact *act;
	id fnt, fg, hi, ot, port;
	double left, sc, off, oh;
	struct ax_it *it;
	size_t n;
	pid_t own;
	long win, open, hov;
	int ho;
	void (^pop_prepare)(pid_t, uint64_t);
};
struct rvd {
	TrayCell *cell;
	mak4_wbox wk;
	pid_t own;
	long win;
	id port, px, ap, ic, lb, col;
	double sc;
	int rst, itr, hov, bot, act;
	BOOL (^scmd)(const char *, id);
	void (^pop_prepare)(pid_t, uint64_t);
	BOOL (^pop_open)(id, double);
};
static Class cls[5];
static ptrdiff_t off[5];
static CFArrayRef tis_cache;
static int tis_obs;
#define D(o, k, T) ((T *)((char *)(o) + off[k]))
#define CC(o) ((o) ? D(o, 2, struct cc) : 0)
#define IF(c, a) ((c) ? (void)(a) : (void)0)
#define RETV(c) \
        if (c)  \
        return
#define RET(c, v) \
        if (c)    \
        return (v)
#define REP(i, n) for ((i) = 0; (i) < (n); (i)++)
#define RT(p) ((void *)CFRetain(p))
#define OSTR(v) (mak4_kind(v, "NSString") ? (v) : 0)
#define NSVAL(v) (mak4_kind(v, "NSValue") && !mak4_kind(v, "NSNumber"))
#define TK(s) ((s)->rst || (s)->itr)
#define KB(s) (!mak4_length((s)->port) && mak4_eqs((s)->ap, "keyboard"))
#define ACB &kCFTypeArrayCallBacks
#define FNT(s)              \
        ((s)->fnt ?         \
                 (s)->fnt : \
                 MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat, 14))

static Class
dcls(int k, const char *sup, const char *nm, size_t sz,
     const struct mak4_method_desc *m, size_t n)
{
	if (!cls[k])
		cls[k] = mak4_define_class(sup, nm, sz, m, n, &off[k]);
	return cls[k];
}
static dispatch_queue_t
ax_menu_q(void)
{
	static dispatch_queue_t q;
	static dispatch_once_t once;
	dispatch_once(&once, ^{
	  q = dispatch_queue_create("org.mak4.menu-actions",
		                    dispatch_queue_attr_make_with_qos_class(
					    DISPATCH_QUEUE_SERIAL,
					    QOS_CLASS_USER_INTERACTIVE, 0));
	});
	return q;
}
static void
tis_changed(CFNotificationCenterRef c, void *obs, CFNotificationName n,
            const void *obj, CFDictionaryRef info)
{
	(void)c, (void)obs, (void)n, (void)obj, (void)info;
	IF(tis_cache, CFRelease(tis_cache));
	tis_cache = 0;
}
static CFArrayRef
tis_sources(void)
{
	const void *ks[2] = { kTISPropertyInputSourceCategory,
	                      kTISPropertyInputSourceIsSelectCapable },
		   *vs[2] = { kTISCategoryKeyboardInputSource,
		              kCFBooleanTrue };
	CD f;
	if (!tis_obs && (tis_obs = 1))
		CFNotificationCenterAddObserver(
			CFNotificationCenterGetDistributedCenter(), &tis_obs,
			tis_changed,
			kTISNotifyEnabledKeyboardInputSourcesChanged, 0, 4);
	if (!tis_cache &&
	    (f = CFDictionaryCreate(0, ks, vs, 2,
	                            &kCFTypeDictionaryKeyCallBacks,
	                            &kCFTypeDictionaryValueCallBacks))) {
		tis_cache = TISCreateInputSourceList(f, false);
		CFRelease(f);
	}
	return tis_cache;
}

static double
win_scale(id o)
{
	id w = MID(o, "window");
	return w ? MD(w, "backingScaleFactor") : 0;
}

static void
set_layer_img(id l, id img, id grav, double sc)
{
	MV1(l, "setContents:", id, img);
	MV1(l, "setContentsGravity:", id, grav);
	MV1(l, "setContentsScale:", CGFloat, sc);
}

static CA
ax_children(AXE el, mak4_menu_attribute attr)
{
	CFTypeRef ch = 0;
	return !attr(el, kAXChildrenAttribute, &ch) && ch &&
	                       CFGetTypeID(ch) == CFArrayGetTypeID() ?
	               (CA)ch :
	               (IF(ch, CFRelease(ch)), (CA)0);
}

static BOOL
view_accepts_first_mouse(id self, SEL cmd, id event)
{
	(void)self;
	(void)cmd;
	(void)event;
	return YES;
}

static BOOL
view_wants_update_layer(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return YES;
}

static BOOL
view_is_opaque(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return NO;
}

static void
tclr(id o)
{
	id as = MID(o, "trackingAreas"), a;
	UL i, n = mak4_count(as);
	REP(i, n)
	IF(MID((a = mak4_at(as, i)), "owner") == o,
	   MV1(o, "removeTrackingArea:", id, a));
}

static void
fade_sources_dealloc(id self, SEL cmd)
{
	free(D(self, 0, struct fade_sources)->declared);
	free(D(self, 0, struct fade_sources)->accepted);
	MSUPER(void, self, CLS("NSObject"), cmd);
}

static void
source_layouts_clear(id self, SEL cmd)
{
	(void)cmd;
	if (D(self, 1, struct ld)->sent)
		MV(D(self, 1, struct ld)->sent, "removeAllObjects");
	D(self, 1, struct ld)->gen++;
}

static void
source_layouts_dealloc(id self, SEL cmd)
{
	mak4_assign(&D(self, 1, struct ld)->sent, 0);
	MSUPER(void, self, CLS("NSObject"), cmd);
}

static void
composition_cache_dealloc(id self, SEL cmd)
{
	mak4_assign(&CC(self)->ch, 0);
	mak4_assign(&CC(self)->tray, 0);
	mak4_assign(&CC(self)->col, 0);
	MSUPER(void, self, CLS("NSObject"), cmd);
}

static uint32_t
positive_id(id value, uint32_t limit)
{
	double number;

	if (!mak4_kind(value, "NSNumber"))
		return 0;
	number = mak4_double(value);
	if (!(number > 0 && number <= limit) || floor(number) != number)
		return 0;
	return (uint32_t)number;
}

static int
compare_window(const void *a, const void *b)
{
	const struct fade_window *left = a, *right = b;

	return (left->window > right->window) - (left->window < right->window);
}

static uint32_t
hosted_window(id item)
{
	id raster;

	if (!mak4_kind(item, "NSDictionary"))
		return 0;
	raster = mak4_get(item, "raster");
	if (raster && (!mak4_kind(raster, "NSNumber") || mak4_flag(raster)))
		return 0;
	if (!positive_id(mak4_get(item, "context"), UINT32_MAX))
		return 0;
	return positive_id(mak4_get(item, "window"), UINT32_MAX);
}

static size_t
unique_windows(struct fade_window *items, size_t count)
{
	size_t i, next, used = 0;

	if (count < 2)
		return count;
	qsort(items, count, sizeof(*items), compare_window);
	for (i = 0; i < count; i = next) {
		int conflict = 0;

		for (next = i + 1;
		     next < count && items[next].window == items[i].window;
		     next++)
			if (items[next].pid != items[i].pid)
				conflict = 1;
		if (!conflict)
			items[used++] = items[i];
	}
	return used;
}

static int
collect_windows(id groups, struct fade_window **items, size_t *count)
{
	id keys = MID(groups, "allKeys");
	size_t i, j, capacity = 0, used = 0, n = mak4_count(keys);

	for (i = 0; i < n; i++) {
		id key = mak4_at(keys, i),
		   group = MSG1(id, groups, "objectForKey:", id, key);
		pid_t pid = (pid_t)positive_id(key, INT_MAX);
		size_t length;

		if (!pid || !mak4_kind(group, "NSArray"))
			continue;
		length = mak4_count(group);
		for (j = 0; j < length; j++) {
			uint32_t window = hosted_window(mak4_at(group, j));

			if (!window)
				continue;
			if (used == capacity) {
				struct fade_window *grown;

				capacity = capacity ? capacity * 2 : 16;
				if (capacity > SIZE_MAX / sizeof(**items))
					return 0;
				grown = realloc(*items,
				                capacity * sizeof(**items));
				if (!grown)
					return 0;
				*items = grown;
			}
			(*items)[used++] = (struct fade_window){ window, pid };
		}
	}
	*count = unique_windows(*items, used);
	return 1;
}

/* CoreGraphics takes raw window IDs, without CFNumber wrappers. */
static CFArrayRef
window_snapshot(const struct fade_window *items, size_t count)
{
	CFMutableArrayRef ids = CFArrayCreateMutable(NULL, count, NULL);
	CFArrayRef snapshot;
	size_t i;

	if (!ids)
		return NULL;
	for (i = 0; i < count; i++)
		CFArrayAppendValue(ids,
		                   (const void *)(uintptr_t)items[i].window);
	snapshot = CGWindowListCreateDescriptionFromArray(ids);
	CFRelease(ids);
	return snapshot;
}

static size_t
verify_owners(struct fade_window *items, size_t count, CFArrayRef snapshot,
              struct fade_window *accepted, int *retry)
{
	CFIndex i, n = CFArrayGetCount(snapshot);
	size_t j, used = 0;

	for (i = 0; i < n; i++) {
		id info = (id)CFArrayGetValueAtIndex(snapshot, i);
		struct fade_window key, *match;
		pid_t pid;

		key.window = positive_id(mak4_get_key(info, kCGWindowNumber),
		                         UINT32_MAX);
		match = bsearch(&key, items, count, sizeof(*items),
		                compare_window);
		if (!match)
			continue;
		pid = (pid_t)positive_id(mak4_get_key(info, kCGWindowOwnerPID),
		                         INT_MAX);
		if (pid)
			accepted[match - items] =
				(struct fade_window){ key.window, pid };
	}
	for (j = 0; j < count; j++) {
		if (!accepted[j].pid)
			*retry = 1;
		else if (accepted[j].pid == items[j].pid)
			accepted[used++] = items[j];
	}
	return used;
}

/* A failed query can keep a previously verified pair, never add one. */
static size_t
retain_verified(const struct fade_sources *state, struct fade_window *items,
                size_t count, struct fade_window *accepted)
{
	size_t i, j = 0, used = 0;

	for (i = 0; i < count && j < state->accepted_count; i++) {
		while (j < state->accepted_count &&
		       state->accepted[j].window < items[i].window)
			j++;
		if (j < state->accepted_count &&
		    state->accepted[j].window == items[i].window &&
		    state->accepted[j].pid == items[i].pid)
			accepted[used++] = items[i];
	}
	return used;
}

id
mak4_fade_sources_create(void)
{
	static const struct mak4_method_desc methods[] = {
		{ "dealloc", (IMP)fade_sources_dealloc, NULL }
	};
	Class type = dcls(0, "NSObject", "MAK4FadeSources",
	                  sizeof(struct fade_sources), methods, 1);

	return type ? mak4_ar(MID(MID((id)type, "alloc"), "init")) : nil;
}

void
mak4_fade_sources_set_pending(id sources, int pending)
{
	if (sources)
		D(sources, 0, struct fade_sources)->pending = pending != 0;
}

int
mak4_fade_sources_update(id sources, id groups)
{
	struct fade_sources *state;
	struct fade_window *items = NULL, *accepted = NULL;
	size_t count = 0, used = 0, i;
	int retry = 0;

	if (!sources)
		return 0;
	state = D(sources, 0, struct fade_sources);
	if (!collect_windows(groups, &items, &count))
		goto failed;
	if (!state->retry && count == state->declared_count &&
	    (!count ||
	     !memcmp(items, state->declared, count * sizeof(*items)))) {
		free(items);
		return state->pending;
	}
	if (count) {
		CFArrayRef snapshot;

		accepted = calloc(count, sizeof(*accepted));
		if (!accepted)
			goto failed;
		snapshot = window_snapshot(items, count);
		if (snapshot) {
			used = verify_owners(items, count, snapshot, accepted,
			                     &retry);
			CFRelease(snapshot);
		} else {
			retry = 1;
			used = retain_verified(state, items, count, accepted);
		}
	}
	if (used != state->accepted_count)
		state->pending = 1;
	for (i = 0; !state->pending && i < used; i++)
		if (accepted[i].window != state->accepted[i].window)
			state->pending = 1;
	free(state->declared);
	free(state->accepted);
	state->declared = items;
	state->declared_count = count;
	state->accepted = accepted;
	state->accepted_count = used;
	state->retry = retry;
	return state->pending;
failed:
	free(items);
	state->retry = 1;
	return state->pending;
}

id
mak4_fade_sources_windows(id sources, uint64_t space)
{
	struct fade_sources *state;
	CFMutableStringRef message;
	size_t i;

	if (!sources || !(message = CFStringCreateMutable(NULL, 0)))
		return nil;
	state = D(sources, 0, struct fade_sources);
	for (i = 0; space && i < state->accepted_count; i++)
		CFStringAppendFormat(message, NULL, CFSTR("%u %llu\n"),
		                     state->accepted[i].window,
		                     (unsigned long long)space);
	return mak4_ar((id)message);
}

static CA
retk(CD r, CFTypeRef c, int set)
{
	CFIndex i, n = r ? CFDictionaryGetCount(r) : 0;
	const void **ks;
	CFMutableArrayRef out = 0;
	RET(!n || !(ks = malloc((size_t)n * sizeof(*ks))), 0);
	CFDictionaryGetKeysAndValues(r, ks, 0);
	for (i = 0; i < n; i++) {
		if (c && (set ? CFSetContainsValue(c, ks[i]) :
		                CFDictionaryContainsKey(c, ks[i])))
			continue;
		if (!out && !(out = CFArrayCreateMutable(0, 0, ACB)))
			break;
		CFArrayAppendValue(out, ks[i]);
	}
	free(ks);
	return out;
}

CA
mak4_retired_set_keys(CD r, CFSetRef c)
{
	return retk(r, c, 1);
}

CD
mak4_layout_placement(CFTypeRef w, CFTypeRef f, CFTypeRef sc, CFTypeRef sp,
                      CFTypeRef pop, CFTypeRef cell, int vis, int dr)
{
	const void *ks[8] = { CFSTR("window"), CFSTR("frame"),
	                      CFSTR("visible"), CFSTR("scale") };
	const void *vs[8] = { w, f, vis ? kCFBooleanTrue : kCFBooleanFalse,
	                      sc };
	CFIndex n = 4;
	IF(sp, (ks[n] = CFSTR("popupSpacing"), vs[n++] = sp));
	IF(pop, (ks[n] = CFSTR("popup"), vs[n++] = pop));
	IF(cell, (ks[n] = CFSTR("cell"), vs[n++] = cell));
	IF(dr || !vis, (ks[n] = CFSTR("drawn"),
	                vs[n++] = dr ? kCFBooleanTrue : kCFBooleanFalse));
	return CFDictionaryCreate(0, ks, vs, n, &kCFTypeDictionaryKeyCallBacks,
	                          &kCFTypeDictionaryValueCallBacks);
}

int
mak4_layout_has_window(CA ps, CFTypeRef win)
{
	CFIndex i, n = CFArrayGetCount(ps);
	REP(i, n)
	RET(CFDictionaryGetValue(CFArrayGetValueAtIndex(ps, i),
	                         CFSTR("window")) &&
	            CFEqual(CFDictionaryGetValue(CFArrayGetValueAtIndex(ps, i),
	                                         CFSTR("window")),
	                    win),
	    1);
	return 0;
}

static void
l_forget(id o, SEL c, id p)
{
	IF(((void)c, p), (IF(D(o, 1, struct ld)->sent,
	                     mak4_del(D(o, 1, struct ld)->sent, p)),
	                  D(o, 1, struct ld)->gen++));
}
static void
l_pub(id o, SEL c, id lays, BOOL (^snd)(id, id))
{
	struct ld *s = D(o, 1, struct ld);
	CA ret;
	CFIndex ri, rc;
	uint64_t gen;
	id ks, p, fs, wire, f, enc, v, ns;
	UL i, n, j, fn;
	IF(((void)c, !s->sent), s->sent = MC("NSMutableDictionary", "new"));
	if ((ret = retk((CD)s->sent, (CD)lays, 0))) {
		rc = CFArrayGetCount(ret);
		REP(ri, rc)
		IF(!lays || !MSG1(id, lays, "objectForKey:", id,
		                  (p = (id)CFArrayGetValueAtIndex(ret, ri))),
		   l_forget(o, 0, p));
		CFRelease(ret);
	}
	gen = ++s->gen, ks = lays ? MID(lays, "allKeys") : 0,
	n = mak4_count(ks);
	for (i = 0; i < n && gen == s->gen; i++) {
		p = mak4_at(ks, i);
		fs = MSG1(id, lays, "objectForKey:", id, p);
		if (mak4_eq(MSG1(id, s->sent, "objectForKey:", id, p), fs))
			continue;
		ns = MSG2(id, MID(CLS("NSArray"), "alloc"),
		          "initWithArray:copyItems:", id, fs, BOOL, YES);
		wire = MC("NSMutableArray", "new");
		for (j = 0, fn = mak4_count(fs); j < fn; j++) {
			f = mak4_at(fs, j);
			enc = MID(f, "mutableCopy");
			IF(NSVAL((v = mak4_get(f, "frame"))),
			   mak4_put(enc, "frame",
			            NSStringFromRect(MRECT(v, "rectValue"))));
			IF(NSVAL((v = mak4_get(f, "cell"))),
			   mak4_put(enc, "cell",
			            NSStringFromSize(
					    MSG(CGSize, v, "sizeValue"))));
			mak4_add(wire, enc);
			CFRelease(enc);
		}
		IF(snd && snd(p, wire) && gen == s->gen && ns,
		   mak4_set(s->sent, p, ns));
		CFRelease(wire);
		mak4_rel(ns);
	}
}

static Class
ilay(void)
{
	static const struct mak4_method_desc ms[] = {
		{ "dealloc", (IMP)source_layouts_dealloc, "v@:" },
		{ "clear", (IMP)source_layouts_clear, "v@:" },
		{ "forgetPort:", (IMP)l_forget, "v@:@" },
		{ "publish:sender:", (IMP)l_pub, "v@:@@?" }
	};
	return dcls(1, "NSObject", "MAK4SourceLayouts", sizeof(struct ld), ms,
	            sizeof(ms) / sizeof(*ms));
}

static struct cc *
c_get(id p, int cr)
{
	static const struct mak4_method_desc ms[] = {
		{ "dealloc", (IMP)composition_cache_dealloc, NULL }
	};
	SEL k = sel_registerName("mak4CompositionCache");
	id b;
	Class c;
	RET(!p, 0);
	if (!(b = mak4_assoc(p, k)) && cr) {
		c = dcls(2, "NSObject", "MAK4CompositionCache_",
		         sizeof(struct cc), ms, 1);
		RET(!c || !(b = MID(MID((id)c, "alloc"), "init")), 0);
		CC(b)->edge = NAN;
		mak4_setassoc(p, k, b);
		CFRelease(b);
	}
	return CC(b);
}

int
mak4_panel_tray_changed(id p, id it, CGRect ar, id col)
{
	struct cc *s = c_get(p, 1);
	RET(!s, 1);
	RET(s->tray && (s->tray == it || mak4_eq(s->tray, it)) &&
	            CGRectEqualToRect(s->area, ar) &&
	            (s->col == col || mak4_eq(s->col, col)),
	    0);
	mak4_assign(&s->tray, it);
	s->area = ar;
	mak4_assign(&s->col, col);
	return 1;
}

id
mak4_panel_child(id p, id k, id (^cr)(void))
{
	struct cc *s = c_get(p, 0);
	id ch = s && s->ch ? MSG1(id, s->ch, "objectForKey:", id, k) : 0;
	RET(ch && MID(ch, "superview") == p &&
	            mak4_eq(MID(ch, "identifier"), k),
	    ch);
	IF(s && s->ch, mak4_del(s->ch, k));
	if (cr && (ch = cr()) && (s = c_get(p, 1))) {
		IF(!s->ch, s->ch = MC("NSMutableDictionary", "new"));
		MV1(ch, "setIdentifier:", id, k);
		MV1(p, "addSubview:", id, ch);
		mak4_set(s->ch, k, ch);
	}
	return ch;
}

void
mak4_panel_remove_children(id p, id want)
{
	struct cc *s = c_get(p, 0);
	CA ret;
	CFIndex i, n;
	id k, ch;
	RETV(!s || !s->ch || !(ret = retk((CD)s->ch, (CFSetRef)want, 1)));
	for (i = 0, n = CFArrayGetCount(ret); i < n; i++) {
		if (mak4_has(want, (k = (id)CFArrayGetValueAtIndex(ret, i))) ||
		    !(ch = MSG1(id, s->ch, "objectForKey:", id, k)))
			continue;
		CFRetain(ch);
		IF(MID(ch, "superview") == p, MV(ch, "removeFromSuperview"));
		IF(MSG1(id, s->ch, "objectForKey:", id, k) == ch,
		   mak4_del(s->ch, k));
		CFRelease(ch);
	}
	CFRelease(ret);
}

void
mak4_panel_popup_set(id w, CGFloat e, CGFloat sp)
{
	struct cc *s = c_get(w, 1);
	IF(s, (s->edge = e, s->sp = sp));
}

CGFloat
mak4_panel_popup_edge(id w)
{
	struct cc *s = c_get(w, 0);
	return s ? s->edge : NAN;
}

CGFloat
mak4_panel_popup_spacing(id w)
{
	struct cc *s = c_get(w, 0);
	return s ? s->sp : 0;
}
MQY *
mak4_menu_query_start(pid_t pid, mak4_menu_attribute attr, void (^fin)(CA))
{
	MQY *q = calloc(1, sizeof(*q));
	dispatch_queue_t gq =
		dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0);
	IF(!q, abort()), q->refs = 2, q->fin = fin ? Block_copy(fin) : 0;
	dispatch_async(gq, ^{
	  AXE app = AXUIElementCreateApplication(pid);
	  CFMutableArrayRef res = CFArrayCreateMutable(0, 0, ACB);
	  CFTypeRef bar = 0, ch = 0, t, e;
	  CFTypeID st = CFStringGetTypeID(), bt = CFBooleanGetTypeID();
	  CFIndex i, n;
	  const void *ks[] = { CFSTR("element"), CFSTR("title"),
		               CFSTR("enabled") };
	  const void *ak[] = { kAXTitleAttribute, kAXEnabledAttribute };
	  CA attrs = attr == AXUIElementCopyAttributeValue ?
		             CFArrayCreate(0, ak, 2, ACB) :
		             0;
	  IF(!res, abort()), AXUIElementSetMessagingTimeout(app, .5);
	  if (!attr(app, kAXMenuBarAttribute, &bar) && bar &&
	      (ch = ax_children((void *)bar, attr)))
		  for (i = 0, n = CFArrayGetCount(ch); i < n; i++) {
			  AXE el = (void *)CFArrayGetValueAtIndex(ch, i);
			  CA vals = 0;
			  t = e = 0;
			  if (attrs &&
			      !AXUIElementCopyMultipleAttributeValues(
				      el, attrs, 0, &vals) &&
			      vals && CFArrayGetCount(vals) == 2)
				  t = CFArrayGetValueAtIndex(vals, 0),
				  e = CFArrayGetValueAtIndex(vals, 1);
			  else
				  IF(vals, CFRelease(vals)),
					  vals = 0,
					  attr(el, kAXTitleAttribute, &t),
					  attr(el, kAXEnabledAttribute, &e);
			  if (t && CFGetTypeID(t) == st &&
			      CFStringGetLength(t) &&
			      !CFEqual(t, CFSTR("Apple"))) {
				  const void *vs[] = {
					  el, t,
					  e && CFGetTypeID(e) == bt ?
						  e :
						  kCFBooleanTrue
				  };
				  CD it = CFDictionaryCreate(
					  0, ks, vs, 3,
					  &kCFTypeDictionaryKeyCallBacks,
					  &kCFTypeDictionaryValueCallBacks);
				  IF(!it, abort()),
					  CFArrayAppendValue(res, it),
					  CFRelease(it);
			  }
			  vals ? CFRelease(vals) :
				 (IF(t, CFRelease(t)), IF(e, CFRelease(e)));
		  }
	  IF(attrs, CFRelease(attrs)), IF(ch, CFRelease(ch)),
		  IF(bar, CFRelease(bar)), CFRelease(app);
	  dispatch_async(dispatch_get_main_queue(), ^{
	    IF(!__atomic_load_n(&q->stop, __ATOMIC_ACQUIRE) && q->fin,
	       q->fin(res)),
		    CFRelease(res),
		    IF(!__atomic_sub_fetch(&q->refs, 1, __ATOMIC_ACQ_REL),
		       (IF(q->fin, Block_release(q->fin)), free(q)));
	  });
	});
	return q;
}

void
mak4_menu_query_stop(MQY *q)
{
	IF(q && !__atomic_exchange_n(&q->stop, 1, __ATOMIC_ACQ_REL),
	   IF(!__atomic_sub_fetch(&q->refs, 1, __ATOMIC_ACQ_REL),
	      (IF(q->fin, Block_release(q->fin)), free(q))));
}
static void
acancel(struct mact *a)
{
	AXE pr;
	int sent;
	RETV(!a);
	pthread_mutex_lock(&a->lk);
	a->gen++, pr = a->pr, a->pr = 0, sent = a->sent, a->sent = 0;
	pthread_mutex_unlock(&a->lk);
	RETV(!pr || (!sent && (CFRelease(pr), 1)));
	dispatch_group_async(a->grp, a->q, ^{
	  CA ch = ax_children(pr, AXUIElementCopyAttributeValue);
	  CFIndex i, n = ch ? CFArrayGetCount(ch) : 0;
	  REP(i, n)
	  AXUIElementPerformAction((void *)CFArrayGetValueAtIndex(ch, i),
		                   kAXCancelAction);
	  IF(ch, CFRelease(ch)), CFRelease(pr);
	});
}
static void
ax_free_items(struct ax_it *it, size_t n, int all)
{
	size_t i;
	for (i = 0; i < n; i++) {
		IF(it[i].img[0],
		   (CGImageRelease(it[i].img[0]), it[i].img[0] = 0)),
			IF(it[i].img[1],
			   (CGImageRelease(it[i].img[1]), it[i].img[1] = 0)),
			it[i].th = 0;
		IF(all, (IF(it[i].ttl, CFRelease(it[i].ttl)),
		         IF(it[i].el, CFRelease(it[i].el)),
		         IF(it[i].l, (MV(it[i].l, "removeFromSuperlayer"),
		                      CFRelease(it[i].l)))));
	}
	IF(all, free(it));
}
#define axdrop(s, all)                          \
        (ax_free_items((s)->it, (s)->n, (all)), \
         IF((all), ((s)->it = 0, (s)->n = 0)))

static void
view_enable_layer(id view)
{
	MV1(view, "setWantsLayer:", BOOL, YES);
	MV1(view, "setLayerContentsRedrawPolicy:", long, 1);
}

static id
ax_menu_view_init(id self, SEL cmd, CGRect frame)
{
	struct axd *s;
	struct mact *a;

	self = MSUPER1(id, self, objc_getClass("NSView"), cmd, CGRect, frame);
	if (!self)
		return 0;
	view_enable_layer(self);
	s = D(self, 3, struct axd);
	s->open = -1;
	s->hov = -1;
	if (!(a = calloc(1, sizeof(*a)))) {
		CFRelease(self);
		return 0;
	}
	pthread_mutex_init(&a->lk, NULL);
	a->q = ax_menu_q();
	a->grp = dispatch_group_create();
	s->act = a;
	return self;
}

static id
remote_view_init(id self, SEL cmd, CGRect frame)
{
	self = MSUPER1(id, self, mak4_tray_accessible_view_class(), cmd,
	               CGRect, frame);
	if (!self)
		return 0;
	view_enable_layer(self);
	D(self, 4, struct rvd)->wk = mak4_wbox_new(self);
	return self;
}

static BOOL
ax_menu_view_is_accessibility_element(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return NO;
}

static BOOL
ax_menu_view_shows_owner(id self, SEL cmd)
{
	(void)cmd;
	return D(self, 3, struct axd)->ho != 0;
}

static BOOL
remote_view_is_raster(id self, SEL cmd)
{
	(void)cmd;
	return D(self, 4, struct rvd)->rst != 0;
}

static BOOL
remote_view_is_interactive(id self, SEL cmd)
{
	(void)cmd;
	return D(self, 4, struct rvd)->itr != 0;
}

static BOOL
remote_view_accepts_first_responder(id self, SEL cmd)
{
	(void)cmd;
	return TK(D(self, 4, struct rvd)) != 0;
}

static BOOL
remote_view_has_applet_layer(id self, SEL cmd)
{
	struct rvd *r = D(self, 4, struct rvd);
	id l;

	(void)cmd;
	return r->ap && (l = MID(self, "layer")) &&
	       (MID(l, "contents") != 0 ||
	        (mak4_eqs(r->ap, "controlcenter") &&
	         mak4_count(MID(l, "sublayers")) > 0));
}

static id
ax_menu_view_foreground(id self, SEL cmd)
{
	(void)cmd;
	return D(self, 3, struct axd)->fg;
}

static id
remote_view_port(id self, SEL cmd)
{
	(void)cmd;
	return D(self, 4, struct rvd)->port;
}

static id
remote_view_pixels(id self, SEL cmd)
{
	(void)cmd;
	return D(self, 4, struct rvd)->px;
}

static id
remote_view_applet(id self, SEL cmd)
{
	(void)cmd;
	return D(self, 4, struct rvd)->ap;
}

static id
remote_view_status_command(id self, SEL cmd)
{
	(void)cmd;
	return (id)D(self, 4, struct rvd)->scmd;
}

static id
remote_view_popup_prepare(id self, SEL cmd)
{
	(void)cmd;
	return (id)D(self, 4, struct rvd)->pop_prepare;
}

static id
remote_view_popup_open(id self, SEL cmd)
{
	(void)cmd;
	return (id)D(self, 4, struct rvd)->pop_open;
}

static id
ax_menu_view_hit_test(id self, SEL cmd, CGPoint point)
{
	struct axd *s = D(self, 3, struct axd);
	CGPoint p;
	size_t i;

	(void)cmd;
	p = MSG2(CGPoint, self, "convertPoint:fromView:", CGPoint, point, id,
	         MID(self, "superview"));
	for (i = 0; i < s->n; i++)
		if (CGRectContainsPoint(s->it[i].r, p))
			return self;
	return 0;
}

static id
remote_view_hit_test(id self, SEL cmd, CGPoint point)
{
	(void)cmd;
	if (TK(D(self, 4, struct rvd)) &&
	    CGRectContainsPoint(mak4_frame(self), point))
		return self;
	return 0;
}

static CGFloat
ax_menu_view_content_left(id self, SEL cmd)
{
	(void)cmd;
	return D(self, 3, struct axd)->left;
}

static CGFloat
ax_menu_view_menu_end(id self, SEL cmd)
{
	struct axd *s = D(self, 3, struct axd);

	(void)cmd;
	if (!s->n)
		return 0;
	return CGRectGetMaxX(s->it[s->n - 1].r);
}

static void
ax_menu_view_set_content_left(id self, SEL cmd, CGFloat left)
{
	(void)cmd;
	D(self, 3, struct axd)->left = left;
}

static void
axsz(id o, SEL c, CGSize sz)
{
	double pr = mak4_bounds(o).size.height;
	MSUPER1(void, o, CLS("NSView"), c, CGSize, sz);
	IF(sz.height != pr, (axdrop(D(o, 3, struct axd), 0),
	                     MV1(o, "setNeedsDisplay:", BOOL, YES)));
}
#define AX_LRU_CAP 32
struct ax_title_entry {
	CFStringRef ttl;
	size_t pw;
	double sc, th;
	int capped;
	void *font;
	CGColorRef col;
	CGImageRef img;
};
static struct ax_title_entry ax_lru[AX_LRU_CAP];
static size_t ax_lru_count;
static CGImageRef
axren(struct axd *s, struct ax_it *it, int hi, double sc)
{
	double h = it->r.size.height, th;
	size_t pw = (size_t)ceil(it->r.size.width * sc), ph, i;
	CGContextRef ctx;
	id col = hi && s->hi ? s->hi :
	         s->fg       ? s->fg :
	                       MC("NSColor", "whiteColor");
	const void *fnt = FNT(s), *ks[2], *vs[2];
	CGColorRef cgcol = MSG(CGColorRef, col, "CGColor");
	CFIndex nk = 0;
	CD at;
	CFAttributedStringRef as;
	CFStringRef cp;
	CTLineRef ln;
	CGFloat asc = 0, dsc = 0;
	struct ax_title_entry tmp;
	RET(it->img[hi] || !pw || h <= 0, it->img[hi]);
	for (i = it->ttl ? ax_lru_count : 0; i-- > 0;) {
		struct ax_title_entry *e = &ax_lru[i];
		if (e->pw == pw && e->sc == sc &&
		    (e->capped ? e->th == h : e->th <= h) &&
		    !CFStringCompare(e->ttl, it->ttl, 0) &&
		    (e->font == fnt ||
		     (e->font && fnt && CFEqual(e->font, fnt))) &&
		    (e->col == cgcol ||
		     (e->col && cgcol &&
		      CGColorEqualToColor(e->col, cgcol)))) {
			it->th = e->th;
			it->img[hi] = CGImageRetain(e->img);
			mak4_lru_promote(ax_lru, sizeof(tmp), ax_lru_count, i,
			                 &tmp);
			return it->img[hi];
		}
	}
	IF(fnt, (ks[nk] = kCTFontAttributeName, vs[nk++] = fnt));
	IF(cgcol,
	   (ks[nk] = kCTForegroundColorAttributeName, vs[nk++] = cgcol));
	at = CFDictionaryCreate(0, ks, vs, nk, &kCFTypeDictionaryKeyCallBacks,
	                        &kCFTypeDictionaryValueCallBacks);
	as = CFAttributedStringCreate(0, it->ttl, at);
	IF(at, CFRelease(at));
	ln = CTLineCreateWithAttributedString(as);
	CFRelease(as);
	CTLineGetTypographicBounds(ln, &asc, &dsc, 0);
	th = fmin(h, ceil(asc + dsc) + 4.0);
	ph = (size_t)ceil(th * sc);
	if (!ph || !(ctx = mak4_bitmap_ctx(pw, ph, 0, 0))) {
		CFRelease(ln);
		return (CGImageRef)0;
	}
	it->th = th;
	CGContextScaleCTM(ctx, sc, sc);
	CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
	CGContextSetTextPosition(ctx, 6, round((th - asc - dsc) / 2.0 + dsc));
	CTLineDraw(ln, ctx);
	CFRelease(ln);
	it->img[hi] = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	if (it->ttl && it->img[hi] && cgcol &&
	    (cp = CFStringCreateCopy(0, it->ttl))) {
		if (ax_lru_count == AX_LRU_CAP) {
			IF(ax_lru[0].ttl, CFRelease(ax_lru[0].ttl));
			IF(ax_lru[0].font, CFRelease(ax_lru[0].font));
			IF(ax_lru[0].col, CGColorRelease(ax_lru[0].col));
			IF(ax_lru[0].img,
			   (CGImageRelease(ax_lru[0].img), ax_lru[0].img = 0));
			mak4_lru_shift(ax_lru, sizeof(tmp), AX_LRU_CAP);
			ax_lru_count--;
		}
		ax_lru[ax_lru_count++] =
			(struct ax_title_entry){ cp,
			                         pw,
			                         sc,
			                         th,
			                         th >= h,
			                         fnt ? RT(fnt) : 0,
			                         CGColorRetain(cgcol),
			                         CGImageRetain(it->img[hi]) };
	}
	return it->img[hi];
}
static void
ax_menu_view_cancel_menu(id self, SEL cmd)
{
	(void)cmd;
	acancel(D(self, 3, struct axd)->act);
}

static void
ax_menu_view_finish_menu_work(id self, SEL cmd)
{
	struct axd *s = D(self, 3, struct axd);

	(void)cmd;
	if (s->act)
		dispatch_group_wait(
			s->act->grp,
			dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC));
}

static void
ax_menu_view_backing_changed(id self, SEL cmd)
{
	MSUPER(void, self, CLS("NSView"), cmd);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
ax_menu_view_clear(id self, SEL cmd)
{
	struct axd *s = D(self, 3, struct axd);

	(void)cmd;
	acancel(s->act);
	s->ho = 0;
	s->own = 0;
	s->open = -1;
	mak4_assign(&s->ot, 0);
	mak4_assign(&s->port, 0);
	if (s->n) {
		axdrop(s, 1);
		s->hov = -1;
		MV(self, "updateTrackingAreas");
		MV1(self, "setNeedsDisplay:", BOOL, YES);
	}
}

static void
ax_menu_view_dealloc(id self, SEL cmd)
{
	struct axd *s = D(self, 3, struct axd);
	struct mact *ma = s->act;
	id *ps[] = { &s->fnt, &s->fg, &s->hi, &s->ot, &s->port };
	size_t i;

	mak4_assign_block(&s->pop_prepare, 0);
	s->act = 0;
	if (ma) {
		acancel(ma);
		dispatch_group_notify(ma->grp, ma->q, ^{
		  pthread_mutex_destroy(&ma->lk);
		  dispatch_release(ma->grp);
		  free(ma);
		});
	}
	axdrop(s, 1);
	for (i = 0; i < 5; i++)
		mak4_assign(ps[i], 0);
	MSUPER(void, self, CLS("NSView"), cmd);
}

static void
ax_menu_view_update_tracking_areas(id self, SEL cmd)
{
	struct axd *s = D(self, 3, struct axd);
	id a, inf;
	size_t i;

	tclr(self);
	for (i = 0; i < s->n; i++) {
		inf = MC("NSMutableDictionary", "new");
		mak4_put(inf, "index", mak4_num_u(i));
		a = MSG4(id, MID(CLS("NSTrackingArea"), "alloc"),
		         "initWithRect:options:owner:userInfo:", CGRect,
		         s->it[i].r, UL, 0x81, id, self, id, inf);
		MV1(self, "addTrackingArea:", id, a);
		CFRelease(a);
		CFRelease(inf);
	}
	MSUPER(void, self, CLS("NSView"), cmd);
}

static void
ax_menu_view_update_layer(id self, SEL cmd)
{
	struct axd *s = D(self, 3, struct axd);
	id rt, l;
	double sc;
	size_t i;

	(void)cmd;
	if (!(rt = MID(self, "layer")))
		return;
	sc = mak4_backing_scale(self, 0);
	if (s->sc != sc) {
		axdrop(s, 0);
		s->sc = sc;
	}
	mak4_tx_begin();
	for (i = 0; i < s->n; i++) {
		struct ax_it *it = &s->it[i];
		int hi = it->en && ((long)i == s->hov || (long)i == s->open);
		CGImageRef img = axren(s, it, hi, sc);
		double th = it->th > 0 ? it->th : it->r.size.height;
		CGRect lf = CGRectMake(
			it->r.origin.x,
			it->r.origin.y + round((it->r.size.height - th) * 0.5),
			it->r.size.width, th);

		if (!it->l) {
			l = MC("CALayer", "layer");
			MV1(l, "setActions:", id, mak4_no_layer_actions());
			MV1(rt, "addSublayer:", id, l);
			it->l = RT(l);
		}
		mak4_set_frame_if(it->l, lf);
		set_layer_img(it->l, (id)img, kCAGravityResize, sc);
		MV1(it->l, "setOpacity:", float, it->en ? 1.0f : 0.45f);
	}
	mak4_tx_commit();
}

static void
ax_sync(id o)
{
	MV1(o, "setNeedsDisplay:", BOOL, YES);
	if (MID(o, "layer"))
		ax_menu_view_update_layer(o, sel_registerName("updateLayer"));
}
static void
ax_fill(id o, id arr, int own, double ox, double h)
{
	struct axd *s = D(o, 3, struct axd);
	const void *k = NSFontAttributeName, *fv = FNT(s);
	CD at = own ? 0 :
	              CFDictionaryCreate(0, &k, &fv, 1,
	                                 &kCFTypeDictionaryKeyCallBacks,
	                                 &kCFTypeDictionaryValueCallBacks);
	double x = s->left, w;
	struct ax_it *old_it = s->it;
	size_t old_n = s->n;
	UL i, n;
	acancel(s->act);
	s->ho = 0;
	s->open = s->hov = -1;
	mak4_assign(&s->ot, 0);
	mak4_assign(&s->port, 0);
	s->it = 0;
	s->n = 0;
	if ((n = mak4_count(arr)) && (s->it = calloc(n, sizeof(*s->it))))
		for (s->n = n, i = 0; i < n; i++) {
			id t = mak4_at(arr, i), tl = mak4_get(t, "title"),
			   en = mak4_get(t, "enabled"),
			   el = own ? 0 : mak4_get(t, "element");
			struct ax_it *it = &s->it[i];
			it->ttl = RT(tl ? tl : STR(""));
			it->el = el ? RT(el) : 0,
			it->en = en ? mak4_flag(en) : 1;
			IF(i < old_n && old_it[i].l,
			   (it->l = old_it[i].l, old_it[i].l = 0));
			if (own) {
				it->r = CGRectMake(
					mak4_double(mak4_get(t, "x")) + ox, 0,
					mak4_double(mak4_get(t, "width")), h);
				it->idx = (long)i;
			} else {
				w = ceil(tl ? MSG1(CGSize, tl,
				                   "sizeWithAttributes:", id,
				                   (id)at)
				                         .width :
				              0) +
				    12;
				it->r = CGRectMake(x, 0, w, h);
				it->idx = -1;
				x += w;
			}
		}
	ax_free_items(old_it, old_n, 1);
	IF(!s->n && old_n, MV1(o, "setNeedsDisplay:", BOOL, YES));
	IF(at, CFRelease(at));
}

static void
ax_own(id o, SEL c, id tls, id port, long win, long op, CGFloat ox)
{
	struct axd *s = D(o, 3, struct axd);
	id sup = MID(o, "superview"), w;
	double h = sup ? mak4_bounds(sup).size.height : 0;
	UL i;
	CGPoint ptr;
	if (((void)c, s->ho && (s->ot == tls || mak4_eq(s->ot, tls)) &&
	                      (s->port == port || mak4_eq(s->port, port)) &&
	                      s->win == win && s->off == ox && s->oh == h))
		return IF(s->open != op, (s->open = op, ax_sync(o)));
	ax_fill(o, tls, 1, ox, h);
	mak4_assign_copy(&s->ot, tls);
	mak4_assign_copy(&s->port, port);
	s->ho = 1;
	s->win = win;
	s->open = op;
	s->off = ox;
	s->oh = h;
	w = MID(o, "window");
	ptr = w ? MSG2(CGPoint, o, "convertPoint:fromView:", CGPoint,
	               MSG(CGPoint, w, "mouseLocationOutsideOfEventStream"),
	               id, 0) :
	          CGPointMake(-1, -1);
	REP(i, s->n)
	IF(CGRectContainsPoint(s->it[i].r, ptr), s->hov = (long)i);
	MV(o, "updateTrackingAreas");
	ax_sync(o);
}
static void
ax_menu_view_set_panel_assets(id self, SEL cmd, id assets)
{
	(void)self;
	(void)cmd;
	(void)assets;
}

static void
ax_menu_view_set_popup_prepare(id self, SEL cmd, id block)
{
	(void)cmd;
	mak4_assign_block(&D(self, 3, struct axd)->pop_prepare, block);
}

static void
ax_menu_view_set_style(id self, id *slot, id value)
{
	if (*slot == value || mak4_eq(*slot, value))
		return;
	mak4_assign(slot, value);
	axdrop(D(self, 3, struct axd), 0);
	ax_sync(self);
}

static void
ax_menu_view_set_font(id self, SEL cmd, id font)
{
	(void)cmd;
	ax_menu_view_set_style(self, &D(self, 3, struct axd)->fnt, font);
}

static void
ax_menu_view_set_foreground(id self, SEL cmd, id color)
{
	(void)cmd;
	ax_menu_view_set_style(self, &D(self, 3, struct axd)->fg, color);
}

static void
ax_menu_view_set_highlighted_text(id self, SEL cmd, id color)
{
	(void)cmd;
	ax_menu_view_set_style(self, &D(self, 3, struct axd)->hi, color);
}

static long
ax_menu_tracking_index(id event)
{
	id a = MID(event, "trackingArea");

	return mak4_int(mak4_get(a ? MID(a, "userInfo") : 0, "index"));
}

static void
ax_menu_view_mouse_entered(id self, SEL cmd, id event)
{
	struct axd *s = D(self, 3, struct axd);

	(void)cmd;
	s->hov = ax_menu_tracking_index(event);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
ax_menu_view_mouse_exited(id self, SEL cmd, id event)
{
	struct axd *s = D(self, 3, struct axd);
	long ix = ax_menu_tracking_index(event);

	(void)cmd;
	if (s->hov != ix)
		return;
	s->hov = -1;
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
ax_menu_press(struct mact *a, AXE el)
{
	uint64_t gen;

	acancel(a);
	pthread_mutex_lock(&a->lk);
	a->pr = RT(el);
	a->sent = 0;
	gen = a->gen;
	pthread_mutex_unlock(&a->lk);
	CFRetain(el);
	dispatch_group_async(a->grp, a->q, ^{
	  AXError err;
	  int go;

	  pthread_mutex_lock(&a->lk);
	  go = gen == a->gen;
	  if (go)
		  a->sent = 1;
	  pthread_mutex_unlock(&a->lk);
	  if (go) {
		  AXUIElementSetMessagingTimeout(el, 1);
		  err = AXUIElementPerformAction(el, kAXPressAction);
		  if (err)
			  fprintf(stderr,
				  "Global menu accessibility "
				  "press failed: %d\n",
				  err);
	  }
	  CFRelease(el);
	});
}

static void
ax_menu_view_mouse_down(id self, SEL cmd, id event)
{
	struct axd *s = D(self, 3, struct axd);
	CGPoint pt;
	char buf[96];
	size_t i;

	(void)cmd;
	pt = MSG2(CGPoint, self, "convertPoint:fromView:", CGPoint,
	          MSG(CGPoint, event, "locationInWindow"), id, 0);
	for (i = 0; i < s->n; i++) {
		if (!CGRectContainsPoint(s->it[i].r, pt) || !s->it[i].en)
			continue;
		if (s->pop_prepare) {
			void (^prep)(pid_t, uint64_t) =
				Block_copy(s->pop_prepare);
			prep(s->own,
			     (uint64_t)(s->it[i].idx >= 0 ? s->it[i].idx :
			                                    (long)i));
			Block_release(prep);
		}
		if (s->it[i].idx >= 0) {
			snprintf(buf, sizeof(buf), "%ld %ld %.6f", s->win,
			         s->it[i].idx, MD(event, "timestamp"));
			mak4_remote_command(s->port, "remote-open", STR(buf));
		} else if (s->act && s->it[i].el) {
			ax_menu_press(s->act, s->it[i].el);
		}
		return;
	}
}

static void
ax_menu_view_show_items(id self, SEL cmd, id items)
{
	(void)cmd;
	ax_fill(self, items, 0, 0, mak4_bounds(self).size.height);
	MV(self, "updateTrackingAreas");
	ax_sync(self);
}

id
mak4_panel_tray_applet(id it)
{
	id a = mak4_get(it, "applet");
	return mak4_kind(a, "NSString") &&
	                       (tray_applets_known(mak4_cstr(a)) ||
	                        mak4_kind(mak4_get(it, "icon"), "NSString")) ?
	               a :
	               0;
}

static pid_t
ax_menu_view_owner(id self, SEL cmd)
{
	(void)cmd;
	return D(self, 3, struct axd)->own;
}

static void
ax_menu_view_set_owner(id self, SEL cmd, pid_t owner)
{
	(void)cmd;
	D(self, 3, struct axd)->own = owner;
}

static pid_t
remote_view_owner(id self, SEL cmd)
{
	(void)cmd;
	return D(self, 4, struct rvd)->own;
}

static void
remote_view_set_owner(id self, SEL cmd, pid_t owner)
{
	(void)cmd;
	D(self, 4, struct rvd)->own = owner;
}

static long
remote_view_source_window(id self, SEL cmd)
{
	(void)cmd;
	return D(self, 4, struct rvd)->win;
}

static void
remote_view_set_source_window(id self, SEL cmd, long window)
{
	(void)cmd;
	D(self, 4, struct rvd)->win = window;
}

static const char *
rvsh(id o, SEL c)
{
	struct rvd *s = D(o, 4, struct rvd);
	RET(((void)c, mak4_eqs(s->ap, "controlcenter")),
	    (s->ic ? mak4_eqs(s->ic, "arrow-up") : s->bot) ? "arrow-up" :
	                                                     "arrow-down");
	return s->cell ? tray_cell_icon(s->cell) :
	       s->ic   ? mak4_cstr(s->ic) :
	                 "";
}

static BOOL
rvsend(id o, const char *vb, id arg)
{
	struct rvd *s = D(o, 4, struct rvd);
	return s->scmd ? s->scmd(vb, arg) :
	                 mak4_remote_command(s->port, vb, arg) != 0;
}
int
mak4_remote_view_is_local_keyboard(id o)
{
	if (!o || !cls[4] || !MSG1(BOOL, o, "isKindOfClass:", id, (id)cls[4]))
		return 0;
	return KB(D(o, 4, struct rvd)) != 0;
}
id
mak4_remote_view_keyboard_popup(id o, struct mak4_popup_anchor *anchor_out)
{
	id srcs, win, res;
	id __attribute__((cleanup(mak4_releasing))) cur = 0;
	id __attribute__((cleanup(mak4_releasing))) mn = 0;
	UL i, n;

	if (!mak4_remote_view_is_local_keyboard(o))
		return 0;
	srcs = (id)tis_sources();
	win = MID(o, "window");
	if (!mak4_count(srcs) || !win)
		return 0;
	cur = (id)TISCopyCurrentKeyboardInputSource();
	mn = MC("NSMenu", "new");
	for (i = 0, n = mak4_count(srcs); i < n; i++) {
		id src = mak4_at(srcs, i), it;
		id tl = (id)TISGetInputSourceProperty(
			(TISRef)src, kTISPropertyLocalizedName);
		if (!mak4_length(tl))
			continue;
		it = MSG3(id, mn, "addItemWithTitle:action:keyEquivalent:", id,
		          tl, SEL, sel_registerName("selectInputSource:"), id,
		          STR(""));
		MV1(it, "setTarget:", id, o);
		MV1(it, "setRepresentedObject:", id, src);
		MV1(it, "setState:", long, mak4_eq(src, cur) ? 1 : 0);
	}
	if (!ML(mn, "numberOfItems"))
		return 0;
	if (anchor_out &&
	    !mak4_popup_view_anchor(o, mak4_panel_popup_edge(win),
	                            mak4_panel_popup_spacing(win), anchor_out))
		return 0;
	res = mak4_ar(mn);
	mn = 0;
	return res;
}
static BOOL
rvsrc(id o, double ev_ts)
{
	__block BOOL res = NO;
	mak4_try_log("showInputSources", ^{
	  struct rvd *s = D(o, 4, struct rvd);
	  struct mak4_popup_anchor anchor;
	  id mn;
	  if (s->pop_open) {
		  BOOL (^open_blk)(id, double) = Block_copy(s->pop_open);
		  res = open_blk(o, ev_ts);
		  Block_release(open_blk);
		  return;
	  }
	  memset(&anchor, 0, sizeof(anchor));
	  if (!(mn = mak4_remote_view_keyboard_popup(o, &anchor)))
		  return;
	  res = mak4_popup_menu_present_anchored(mn, &anchor) != 0;
	});
	return res;
}
static BOOL
rvax(mak4_wbox w, id idn)
{
	id u = mak4_wbox_load(w), cmd;
	BOOL r;
	RET(!u, NO);
	cmd = idn ? mak4_tray_accessibility_command(D(u, 4, struct rvd)->win,
	                                            idn) :
	            MID(mak4_integer(D(u, 4, struct rvd)->win), "stringValue");
	if (!idn && KB(D(u, 4, struct rvd)))
		r = rvsrc(u, 0.0);
	else {
		if (D(u, 4, struct rvd)->pop_prepare) {
			void (^prep)(pid_t, uint64_t) =
				Block_copy(D(u, 4, struct rvd)->pop_prepare);
			prep(D(u, 4, struct rvd)->own,
			     (uint64_t)D(u, 4, struct rvd)->win);
			Block_release(prep);
		}
		r = rvsend(u, "remote-ax", cmd);
	}
	CFRelease(u);
	return r;
}
static void
remote_view_update_layer(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
}

static void
remote_view_dealloc(id self, SEL cmd)
{
	struct rvd *s = D(self, 4, struct rvd);
	id *ps[] = { &s->port, &s->px, &s->ap, &s->ic, &s->lb, &s->col };
	size_t i;

	MV1(self, "setTrayPress:", void *, 0);
	MV1(self, "setTrayControlRequest:", void *, 0);
	mak4_rel((id)s->wk);
	s->wk = NULL;
	tray_cell_free(s->cell);
	mak4_assign_block(&s->scmd, 0);
	mak4_assign_block(&s->pop_prepare, 0);
	mak4_assign_block(&s->pop_open, 0);
	for (i = 0; i < 6; i++)
		mak4_assign(ps[i], 0);
	MSUPER(void, self, mak4_tray_accessible_view_class(), cmd);
}

static void
remote_view_update_tracking_areas(id self, SEL cmd)
{
	id a;

	tclr(self);
	if (TK(D(self, 4, struct rvd))) {
		a = MSG4(id, MID(CLS("NSTrackingArea"), "alloc"),
		         "initWithRect:options:owner:userInfo:", CGRect,
		         CGRectZero, UL, 0x281, id, self, id, 0);
		MV1(self, "addTrackingArea:", id, a);
		CFRelease(a);
	}
	MSUPER(void, self, mak4_tray_accessible_view_class(), cmd);
}

static void
remote_view_draw(id o)
{
	struct rvd *s = D(o, 4, struct rvd);
	CGRect b;
	id l;
	double wsc, sc;
	CGImageRef im;

	if (!s->ap)
		return;
	b = mak4_bounds(o);
	if (CGRectIsEmpty(b))
		return;
	wsc = win_scale(o);
	sc = wsc > 0 ? wsc : (s->sc > 0 ? s->sc : 1);
	if (mak4_eqs(s->ap, "controlcenter")) {
		MV1(o, "setWantsLayer:", BOOL, YES);
		l = MID(o, "layer");
		if (l && MID(l, "contents"))
			MV1(l, "setContents:", id, 0);
		tray_expander_show(
			l, b.size.width, b.size.height, sc,
			s->ic ? mak4_eqs(s->ic, "arrow-up") : s->bot, s->hov);
		return;
	}
	if (!s->cell)
		s->cell = tray_cell_new();
	if (!s->cell)
		return;
	im = tray_cell_draw(s->cell, mak4_cstr(s->ap), mak4_cstr(s->ic),
	                    mak4_cstr(s->lb), b.size.width, b.size.height, sc,
	                    s->hov,
	                    s->col ? MSG(CGColorRef, s->col, "CGColor") : 0);
	if (!im)
		return;
	MV1(o, "setWantsLayer:", BOOL, YES);
	if ((l = MID(o, "layer")))
		set_layer_img(l, (id)im, kCAGravityResize, sc);
	CGImageRelease(im);
}

static void
remote_view_draw_applet(id self, SEL cmd)
{
	(void)cmd;
	remote_view_draw(self);
}
static void
rvfwd(id o, id ev)
{
	struct rvd *s = D(o, 4, struct rvd);
	CGPoint pt;
	double dy = 0, dx = 0;
	long cl = 1, btn = 0;
	unsigned kc = 0;
	UL t, i, n;
	uint64_t m;
	char hex[129] = "-", arg[320];
	RETV(!TK(s));
	pt = MSG2(CGPoint, o, "convertPoint:fromView:", CGPoint,
	          MSG(CGPoint, ev, "locationInWindow"), id, 0);
	t = MSG(UL, ev, "type");
	if (KB(s)) {
		if (t == 1 && CGRectContainsPoint(mak4_bounds(o), pt))
			rvsrc(o, MD(ev, "timestamp"));
		else if ((t == 3 || t == 25) &&
		         CGRectContainsPoint(mak4_bounds(o), pt) &&
		         s->pop_prepare) {
			void (^prep)(pid_t, uint64_t) =
				Block_copy(s->pop_prepare);
			prep(s->own, (uint64_t)s->win);
			Block_release(prep);
		}
		return;
	}
	RETV(t == 5 && !s->act &&
	     !MSG(UL, CLS("NSEvent"), "pressedMouseButtons"));
	if ((t == 1 || t == 3 || t == 25) && s->pop_prepare) {
		void (^prep)(pid_t, uint64_t) = Block_copy(s->pop_prepare);
		prep(s->own, (uint64_t)s->win);
		Block_release(prep);
	}
	m = t < 64 ? 1ULL << t : 0;
	IF(m & 0x0a0000caULL, s->act = 1);
	IF(t == 9, s->act = 0);
	if (t == 22) {
		int p = MB(ev, "hasPreciseScrollingDeltas");
		dy = MD(ev, p ? "scrollingDeltaY" : "deltaY");
		dx = MD(ev, p ? "scrollingDeltaX" : "deltaX");
	} else if (m & 0x600001eULL) {
		cl = ML(ev, "clickCount");
		btn = ML(ev, "buttonNumber");
	} else if (m & 0x80000c0ULL)
		btn = ML(ev, "buttonNumber");
	else if (m & 0x1c00ULL)
		kc = MSG(unsigned short, ev, "keyCode");
	if (t == 10 || t == 11) {
		id d = mak4_ns_utf8(MID(ev, "characters"));
		const unsigned char *b =
			d ? MSG(const unsigned char *, d, "bytes") : 0;
		n = mak4_length(d), n = n > 64 ? 64 : n;
		REP(i, n) snprintf(hex + i * 2, 3, "%02x", b[i]);
	}
	snprintf(arg, sizeof(arg),
	         "%ld %lu %.3f %.3f %.6f %.3f %.3f %ld %ld %lu %u %s", s->win,
	         t, pt.x, pt.y, MD(ev, "timestamp"), dy, dx, cl, btn,
	         MSG(UL, ev, "modifierFlags"), kc, hex);
	if (t == 8 || t == 9) {
		CFStringRef sa = CFStringCreateWithCString(
				    0, arg, kCFStringEncodingUTF8),
			    pn = !s->scmd && s->port ?
			                 CFStringCreateCopy(
						 0, (CFStringRef)s->port) :
			                 0;
		mak4_wbox w = s->scmd && s->wk ? RT(s->wk) : 0;
		if (sa && (w || pn))
			dispatch_async(
				w ? dispatch_get_main_queue() : ax_menu_q(), ^{
				  id u = w ? mak4_wbox_load(w) : 0;
				  if (w)
					  IF(u, (rvsend(u, "remote-input",
					                (id)sa),
					         CFRelease(u))),
						  CFRelease(w);
				  else
					  mak4_remote_command((id)pn,
					                      "remote-input",
					                      (id)sa),
						  CFRelease(pn);
				  CFRelease(sa);
				});
		else {
			IF(sa, CFRelease(sa));
			IF(w, CFRelease(w));
			IF(pn, CFRelease(pn));
		}
		return;
	}
	rvsend(o, "remote-input", STR(arg));
}

static void
rv_clear_applet(id o, struct rvd *s)
{
	tray_cell_free(s->cell);
	s->cell = 0;
	tray_expander_clear(MID(o, "layer"));
}

static void
remote_view_set_top_edge(id self, SEL cmd, BOOL top)
{
	struct rvd *s = D(self, 4, struct rvd);
	int bot = !top;

	(void)cmd;
	if (s->bot == bot)
		return;
	s->bot = bot;
	if (s->ap && mak4_eqs(s->ap, "controlcenter"))
		remote_view_draw(self);
}

static void
remote_view_set_port(id self, SEL cmd, id port)
{
	(void)cmd;
	mak4_assign_copy(&D(self, 4, struct rvd)->port, port);
}

static void
remote_view_set_applet_color(id self, SEL cmd, id color)
{
	(void)cmd;
	mak4_assign(&D(self, 4, struct rvd)->col, color);
}

static void
remote_view_set_status_command(id self, SEL cmd, id block)
{
	(void)cmd;
	mak4_assign_block(&D(self, 4, struct rvd)->scmd, block);
}

static void
remote_view_set_popup_prepare(id self, SEL cmd, id block)
{
	(void)cmd;
	mak4_assign_block(&D(self, 4, struct rvd)->pop_prepare, block);
}

static void
remote_view_set_popup_open(id self, SEL cmd, id block)
{
	(void)cmd;
	mak4_assign_block(&D(self, 4, struct rvd)->pop_open, block);
}

static int
surface_fills_bounds(id view, id surface, double scale)
{
	CGRect b = mak4_bounds(view);

	if (mak4_empty_rect(b))
		return 0;
	return IOSurfaceGetWidth((IOSurfaceRef)surface) ==
	               (size_t)ceil(b.size.width * scale) &&
	       IOSurfaceGetHeight((IOSurfaceRef)surface) ==
	               (size_t)ceil(b.size.height * scale);
}

static void
remote_view_set_pixels(id self, SEL cmd, id pixels)
{
	struct rvd *s = D(self, 4, struct rvd);
	double sc = s->sc > 0 ? s->sc : 1, wsc;
	id l;

	(void)cmd;
	if (s->px == pixels)
		return;
	mak4_assign(&s->px, pixels);
	rv_clear_applet(self, s);
	if (pixels) {
		MV1(self, "setWantsLayer:", BOOL, YES);
		wsc = win_scale(self);
		if (wsc > 0 &&
		    (s->sc <= 0 || surface_fills_bounds(self, pixels, wsc)))
			sc = wsc;
	}
	if ((l = MID(self, "layer"))) {
		set_layer_img(l, pixels, kCAGravityCenter, sc);
		MV1(l, "setMasksToBounds:", BOOL, YES);
	}
}

static void
remote_view_select_input_source(id self, SEL cmd, id item)
{
	(void)self;
	(void)cmd;
	TISSelectInputSource((TISRef)MID(item, "representedObject"));
}

static void
remote_view_forward(id self, SEL cmd, id event)
{
	(void)cmd;
	mak4_try_log("remote forward", ^{
	  rvfwd(self, event);
	});
}

static void
remote_view_hover(id self, SEL cmd, id event, int entered)
{
	struct rvd *s = D(self, 4, struct rvd);

	if (s->ap) {
		s->hov = entered;
		if (!s->hov)
			s->act = 0;
		remote_view_draw(self);
		if (!s->rst)
			return;
	}
	remote_view_forward(self, cmd, event);
}

static void
remote_view_mouse_entered(id self, SEL cmd, id event)
{
	remote_view_hover(self, cmd, event, 1);
}

static void
remote_view_mouse_exited(id self, SEL cmd, id event)
{
	remote_view_hover(self, cmd, event, 0);
}
static void
rvcfg(id o, SEL c, id it, id px)
{
	struct rvd *s = D(o, 4, struct rvd);
	mak4_wbox w = s->wk;
	int had = TK(s);
	id v, ap, l;
	double sc = mak4_double(mak4_get(it, "scale"));
	(void)c, s->own = (v = mak4_get(it, "pid")) ? MSG(int, v, "intValue") :
	                                              0;
	s->win = mak4_int(mak4_get(it, "window"));
	mak4_assign_copy(&s->port, OSTR(mak4_get(it, "port")));
	IF(s->sc != sc &&
	           ((s->sc = sc), s->px && !s->ap && (l = MID(o, "layer"))),
	   MV1(l, "setContentsScale:", CGFloat, sc > 0 ? sc : 1));
	s->rst = mak4_flag(mak4_get(it, "raster"));
	s->itr = mak4_flag(mak4_get(it, "interactive"));
	if (had != TK(s)) {
		MV(o, "updateTrackingAreas");
		MV1(o, "setTrayPress:", BOOL(^)(void),
		    TK(s) ?
		            ^BOOL {
			      return rvax(w, 0);
			    } :
		            0);
		MV1(o, "setTrayControlRequest:", BOOL(^)(id),
		    TK(s) ?
		            ^BOOL(id idn) {
			      return rvax(w, idn);
			    } :
		            0);
	}
	if ((ap = mak4_panel_tray_applet(it),
	     s->ap != ap && !mak4_eq(s->ap, ap))) {
		mak4_assign_copy(&s->ap, ap);
		rv_clear_applet(o, s);
		IF(!s->px && (l = MID(o, "layer")),
		   MV1(l, "setContents:", id, 0));
	}
	mak4_assign_copy(&s->ic,
	                 s->ap && (!tray_applets_known(mak4_cstr(s->ap)) ||
	                           mak4_eqs(s->ap, "controlcenter")) ?
	                         OSTR(mak4_get(it, "icon")) :
	                         0);
	mak4_assign_copy(&s->lb, s->ic ? OSTR(mak4_get(it, "label")) : 0);
	remote_view_set_pixels(o, sel_registerName("setPixels:"),
	                       s->rst && !s->ap ? px : 0);
	mak4_tray_accessibility_metadata(o, it);
}

static Class
iax(void)
{
	static const struct mak4_method_desc ms[] = {
		{ "initWithFrame:", (IMP)ax_menu_view_init, NULL },
		{ "hitTest:", (IMP)ax_menu_view_hit_test, NULL },
		{ "acceptsFirstMouse:", (IMP)view_accepts_first_mouse, NULL },
		{ "setFrameSize:", (IMP)axsz, NULL },
		{ "isOpaque", (IMP)view_is_opaque, "B@:" },
		{ "wantsUpdateLayer", (IMP)view_wants_update_layer, "B@:" },
		{ "isAccessibilityElement",
		  (IMP)ax_menu_view_is_accessibility_element, "B@:" },
		{ "showsOwner", (IMP)ax_menu_view_shows_owner, "B@:" },
		{ "dealloc", (IMP)ax_menu_view_dealloc, "v@:" },
		{ "viewDidChangeBackingProperties",
		  (IMP)ax_menu_view_backing_changed, "v@:" },
		{ "updateTrackingAreas",
		  (IMP)ax_menu_view_update_tracking_areas, "v@:" },
		{ "updateLayer", (IMP)ax_menu_view_update_layer, "v@:" },
		{ "cancelMenu", (IMP)ax_menu_view_cancel_menu, "v@:" },
		{ "finishMenuWork", (IMP)ax_menu_view_finish_menu_work,
		  "v@:" },
		{ "clear", (IMP)ax_menu_view_clear, "v@:" },
		{ "mouseEntered:", (IMP)ax_menu_view_mouse_entered, "v@:@" },
		{ "mouseExited:", (IMP)ax_menu_view_mouse_exited, "v@:@" },
		{ "mouseDown:", (IMP)ax_menu_view_mouse_down, "v@:@" },
		{ "setFont:", (IMP)ax_menu_view_set_font, "v@:@" },
		{ "setForeground:", (IMP)ax_menu_view_set_foreground, "v@:@" },
		{ "setHighlightedText:",
		  (IMP)ax_menu_view_set_highlighted_text, "v@:@" },
		{ "setPanelAssets:", (IMP)ax_menu_view_set_panel_assets,
		  "v@:@" },
		{ "showItems:", (IMP)ax_menu_view_show_items, "v@:@" },
		{ "setPopupPrepare:", (IMP)ax_menu_view_set_popup_prepare,
		  "v@:@?" },
		{ "owner", (IMP)ax_menu_view_owner, "i@:" },
		{ "setOwner:", (IMP)ax_menu_view_set_owner, "v@:i" },
		{ "foreground", (IMP)ax_menu_view_foreground, "@@:" },
		{ "contentLeft", (IMP)ax_menu_view_content_left, "d@:" },
		{ "menuEnd", (IMP)ax_menu_view_menu_end, "d@:" },
		{ "setContentLeft:", (IMP)ax_menu_view_set_content_left,
		  "v@:d" },
		{ "showOwnerTitles:port:window:open:offset:", (IMP)ax_own,
		  "v@:@@qqd" }
	};
	return dcls(3, "NSView", "MAK4AXMenuView", sizeof(struct axd), ms,
	            sizeof(ms) / sizeof(*ms));
}

static Class
irv(void)
{
	static const struct mak4_method_desc ms[] = {
		{ "initWithFrame:", (IMP)remote_view_init, NULL },
		{ "hitTest:", (IMP)remote_view_hit_test, NULL },
		{ "acceptsFirstMouse:", (IMP)view_accepts_first_mouse, NULL },
		{ "isOpaque", (IMP)view_is_opaque, "B@:" },
		{ "wantsUpdateLayer", (IMP)view_wants_update_layer, "B@:" },
		{ "acceptsFirstResponder",
		  (IMP)remote_view_accepts_first_responder, "B@:" },
		{ "raster", (IMP)remote_view_is_raster, "B@:" },
		{ "interactive", (IMP)remote_view_is_interactive, "B@:" },
		{ "hasAppletLayer", (IMP)remote_view_has_applet_layer, "B@:" },
		{ "dealloc", (IMP)remote_view_dealloc, "v@:" },
		{ "updateLayer", (IMP)remote_view_update_layer, "v@:" },
		{ "updateTrackingAreas",
		  (IMP)remote_view_update_tracking_areas, "v@:" },
		{ "drawApplet", (IMP)remote_view_draw_applet, "v@:" },
		{ "owner", (IMP)remote_view_owner, "i@:" },
		{ "setOwner:", (IMP)remote_view_set_owner, "v@:i" },
		{ "sourceWindow", (IMP)remote_view_source_window, "q@:" },
		{ "setSourceWindow:", (IMP)remote_view_set_source_window,
		  "v@:q" },
		{ "setTopEdge:", (IMP)remote_view_set_top_edge, "v@:B" },
		{ "port", (IMP)remote_view_port, "@@:" },
		{ "pixels", (IMP)remote_view_pixels, "@@:" },
		{ "applet", (IMP)remote_view_applet, "@@:" },
		{ "statusCommand", (IMP)remote_view_status_command, "@?@:" },
		{ "popupPrepare", (IMP)remote_view_popup_prepare, "@?@:" },
		{ "popupOpen", (IMP)remote_view_popup_open, "@?@:" },
		{ "setStatusCommand:", (IMP)remote_view_set_status_command,
		  "v@:@?" },
		{ "setPopupPrepare:", (IMP)remote_view_set_popup_prepare,
		  "v@:@?" },
		{ "setPopupOpen:", (IMP)remote_view_set_popup_open, "v@:@?" },
		{ "setPort:", (IMP)remote_view_set_port, "v@:@" },
		{ "setPixels:", (IMP)remote_view_set_pixels, "v@:@" },
		{ "setAppletColor:", (IMP)remote_view_set_applet_color,
		  "v@:@" },
		{ "selectInputSource:", (IMP)remote_view_select_input_source,
		  "v@:@" },
		{ "mouseEntered:", (IMP)remote_view_mouse_entered, "v@:@" },
		{ "mouseExited:", (IMP)remote_view_mouse_exited, "v@:@" },
		{ "mouseDown:", (IMP)remote_view_forward, "v@:@" },
		{ "mouseUp:", (IMP)remote_view_forward, "v@:@" },
		{ "mouseDragged:", (IMP)remote_view_forward, "v@:@" },
		{ "mouseMoved:", (IMP)remote_view_forward, "v@:@" },
		{ "rightMouseDown:", (IMP)remote_view_forward, "v@:@" },
		{ "rightMouseUp:", (IMP)remote_view_forward, "v@:@" },
		{ "rightMouseDragged:", (IMP)remote_view_forward, "v@:@" },
		{ "otherMouseDown:", (IMP)remote_view_forward, "v@:@" },
		{ "otherMouseUp:", (IMP)remote_view_forward, "v@:@" },
		{ "otherMouseDragged:", (IMP)remote_view_forward, "v@:@" },
		{ "scrollWheel:", (IMP)remote_view_forward, "v@:@" },
		{ "keyDown:", (IMP)remote_view_forward, "v@:@" },
		{ "keyUp:", (IMP)remote_view_forward, "v@:@" },
		{ "flagsChanged:", (IMP)remote_view_forward, "v@:@" },
		{ "appletShown", (IMP)rvsh, "r*@:" },
		{ "configureTrayItem:pixels:", (IMP)rvcfg, "v@:@@" }
	};
	Class p;

	if (cls[4])
		return cls[4];
	if (!(p = mak4_tray_accessible_view_class()))
		return 0;
	return dcls(4, class_getName(p), "MAK4RemoteSurfaceView",
	            sizeof(struct rvd), ms, sizeof(ms) / sizeof(*ms));
}

Class
mak4_ax_menu_view_class(void)
{
	return iax();
}

Class
mak4_remote_surface_view_class(void)
{
	return irv();
}
Class
mak4_source_layouts_class(void)
{
	return ilay();
}
