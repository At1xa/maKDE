/* System banner visibility and tray-anchored placement across MenuBarAgent
 * and ControlCenter. Pure C99 so the status image remains unloadable. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdlib.h>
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
	HOOK_CC = 0,
	HOOK_SBUI = 1,
	HOOK_AGENT = 2,
	HOOK_CLASSES = 3
};

struct banner_class {
	const char *name;
	int is_agent;
	struct mb_addhook frame, anim, order, front, term;
	IMP frame_imp, anim_imp, order_imp, front_imp, term_imp;
};

static const char *const slot_channel = "org.mak4.panel.banner-slots";
static const char *const req_channel = "org.mak4.panel.banner-slots-request";
static const char *const frame_enc =
	"v52@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16B48";
static const char *const anim_enc =
	"v56@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16B48B52";
static const char *const order_enc = "v32@0:8q16q24";
static const char *const void_enc = "v16@0:8";

static int banner_active, retire_guard, placing_frame;
static unsigned long banner_placements;
static const char *banner_state = "off";
static mak4_banner_local_fn local_lookup_fn;
static mak4_banner_walk_fn walk_slots_fn;
static IMP orig_order_window, orig_order_front;
static id local_slots, remote_slots, published_json;
static id observer_slots, observer_req, saved_windows;

/* Reads an object-valued instance variable by exact name, or nil. */
static id
ivar_obj(id obj, const char *name)
{
	Ivar iv;

	iv = obj ? class_getInstanceVariable(object_getClass(obj), name) :
	           NULL;
	return iv ? object_getIvar(obj, iv) : 0;
}

/* Nonzero when an IMP address lives in our loaded image rather than AppKit. */
static int
own_image_imp(IMP imp)
{
	Dl_info self_info, imp_info;
	const void *raw;

	if (!imp)
		return 0;
	raw = ptrauth_strip((const void *)imp, ptrauth_key_function_pointer);
	if (!dladdr((const void *)&own_image_imp, &self_info) ||
	    !dladdr(raw, &imp_info))
		return 0;
	return self_info.dli_fbase == imp_info.dli_fbase;
}

/* Captures AppKit NSWindow order IMPs before status-scene hooks NSWindow. */
static void
capture_window_originals(void)
{
	Class window;
	IMP imp;

	window = objc_getClass("NSWindow");
	if (!window)
		return;
	if (!orig_order_window) {
		imp = class_getMethodImplementation(
			window, sel_registerName("orderWindow:relativeTo:"));
		if (imp && !own_image_imp(imp))
			orig_order_window = imp;
	}
	if (!orig_order_front) {
		imp = class_getMethodImplementation(
			window, sel_registerName("orderFrontRegardless"));
		if (imp && !own_image_imp(imp))
			orig_order_front = imp;
	}
}

/* Case-insensitive substring check helper for banner/item identifiers. */
static int
has_ci(const char *hay, const char *needle)
{
	size_t n;

	if (!hay || !needle)
		return 0;
	n = strlen(needle);
	if (!n)
		return 1;
	for (; *hay; ++hay)
		if (!strncasecmp(hay, needle, n))
			return 1;
	return 0;
}

/* Reads a non-empty UTF-8 identifier or accessibilityIdentifier from win. */
static const char *
window_ident_utf8(id win)
{
	id val;

	val = mb_getter(win, "identifier");
	if (mak4_kind(val, "NSString") && mak4_length(val))
		return mb_utf8(val);
	val = mb_getter(win, "accessibilityIdentifier");
	if (mak4_kind(val, "NSString") && mak4_length(val))
		return mb_utf8(val);
	return NULL;
}

/* Returns any banner/item identifier visible via window or controller ivars.
 */
static const char *
banner_ident_utf8(id win)
{
	const char *ident;
	id controller, item, val;

	ident = window_ident_utf8(win);
	if (ident)
		return ident;
	controller = ivar_obj(win, "controller");
	item = ivar_obj(controller, "statusItem");
	val = ivar_obj(item, "_sceneIdentifier");
	if (mak4_kind(val, "NSString") && mak4_length(val))
		return mb_utf8(val);
	val = mb_getter(item, "autosaveName");
	if (mak4_kind(val, "NSString") && mak4_length(val))
		return mb_utf8(val);
	return NULL;
}

/* Nonzero when a DisplayItemAppKitWindow represents a system banner. */
static int
is_agent_banner(id win)
{
	if (!win)
		return 0;
	if (has_ci(window_ident_utf8(win), "system-banner"))
		return 1;
	return MSG(long, win, "level") >= 101;
}

/* Maps a banner identifier onto up to two preferred tray applet/scene keys. */
static void
banner_candidates(const char *ident, const char *applets[2],
                  const char *scenes[2])
{
	applets[0] = applets[1] = NULL;
	scenes[0] = scenes[1] = NULL;
	if (!ident)
		return;
	if (has_ci(ident, "volume") || has_ci(ident, "sound")) {
		applets[0] = "sound";
		scenes[0] = "com.apple.menuextra.sound";
	} else if (has_ci(ident, "display")) {
		applets[0] = "display";
		scenes[0] = "com.apple.menuextra.display";
	} else if (has_ci(ident, "keyboard")) {
		applets[0] = "keyboard";
		scenes[0] = "com.apple.menuextra.keyboard";
		scenes[1] = "com.apple.menuextra.keyboardbrightness";
	} else if (has_ci(ident, "battery")) {
		applets[0] = "battery";
		scenes[0] = "com.apple.menuextra.battery";
	} else if (has_ci(ident, "listening-mode") ||
	           has_ci(ident, "smart-routing")) {
		applets[0] = "sound";
		scenes[0] = "com.apple.menuextra.sound";
		applets[1] = "bluetooth";
		scenes[1] = "com.apple.menuextra.bluetooth";
	} else if (has_ci(ident, "focus")) {
		applets[0] = "focus";
		scenes[0] = "com.apple.menuextra.focus";
	} else if (has_ci(ident, "accessory") || has_ci(ident, "bluetooth")) {
		applets[0] = "bluetooth";
		scenes[0] = "com.apple.menuextra.bluetooth";
		applets[1] = "battery";
		scenes[1] = "com.apple.menuextra.battery";
	}
}

/* Extracts a mak4_banner_slot from a serialized slot dictionary. */
static int
decode_slot_dict(id dict, struct mak4_banner_slot *out)
{
	id fstr, edge, spacing;
	CGRect frame;

	if (!mak4_kind(dict, "NSDictionary"))
		return 0;
	fstr = mak4_get(dict, "frame");
	if (!mak4_kind(fstr, "NSString") || !mak4_length(fstr))
		return 0;
	frame = NSRectFromString(fstr);
	if (frame.size.width <= 0 || frame.size.height <= 0)
		return 0;
	edge = mak4_get(dict, "edge");
	spacing = mak4_get(dict, "spacing");
	out->x = frame.origin.x;
	out->y = frame.origin.y;
	out->w = frame.size.width;
	out->h = frame.size.height;
	out->edge = mak4_kind(edge, "NSNumber") ? mak4_double(edge) : NAN;
	out->spacing =
		mak4_kind(spacing, "NSNumber") ? mak4_double(spacing) : 0;
	out->valid = 1;
	return 1;
}

/* Nonzero when a string field matches target case-insensitively. */
static int
field_eq(id dict, CFStringRef key, const char *target)
{
	id val;

	if (!target || !*target)
		return 0;
	val = mak4_get_key(dict, key);
	if (!mak4_kind(val, "NSString") || !mak4_length(val))
		return 0;
	return !strcasecmp(mb_utf8(val), target);
}

/* Searches list for an entry matching either applet or scene (or
 * controlcenter). */
static int
find_in_slots(id list, const char *applet, const char *scene, int cc_fallback,
              struct mak4_banner_slot *out)
{
	unsigned long i, n;
	id dict;

	for (i = 0, n = mak4_count(list); i < n; i++) {
		dict = mak4_at(list, i);
		if (cc_fallback) {
			if (field_eq(dict, CFSTR("applet"), "controlcenter") ||
			    field_eq(dict, CFSTR("scene"),
			             "com.apple.menuextra.controlcenter") ||
			    field_eq(dict, CFSTR("autosave"), "BentoBox"))
				return decode_slot_dict(dict, out);
		} else if (field_eq(dict, CFSTR("applet"), applet) ||
		           field_eq(dict, CFSTR("scene"), scene)) {
			return decode_slot_dict(dict, out);
		}
	}
	return 0;
}

/* Searches local_slots then remote_slots with the same predicate. */
static int
find_across_slots(const char *applet, const char *scene, int cc_fallback,
                  struct mak4_banner_slot *out)
{
	if (find_in_slots(local_slots, applet, scene, cc_fallback, out))
		return 1;
	return find_in_slots(remote_slots, applet, scene, cc_fallback, out);
}

/* Searches list for a direct exact match against ident. */
static int
find_exact_ident(id list, const char *ident, struct mak4_banner_slot *out)
{
	unsigned long i, n;
	id dict;

	if (!ident || !*ident)
		return 0;
	for (i = 0, n = mak4_count(list); i < n; i++) {
		dict = mak4_at(list, i);
		if (field_eq(dict, CFSTR("scene"), ident) ||
		    field_eq(dict, CFSTR("applet"), ident) ||
		    field_eq(dict, CFSTR("autosave"), ident))
			return decode_slot_dict(dict, out);
	}
	return 0;
}

/* Resolves the tray button slot for win, falling back to controlcenter. */
static int
resolve_banner_slot(id win, struct mak4_banner_slot *out)
{
	const char *ident;
	const char *applets[2], *scenes[2];
	size_t i;

	if (local_lookup_fn && local_lookup_fn(win, out) && out->valid &&
	    out->w > 0 && out->h > 0)
		return 1;
	ident = banner_ident_utf8(win);
	if (find_exact_ident(local_slots, ident, out) ||
	    find_exact_ident(remote_slots, ident, out))
		return 1;
	banner_candidates(ident, applets, scenes);
	for (i = 0; i < 2; i++)
		if ((applets[i] || scenes[i]) &&
		    find_across_slots(applets[i], scenes[i], 0, out))
			return 1;
	return find_across_slots(NULL, NULL, 1, out);
}

/* Chooses the NSScreen intersecting the tray slot, or win's screen. */
static id
screen_for_slot(id win, CGRect slot)
{
	id list, screen;
	unsigned long i, n;

	list = mb_screens();
	for (i = 0, n = mak4_count(list); i < n; i++) {
		screen = mak4_at(list, i);
		if (CGRectIntersectsRect(mb_frame(screen), slot))
			return screen;
	}
	screen = win ? MSG(id, win, "screen") : 0;
	if (screen)
		return screen;
	screen = MSG(id, CLS("NSScreen"), "mainScreen");
	return screen ? screen : (n ? mak4_at(list, 0) : 0);
}

/* Converts a plain slot descriptor into a CoreGraphics rectangle. */
static CGRect
slot_rect(const struct mak4_banner_slot *s)
{
	return CGRectMake(s->x, s->y, s->w, s->h);
}

/* Computes the tray-anchored Cocoa frame for a banner window of size. */
static int
compute_banner_frame(id win, CGSize size, CGRect *out_frame)
{
	struct mak4_banner_slot slot = { 0 };
	struct PopupMargin margin = { 0 };
	id scr;
	CGRect screen, srect;
	CGPoint pt;
	CGFloat edge;
	int top;

	if (!win || size.width <= 0 || size.height <= 0 ||
	    !resolve_banner_slot(win, &slot))
		return 0;
	srect = slot_rect(&slot);
	if (!(scr = screen_for_slot(win, srect)))
		return 0;
	screen = mb_frame(scr);
	top = CGRectGetMidY(srect) >= CGRectGetMidY(screen);
	edge = !isnan(slot.edge) ?
	               slot.edge :
	               (top ? CGRectGetMinY(srect) : CGRectGetMaxY(srect));
	pt = popup_place(srect, edge, screen, size, margin, slot.spacing);
	*out_frame =
		CGRectMake(pt.x, pt.y - size.height, size.width, size.height);
	return 1;
}

/* Returns or creates the saved-property record for a modified banner window.
 */
static id
saved_record(id win)
{
	id rec;

	if (!saved_windows)
		saved_windows = (id)CFRetain(mb_weakmap());
	rec = MSG1(id, saved_windows, "objectForKey:", id, win);
	if (!rec) {
		rec = mb_dict();
		MSG2(void, saved_windows, "setObject:forKey:", id, rec, id,
		     win);
	}
	return rec;
}

/* Ensures win sits at banner level >= 101 and joins active Space if unset. */
static void
ensure_banner_visibility(id win)
{
	long level;
	unsigned long behavior;
	id rec;

	level = MSG(long, win, "level");
	if (level < 101) {
		rec = saved_record(win);
		if (!mak4_flag(mak4_get(rec, "hasLevel"))) {
			mak4_put(rec, "hasLevel", mak4_boolean(1));
			mak4_put(rec, "level", mak4_integer(level));
		}
		MSG1(void, win, "setLevel:", long, 101L);
	}
	behavior = MSG(unsigned long, win, "collectionBehavior");
	if ((behavior & 0x53UL) == 0) {
		rec = saved_record(win);
		if (!mak4_flag(mak4_get(rec, "hasBehavior"))) {
			mak4_put(rec, "hasBehavior", mak4_boolean(1));
			mak4_put(rec, "behavior",
			         MSG1(id, CLS("NSNumber"),
			              "numberWithUnsignedLong:", unsigned long,
			              behavior));
		}
		MSG1(void, win, "setCollectionBehavior:", unsigned long,
		     behavior | 0x2UL);
	}
}

/* Restores level and collectionBehavior on any modified banner windows. */
static void
restore_banner_windows(void)
{
	id keys, win, rec;
	unsigned long i, n;

	if (!saved_windows)
		return;
	keys = MSG(id, MSG(id, saved_windows, "keyEnumerator"), "allObjects");
	for (i = 0, n = mak4_count(keys); i < n; i++) {
		win = mak4_at(keys, i);
		rec = MSG1(id, saved_windows, "objectForKey:", id, win);
		if (!rec)
			continue;
		if (mak4_flag(mak4_get(rec, "hasLevel")))
			MSG1(void, win, "setLevel:", long,
			     MSG(long, mak4_get(rec, "level"), "longValue"));
		if (mak4_flag(mak4_get(rec, "hasBehavior")))
			MSG1(void, win,
			     "setCollectionBehavior:", unsigned long,
			     MSG(unsigned long, mak4_get(rec, "behavior"),
			         "unsignedLongValue"));
	}
	mak4_assign(&saved_windows, 0);
}

/* Repositions win before ordering in if its origin is not yet anchored. */
static void
place_before_order(id win, const struct mb_addhook *frame_hook)
{
	CGRect cur, placed;
	IMP fn;

	cur = MSG(CGRect, win, "frame");
	if (compute_banner_frame(win, cur.size, &placed) &&
	    (fabs(cur.origin.x - placed.origin.x) > 0.5 ||
	     fabs(cur.origin.y - placed.origin.y) > 0.5)) {
		fn = mb_addhook_next(frame_hook,
		                     sel_registerName("setFrame:display:"));
		++banner_placements;
		++placing_frame;
		((void (*)(id, SEL, CGRect, BOOL))fn)(
			win, sel_registerName("setFrame:display:"), placed,
			NO);
		--placing_frame;
	}
	ensure_banner_visibility(win);
}

/* Shared setFrame:display: handler for banner window classes. */
static void
common_set_frame(const struct banner_class *cls, id self, SEL selector,
                 CGRect frame, BOOL display)
{
	IMP next;
	CGRect placed;

	next = mb_addhook_next(&cls->frame, selector);
	if (banner_active && !placing_frame &&
	    (!cls->is_agent || is_agent_banner(self)) &&
	    compute_banner_frame(self, frame.size, &placed)) {
		frame.origin = placed.origin;
		++banner_placements;
		ensure_banner_visibility(self);
	}
	++placing_frame;
	((void (*)(id, SEL, CGRect, BOOL))next)(self, selector, frame,
	                                        display);
	--placing_frame;
}

/* Shared setFrame:display:animate: handler for banner window classes. */
static void
common_set_frame_anim(const struct banner_class *cls, id self, SEL selector,
                      CGRect frame, BOOL display, BOOL animate)
{
	IMP next;
	CGRect placed;

	next = mb_addhook_next(&cls->anim, selector);
	if (banner_active && !placing_frame &&
	    (!cls->is_agent || is_agent_banner(self)) &&
	    compute_banner_frame(self, frame.size, &placed)) {
		frame.origin = placed.origin;
		++banner_placements;
		ensure_banner_visibility(self);
	}
	++placing_frame;
	((void (*)(id, SEL, CGRect, BOOL, BOOL))next)(self, selector, frame,
	                                              display, animate);
	--placing_frame;
}

/* Shared orderWindow:relativeTo: handler for banner window classes. */
static void
common_order_window(const struct banner_class *cls, id self, SEL selector,
                    long place, long other)
{
	IMP next;
	int banner;

	next = mb_addhook_next(&cls->order, selector);
	if (!banner_active) {
		((void (*)(id, SEL, long, long))next)(self, selector, place,
		                                      other);
		return;
	}
	banner = !cls->is_agent || is_agent_banner(self);
	if (!banner) {
		((void (*)(id, SEL, long, long))next)(self, selector, place,
		                                      other);
		return;
	}
	if (cls->is_agent && place == 0 && retire_guard)
		return;
	if (place != 0)
		place_before_order(self, &cls->frame);
	if (cls->is_agent && orig_order_window)
		next = orig_order_window;
	((void (*)(id, SEL, long, long))next)(self, selector, place, other);
}

static struct banner_class classes[HOOK_CLASSES];

static void
cc_set_frame(id self, SEL sel, CGRect frame, BOOL display)
{
	common_set_frame(&classes[HOOK_CC], self, sel, frame, display);
}

static void
cc_set_frame_anim(id self, SEL sel, CGRect frame, BOOL display, BOOL animate)
{
	common_set_frame_anim(&classes[HOOK_CC], self, sel, frame, display,
	                      animate);
}

static void
cc_order_window(id self, SEL sel, long place, long other)
{
	common_order_window(&classes[HOOK_CC], self, sel, place, other);
}

static void
sbui_set_frame(id self, SEL sel, CGRect frame, BOOL display)
{
	common_set_frame(&classes[HOOK_SBUI], self, sel, frame, display);
}

static void
sbui_set_frame_anim(id self, SEL sel, CGRect frame, BOOL display, BOOL animate)
{
	common_set_frame_anim(&classes[HOOK_SBUI], self, sel, frame, display,
	                      animate);
}

static void
sbui_order_window(id self, SEL sel, long place, long other)
{
	common_order_window(&classes[HOOK_SBUI], self, sel, place, other);
}

static void
agent_set_frame(id self, SEL sel, CGRect frame, BOOL display)
{
	common_set_frame(&classes[HOOK_AGENT], self, sel, frame, display);
}

static void
agent_set_frame_anim(id self, SEL sel, CGRect frame, BOOL display,
                     BOOL animate)
{
	common_set_frame_anim(&classes[HOOK_AGENT], self, sel, frame, display,
	                      animate);
}

static void
agent_order_window(id self, SEL sel, long place, long other)
{
	common_order_window(&classes[HOOK_AGENT], self, sel, place, other);
}

/* Allows MenuBarAgent system banners to orderFrontRegardless unblocked. */
static void
agent_order_front_regardless(id self, SEL selector)
{
	IMP next;

	next = mb_addhook_next(&classes[HOOK_AGENT].front, selector);
	if (banner_active && is_agent_banner(self)) {
		place_before_order(self, &classes[HOOK_AGENT].frame);
		if (orig_order_front)
			next = orig_order_front;
	}
	((void (*)(id, SEL))next)(self, selector);
}

/* Protects live agent banners from _termWindowIfOwner during retire. */
static void
agent_term_window(id self, SEL selector)
{
	IMP next;

	if (banner_active && retire_guard && is_agent_banner(self))
		return;
	next = mb_addhook_next(&classes[HOOK_AGENT].term, selector);
	((void (*)(id, SEL))next)(self, selector);
}

static struct banner_class classes[HOOK_CLASSES] = {
	{
		"ControlCenterApp.SystemBannerWindow",
		0,
		{ 0 },
		{ 0 },
		{ 0 },
		{ 0 },
		{ 0 },
		(IMP)cc_set_frame,
		(IMP)cc_set_frame_anim,
		(IMP)cc_order_window,
		NULL,
		NULL,
	},
	{
		"SystemBannerUI.SystemBannerWindow",
		0,
		{ 0 },
		{ 0 },
		{ 0 },
		{ 0 },
		{ 0 },
		(IMP)sbui_set_frame,
		(IMP)sbui_set_frame_anim,
		(IMP)sbui_order_window,
		NULL,
		NULL,
	},
	{
		"MenuBarCore.DisplayItemAppKitWindow",
		1,
		{ 0 },
		{ 0 },
		{ 0 },
		{ 0 },
		{ 0 },
		(IMP)agent_set_frame,
		(IMP)agent_set_frame_anim,
		(IMP)agent_order_window,
		(IMP)agent_order_front_regardless,
		(IMP)agent_term_window,
	},
};

/* Installs all relevant banner hooks onto cls if cls subclasses NSWindow. */
static int
install_class_hooks(struct banner_class *cls)
{
	Class type, window;
	int any = 0;

	type = objc_getClass(cls->name);
	window = objc_getClass("NSWindow");
	if (!type || !window ||
	    !MSG1(BOOL, (id)type, "isSubclassOfClass:", Class, window))
		return 0;
	any |= mb_addhook_install(&cls->frame, type,
	                          "setFrame:display:", frame_enc,
	                          cls->frame_imp);
	any |= mb_addhook_install(&cls->anim, type,
	                          "setFrame:display:animate:", anim_enc,
	                          cls->anim_imp);
	any |= mb_addhook_install(&cls->order, type,
	                          "orderWindow:relativeTo:", order_enc,
	                          cls->order_imp);
	if (cls->is_agent) {
		any |= mb_addhook_install(&cls->front, type,
		                          "orderFrontRegardless", void_enc,
		                          cls->front_imp);
		any |= mb_addhook_install(&cls->term, type,
		                          "_termWindowIfOwner", void_enc,
		                          cls->term_imp);
	}
	return any;
}

/* Removes banner hooks for cls; inherited overrides detach only when final. */
static void
remove_class_hooks(struct banner_class *cls, int final)
{
	mb_addhook_remove(&cls->frame, "setFrame:display:", cls->frame_imp,
	                  final);
	mb_addhook_remove(&cls->anim,
	                  "setFrame:display:animate:", cls->anim_imp, final);
	mb_addhook_remove(&cls->order,
	                  "orderWindow:relativeTo:", cls->order_imp, final);
	if (cls->is_agent) {
		mb_addhook_remove(&cls->front, "orderFrontRegardless",
		                  cls->front_imp, final);
		mb_addhook_remove(&cls->term, "_termWindowIfOwner",
		                  cls->term_imp, final);
	}
}

/* Appends one serialized tray slot dictionary onto ctx (an NSMutableArray). */
static void
emit_slot(const char *applet, const char *scene, const char *autosave,
          const struct mak4_banner_slot *slot, void *ctx)
{
	id dict, arr = (id)ctx;

	if (!slot || !slot->valid || slot->w <= 0 || slot->h <= 0)
		return;
	dict = mb_dict();
	if (applet && *applet)
		mak4_put(dict, "applet", STR(applet));
	if (scene && *scene)
		mak4_put(dict, "scene", STR(scene));
	if (autosave && *autosave)
		mak4_put(dict, "autosave", STR(autosave));
	mak4_put(dict, "frame", NSStringFromRect(slot_rect(slot)));
	if (!isnan(slot->edge))
		mak4_put(dict, "edge", mak4_number(slot->edge));
	mak4_put(dict, "spacing", mak4_number(slot->spacing));
	mb_add(arr, dict);
}

/* Encodes slots as a pid-stamped JSON string and posts it across processes. */
static void
broadcast_slots(id slots, int force)
{
	id body, message;

	body = mb_dict();
	mak4_put(body, "pid", mak4_integer(getpid()));
	mak4_put(body, "slots", slots ? slots : mb_arr());
	message = mak4_remote_encode(body);
	if (!message)
		return;
	if (!force && published_json && mb_eq(published_json, message))
		return;
	if (!force && !published_json && !mak4_count(slots))
		return;
	mak4_assign(&published_json, message);
	MSG4(void, mb_dnc(),
	     "postNotificationName:object:userInfo:deliverImmediately:", id,
	     mak4_remote_channel(slot_channel), id, message, id, 0, BOOL, YES);
}

/* Applies an incoming org.mak4.panel.banner-slots JSON payload. */
static void
apply_remote_slots(id note)
{
	id obj, decoded, slots, pidv;

	if (!banner_active)
		return;
	obj = MSG(id, note, "object");
	if (!mak4_kind(obj, "NSString") || !mak4_length(obj))
		return;
	decoded = mak4_remote_decode(obj);
	if (mak4_kind(decoded, "NSArray")) {
		mak4_assign(&remote_slots, decoded);
		return;
	}
	if (!mak4_kind(decoded, "NSDictionary"))
		return;
	slots = mak4_get(decoded, "slots");
	if (!mak4_kind(slots, "NSArray"))
		return;
	pidv = mak4_get(decoded, "pid");
	if (mak4_kind(pidv, "NSNumber") &&
	    MSG(int, pidv, "intValue") == getpid() && mak4_count(local_slots))
		return;
	mak4_assign(&remote_slots, slots);
}

/* Removes a distributed notification observer and clears its token slot. */
static void
drop_observer(id *slot)
{
	if (!*slot)
		return;
	MSG1(void, mb_dnc(), "removeObserver:", id, *slot);
	mak4_assign(slot, 0);
}

/* Hooks banner classes and subscribes to cross-process tray slot sync. */
void
mak4_status_banner_install(mak4_banner_local_fn local_lookup,
                           mak4_banner_walk_fn walk_slots)
{
	size_t i;
	int any = 0;
	id q;

	local_lookup_fn = local_lookup;
	walk_slots_fn = walk_slots;
	banner_placements = 0;
	capture_window_originals();
	for (i = 0; i < HOOK_CLASSES; i++)
		any |= install_class_hooks(&classes[i]);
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
		mak4_assign(
			&observer_req,
			mb_addobs(
				mb_dnc(), mak4_remote_channel(req_channel), 0,
				q, ^(id note) {
				  (void)note;
				  if (banner_active && published_json &&
				      mak4_count(local_slots))
					  MSG4(void, mb_dnc(),
					       "postNotificationName:object:"
					       "userInfo:deliverImmediately:",
					       id,
					       mak4_remote_channel(
						       slot_channel),
					       id, published_json, id, 0, BOOL,
					       YES);
				}));
	if (classes[HOOK_AGENT].order.hooked)
		MSG4(void, mb_dnc(),
		     "postNotificationName:object:userInfo:"
		     "deliverImmediately:",
		     id, mak4_remote_channel(req_channel), id, 0, id, 0, BOOL,
		     YES);
}

/* Restores modified banners, removes observers, and detaches hooks on final.
 */
void
mak4_status_banner_uninstall(int final)
{
	size_t i;

	banner_active = retire_guard = placing_frame = 0;
	banner_state = "off";
	local_lookup_fn = NULL;
	walk_slots_fn = NULL;
	restore_banner_windows();
	drop_observer(&observer_slots);
	drop_observer(&observer_req);
	mak4_assign(&local_slots, 0);
	mak4_assign(&remote_slots, 0);
	mak4_assign(&published_json, 0);
	for (i = 0; i < HOOK_CLASSES; i++)
		remove_class_hooks(&classes[i], final);
}

/* Enables or disables protection of live banner windows during agent retire.
 */
void
mak4_status_banner_retire_guard(int active)
{
	retire_guard = active != 0;
}

/* Rebuilds the local visible tray slot table and publishes diffs if active. */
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

/* Clears local tray slots and withdraws any prior cross-process publication.
 */
void
mak4_status_banner_clear_slots(void)
{
	id was;

	was = published_json;
	mak4_assign(&local_slots, 0);
	if (was) {
		broadcast_slots(mb_arr(), 1);
		mak4_assign(&published_json, 0);
	}
}

/* Returns "on", "off", or "unavailable". */
const char *
mak4_status_banner_state(void)
{
	return banner_state;
}

/* Returns anchored banner placements recorded since the last install. */
unsigned long
mak4_status_banner_placements(void)
{
	return banner_placements;
}

/* Nonzero when all banner hooks, observers, and retained state are clear. */
int
mak4_status_banner_ready(void)
{
	size_t i;

	if (banner_active || retire_guard || placing_frame || observer_slots ||
	    observer_req || local_slots || remote_slots || published_json ||
	    saved_windows)
		return 0;
	for (i = 0; i < HOOK_CLASSES; i++)
		if (classes[i].frame.hooked || classes[i].anim.hooked ||
		    classes[i].order.hooked || classes[i].front.hooked ||
		    classes[i].term.hooked)
			return 0;
	return 1;
}
