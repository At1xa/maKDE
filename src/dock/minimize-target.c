#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../inject/calls.h"
#include "../objc.h"
#include "lifecycle.h"
#include "minimize-target.h"

typedef struct {
	uint32_t high;
	uint32_t low;
} Psn;

typedef struct {
	float left;
	float top;
	float right;
	float bottom;
} FloatRect;

struct transformer {
	float build;
	int64_t direction;
	unsigned char tiny;
};

enum {
	OP_MINIMIZE = 1,
	OP_RESTORE = 2,
	MAX_INFLIGHT = 64,
};

struct inflight {
	uint32_t wid;
	Psn psn;
	int op;
	pthread_t thread;
	CFAbsoluteTime stamp;
};

enum {
	H_BEGIN,
	H_FRAME,
	H_END,
	H_GLOBAL_FRAME,
	H_LIST_ADD,
	H_LIST_REMOVE,
	H_WA_FRAME,
	H_WA_RESTORE,
	H_WA_GENIE,
	H_WA_SUCK,
	H_COUNT,
};

static struct hook_slot {
	const char *cls;
	const char *sel;
	const char *enc;
	IMP replacement;
	IMP original;
	Method method;
} hooks[H_COUNT];

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct inflight inflights[MAX_INFLIGHT];
static CFStringRef target_host;
static id dock_bar;
static Class tile_base_class, rectangle_class;
static Ivar rectangle_ivar;
static ptrdiff_t global_bounds_offset, bounds_offset;
static ptrdiff_t now_offset, from_offset, to_offset;
static ptrdiff_t image_offset, transformer_offset;
static char target_key, direction_key, active_key;
static id live, live_snapshot;
static int active;
static unsigned pending;
static int (*windowbounds)(uint32_t, uint32_t, CGRect *);
static int (*window_owner)(uint32_t, Psn *);
static uint32_t (*connection)(void), lastwindow;
static unsigned long queries, routed, mta_routed, tile_routed;
static unsigned long missing_targets, native_cleared, frames;
static CGRect lasticon;
static FloatRect lastframe;

static void
snapshot_live(void)
{
	id s = MSG(id, MSG(id, live, "allObjects"), "retain");

	MSG(void, live_snapshot, "release");
	live_snapshot = s;
}

static int
validrect(CGRect r)
{
	return isfinite(r.origin.x) && isfinite(r.origin.y) &&
	       isfinite(CGRectGetMaxX(r)) && isfinite(CGRectGetMaxY(r)) &&
	       r.size.width > 0 && r.size.height > 0;
}

static void
clear_tile_target(id tile)
{
	objc_setAssociatedObject(tile, &target_key, nil,
	                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	objc_setAssociatedObject(tile, &direction_key, nil,
	                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

static void
inflight_record(uint32_t wid, Psn psn, int op)
{
	CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
	size_t i, slot = MAX_INFLIGHT, oldest = 0;

	if (!wid)
		return;
	pthread_mutex_lock(&lock);
	for (i = 0; i < MAX_INFLIGHT; i++) {
		if (inflights[i].wid && now - inflights[i].stamp > 5.0)
			memset(&inflights[i], 0, sizeof(inflights[i]));
		if (inflights[i].wid == wid) {
			slot = i;
			break;
		}
		if (!inflights[i].wid && slot == MAX_INFLIGHT)
			slot = i;
		if (inflights[i].stamp < inflights[oldest].stamp)
			oldest = i;
	}
	if (slot == MAX_INFLIGHT)
		slot = oldest;
	inflights[slot].wid = wid;
	inflights[slot].psn = psn;
	inflights[slot].op = op;
	inflights[slot].thread = pthread_self();
	inflights[slot].stamp = now;
	pthread_mutex_unlock(&lock);
}

static int
inflight_take(uint32_t wid, int op, Psn *out)
{
	CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
	pthread_t self = pthread_self();
	size_t i;
	int found = 0;

	if (!wid)
		return 0;
	pthread_mutex_lock(&lock);
	for (i = 0; i < MAX_INFLIGHT; i++) {
		if (!inflights[i].wid)
			continue;
		if (now - inflights[i].stamp > 5.0) {
			memset(&inflights[i], 0, sizeof(inflights[i]));
			continue;
		}
		if (inflights[i].wid == wid && inflights[i].op == op &&
		    pthread_equal(inflights[i].thread, self)) {
			if (out)
				*out = inflights[i].psn;
			memset(&inflights[i], 0, sizeof(inflights[i]));
			found = 1;
			break;
		}
	}
	pthread_mutex_unlock(&lock);
	return found;
}

static void
inflight_clear(uint32_t wid)
{
	size_t i;

	if (!wid)
		return;
	pthread_mutex_lock(&lock);
	for (i = 0; i < MAX_INFLIGHT; i++)
		if (inflights[i].wid == wid)
			memset(&inflights[i], 0, sizeof(inflights[i]));
	pthread_mutex_unlock(&lock);
}

static double
overlap_area(CGRect bounds, CGRect screen)
{
	CGRect overlap;

	if (!validrect(bounds))
		return 0.0;
	overlap = CGRectIntersection(bounds, screen);
	return CGRectIsNull(overlap) ?
	               0.0 :
	               overlap.size.width * overlap.size.height;
}

/*
 * Direction codes from Dock -[WAWindow genieTo:direction:genie:] /
 * DOCKWindowTile: 1 = top edge, 2 = bottom edge, 3 = right edge, 4 = left.
 * Horizontal panels require the 128pt edge guard so corner items do not fold
 * horizontally instead of up/down.
 */
static int64_t
target_direction(CGRect icon, CGRect screen)
{
	double cx = CGRectGetMidX(icon), cy = CGRectGetMidY(icon);
	double top_d = cy - CGRectGetMinY(screen);
	double bot_d = CGRectGetMaxY(screen) - cy;
	double left_d = cx - CGRectGetMinX(screen);
	double right_d = CGRectGetMaxX(screen) - cx;
	double v_min = top_d < bot_d ? top_d : bot_d;
	double h_min = left_d < right_d ? left_d : right_d;

	if (v_min > 128.0 && h_min < v_min)
		return left_d <= right_d ? 4 : 3;
	return cy < CGRectGetMidY(screen) ? 1 : 2;
}

static int
query_target(Psn psn, CGRect bounds, struct Mak4MinimizeTarget *out)
{
	struct Mak4MinimizeQuery req_data = { { psn.high, psn.low }, bounds };
	const struct Mak4MinimizeTarget *cands;
	CFStringRef host;
	CFMessagePortRef port;
	CFDataRef req, reply = NULL;
	CFIndex len;
	size_t i, count;
	double best = -1.0, area;
	int found = 0;

	pthread_mutex_lock(&lock);
	host = target_host ? CFRetain(target_host) : NULL;
	pthread_mutex_unlock(&lock);
	if (!host)
		return 0;
	port = CFMessagePortCreateRemote(NULL, host);
	CFRelease(host);
	if (!port)
		return 0;
	req = CFDataCreate(NULL, (const UInt8 *)&req_data, sizeof(req_data));
	if (req) {
		if (CFMessagePortSendRequest(port, 8, req, 0.02, 0.05,
		                             kCFRunLoopDefaultMode,
		                             &reply) != kCFMessagePortSuccess)
			reply = NULL;
		CFRelease(req);
	}
	CFRelease(port);
	pthread_mutex_lock(&lock);
	queries++;
	pthread_mutex_unlock(&lock);
	if (!reply)
		return 0;
	len = CFDataGetLength(reply);
	if (len > 0 && len % (CFIndex)sizeof(*cands) == 0 &&
	    (size_t)len <= 1024 * sizeof(*cands)) {
		cands = (const struct Mak4MinimizeTarget *)CFDataGetBytePtr(
			reply);
		count = (size_t)len / sizeof(*cands);
		for (i = 0; i < count; i++) {
			if (!validrect(cands[i].icon) ||
			    !validrect(cands[i].screen) ||
			    memcmp(cands[i].psn, &psn, sizeof(psn)))
				continue;
			area = overlap_area(bounds, cands[i].screen);
			if (area > best) {
				best = area;
				*out = cands[i];
				found = 1;
			}
		}
	}
	CFRelease(reply);
	return found;
}

static void
clear_tile_array(id list)
{
	unsigned long i, count = mak4_count(list);
	CGRect zero = CGRectZero;

	for (i = 0; i < count; i++) {
		id tile = mak4_at(list, i);

		if (!MSG1(unsigned char, tile, "isKindOfClass:", Class,
		          tile_base_class))
			continue;
		memcpy((char *)tile + global_bounds_offset, &zero,
		       sizeof(zero));
		pthread_mutex_lock(&lock);
		native_cleared++;
		pthread_mutex_unlock(&lock);
	}
}

static int
resolve_wa_target(id win, uint32_t wid, Psn psn, CGRect *dst,
                  unsigned char *dir)
{
	struct Mak4MinimizeTarget target;
	CGRect bounds = MSG(CGRect, win, "frame");

	if (!validrect(bounds) && windowbounds(connection(), wid, &bounds))
		bounds = CGRectZero;
	if (query_target(psn, bounds, &target)) {
		*dst = target.icon;
		if (dir)
			*dir = (unsigned char)target_direction(target.icon,
			                                       target.screen);
		pthread_mutex_lock(&lock);
		lasticon = target.icon;
		lastwindow = wid;
		routed++;
		mta_routed++;
		pthread_mutex_unlock(&lock);
		return 1;
	}
	pthread_mutex_lock(&lock);
	missing_targets++;
	lastwindow = wid;
	pthread_mutex_unlock(&lock);
	if (!validrect(*dst))
		*dst = CGRectZero;
	return 0;
}

static int
take_or_owner_psn(uint32_t wid, int primary_op, int alt_op, Psn *psn)
{
	if (inflight_take(wid, primary_op, psn))
		return 1;
	if (inflight_take(wid, alt_op, psn))
		return 1;
	return window_owner && !window_owner(wid, psn);
}

static void
ignore_global_frame(id self, SEL selector, FloatRect rect)
{
	dispatch_group_enter(mak4_calls());
	(void)self;
	(void)selector;
	(void)rect;
	dispatch_group_leave(mak4_calls());
}

static id
list_add(id self, SEL selector, uint32_t wid, Psn psn)
{
	id res;

	dispatch_group_enter(mak4_calls());
	res = ((id (*)(id, SEL, uint32_t, Psn))hooks[H_LIST_ADD].original)(
		self, selector, wid, psn);
	inflight_record(wid, psn, OP_MINIMIZE);
	dispatch_group_leave(mak4_calls());
	return res;
}

static void
list_remove(id self, SEL selector, uint32_t wid, Psn psn)
{
	dispatch_group_enter(mak4_calls());
	((void (*)(id, SEL, uint32_t, Psn))hooks[H_LIST_REMOVE].original)(
		self, selector, wid, psn);
	inflight_record(wid, psn, OP_RESTORE);
	dispatch_group_leave(mak4_calls());
}

static void
wa_set_system_frame(id self, SEL selector, CGRect rect)
{
	uint32_t wid;
	CGRect bounds;
	Psn psn;

	dispatch_group_enter(mak4_calls());
	wid = MSG(uint32_t, self, "wid");
	bounds = MSG(CGRect, self, "frame");
	if (!CGRectEqualToRect(rect, bounds) &&
	    inflight_take(wid, OP_MINIMIZE, &psn))
		resolve_wa_target(self, wid, psn, &rect, NULL);
	((void (*)(id, SEL, CGRect))hooks[H_WA_FRAME].original)(self, selector,
	                                                        rect);
	dispatch_group_leave(mak4_calls());
}

static void
wa_set_system_frame_from(id self, SEL selector, CGRect to, CGRect from)
{
	uint32_t wid;
	Psn psn;

	dispatch_group_enter(mak4_calls());
	wid = MSG(uint32_t, self, "wid");
	if (inflight_take(wid, OP_RESTORE, &psn))
		resolve_wa_target(self, wid, psn, &from, NULL);
	((void (*)(id, SEL, CGRect, CGRect))hooks[H_WA_RESTORE].original)(
		self, selector, to, from);
	dispatch_group_leave(mak4_calls());
}

static void
wa_genie_to(id self, SEL selector, CGRect rect, unsigned char dir,
            unsigned char genie)
{
	uint32_t wid;
	Psn psn;
	int primary = genie ? OP_MINIMIZE : OP_RESTORE;
	int alt = genie ? OP_RESTORE : OP_MINIMIZE;

	dispatch_group_enter(mak4_calls());
	wid = MSG(uint32_t, self, "wid");
	if (take_or_owner_psn(wid, primary, alt, &psn))
		resolve_wa_target(self, wid, psn, &rect, &dir);
	else if (!validrect(rect))
		rect = CGRectZero;
	((void (*)(id, SEL, CGRect, unsigned char,
	           unsigned char))hooks[H_WA_GENIE]
	         .original)(self, selector, rect, dir, !!genie);
	dispatch_group_leave(mak4_calls());
}

static void
wa_suck_to(id self, SEL selector, CGRect rect, unsigned char suck)
{
	uint32_t wid;
	Psn psn;
	int primary = suck ? OP_MINIMIZE : OP_RESTORE;
	int alt = suck ? OP_RESTORE : OP_MINIMIZE;

	dispatch_group_enter(mak4_calls());
	wid = MSG(uint32_t, self, "wid");
	if (take_or_owner_psn(wid, primary, alt, &psn))
		resolve_wa_target(self, wid, psn, &rect, NULL);
	else if (!validrect(rect))
		rect = CGRectZero;
	((void (*)(id, SEL, CGRect, unsigned char))hooks[H_WA_SUCK].original)(
		self, selector, rect, !!suck);
	dispatch_group_leave(mak4_calls());
}

static int
route(id tile)
{
	struct Mak4MinimizeTarget target;
	FloatRect frame;
	id property, direction;
	CGRect bounds, icon;
	uint32_t window = MSG(uint32_t, tile, "wid");
	Psn psn = MSG(Psn, tile, "owner");

	inflight_clear(window);
	if (windowbounds(connection(), window, &bounds))
		memcpy(&bounds, (char *)tile + bounds_offset, sizeof(bounds));
	if (!query_target(psn, bounds, &target) ||
	    !(property = MSG(id, (id)rectangle_class, "new"))) {
		pthread_mutex_lock(&lock);
		missing_targets++;
		lastwindow = window;
		pthread_mutex_unlock(&lock);
		clear_tile_target(tile);
		return 0;
	}
	icon = target.icon;
	frame = (FloatRect){ CGRectGetMinX(icon), CGRectGetMinY(icon),
	                     CGRectGetMaxX(icon), CGRectGetMaxY(icon) };
	memcpy((char *)property + now_offset, &frame, sizeof(frame));
	memcpy((char *)property + from_offset, &frame, sizeof(frame));
	memcpy((char *)property + to_offset, &frame, sizeof(frame));
	objc_setAssociatedObject(tile, &target_key, property,
	                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	direction = MSG1(id, CLS("NSNumber"), "numberWithLongLong:", long long,
	                 target_direction(icon, target.screen));
	objc_setAssociatedObject(tile, &direction_key, direction,
	                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	MSG(void, property, "release");
	pthread_mutex_lock(&lock);
	lasticon = icon;
	lastwindow = window;
	routed++;
	tile_routed++;
	pthread_mutex_unlock(&lock);
	return 1;
}

static void
update_frame(id self, SEL selector)
{
	id target, native;
	int64_t saved_direction, direction;
	void *dir_addr;

	dispatch_group_enter(mak4_calls());
	if ((target = objc_getAssociatedObject(self, &target_key))) {
		MSG(void, target, "retain");
		native = MSG(id, object_getIvar(self, rectangle_ivar),
		             "retain");
		direction = MSG(long long,
		                objc_getAssociatedObject(self, &direction_key),
		                "longLongValue");
		dir_addr = (char *)self + transformer_offset +
		           offsetof(struct transformer, direction);
		memcpy(&saved_direction, dir_addr, sizeof(saved_direction));
		memcpy(dir_addr, &direction, sizeof(direction));
		object_setIvar(self, rectangle_ivar, target);
		((void (*)(id, SEL))hooks[H_FRAME].original)(self, selector);
		object_setIvar(self, rectangle_ivar, native);
		memcpy(dir_addr, &saved_direction, sizeof(saved_direction));
		MSG(void, native, "release");
		MSG(void, target, "release");
		pthread_mutex_lock(&lock);
		memcpy(&lastframe, (char *)self + image_offset,
		       sizeof(lastframe));
		frames++;
		pthread_mutex_unlock(&lock);
	} else {
		((void (*)(id, SEL))hooks[H_FRAME].original)(self, selector);
	}
	dispatch_group_leave(mak4_calls());
}

static void
end(id self, SEL selector)
{
	dispatch_group_enter(mak4_calls());
	pthread_mutex_lock(&lock);
	if (objc_getAssociatedObject(self, &active_key)) {
		objc_setAssociatedObject(self, &active_key, nil,
		                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		__atomic_sub_fetch(&pending, 1, __ATOMIC_RELEASE);
		MSG1(void, live, "removeObject:", id, self);
		snapshot_live();
	}
	clear_tile_target(self);
	pthread_mutex_unlock(&lock);
	((void (*)(id, SEL))hooks[H_END].original)(self, selector);
	dispatch_group_leave(mak4_calls());
}

static void
begin(id self, SEL selector, double duration, unsigned char minimizing,
      unsigned char animate)
{
	dispatch_group_enter(mak4_calls());
	animate = (unsigned char)(route(self) && animate);
	pthread_mutex_lock(&lock);
	if (!objc_getAssociatedObject(self, &active_key)) {
		objc_setAssociatedObject(self, &active_key,
		                         MSG(id, CLS("NSNull"), "null"),
		                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		MSG1(void, live, "addObject:", id, self);
		snapshot_live();
		__atomic_add_fetch(&pending, 1, __ATOMIC_RELEASE);
	}
	pthread_mutex_unlock(&lock);
	((void (*)(id, SEL, double, unsigned char,
	           unsigned char))hooks[H_BEGIN]
	         .original)(self, selector, duration, !!minimizing, !!animate);
	dispatch_group_leave(mak4_calls());
}

static struct hook_slot hooks[H_COUNT] = {
	{
		"DOCKWindowTile",
		"beginMinMax:minimizing:animate:",
		"v32@0:8d16B24B28",
		(IMP)begin,
		NULL,
		NULL,
	},
	{
		"DOCKWindowTile",
		"updateTransition",
		"v16@0:8",
		(IMP)update_frame,
		NULL,
		NULL,
	},
	{
		"DOCKWindowTile",
		"endMinMax",
		"v16@0:8",
		(IMP)end,
		NULL,
		NULL,
	},
	{
		"Tile",
		"setGlobalFrame:",
		"v32@0:8{FloatRect=ffff}16",
		(IMP)ignore_global_frame,
		NULL,
		NULL,
	},
	{
		"_TtC8DockCore19MinimizedWindowList",
		"addWithWid:for:",
		"@28@0:8I16{CPSProcessSerNum=II}20",
		(IMP)list_add,
		NULL,
		NULL,
	},
	{
		"_TtC8DockCore19MinimizedWindowList",
		"removeWithWid:for:",
		"v28@0:8I16{CPSProcessSerNum=II}20",
		(IMP)list_remove,
		NULL,
		NULL,
	},
	{
		"WAWindow",
		"setSystemFrame:",
		"v48@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16",
		(IMP)wa_set_system_frame,
		NULL,
		NULL,
	},
	{
		"WAWindow",
		"setSystemFrame:from:",
		"v80@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16"
		"{CGRect={CGPoint=dd}{CGSize=dd}}48",
		(IMP)wa_set_system_frame_from,
		NULL,
		NULL,
	},
	{
		"WAWindow",
		"genieTo:direction:genie:",
		"v56@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16C48B52",
		(IMP)wa_genie_to,
		NULL,
		NULL,
	},
	{
		"WAWindow",
		"suckTo:suck:",
		"v52@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16B48",
		(IMP)wa_suck_to,
		NULL,
		NULL,
	},
};

const char *
mak4_minimize_status(void)
{
	static char text[320];
	int tile_hook, mta_hook;

	pthread_mutex_lock(&lock);
	tile_hook =
		hooks[H_BEGIN].method &&
		method_getImplementation(hooks[H_BEGIN].method) == (IMP)begin;
	mta_hook = hooks[H_WA_GENIE].method &&
	           method_getImplementation(hooks[H_WA_GENIE].method) ==
	                   (IMP)wa_genie_to;
	snprintf(text, sizeof(text),
	         "minimize mode=on-demand queries=%lu routed=%lu mta=%lu "
	         "tile=%lu "
	         "missing=%lu cleared=%lu last=%u icon=%g,%g %gx%g hook=%d "
	         "mta_hook=%d frames=%lu rendered=%g,%g,%g,%g pending=%u",
	         queries, routed, mta_routed, tile_routed, missing_targets,
	         native_cleared, lastwindow, lasticon.origin.x,
	         lasticon.origin.y, lasticon.size.width, lasticon.size.height,
	         tile_hook, mta_hook, frames, lastframe.left, lastframe.top,
	         lastframe.right, lastframe.bottom, mak4_minimize_pending());
	pthread_mutex_unlock(&lock);
	return text;
}

static int
resolve_contracts(id bar, Method *methods, const char **error)
{
	Class wtile = objc_getClass("DOCKWindowTile");
	Class wa = objc_getClass("WAWindow");
	Class bar_cls = bar ? object_getClass(bar) : Nil;
	Ivar bounds, global_bounds, now, from, to, image, transformer;
	const char *frect =
		"{FloatRect=\"left\"f\"top\"f\"right\"f\"bottom\"f}";
	const char *crect = "{CGRect=";
	size_t i;

	tile_base_class = objc_getClass("Tile");
	rectangle_class = objc_getClass("DockFloatRectAnimatedProperty");
	rectangle_ivar = class_getInstanceVariable(tile_base_class, "_rect");
	global_bounds =
		class_getInstanceVariable(tile_base_class, "_globalBounds");
	bounds = class_getInstanceVariable(wtile, "_windowRect");
	now = class_getInstanceVariable(rectangle_class, "_now");
	from = class_getInstanceVariable(rectangle_class, "_from");
	to = class_getInstanceVariable(rectangle_class, "_to");
	image = class_getInstanceVariable(wtile, "_imageRect");
	transformer = class_getInstanceVariable(wtile, "_transformer");
	connection = dlsym(RTLD_DEFAULT, "CGSMainConnectionID");
	windowbounds = dlsym(RTLD_DEFAULT, "CGSGetScreenRectForWindow");
	window_owner = dlsym(RTLD_DEFAULT, "CPSGetWindowOwner");
	if (!tile_base_class || !wtile || !wa || !rectangle_class || !bounds ||
	    !global_bounds || !rectangle_ivar || !now || !from || !to ||
	    !image || !transformer || !connection || !windowbounds ||
	    !dock_method(wtile, "updateTransing", "v16@0:8") ||
	    !dock_method(wtile, "wid", "I16@0:8") ||
	    !dock_method(wtile, "owner", "{CPSProcessSerNum=II}16@0:8") ||
	    !dock_method(wa, "wid", "I16@0:8") ||
	    !dock_method(wa, "frame",
	                 "{CGRect={CGPoint=dd}{CGSize=dd}}16@0:8") ||
	    strncmp(ivar_getTypeEncoding(global_bounds), crect, 8) ||
	    strncmp(ivar_getTypeEncoding(bounds), crect, 8) ||
	    strcmp(ivar_getTypeEncoding(rectangle_ivar),
	           "@\"DockFloatRectAnimatedProperty\"") ||
	    strcmp(ivar_getTypeEncoding(now), frect) ||
	    strcmp(ivar_getTypeEncoding(from), frect) ||
	    strcmp(ivar_getTypeEncoding(to), frect) ||
	    strcmp(ivar_getTypeEncoding(image), frect) ||
	    strcmp(ivar_getTypeEncoding(transformer),
	           "{Transformer="
	           "\"tileBuild\"f\"direction\"q\"tinyWindow\"B}"))
		return (*error = "Dock minimize target contract unavailable"),
		       -1;
	if (bar && (!dock_method(bar_cls, "tiles", "@16@0:8") ||
	            !dock_method(bar_cls, "miniWindowTiles", "@16@0:8") ||
	            !dock_method(bar_cls, "setNeedUpdate:", "v20@0:8B16")))
		return (*error = "Dock bar tile contract unavailable"), -1;
	for (i = 0; i < H_COUNT; i++) {
		Class c = objc_getClass(hooks[i].cls);

		if (!(methods[i] = dock_method(c, hooks[i].sel, hooks[i].enc)))
			return (*error = "Dock minimize method contract "
			                 "unavailable"),
			       -1;
	}
	global_bounds_offset = ivar_getOffset(global_bounds);
	bounds_offset = ivar_getOffset(bounds);
	now_offset = ivar_getOffset(now);
	from_offset = ivar_getOffset(from);
	to_offset = ivar_getOffset(to);
	image_offset = ivar_getOffset(image);
	transformer_offset = ivar_getOffset(transformer);
	return 0;
}

int
mak4_minimize_start_for(id bar, CFStringRef host_name, const char **error)
{
	Method methods[H_COUNT];
	size_t i;

	if (active)
		return 0;
	if (!host_name)
		return (*error = "Missing minimize target host name"), -1;
	if (resolve_contracts(bar, methods, error))
		return -1;
	if (!(live = MSG(id, CLS("NSMutableSet"), "new")))
		return (*error = "Cannot create panel transition registry"),
		       -1;
	pthread_mutex_lock(&lock);
	target_host = CFStringCreateCopy(NULL, host_name);
	dock_bar = bar ? MSG(id, bar, "retain") : nil;
	memset(inflights, 0, sizeof(inflights));
	queries = routed = mta_routed = tile_routed = 0;
	missing_targets = native_cleared = frames = 0;
	lastwindow = 0;
	lasticon = CGRectZero;
	lastframe = (FloatRect){ 0 };
	for (i = 0; i < H_COUNT; i++) {
		hooks[i].method = methods[i];
		hooks[i].original = method_getImplementation(methods[i]);
		method_setImplementation(methods[i], hooks[i].replacement);
	}
	active = 1;
	pthread_mutex_unlock(&lock);
	if (dock_bar) {
		clear_tile_array(MSG(id, dock_bar, "tiles"));
		clear_tile_array(MSG(id, dock_bar, "miniWindowTiles"));
	}
	return 0;
}

int
mak4_minimize_start(id bar, const char **error)
{
	return mak4_minimize_start_for(bar, CFSTR("org.mak4.panel.host"),
	                               error);
}

int
mak4_minimize_active(void)
{
	return __atomic_load_n(&active, __ATOMIC_ACQUIRE);
}

unsigned
mak4_minimize_pending(void)
{
	return __atomic_load_n(&pending, __ATOMIC_ACQUIRE);
}

unsigned
mak4_minimize_service(void)
{
	id snapshot;
	unsigned long i, count;

	dispatch_group_enter(mak4_calls());
	pthread_mutex_lock(&lock);
	snapshot = MSG(id, live_snapshot, "retain");
	pthread_mutex_unlock(&lock);
	count = MSG(unsigned long, snapshot, "count");
	for (i = 0; i < count; i++) {
		id tile =
			MSG1(id, snapshot, "objectAtIndex:", unsigned long, i);

		MSG(void, tile, "updateTransing");
		MSG(void, tile, "updateTransition");
	}
	MSG(void, snapshot, "release");
	dispatch_group_leave(mak4_calls());
	return (unsigned)count;
}

int
mak4_minimize_stop(void)
{
	id tiles, bar_to_update;
	unsigned long i, count;
	size_t h;

	if (!active)
		return 0;
	pthread_mutex_lock(&lock);
	for (h = 0; h < H_COUNT; h++) {
		if (hooks[h].method) {
			method_setImplementation(hooks[h].method,
			                         hooks[h].original);
			hooks[h].method = NULL;
		}
	}
	tiles = MSG(id, live, "allObjects");
	count = MSG(unsigned long, tiles, "count");
	for (i = 0; i < count; i++) {
		id tile = MSG1(id, tiles, "objectAtIndex:", unsigned long, i);

		objc_setAssociatedObject(tile, &active_key, nil,
		                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		clear_tile_target(tile);
	}
	MSG(void, live, "release");
	live = nil;
	MSG(void, live_snapshot, "release");
	live_snapshot = nil;
	__atomic_store_n(&pending, 0, __ATOMIC_RELEASE);
	memset(inflights, 0, sizeof(inflights));
	if (target_host) {
		CFRelease(target_host);
		target_host = NULL;
	}
	bar_to_update = dock_bar;
	dock_bar = nil;
	active = 0;
	pthread_mutex_unlock(&lock);
	if (bar_to_update) {
		MSG1(void, bar_to_update, "setNeedUpdate:", unsigned char, 1);
		MSG(void, bar_to_update, "release");
	}
	return 0;
}
