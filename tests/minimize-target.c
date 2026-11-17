#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/dock/lifecycle.h"
#include "../src/dock/minimize-target.h"

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
        exit(1); \
    } \
} while (0)

typedef struct { uint32_t high, low; } Psn;
typedef struct { float left, top, right, bottom; } FloatRect;
struct transformer { float build; int64_t direction; bool tiny; };
typedef void (*Begin)(id, SEL, double, _Bool, _Bool);

static Ivar icon_ivar;
static Ivar rectangle_ivar, now_ivar, image_ivar;
static Ivar transformer_ivar;
static int64_t observed_direction;
static CGRect window_rect;
static Psn process = {1, 2};
static int query_fails, queries, transitions;
static FloatRect observed;
static _Bool was_minimizing;
static _Bool was_animated;

static void
frame(id self, SEL selector)
{
	id rectangle;

	(void)selector;
	rectangle = object_getIvar(self, rectangle_ivar);
	memcpy(&observed, (char *)rectangle + ivar_getOffset(now_ivar),
	    sizeof(observed));
	memcpy((char *)self + ivar_getOffset(image_ivar), &observed,
	    sizeof(observed));
	memcpy(&observed_direction, (char *)self +
	    ivar_getOffset(transformer_ivar) +
	    offsetof(struct transformer, direction), sizeof(observed_direction));
}

static void
finish(id self, SEL selector)
{
	(void)self;
	(void)selector;
}

Method
dock_method(Class cls, const char *selector, const char *encoding)
{
	Method method;

	method = class_getInstanceMethod(cls, sel_registerName(selector));
	return method && !strcmp(method_getTypeEncoding(method), encoding)
	    ? method : NULL;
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

static uint32_t
wid(id self, SEL selector)
{
	(void)self;
	(void)selector;
	return 42;
}

static Psn
owner(id self, SEL selector)
{
	(void)self;
	(void)selector;
	return process;
}

static void
begin(id self, SEL selector, double duration, _Bool minimizing, _Bool animate)
{
	CHECK(selector == sel_registerName("beginMinMax:minimizing:animate:"));
	CHECK(duration == 0.25);
	((void (*)(id, SEL))objc_msgSend)(self,
	    sel_registerName("updateTransition"));
	was_minimizing = minimizing;
	was_animated = animate;
	transitions++;
}

static Class
fixture(SEL selector)
{
	Class tile, window_tile, rectangle;
	const char *encoding =
	    "{FloatRect=\"left\"f\"top\"f\"right\"f\"bottom\"f}";

	rectangle = objc_allocateClassPair(objc_getClass("NSObject"),
	    "DockFloatRectAnimatedProperty", 0);
	CHECK(rectangle);
	CHECK(class_addIvar(rectangle, "_now", sizeof(FloatRect), 2, encoding));
	CHECK(class_addIvar(rectangle, "_from", sizeof(FloatRect), 2, encoding));
	CHECK(class_addIvar(rectangle, "_to", sizeof(FloatRect), 2, encoding));
	objc_registerClassPair(rectangle);

	tile = objc_allocateClassPair(objc_getClass("NSObject"), "Tile", 0);
	CHECK(tile);
	CHECK(class_addIvar(tile, "_rect", sizeof(id), 3,
	    "@\"DockFloatRectAnimatedProperty\""));
	CHECK(class_addIvar(tile, "_windowRect", sizeof(CGRect), 3,
	    "{CGRect={CGPoint=dd}{CGSize=dd}}"));
	objc_registerClassPair(tile);

	window_tile = objc_allocateClassPair(tile, "DOCKWindowTile", 0);
	CHECK(window_tile);
	CHECK(class_addIvar(window_tile, "_iconRect", sizeof(FloatRect), 2,
	    "{FloatRect=\"left\"f\"top\"f\"right\"f\"bottom\"f}"));
	CHECK(class_addIvar(window_tile, "_imageRect", sizeof(FloatRect), 2,
	    encoding));
	CHECK(class_addIvar(window_tile, "_transformer",
	    sizeof(struct transformer), 3,
	    "{Transformer=\"tileBuild\"f\"direction\"q\"tinyWindow\"B}"));
	CHECK(class_addMethod(window_tile, sel_registerName("updateTransition"),
	    (IMP)frame, "v16@0:8"));
	CHECK(class_addMethod(window_tile, sel_registerName("endMinMax"),
	    (IMP)finish, "v16@0:8"));
	CHECK(class_addMethod(window_tile, sel_registerName("updateTransing"),
	    (IMP)finish, "v16@0:8"));
	CHECK(class_addMethod(window_tile, selector, (IMP)begin,
	    "v32@0:8d16B24B28"));
	CHECK(class_addMethod(window_tile, sel_registerName("wid"), (IMP)wid,
	    "I16@0:8"));
	CHECK(class_addMethod(window_tile, sel_registerName("owner"),
	    (IMP)owner, "{CPSProcessSerNum=II}16@0:8"));
	objc_registerClassPair(window_tile);
	return window_tile;
}

static void
snapshot(const void *bytes, CFIndex size)
{
	CFDataRef data;

	data = CFDataCreate(NULL, bytes, size);
	CHECK(data);
	mak4_minimize_probe_snapshot(data);
	CFRelease(data);
}

static void
checkframe(FloatRect expected)
{
	CHECK(observed.left == expected.left && observed.top == expected.top &&
	    observed.right == expected.right &&
	    observed.bottom == expected.bottom);
}

int
main(void)
{
	struct Mak4MinimizeTarget targets[] = {
		{{1, 2}, {{100, 20}, {32, 32}}, {{0, 0}, {1200, 800}}},
		{{1, 2}, {{-1100, 12}, {40, 32}}, {{-1200, 0}, {1200, 800}}},
		{{3, 4}, {{50, 20}, {32, 32}}, {{-1200, 0}, {1200, 800}}},
	};
	FloatRect left = {-1100, 12, -1060, 44}, right = {100, 20, 132, 52};
	FloatRect native = {1, 2, 3, 4};
	CGRect bounds = CGRectMake(100, 100, 300, 200);
	const char *error = NULL;
	SEL selector = sel_registerName("beginMinMax:minimizing:animate:");
	Class cls = fixture(selector);
	Method method = class_getInstanceMethod(cls, selector);
	Begin send = (Begin)objc_msgSend;
	Ivar bounds_ivar;
	id tile, native_rectangle;
	FloatRect crop = {4, 4, 124, 124}, unchanged;
	struct transformer native_transformer = {.build = .25, .direction = 4};
	struct transformer restored_transformer;

	tile = class_createInstance(cls, 0);
	CHECK(tile);
	icon_ivar = class_getInstanceVariable(cls, "_iconRect");
	bounds_ivar = class_getInstanceVariable(cls, "_windowRect");
	rectangle_ivar = class_getInstanceVariable(cls, "_rect");
	image_ivar = class_getInstanceVariable(cls, "_imageRect");
	transformer_ivar = class_getInstanceVariable(cls, "_transformer");
	memcpy((char *)tile + ivar_getOffset(transformer_ivar),
	    &native_transformer, sizeof(native_transformer));
	now_ivar = class_getInstanceVariable(
	    objc_getClass("DockFloatRectAnimatedProperty"), "_now");
	native_rectangle = ((id (*)(id, SEL))objc_msgSend)(
	    (id)objc_getClass("DockFloatRectAnimatedProperty"),
	    sel_registerName("new"));
	CHECK(native_rectangle);
	memcpy((char *)native_rectangle + ivar_getOffset(now_ivar),
	    &native, sizeof(native));
	object_setIvar(tile, rectangle_ivar, native_rectangle);
	memcpy((char *)tile + ivar_getOffset(icon_ivar), &crop, sizeof(crop));
	CHECK(icon_ivar && bounds_ivar);
	memcpy((char *)tile + ivar_getOffset(bounds_ivar), &bounds,
	    sizeof(bounds));
	if (mak4_minimize_probe_start(&error) < 0) {
		fprintf(stderr, "%s\n", error);
		return 1;
	}
	CHECK(mak4_minimize_active());
	CHECK(method_getImplementation(method) != (IMP)begin);
	snapshot(targets, sizeof(targets));

	window_rect = CGRectMake(-200, 100, 300, 200);
	send(tile, selector, 0.25, 1, 1);
	CHECK(was_minimizing);
	checkframe(left);
	CHECK(was_animated);
	CHECK(observed_direction == 1);
	memcpy(&restored_transformer, (char *)tile +
	    ivar_getOffset(transformer_ivar), sizeof(restored_transformer));
	CHECK(restored_transformer.direction == native_transformer.direction);
	CHECK(object_getIvar(tile, rectangle_ivar) == native_rectangle);
	memcpy(&unchanged, (char *)tile + ivar_getOffset(icon_ivar),
	    sizeof(unchanged));
	CHECK(!memcmp(&unchanged, &crop, sizeof(crop)));
	CHECK(queries == 1);
	CHECK(mak4_minimize_pending() == 1);
	((void (*)(id, SEL))objc_msgSend)(tile,
	    sel_registerName("updateTransition"));
	checkframe(left);
	CHECK(queries == 1);
	CHECK(mak4_minimize_service() == 1);
	checkframe(left);
	CHECK(queries == 1);
	((void (*)(id, SEL))objc_msgSend)(tile, sel_registerName("endMinMax"));
	CHECK(!mak4_minimize_pending());
	CHECK(!mak4_minimize_service());

	query_fails = 1;
	send(tile, selector, 0.25, 0, 1);
	CHECK(!was_minimizing);
	checkframe(right);
	query_fails = 0;

	targets[1].icon.origin.x = -900;
	snapshot(targets, sizeof(targets) - 1);
	send(tile, selector, 0.25, 1, 1);
	checkframe(left);
	targets[2].screen.origin.x = NAN;
	snapshot(targets, sizeof(targets));
	send(tile, selector, 0.25, 1, 1);
	checkframe(left);

	memcpy((char *)tile + ivar_getOffset(icon_ivar), &native,
	    sizeof(native));
	process = (Psn){9, 9};
	send(tile, selector, 0.25, 1, 1);
	checkframe(native);
	CHECK(!was_animated);
	process = (Psn){1, 2};
	CHECK(strstr(mak4_minimize_status(),
	    "targets=3 routed=4 missing=1 last=42"));
	snapshot(NULL, 0);
	send(tile, selector, 0.25, 1, 1);
	checkframe(native);
	CHECK(strstr(mak4_minimize_status(),
	    "targets=0 routed=4 missing=2 last=42"));

	snapshot(targets, sizeof(targets[0]));
	CHECK(strstr(mak4_minimize_status(), "targets=1 "));
	targets[0].icon.origin.y = 750;
	snapshot(targets, sizeof(targets[0]));
	window_rect = CGRectMake(100, 100, 300, 200);
	send(tile, selector, 0.25, 0, 1);
	checkframe((FloatRect){100, 750, 132, 782});
	CHECK(observed_direction == 2);
	CHECK(mak4_minimize_stop() == 0 && !mak4_minimize_active());
	CHECK(!mak4_minimize_pending());
	CHECK(strstr(mak4_minimize_status(), "targets=0 "));
	CHECK(method_getImplementation(method) == (IMP)begin);
	send(tile, selector, 0.25, 0, 1);
	checkframe(native);
	CHECK(!was_minimizing && transitions == 8 && queries == 7);
	((void (*)(id, SEL))objc_msgSend)(tile, sel_registerName("release"));
	((void (*)(id, SEL))objc_msgSend)(native_rectangle,
	    sel_registerName("release"));
	puts("PASS: Dock minimize routing, snapshot validation "
	    "and swizzle restore");
	return 0;
}
