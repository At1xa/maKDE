/* System banner visibility and tray-anchored placement across MenuBarAgent
 * and ControlCenter. Pure C99 so the status image remains unloadable. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "../objc.h"
#include "../objc-hook.h"
#include "mb-objc.h"
#include "popup-place.h"
#include "remote.h"
#include "status-banner.h"

extern id NSStringFromRect(CGRect rect);
extern CGRect NSRectFromString(id string);

enum {
	H_FRAME,
	H_ANIM,
	H_ORDER,
	H_FRONT,
	H_TERM,
	H_COUNT
};
enum {
	C_CC,
	C_SBUI,
	C_AGENT,
	C_COUNT
};

struct bcls {
	const char *name;
	int agent;
	Class type;
	struct mb_addhook h[H_COUNT];
};

static const char *const slot_channel = "org.mak4.panel.banner-slots";
static const char *const req_channel = "org.mak4.panel.banner-slots-request";

static int banner_active, retire_guard, placing_frame;
static unsigned long banner_placements;
static const char *banner_state = "off";
static mak4_banner_local_fn local_lookup_fn;
static mak4_banner_walk_fn walk_slots_fn;
static IMP orig_order_window, orig_order_front;
static id local_slots, remote_slots, published_json;
static id observer_slots, observer_req, saved_windows;

static id
ivar_obj(id obj, const char *name)
{
	Ivar iv = obj ? class_getInstanceVariable(object_getClass(obj), name) :
	                NULL;

	return iv ? object_getIvar(obj, iv) : 0;
}

/* Capture NSWindow order IMPs before status-scene hooks NSWindow. */
static void
capture_window_originals(void)
{
	static const struct {
		const char *sel;
		IMP *dst;
	} spec[2] = {
		{ "orderWindow:relativeTo:", &orig_order_window },
		{ "orderFrontRegardless", &orig_order_front },
	};
	Class window = objc_getClass("NSWindow");
	Dl_info self_info, imp_info;
	IMP imp;
	const void *raw;
	size_t i;

	if (!window ||
	    !dladdr((const void *)&capture_window_originals, &self_info))
		return;
	for (i = 0; i < 2; i++) {
		if (*spec[i].dst)
			continue;
		imp = class_getMethodImplementation(
			window, sel_registerName(spec[i].sel));
		raw = imp ? ptrauth_strip((const void *)imp,
		                          ptrauth_key_function_pointer) :
		            NULL;
		if (raw && dladdr(raw, &imp_info) &&
		    self_info.dli_fbase == imp_info.dli_fbase)
			continue;
		if (imp)
			*spec[i].dst = imp;
	}
}

static const char *
utf8(id val)
{
	return mak4_kind(val, "NSString") && mak4_length(val) ? mb_utf8(val) :
	                                                        NULL;
}

static const char *
banner_ident(id win, int full)
{
	const char *ax = utf8(mb_getter(win, "accessibilityIdentifier"));
	const char *idv = utf8(mb_getter(win, "identifier"));
	const char *s;
	id item;

	if (ax && strcasestr(ax, "system-banner"))
		return ax;
	if (idv && strcasestr(idv, "system-banner"))
		return idv;
	if ((s = ax ? ax : idv) || !full)
		return s;
	item = ivar_obj(ivar_obj(win, "controller"), "statusItem");
	s = utf8(ivar_obj(item, "_sceneIdentifier"));
	return s ? s : utf8(mb_getter(item, "autosaveName"));
}

static int
is_agent_banner(id win)
{
	const char *s = win ? banner_ident(win, 0) : NULL;

	return win && ((s && strcasestr(s, "system-banner")) ||
	               MSG(long, win, "level") >= 101);
}

static int
decode_slot_dict(id dict, struct mak4_banner_slot *out)
{
	id fstr, edge, spacing;
	CGRect frame;

	if (!mak4_kind(dict, "NSDictionary") ||
	    !(fstr = mak4_get(dict, "frame")) ||
	    !mak4_kind(fstr, "NSString") || !mak4_length(fstr))
		return 0;
	frame = NSRectFromString(fstr);
	if (frame.size.width <= 0 || frame.size.height <= 0)
		return 0;
	edge = mak4_get(dict, "edge");
	spacing = mak4_get(dict, "spacing");
	*out = (struct mak4_banner_slot){
		frame.origin.x,
		frame.origin.y,
		frame.size.width,
		frame.size.height,
		mak4_kind(edge, "NSNumber") ? mak4_double(edge) : NAN,
		mak4_kind(spacing, "NSNumber") ? mak4_double(spacing) : 0,
		1,
	};
	return 1;
}

static int
find_in_list(id list, const char *want[3], struct mak4_banner_slot *out)
{
	static const CFStringRef keys[3] = {
		CFSTR("applet"),
		CFSTR("scene"),
		CFSTR("autosave"),
	};
	unsigned long i, n;
	size_t k;
	const char *v;
	id d;

	for (i = 0, n = mak4_count(list); i < n; i++) {
		d = mak4_at(list, i);
		for (k = 0; k < 3; k++)
			if (want[k] && *want[k] &&
			    (v = utf8(mak4_get_key(d, keys[k]))) &&
			    !strcasecmp(v, want[k]))
				return decode_slot_dict(d, out);
	}
	return 0;
}

static int
find_slot(const char *ap, const char *sc, const char *au,
          struct mak4_banner_slot *out)
{
	const char *want[3] = { ap, sc, au };
	id vals;
	unsigned long i, n;

	if (find_in_list(local_slots, want, out))
		return 1;
	if (!remote_slots)
		return 0;
	vals = MSG(id, remote_slots, "allValues");
	for (i = 0, n = mak4_count(vals); i < n; i++)
		if (find_in_list(mak4_at(vals, i), want, out))
			return 1;
	return 0;
}

static int
resolve_banner_slot(id win, struct mak4_banner_slot *out)
{
	static const struct {
		const char *k1, *k2, *ap0, *sc0, *au0, *ap1, *sc1, *au1;
	} cmap[] = {
		{ "volume", "sound", "sound", "com.apple.menuextra.sound",
		  "Sound", NULL, NULL, NULL },
		{ "display", NULL, "display", "com.apple.menuextra.display",
		  "Display", NULL, NULL, NULL },
		{ "keyboard-brightness", "backlight", "keyboardbrightness",
		  "com.apple.menuextra.keyboard-brightness",
		  "KeyboardBrightness", NULL,
		  "com.apple.menuextra.keyboardbrightness", NULL },
		{ "battery", NULL, "battery", "com.apple.menuextra.battery",
		  "Battery", NULL, NULL, NULL },
		{ "listening-mode", "smart-routing", "sound",
		  "com.apple.menuextra.sound", "Sound", "bluetooth",
		  "com.apple.menuextra.bluetooth", "Bluetooth" },
		{ "focus", NULL, "focus", "com.apple.menuextra.focusmode",
		  "FocusModes", NULL, "com.apple.menuextra.focus", NULL },
		{ "accessory", "bluetooth", "bluetooth",
		  "com.apple.menuextra.bluetooth", "Bluetooth", "battery",
		  "com.apple.menuextra.battery", "Battery" },
	};
	const char *ident;
	size_t i;

	if (local_lookup_fn && local_lookup_fn(win, out) && out->valid &&
	    out->w > 0 && out->h > 0)
		return 1;
	ident = banner_ident(win, 1);
	if (ident && find_slot(ident, ident, ident, out))
		return 1;
	for (i = 0; ident && i < sizeof(cmap) / sizeof(*cmap); i++)
		if (strcasestr(ident, cmap[i].k1) ||
		    (cmap[i].k2 && strcasestr(ident, cmap[i].k2))) {
			if (find_slot(cmap[i].ap0, cmap[i].sc0, cmap[i].au0,
			              out))
				return 1;
			if ((cmap[i].ap1 || cmap[i].sc1 || cmap[i].au1) &&
			    find_slot(cmap[i].ap1, cmap[i].sc1, cmap[i].au1,
			              out))
				return 1;
			break;
		}
	return find_slot("controlcenter", "com.apple.menuextra.controlcenter",
	                 "BentoBox", out);
}

static struct PopupMargin
banner_margin(const struct bcls *c, CGSize size)
{
	/* MenuBarAgent hosts 26B131 SystemBannerUI scenes in a 367x151
	 * DisplayItemAppKitWindow around a 306x66 visible pill band
	 * (left/right 30.5, top 9.5, bottom 75.5). */
	if (c && c->agent && fabs(size.width - 367.0) < 1.0 &&
	    fabs(size.height - 151.0) < 1.0)
		return (struct PopupMargin){ 9.5, 30.5, 75.5, 30.5 };
	return (struct PopupMargin){ 0 };
}

static int
compute_banner_frame(id win, const struct bcls *c, CGSize size,
                     CGRect *out_frame)
{
	struct mak4_banner_slot slot = { 0 };
	struct PopupMargin margin = banner_margin(c, size);
	id list, scr = 0, s;
	CGRect screen, sr;
	CGPoint pt;
	CGFloat edge;
	unsigned long i, n;

	if (!win || size.width <= 0 || size.height <= 0 ||
	    !resolve_banner_slot(win, &slot))
		return 0;
	sr = CGRectMake(slot.x, slot.y, slot.w, slot.h);
	list = mb_screens();
	for (i = 0, n = mak4_count(list); i < n && !scr; i++)
		if (CGRectIntersectsRect(mb_frame((s = mak4_at(list, i))), sr))
			scr = s;
	if (!scr && !(scr = MSG(id, win, "screen")) &&
	    !(scr = MSG(id, CLS("NSScreen"), "mainScreen")) && n)
		scr = mak4_at(list, 0);
	if (!scr)
		return 0;
	screen = mb_frame(scr);
	edge = !isnan(slot.edge) ?
	               slot.edge :
	               (CGRectGetMidY(sr) >= CGRectGetMidY(screen) ?
	                        CGRectGetMinY(sr) :
	                        CGRectGetMaxY(sr));
	pt = popup_place(sr, edge, screen, size, margin, slot.spacing);
	*out_frame =
		CGRectMake(pt.x, pt.y - size.height, size.width, size.height);
	return 1;
}

static void
ensure_banner_visibility(id win)
{
	long level = MSG(long, win, "level");
	unsigned long behavior = MSG(unsigned long, win, "collectionBehavior");
	id rec = 0;

	if (level >= 101 && (behavior & 0x53UL))
		return;
	if (!saved_windows)
		saved_windows = (id)CFRetain(mb_weakmap());
	if (!(rec = MSG1(id, saved_windows, "objectForKey:", id, win))) {
		rec = mb_dict();
		MSG2(void, saved_windows, "setObject:forKey:", id, rec, id,
		     win);
	}
	if (level < 101) {
		if (!mak4_get(rec, "level"))
			mak4_put(rec, "level", mak4_integer(level));
		MSG1(void, win, "setLevel:", long, 101L);
	}
	if ((behavior & 0x53UL) == 0) {
		if (!mak4_get(rec, "behavior"))
			mak4_put(rec, "behavior",
			         MSG1(id, CLS("NSNumber"),
			              "numberWithUnsignedLong:", unsigned long,
			              behavior));
		MSG1(void, win, "setCollectionBehavior:", unsigned long,
		     behavior | 0x2UL);
	}
}

static void
restore_banner_windows(void)
{
	id keys, win, rec, val;
	unsigned long i, n;

	if (!saved_windows)
		return;
	keys = MSG(id, MSG(id, saved_windows, "keyEnumerator"), "allObjects");
	for (i = 0, n = mak4_count(keys); i < n; i++) {
		win = mak4_at(keys, i);
		if (!(rec = MSG1(id, saved_windows, "objectForKey:", id, win)))
			continue;
		if ((val = mak4_get(rec, "level")))
			MSG1(void, win, "setLevel:", long,
			     MSG(long, val, "longValue"));
		if ((val = mak4_get(rec, "behavior")))
			MSG1(void, win,
			     "setCollectionBehavior:", unsigned long,
			     MSG(unsigned long, val, "unsignedLongValue"));
	}
	mak4_assign(&saved_windows, 0);
}

static struct bcls bcls[C_COUNT] = {
	{ "ControlCenterApp.SystemBannerWindow", 0, Nil, { { 0 } } },
	{ "SystemBannerUI.SystemBannerWindow", 0, Nil, { { 0 } } },
	{ "MenuBarCore.DisplayItemAppKitWindow", 1, Nil, { { 0 } } },
};

static const struct bcls *
find_bcls(id self)
{
	Class exact = object_getClass(self);
	size_t i;

	for (i = 0; i < C_COUNT; i++)
		if (bcls[i].type &&
		    (bcls[i].type == exact ||
		     MSG1(BOOL, self, "isKindOfClass:", Class, bcls[i].type)))
			return &bcls[i];
	return NULL;
}

static void
place_before_order(id win, const struct bcls *c)
{
	CGRect cur = MSG(CGRect, win, "frame"), placed;
	SEL sel = sel_registerName("setFrame:display:");
	IMP fn;

	if (compute_banner_frame(win, c, cur.size, &placed) &&
	    (fabs(cur.origin.x - placed.origin.x) > 0.5 ||
	     fabs(cur.origin.y - placed.origin.y) > 0.5)) {
		fn = mb_addhook_next(&c->h[H_FRAME], sel);
		++banner_placements;
		++placing_frame;
		((void (*)(id, SEL, CGRect, BOOL))fn)(win, sel, placed, NO);
		--placing_frame;
	}
	ensure_banner_visibility(win);
}

static void
anchor_frame(const struct bcls *c, id win, CGRect *frame)
{
	CGRect placed;

	if (banner_active && !placing_frame &&
	    (!c->agent || is_agent_banner(win)) &&
	    compute_banner_frame(win, c, frame->size, &placed)) {
		frame->origin = placed.origin;
		++banner_placements;
		ensure_banner_visibility(win);
	}
}

static void
hook_frame(id self, SEL sel, CGRect frame, BOOL display)
{
	const struct bcls *c = find_bcls(self);
	IMP next = c ? mb_addhook_next(&c->h[H_FRAME], sel) : NULL;

	if (c)
		anchor_frame(c, self, &frame);
	if (!next)
		return;
	++placing_frame;
	((void (*)(id, SEL, CGRect, BOOL))next)(self, sel, frame, display);
	--placing_frame;
}

static void
hook_anim(id self, SEL sel, CGRect frame, BOOL display, BOOL animate)
{
	const struct bcls *c = find_bcls(self);
	IMP next = c ? mb_addhook_next(&c->h[H_ANIM], sel) : NULL;

	if (c)
		anchor_frame(c, self, &frame);
	if (!next)
		return;
	++placing_frame;
	((void (*)(id, SEL, CGRect, BOOL, BOOL))next)(self, sel, frame,
	                                              display, animate);
	--placing_frame;
}

static void
hook_order(id self, SEL sel, long place, long other)
{
	const struct bcls *c = find_bcls(self);
	IMP next = c ? mb_addhook_next(&c->h[H_ORDER], sel) : NULL;

	if (!next)
		return;
	if (banner_active && (!c->agent || is_agent_banner(self))) {
		if (c->agent && place == 0 && retire_guard)
			return;
		if (place != 0)
			place_before_order(self, c);
		if (c->agent && orig_order_window)
			next = orig_order_window;
	}
	((void (*)(id, SEL, long, long))next)(self, sel, place, other);
}

static void
hook_front(id self, SEL sel)
{
	const struct bcls *c = find_bcls(self);
	IMP next = c ? mb_addhook_next(&c->h[H_FRONT], sel) : NULL;

	if (!next)
		return;
	if (banner_active && is_agent_banner(self)) {
		place_before_order(self, c);
		if (orig_order_front)
			next = orig_order_front;
	}
	((void (*)(id, SEL))next)(self, sel);
}

static void
hook_term(id self, SEL sel)
{
	const struct bcls *c = find_bcls(self);
	IMP next;

	if (banner_active && retire_guard && is_agent_banner(self))
		return;
	if (c && (next = mb_addhook_next(&c->h[H_TERM], sel)))
		((void (*)(id, SEL))next)(self, sel);
}

static const struct {
	const char *sel, *enc;
	IMP imp;
	int agent_only;
} hspec[H_COUNT] = {
	{ "setFrame:display:", "v52@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16B48",
	  (IMP)hook_frame, 0 },
	{ "setFrame:display:animate:",
	  "v56@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16B48B52", (IMP)hook_anim,
	  0 },
	{ "orderWindow:relativeTo:", "v32@0:8q16q24", (IMP)hook_order, 0 },
	{ "orderFrontRegardless", "v16@0:8", (IMP)hook_front, 1 },
	{ "_termWindowIfOwner", "v16@0:8", (IMP)hook_term, 1 },
};

static void
emit_slot(const char *applet, const char *scene, const char *autosave,
          const struct mak4_banner_slot *slot, void *ctx)
{
	id dict;

	if (!slot || !slot->valid || slot->w <= 0 || slot->h <= 0)
		return;
	dict = mb_dict();
	if (applet && *applet)
		mak4_put(dict, "applet", STR(applet));
	if (scene && *scene)
		mak4_put(dict, "scene", STR(scene));
	if (autosave && *autosave)
		mak4_put(dict, "autosave", STR(autosave));
	mak4_put(dict, "frame",
	         NSStringFromRect(
			 CGRectMake(slot->x, slot->y, slot->w, slot->h)));
	if (!isnan(slot->edge))
		mak4_put(dict, "edge", mak4_number(slot->edge));
	mak4_put(dict, "spacing", mak4_number(slot->spacing));
	mb_add((id)ctx, dict);
}

static void
post_dnc(const char *channel, id obj)
{
	MSG4(void, mb_dnc(),
	     "postNotificationName:object:userInfo:deliverImmediately:", id,
	     mak4_remote_channel(channel), id, obj, id, 0, BOOL, YES);
}

static void
broadcast_slots(id slots, int force)
{
	id body = mb_dict(), msg;

	mak4_put(body, "pid", mak4_integer(getpid()));
	mak4_put(body, "slots", slots ? slots : mb_arr());
	if (!(msg = mak4_remote_encode(body)))
		return;
	if (!force && ((published_json && mb_eq(published_json, msg)) ||
	               (!published_json && !mak4_count(slots))))
		return;
	mak4_assign(&published_json, msg);
	post_dnc(slot_channel, msg);
}

static void
store_remote_slots(id key, id slots)
{
	if (mak4_count(slots) > 0) {
		if (!remote_slots)
			mak4_assign(&remote_slots, mb_dict());
		mb_set(remote_slots, key, slots);
	} else if (remote_slots) {
		mb_del(remote_slots, key);
		if (!mak4_count(remote_slots))
			mak4_assign(&remote_slots, 0);
	}
}

static void
apply_remote_slots(id note)
{
	id obj, decoded, slots, pidv, key;

	if (!banner_active)
		return;
	obj = MSG(id, note, "object");
	if (!utf8(obj))
		return;
	decoded = mak4_remote_decode(obj);
	if (mak4_kind(decoded, "NSArray")) {
		store_remote_slots(mak4_integer(0), decoded);
		return;
	}
	if (!mak4_kind(decoded, "NSDictionary"))
		return;
	slots = mak4_get(decoded, "slots");
	if (!mak4_kind(slots, "NSArray"))
		return;
	pidv = mak4_get(decoded, "pid");
	if (mak4_kind(pidv, "NSNumber") &&
	    MSG(int, pidv, "intValue") == getpid())
		return;
	key = mak4_kind(pidv, "NSNumber") ? pidv : mak4_integer(0);
	store_remote_slots(key, slots);
}

void
mak4_status_banner_install(mak4_banner_local_fn local_lookup,
                           mak4_banner_walk_fn walk_slots)
{
	Class window = objc_getClass("NSWindow"), type;
	size_t i, k;
	int any = 0;
	id q;

	local_lookup_fn = local_lookup;
	walk_slots_fn = walk_slots;
	banner_placements = 0;
	capture_window_originals();
	for (i = 0; i < C_COUNT; i++) {
		type = objc_getClass(bcls[i].name);
		if (!type || !window ||
		    !MSG1(BOOL, (id)type, "isSubclassOfClass:", Class, window))
			continue;
		bcls[i].type = type;
		for (k = 0; k < H_COUNT; k++)
			if (!hspec[k].agent_only || bcls[i].agent)
				any |= mb_addhook_install(
					&bcls[i].h[k], type, hspec[k].sel,
					hspec[k].enc, hspec[k].imp);
	}
	banner_active = 1;
	banner_state = any ? "on" : "unavailable";
	q = MSG(id, CLS("NSOperationQueue"), "mainQueue");
	if (!observer_slots)
		mak4_assign(&observer_slots,
		            mb_addobs(mb_dnc(),
		                      mak4_remote_channel(slot_channel), 0, q,
		                      ^(id note) {
					apply_remote_slots(note);
				      }));
	if (!observer_req)
		mak4_assign(&observer_req,
		            mb_addobs(mb_dnc(),
		                      mak4_remote_channel(req_channel), 0, q,
		                      ^(id note) {
					(void)note;
					if (banner_active && published_json &&
					    mak4_count(local_slots))
						post_dnc(slot_channel,
						         published_json);
				      }));
	if (bcls[C_AGENT].h[H_ORDER].hooked)
		post_dnc(req_channel, 0);
}

void
mak4_status_banner_uninstall(int final)
{
	id *obs[2] = { &observer_slots, &observer_req };
	size_t i, k;

	banner_active = retire_guard = placing_frame = 0;
	banner_state = "off";
	local_lookup_fn = NULL;
	walk_slots_fn = NULL;
	restore_banner_windows();
	for (i = 0; i < 2; i++)
		if (*obs[i]) {
			MSG1(void, mb_dnc(), "removeObserver:", id, *obs[i]);
			mak4_assign(obs[i], 0);
		}
	mak4_assign(&local_slots, 0);
	mak4_assign(&remote_slots, 0);
	mak4_assign(&published_json, 0);
	for (i = 0; i < C_COUNT; i++)
		for (k = 0; k < H_COUNT; k++)
			if (!hspec[k].agent_only || bcls[i].agent)
				mb_addhook_remove(&bcls[i].h[k], hspec[k].sel,
				                  hspec[k].imp, final);
}

void
mak4_status_banner_retire_guard(int active)
{
	retire_guard = active != 0;
}

void
mak4_status_banner_publish_slots(void)
{
	id next;

	if (!banner_active || !walk_slots_fn)
		return;
	next = mb_arr();
	walk_slots_fn(emit_slot, next);
	mak4_assign(&local_slots, next);
	broadcast_slots(next, 0);
}

void
mak4_status_banner_clear_slots(void)
{
	id was = published_json;

	mak4_assign(&local_slots, 0);
	if (was) {
		broadcast_slots(mb_arr(), 1);
		mak4_assign(&published_json, 0);
	}
}

const char *
mak4_status_banner_state(void)
{
	return banner_state;
}
unsigned long
mak4_status_banner_placements(void)
{
	return banner_placements;
}

int
mak4_status_banner_ready(void)
{
	size_t i, k;

	if (banner_active || retire_guard || placing_frame || observer_slots ||
	    observer_req || local_slots || remote_slots || published_json ||
	    saved_windows)
		return 0;
	for (i = 0; i < C_COUNT; i++)
		for (k = 0; k < H_COUNT; k++)
			if (bcls[i].h[k].hooked)
				return 0;
	return 1;
}
