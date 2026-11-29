#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <unistd.h>

#include "../src/objc.h"
#include "../src/dock/lifecycle.h"
#include "../src/dock/minimize-target.h"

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

typedef void (*BeginFn)(id, SEL, double, unsigned char, unsigned char);
typedef id (*AddWidFn)(id, SEL, uint32_t, Psn);
typedef void (*RemoveWidFn)(id, SEL, uint32_t, Psn);
typedef void (*SysFrameFn)(id, SEL, CGRect);
typedef void (*RestoreFrameFn)(id, SEL, CGRect, CGRect);
typedef void (*GenieFn)(id, SEL, CGRect, unsigned char, unsigned char);
typedef void (*SuckFn)(id, SEL, CGRect, unsigned char);

static Ivar icon_ivar, rectangle_ivar, now_ivar, image_ivar, transformer_ivar;
static Ivar global_bounds_ivar, wa_wid_ivar, wa_frame_ivar;
static Ivar bar_tiles_ivar, bar_mini_ivar;
static int64_t observed_direction;
static CGRect window_rect;
static Psn tile_owner = { 1, 2 };
static int query_fails, queries, transitions;
static FloatRect observed;
static unsigned char was_minimizing, was_animated;

static int global_frame_calls, need_update_calls;
static id wa_last_win;
static CGRect wa_frame_rect, wa_restore_to, wa_restore_from;
static CGRect wa_genie_rect, wa_suck_rect;
static unsigned char wa_genie_dir, wa_genie_flag, wa_suck_flag;
static int wa_frame_calls, wa_restore_calls, wa_genie_calls, wa_suck_calls;

static pthread_mutex_t host_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t host_cond = PTHREAD_COND_INITIALIZER;
static struct Mak4MinimizeTarget host_targets[8];
static size_t host_target_count;
static int host_ready, host_queries, host_drop_reply, host_filter_query;
static CFRunLoopRef host_loop;

static void
get_ivar(id obj, Ivar iv, void *out, size_t n)
{
	memcpy(out, (char *)obj + ivar_getOffset(iv), n);
}

static void
set_ivar(id obj, Ivar iv, const void *in, size_t n)
{
	memcpy((char *)obj + ivar_getOffset(iv), in, n);
}

static CFDataRef
host_callback(CFMessagePortRef port, SInt32 message, CFDataRef data,
              void *info)
{
	struct Mak4MinimizeQuery q;
	struct Mak4MinimizeTarget best;
	CFDataRef reply = NULL;
	double best_area = -1.0, area;
	int matched = 0, use_filter = 0;
	size_t i;

	(void)port;
	(void)info;
	CHECK(message == 8);
	pthread_mutex_lock(&host_lock);
	host_queries++;
	if (host_drop_reply) {
		pthread_mutex_unlock(&host_lock);
		return NULL;
	}
	if (host_filter_query && data &&
	    CFDataGetLength(data) == (CFIndex)sizeof(q)) {
		memcpy(&q, CFDataGetBytePtr(data), sizeof(q));
		use_filter = 1;
	}
	if (use_filter) {
		for (i = 0; i < host_target_count; i++) {
			CGRect ov;

			if (memcmp(host_targets[i].psn, q.psn, sizeof(q.psn)))
				continue;
			ov = CGRectIntersection(q.bounds,
			                        host_targets[i].screen);
			area = CGRectIsNull(ov) ?
			               0.0 :
			               ov.size.width * ov.size.height;
			if (area > best_area) {
				best_area = area;
				best = host_targets[i];
				matched = 1;
			}
		}
		reply = CFDataCreate(NULL,
		                     matched ? (const UInt8 *)&best :
		                               (const UInt8 *)"",
		                     matched ? (CFIndex)sizeof(best) : 0);
	} else {
		reply = CFDataCreate(NULL,
		                     host_target_count ?
		                             (const UInt8 *)host_targets :
		                             (const UInt8 *)"",
		                     (CFIndex)(host_target_count *
		                               sizeof(host_targets[0])));
	}
	pthread_mutex_unlock(&host_lock);
	return reply;
}

static void *
host_main(void *arg)
{
	CFStringRef name = arg;
	CFMessagePortRef port = CFMessagePortCreateLocal(
		NULL, name, host_callback, NULL, NULL);
	CFRunLoopSourceRef source;

	CHECK(port);
	source = CFMessagePortCreateRunLoopSource(NULL, port, 0);
	CHECK(source);
	pthread_mutex_lock(&host_lock);
	host_loop = CFRunLoopGetCurrent();
	CFRunLoopAddSource(host_loop, source, kCFRunLoopDefaultMode);
	host_ready = 1;
	pthread_cond_signal(&host_cond);
	pthread_mutex_unlock(&host_lock);
	CFRunLoopRun();
	CFRelease(source);
	CFMessagePortInvalidate(port);
	CFRelease(port);
	return NULL;
}

static void
set_mock_targets(const struct Mak4MinimizeTarget *t, size_t count, int filter,
                 int drop)
{
	pthread_mutex_lock(&host_lock);
	host_target_count = count;
	if (count)
		memcpy(host_targets, t, count * sizeof(*t));
	host_filter_query = filter;
	host_drop_reply = drop;
	pthread_mutex_unlock(&host_lock);
}

static int
rect_eq(CGRect a, CGRect b)
{
	return fabs(a.origin.x - b.origin.x) < 1e-6 &&
	       fabs(a.origin.y - b.origin.y) < 1e-6 &&
	       fabs(a.size.width - b.size.width) < 1e-6 &&
	       fabs(a.size.height - b.size.height) < 1e-6;
}

static void
checkframe(FloatRect e)
{
	CHECK(observed.left == e.left && observed.top == e.top &&
	      observed.right == e.right && observed.bottom == e.bottom);
}

Method
dock_method(Class cls, const char *selector, const char *encoding)
{
	Method method =
		class_getInstanceMethod(cls, sel_registerName(selector));

	return method && !strcmp(method_getTypeEncoding(method), encoding) ?
	               method :
	               NULL;
}

uint32_t
CGSMainConnectionID(void)
{
	return 17;
}

int
CGSGetScreenRectForWindow(uint32_t cid, uint32_t wid, CGRect *rect)
{
	CHECK(cid == 17 && wid == 42);
	queries++;
	if (query_fails)
		return 1;
	*rect = window_rect;
	return 0;
}

static void
tile_set_global(id self, SEL s, FloatRect r)
{
	CGRect cg =
		CGRectMake(r.left, r.top, r.right - r.left, r.bottom - r.top);

	(void)s;
	global_frame_calls++;
	set_ivar(self, global_bounds_ivar, &cg, sizeof(cg));
}

static void
frame_cb(id self, SEL selector)
{
	id rectangle = object_getIvar(self, rectangle_ivar);

	(void)selector;
	get_ivar(rectangle, now_ivar, &observed, sizeof(observed));
	set_ivar(self, image_ivar, &observed, sizeof(observed));
	memcpy(&observed_direction,
	       (char *)self + ivar_getOffset(transformer_ivar) +
	               offsetof(struct transformer, direction),
	       sizeof(observed_direction));
}

static void
finish_cb(id self, SEL selector)
{
	(void)self;
	(void)selector;
}
static uint32_t
tile_wid(id self, SEL s)
{
	(void)self;
	(void)s;
	return 42;
}
static Psn
tile_owner_fn(id s, SEL c)
{
	(void)s;
	(void)c;
	return tile_owner;
}

static void
begin_cb(id self, SEL selector, double duration, unsigned char minimizing,
         unsigned char animate)
{
	CHECK(selector ==
	              sel_registerName("beginMinMax:minimizing:animate:") &&
	      duration == 0.25);
	((void (*)(id, SEL))objc_msgSend)(
		self, sel_registerName("updateTransition"));
	was_minimizing = minimizing;
	was_animated = animate;
	transitions++;
}

static id
list_add_cb(id self, SEL selector, uint32_t wid, Psn psn)
{
	(void)self;
	(void)selector;
	(void)wid;
	(void)psn;
	return wa_last_win;
}

static void
list_remove_cb(id self, SEL selector, uint32_t wid, Psn psn)
{
	(void)self;
	(void)selector;
	(void)wid;
	(void)psn;
}

static uint32_t
wa_wid_fn(id self, SEL s)
{
	uint32_t v;

	(void)s;
	get_ivar(self, wa_wid_ivar, &v, sizeof(v));
	return v;
}

static CGRect
wa_frame_fn(id self, SEL s)
{
	CGRect r;

	(void)s;
	get_ivar(self, wa_frame_ivar, &r, sizeof(r));
	return r;
}

static void
wa_sysframe_cb(id self, SEL s, CGRect r)
{
	(void)s;
	wa_last_win = self;
	wa_frame_rect = r;
	wa_frame_calls++;
}

static void
wa_restore_cb(id self, SEL s, CGRect to, CGRect from)
{
	(void)s;
	wa_last_win = self;
	wa_restore_to = to;
	wa_restore_from = from;
	wa_restore_calls++;
}

static void
wa_genie_cb(id self, SEL s, CGRect r, unsigned char dir, unsigned char genie)
{
	(void)s;
	wa_last_win = self;
	wa_genie_rect = r;
	wa_genie_dir = dir;
	wa_genie_flag = genie;
	wa_genie_calls++;
}

static void
wa_suck_cb(id self, SEL s, CGRect r, unsigned char suck)
{
	(void)s;
	wa_last_win = self;
	wa_suck_rect = r;
	wa_suck_flag = suck;
	wa_suck_calls++;
}

static id
bar_tiles_fn(id self, SEL s)
{
	(void)s;
	return object_getIvar(self, bar_tiles_ivar);
}

static id
bar_mini_fn(id self, SEL s)
{
	(void)s;
	return object_getIvar(self, bar_mini_ivar);
}

static void
bar_need_update_fn(id self, SEL s, unsigned char val)
{
	(void)self;
	(void)s;
	if (val)
		need_update_calls++;
}

static void
register_fixtures(Class *out_tile, Class *out_wtile, Class *out_list,
                  Class *out_wa, Class *out_bar)
{
	const char *enc = "{FloatRect=\"left\"f\"top\"f\"right\"f\"bottom\"f}";
	const char *crect = "{CGRect={CGPoint=dd}{CGSize=dd}}";
	Class rect, tile, wtile, list, wa, bar;
	size_t i;

	rect = objc_allocateClassPair(objc_getClass("NSObject"),
	                              "DockFloatRectAnimatedProperty", 0);
	CHECK(rect);
	for (i = 0; i < 3; i++)
		CHECK(class_addIvar(
			rect, ((const char *[]){ "_now", "_from", "_to" })[i],
			sizeof(FloatRect), 2, enc));
	objc_registerClassPair(rect);

	tile = objc_allocateClassPair(objc_getClass("NSObject"), "Tile", 0);
	CHECK(tile);
	CHECK(class_addIvar(tile, "_rect", sizeof(id), 3,
	                    "@\"DockFloatRectAnimatedProperty\""));
	CHECK(class_addIvar(tile, "_globalBounds", sizeof(CGRect), 3,
	                    "{CGRect=\"origin\"{CGPoint=\"x\"d\"y\"d}"
	                    "\"size\"{CGSize=\"width\"d\"height\"d}}"));
	CHECK(class_addMethod(tile, sel_registerName("setGlobalFrame:"),
	                      (IMP)tile_set_global,
	                      "v32@0:8{FloatRect=ffff}16"));
	objc_registerClassPair(tile);

	wtile = objc_allocateClassPair(tile, "DOCKWindowTile", 0);
	CHECK(wtile);
	CHECK(class_addIvar(wtile, "_windowRect", sizeof(CGRect), 3, crect));
	CHECK(class_addIvar(wtile, "_iconRect", sizeof(FloatRect), 2, enc));
	CHECK(class_addIvar(wtile, "_imageRect", sizeof(FloatRect), 2, enc));
	CHECK(class_addIvar(
		wtile, "_transformer", sizeof(struct transformer), 3,
		"{Transformer=\"tileBuild\"f\"direction\"q\"tinyWindow\"B}"));
	CHECK(class_addMethod(wtile, sel_registerName("updateTransition"),
	                      (IMP)frame_cb, "v16@0:8"));
	CHECK(class_addMethod(wtile, sel_registerName("endMinMax"),
	                      (IMP)finish_cb, "v16@0:8"));
	CHECK(class_addMethod(wtile, sel_registerName("updateTransing"),
	                      (IMP)finish_cb, "v16@0:8"));
	CHECK(class_addMethod(
		wtile, sel_registerName("beginMinMax:minimizing:animate:"),
		(IMP)begin_cb, "v32@0:8d16B24B28"));
	CHECK(class_addMethod(wtile, sel_registerName("wid"), (IMP)tile_wid,
	                      "I16@0:8"));
	CHECK(class_addMethod(wtile, sel_registerName("owner"),
	                      (IMP)tile_owner_fn,
	                      "{CPSProcessSerNum=II}16@0:8"));
	objc_registerClassPair(wtile);

	list = objc_allocateClassPair(objc_getClass("NSObject"),
	                              "_TtC8DockCore19MinimizedWindowList", 0);
	CHECK(list);
	CHECK(class_addMethod(list, sel_registerName("addWithWid:for:"),
	                      (IMP)list_add_cb,
	                      "@28@0:8I16{CPSProcessSerNum=II}20"));
	CHECK(class_addMethod(list, sel_registerName("removeWithWid:for:"),
	                      (IMP)list_remove_cb,
	                      "v28@0:8I16{CPSProcessSerNum=II}20"));
	objc_registerClassPair(list);

	wa = objc_allocateClassPair(objc_getClass("NSObject"), "WAWindow", 0);
	CHECK(wa);
	CHECK(class_addIvar(wa, "_wid", sizeof(uint32_t), 2, "I"));
	CHECK(class_addIvar(wa, "_frame", sizeof(CGRect), 3, crect));
	CHECK(class_addMethod(wa, sel_registerName("wid"), (IMP)wa_wid_fn,
	                      "I16@0:8"));
	CHECK(class_addMethod(wa, sel_registerName("frame"), (IMP)wa_frame_fn,
	                      "{CGRect={CGPoint=dd}{CGSize=dd}}16@0:8"));
	CHECK(class_addMethod(wa, sel_registerName("setSystemFrame:"),
	                      (IMP)wa_sysframe_cb,
	                      "v48@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16"));
	CHECK(class_addMethod(wa, sel_registerName("setSystemFrame:from:"),
	                      (IMP)wa_restore_cb,
	                      "v80@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16"
	                      "{CGRect={CGPoint=dd}{CGSize=dd}}48"));
	CHECK(class_addMethod(
		wa, sel_registerName("genieTo:direction:genie:"),
		(IMP)wa_genie_cb,
		"v56@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16C48B52"));
	CHECK(class_addMethod(wa, sel_registerName("suckTo:suck:"),
	                      (IMP)wa_suck_cb,
	                      "v52@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16B48"));
	objc_registerClassPair(wa);

	bar = objc_allocateClassPair(objc_getClass("NSObject"), "DockBar", 0);
	CHECK(bar);
	CHECK(class_addIvar(bar, "_tiles", sizeof(id), 3, "@"));
	CHECK(class_addIvar(bar, "_miniTiles", sizeof(id), 3, "@"));
	CHECK(class_addMethod(bar, sel_registerName("tiles"),
	                      (IMP)bar_tiles_fn, "@16@0:8"));
	CHECK(class_addMethod(bar, sel_registerName("miniWindowTiles"),
	                      (IMP)bar_mini_fn, "@16@0:8"));
	CHECK(class_addMethod(bar, sel_registerName("setNeedUpdate:"),
	                      (IMP)bar_need_update_fn, "v20@0:8B16"));
	objc_registerClassPair(bar);

	*out_tile = tile;
	*out_wtile = wtile;
	*out_list = list;
	*out_wa = wa;
	*out_bar = bar;
}

static id
make_wa(Class cls, uint32_t w, CGRect f)
{
	id obj = class_createInstance(cls, 0);

	CHECK(obj);
	set_ivar(obj, wa_wid_ivar, &w, sizeof(w));
	set_ivar(obj, wa_frame_ivar, &f, sizeof(f));
	return obj;
}

int
main(void)
{
	struct Mak4MinimizeTarget initial[] = {
		{ { 1, 2 },
		  { { 100, 20 }, { 32, 32 } },
		  { { 0, 0 }, { 1200, 800 } } },
		{ { 1, 2 },
		  { { -1100, 12 }, { 40, 32 } },
		  { { -1200, 0 }, { 1200, 800 } } },
		{ { 3, 4 },
		  { { 50, 20 }, { 32, 32 } },
		  { { -1200, 0 }, { 1200, 800 } } },
	};
	FloatRect left = { -1100, 12, -1060, 44 },
		  right = { 100, 20, 132, 52 };
	FloatRect native = { 1, 2, 3, 4 }, crop = { 4, 4, 124, 124 },
		  unchanged;
	CGRect bounds = CGRectMake(100, 100, 300, 200), gb;
	struct transformer native_tf = { .build = .25, .direction = 4 },
			   restored;
	const char *error = NULL;
	Class tile_cls, wtile_cls, list_cls, wa_cls, bar_cls;
	SEL begin_sel = sel_registerName("beginMinMax:minimizing:animate:");
	Method begin_method, genie_method;
	id app_tile, wtile, native_rect, list, wa1, wa2, bar, arr1, arr2;
	CFStringRef host_name;
	pthread_t host_thread;
	void *pool = objc_autoreleasePoolPush();

	register_fixtures(&tile_cls, &wtile_cls, &list_cls, &wa_cls, &bar_cls);
	icon_ivar = class_getInstanceVariable(wtile_cls, "_iconRect");
	global_bounds_ivar =
		class_getInstanceVariable(tile_cls, "_globalBounds");
	rectangle_ivar = class_getInstanceVariable(tile_cls, "_rect");
	image_ivar = class_getInstanceVariable(wtile_cls, "_imageRect");
	transformer_ivar =
		class_getInstanceVariable(wtile_cls, "_transformer");
	now_ivar = class_getInstanceVariable(
		objc_getClass("DockFloatRectAnimatedProperty"), "_now");
	wa_wid_ivar = class_getInstanceVariable(wa_cls, "_wid");
	wa_frame_ivar = class_getInstanceVariable(wa_cls, "_frame");
	bar_tiles_ivar = class_getInstanceVariable(bar_cls, "_tiles");
	bar_mini_ivar = class_getInstanceVariable(bar_cls, "_miniTiles");

	app_tile = class_createInstance(tile_cls, 0);
	wtile = class_createInstance(wtile_cls, 0);
	list = class_createInstance(list_cls, 0);
	wa1 = make_wa(wa_cls, 101, bounds);
	wa2 = make_wa(wa_cls, 102, CGRectMake(-200, 100, 300, 200));
	bar = class_createInstance(bar_cls, 0);
	native_rect = ((id (*)(id, SEL))objc_msgSend)(
		(id)objc_getClass("DockFloatRectAnimatedProperty"),
		sel_registerName("new"));
	CHECK(app_tile && wtile && list && wa1 && wa2 && bar && native_rect);

	set_ivar(wtile, transformer_ivar, &native_tf, sizeof(native_tf));
	set_ivar(native_rect, now_ivar, &native, sizeof(native));
	object_setIvar(wtile, rectangle_ivar, native_rect);
	set_ivar(wtile, icon_ivar, &crop, sizeof(crop));
	set_ivar(wtile, class_getInstanceVariable(wtile_cls, "_windowRect"),
	         &bounds, sizeof(bounds));
	((void (*)(id, SEL, FloatRect))objc_msgSend)(
		app_tile, sel_registerName("setGlobalFrame:"),
		(FloatRect){ 10, 700, 58, 748 });
	((void (*)(id, SEL, FloatRect))objc_msgSend)(
		wtile, sel_registerName("setGlobalFrame:"),
		(FloatRect){ 64, 700, 112, 748 });
	CHECK(global_frame_calls == 2);
	arr1 = ((id (*)(id, SEL, id))objc_msgSend)(
		(id)objc_getClass("NSArray"),
		sel_registerName("arrayWithObject:"), app_tile);
	arr2 = ((id (*)(id, SEL, id))objc_msgSend)(
		(id)objc_getClass("NSArray"),
		sel_registerName("arrayWithObject:"), wtile);
	object_setIvar(bar, bar_tiles_ivar, arr1);
	object_setIvar(bar, bar_mini_ivar, arr2);

	host_name = CFStringCreateWithFormat(
		NULL, NULL, CFSTR("org.mak4.test.minimize.host.%ld"),
		(long)getpid());
	CHECK(host_name);
	set_mock_targets(initial, TEST_LEN(initial), 0, 0);
	CHECK(!pthread_create(&host_thread, NULL, host_main,
	                      (void *)host_name));
	pthread_mutex_lock(&host_lock);
	while (!host_ready)
		pthread_cond_wait(&host_cond, &host_lock);
	pthread_mutex_unlock(&host_lock);

	begin_method = class_getInstanceMethod(wtile_cls, begin_sel);
	genie_method = class_getInstanceMethod(
		wa_cls, sel_registerName("genieTo:direction:genie:"));
	CHECK(!mak4_minimize_start_for(bar, host_name, &error));
	CHECK(!error && mak4_minimize_active() && host_queries == 0);
	CHECK(method_getImplementation(begin_method) != (IMP)begin_cb);
	CHECK(method_getImplementation(genie_method) != (IMP)wa_genie_cb);

	get_ivar(app_tile, global_bounds_ivar, &gb, sizeof(gb));
	CHECK(CGRectEqualToRect(gb, CGRectZero));
	get_ivar(wtile, global_bounds_ivar, &gb, sizeof(gb));
	CHECK(CGRectEqualToRect(gb, CGRectZero));
	((void (*)(id, SEL, FloatRect))objc_msgSend)(
		app_tile, sel_registerName("setGlobalFrame:"),
		(FloatRect){ 20, 700, 68, 748 });
	CHECK(global_frame_calls == 2);
	get_ivar(app_tile, global_bounds_ivar, &gb, sizeof(gb));
	CHECK(CGRectEqualToRect(gb, CGRectZero));

	/* Path A: minimize-to-application = 1 (scale + completion + Expose) */
	wa_last_win = wa1;
	((AddWidFn)objc_msgSend)(list, sel_registerName("addWithWid:for:"),
	                         101, (Psn){ 1, 2 });
	((SysFrameFn)objc_msgSend)(wa1, sel_registerName("setSystemFrame:"),
	                           CGRectNull);
	CHECK(wa_frame_calls == 1 && host_queries == 1);
	CHECK(rect_eq(wa_frame_rect, initial[0].icon));
	/* Scale completion block resets to [win frame] without rerouting */
	((SysFrameFn)objc_msgSend)(wa1, sel_registerName("setSystemFrame:"),
	                           bounds);
	CHECK(wa_frame_calls == 2 && host_queries == 1 &&
	      rect_eq(wa_frame_rect, bounds));
	/* Expose / Spaces without MinimizedWindowList passes through */
	((SysFrameFn)objc_msgSend)(wa1, sel_registerName("setSystemFrame:"),
	                           CGRectMake(50, 50, 80, 60));
	CHECK(wa_frame_calls == 3 && host_queries == 1 &&
	      rect_eq(wa_frame_rect, CGRectMake(50, 50, 80, 60)));
	((RestoreFrameFn)objc_msgSend)(
		wa1, sel_registerName("setSystemFrame:from:"), bounds,
		CGRectMake(1, 2, 3, 4));
	CHECK(wa_restore_calls == 1 && host_queries == 1 &&
	      rect_eq(wa_restore_from, CGRectMake(1, 2, 3, 4)));
	/* Scale restore after removeWithWid:for: */
	((RemoveWidFn)objc_msgSend)(list,
	                            sel_registerName("removeWithWid:for:"),
	                            101, (Psn){ 1, 2 });
	((RestoreFrameFn)objc_msgSend)(
		wa1, sel_registerName("setSystemFrame:from:"), bounds,
		CGRectNull);
	CHECK(wa_restore_calls == 2 && host_queries == 2 &&
	      rect_eq(wa_restore_from, initial[0].icon));

	/* Path A: multi-monitor WAWindow selection + genie direction guards */
	initial[0].icon = CGRectMake(8, 10, 24, 24);
	set_mock_targets(initial, TEST_LEN(initial), 1, 0);
	wa_last_win = wa2;
	((AddWidFn)objc_msgSend)(list, sel_registerName("addWithWid:for:"),
	                         102, (Psn){ 1, 2 });
	((GenieFn)objc_msgSend)(wa2,
	                        sel_registerName("genieTo:direction:genie:"),
	                        CGRectNull, 4, 1);
	CHECK(wa_genie_calls == 1 && host_queries == 3 &&
	      rect_eq(wa_genie_rect, initial[1].icon) && wa_genie_dir == 1 &&
	      wa_genie_flag == 1);

	wa_last_win = wa1;
	((AddWidFn)objc_msgSend)(list, sel_registerName("addWithWid:for:"),
	                         101, (Psn){ 1, 2 });
	((GenieFn)objc_msgSend)(wa1,
	                        sel_registerName("genieTo:direction:genie:"),
	                        CGRectNull, 4, 1);
	CHECK(wa_genie_calls == 2 && host_queries == 4 &&
	      rect_eq(wa_genie_rect, initial[0].icon) && wa_genie_dir == 1 &&
	      wa_genie_flag == 1);

	initial[0].icon = CGRectMake(500, 770, 24, 24);
	set_mock_targets(initial, 1, 1, 0);
	((RemoveWidFn)objc_msgSend)(list,
	                            sel_registerName("removeWithWid:for:"),
	                            101, (Psn){ 1, 2 });
	((GenieFn)objc_msgSend)(wa1,
	                        sel_registerName("genieTo:direction:genie:"),
	                        CGRectNull, 1, 0);
	CHECK(wa_genie_dir == 2 && wa_genie_flag == 0 &&
	      rect_eq(wa_genie_rect, initial[0].icon));

	initial[0].icon = CGRectMake(10, 400, 24, 24);
	set_mock_targets(initial, 1, 1, 0);
	((AddWidFn)objc_msgSend)(list, sel_registerName("addWithWid:for:"),
	                         101, (Psn){ 1, 2 });
	((GenieFn)objc_msgSend)(wa1,
	                        sel_registerName("genieTo:direction:genie:"),
	                        CGRectNull, 2, 1);
	CHECK(wa_genie_dir == 4);

	initial[0].icon = CGRectMake(1170, 400, 24, 24);
	set_mock_targets(initial, 1, 1, 0);
	((RemoveWidFn)objc_msgSend)(list,
	                            sel_registerName("removeWithWid:for:"),
	                            101, (Psn){ 1, 2 });
	((GenieFn)objc_msgSend)(wa1,
	                        sel_registerName("genieTo:direction:genie:"),
	                        CGRectNull, 2, 0);
	CHECK(wa_genie_dir == 3);

	/* Path A: suck + multi-window minimize */
	initial[0].icon = CGRectMake(100, 20, 32, 32);
	set_mock_targets(initial, 1, 0, 0);
	initial[0] =
		(struct Mak4MinimizeTarget){ { 1, 2 },
		                             { { 100, 20 }, { 32, 32 } },
		                             { { 0, 0 }, { 1200, 800 } } };
	set_mock_targets(initial, TEST_LEN(initial), 1, 0);
	wa_last_win = wa1;
	((AddWidFn)objc_msgSend)(list, sel_registerName("addWithWid:for:"),
	                         101, (Psn){ 1, 2 });
	wa_last_win = wa2;
	((AddWidFn)objc_msgSend)(list, sel_registerName("addWithWid:for:"),
	                         102, (Psn){ 3, 4 });
	((SuckFn)objc_msgSend)(wa1, sel_registerName("suckTo:suck:"),
	                       CGRectNull, 1);
	CHECK(rect_eq(wa_suck_rect, initial[0].icon) && wa_suck_flag == 1);
	((SuckFn)objc_msgSend)(wa2, sel_registerName("suckTo:suck:"),
	                       CGRectNull, 1);
	CHECK(rect_eq(wa_suck_rect, initial[2].icon) && wa_suck_flag == 1);

	/* Missing target + CGRectNull safety */
	((AddWidFn)objc_msgSend)(list, sel_registerName("addWithWid:for:"),
	                         101, (Psn){ 9, 9 });
	((SysFrameFn)objc_msgSend)(wa1, sel_registerName("setSystemFrame:"),
	                           CGRectNull);
	CHECK(!CGRectIsNull(wa_frame_rect) &&
	      CGRectEqualToRect(wa_frame_rect, CGRectZero));
	initial[0].screen.origin.x = NAN;
	set_mock_targets(initial, 1, 0, 0);
	((RemoveWidFn)objc_msgSend)(list,
	                            sel_registerName("removeWithWid:for:"),
	                            101, (Psn){ 1, 2 });
	((GenieFn)objc_msgSend)(wa1,
	                        sel_registerName("genieTo:direction:genie:"),
	                        CGRectNull, 2, 0);
	CHECK(!CGRectIsNull(wa_genie_rect) &&
	      CGRectEqualToRect(wa_genie_rect, CGRectZero));

	/* Path B: DOCKWindowTile on-demand routing + inflight cleanup */
	initial[0].screen.origin.x = 0;
	set_mock_targets(initial, TEST_LEN(initial), 0, 0);
	((AddWidFn)objc_msgSend)(list, sel_registerName("addWithWid:for:"), 42,
	                         (Psn){ 1, 2 });
	window_rect = CGRectMake(-200, 100, 300, 200);
	((BeginFn)objc_msgSend)(wtile, begin_sel, 0.25, 1, 1);
	CHECK(was_minimizing && was_animated && observed_direction == 1);
	checkframe(left);
	get_ivar(wtile, transformer_ivar, &restored, sizeof(restored));
	CHECK(restored.direction == native_tf.direction &&
	      object_getIvar(wtile, rectangle_ivar) == native_rect);
	get_ivar(wtile, icon_ivar, &unchanged, sizeof(unchanged));
	CHECK(!memcmp(&unchanged, &crop, sizeof(crop)) && queries == 1 &&
	      mak4_minimize_pending() == 1 && mak4_minimize_service() == 1);
	((void (*)(id, SEL))objc_msgSend)(wtile,
	                                  sel_registerName("endMinMax"));
	CHECK(!mak4_minimize_pending() && !mak4_minimize_service());

	/* Query failure falls back cleanly to _windowRect */
	query_fails = 1;
	((BeginFn)objc_msgSend)(wtile, begin_sel, 0.25, 0, 1);
	checkframe(right);
	query_fails = 0;

	/* Dropped host reply disables tile animation without crash */
	set_mock_targets(initial, TEST_LEN(initial), 0, 1);
	set_ivar(wtile, icon_ivar, &native, sizeof(native));
	((BeginFn)objc_msgSend)(wtile, begin_sel, 0.25, 1, 1);
	checkframe(native);
	CHECK(!was_animated);

	CHECK(strstr(mak4_minimize_status(), "mode=on-demand"));
	CHECK(strstr(mak4_minimize_status(), "cleared=2"));
	CHECK(need_update_calls == 0);
	CHECK(mak4_minimize_stop() == 0 && !mak4_minimize_active());
	CHECK(need_update_calls == 1);
	CHECK(method_getImplementation(begin_method) == (IMP)begin_cb);
	CHECK(method_getImplementation(genie_method) == (IMP)wa_genie_cb);

	/* Restored tile updates _globalBounds and bypasses host queries */
	((void (*)(id, SEL, FloatRect))objc_msgSend)(
		app_tile, sel_registerName("setGlobalFrame:"),
		(FloatRect){ 10, 700, 58, 748 });
	CHECK(global_frame_calls == 3);
	get_ivar(app_tile, global_bounds_ivar, &gb, sizeof(gb));
	CHECK(rect_eq(gb, CGRectMake(10, 700, 48, 48)));

	pthread_mutex_lock(&host_lock);
	wa_genie_calls = host_queries;
	pthread_mutex_unlock(&host_lock);
	((BeginFn)objc_msgSend)(wtile, begin_sel, 0.25, 0, 1);
	checkframe(native);
	CHECK(host_queries == wa_genie_calls);

	CFRunLoopStop(host_loop);
	pthread_join(host_thread, NULL);
	CFRelease(host_name);
	((void (*)(id, SEL))objc_msgSend)(app_tile,
	                                  sel_registerName("release"));
	((void (*)(id, SEL))objc_msgSend)(wtile, sel_registerName("release"));
	((void (*)(id, SEL))objc_msgSend)(list, sel_registerName("release"));
	((void (*)(id, SEL))objc_msgSend)(wa1, sel_registerName("release"));
	((void (*)(id, SEL))objc_msgSend)(wa2, sel_registerName("release"));
	((void (*)(id, SEL))objc_msgSend)(bar, sel_registerName("release"));
	((void (*)(id, SEL))objc_msgSend)(native_rect,
	                                  sel_registerName("release"));
	objc_autoreleasePoolPop(pool);
	puts("PASS: on-demand Path A + Path B routing, native tile clear and "
	     "clean restore");
	return 0;
}
