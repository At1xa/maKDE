#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "helpers.h"

struct mak4_floor_swift_ops;

static int test_gate_dock(char *err, size_t err_size);
static int test_ctrl_dispose(void *controller, void *root_layer,
                             const struct mak4_floor_swift_ops *ops, char *err,
                             size_t err_size);
static int test_ctrl_disposed(void *controller, void *root_layer,
                              const struct mak4_floor_swift_ops *ops,
                              char *err, size_t err_size);

static id mock_bar, mock_floor, mock_root, mock_gc, mock_view;
static id mock_hit, mock_sep, mock_tile;
static CGRect bar_frame = { { 100.0, 0.0 }, { 520.0, 64.0 } };
static int64_t bar_orientation;

static unsigned sublayer_live, sublayer_deallocs, bridge_releases;
static unsigned objc_releases, produce_calls, layout_calls;
static unsigned appear_calls, mat_calls, border_calls, scale_calls;
static unsigned display_calls, hdr_calls, icon_calls;

static uint32_t empty_array_sentinel;
static uint32_t *trampoline_page;
static void (*layout_call_trampoline)(id, uintptr_t);
static uintptr_t produce_target;

#define mak4_floor_producer_gate_dock test_gate_dock
#define mak4_floor_controller_dispose test_ctrl_dispose
#define mak4_floor_controller_disposed test_ctrl_disposed
#include "../src/dock/background.c"
#undef mak4_floor_producer_gate_dock
#undef mak4_floor_controller_dispose
#undef mak4_floor_controller_disposed

int mak4_floor_producer_gate_dock(char *err, size_t err_size);
int mak4_floor_controller_dispose(void *controller, void *root_layer,
                                  const struct mak4_floor_swift_ops *ops,
                                  char *err, size_t err_size);
int mak4_floor_controller_disposed(void *controller, void *root_layer,
                                   const struct mak4_floor_swift_ops *ops,
                                   char *err, size_t err_size);

static struct mak4_floor_swift_ops test_swift_ops;

static int
test_gate_dock(char *err, size_t err_size)
{
	return mak4_floor_producer_gate_site(trampoline_page + 2, 0x94000003u,
	                                     err, err_size);
}

static int
test_ctrl_dispose(void *controller, void *root_layer,
                  const struct mak4_floor_swift_ops *ops, char *err,
                  size_t err_size)
{
	(void)ops;
	return mak4_floor_controller_dispose(controller, root_layer,
	                                     &test_swift_ops, err, err_size);
}

static int
test_ctrl_disposed(void *controller, void *root_layer,
                   const struct mak4_floor_swift_ops *ops, char *err,
                   size_t err_size)
{
	(void)ops;
	return mak4_floor_controller_disposed(controller, root_layer,
	                                      &test_swift_ops, err, err_size);
}

static void
test_bridge_release(void *obj)
{
	if (!obj || obj == &empty_array_sentinel)
		return;
	bridge_releases++;
	MSG(void, (id)obj, "release");
}

static void
test_objc_release(void *obj)
{
	if (!obj)
		return;
	objc_releases++;
	MSG(void, (id)obj, "release");
}

Method
dock_method(Class cls, const char *name, const char *encoding)
{
	Method m = cls ? class_getInstanceMethod(cls, sel_registerName(name)) :
	                 NULL;

	return m && !strcmp(method_getTypeEncoding(m), encoding) ? m : NULL;
}

id
dock_bar_retain(void)
{
	return mock_bar ? MSG(id, mock_bar, "retain") : nil;
}

int
dock_frames_retire(const char **e)
{
	(void)e;
	return 0;
}
void
dock_frames_restore(void)
{
}
int
dock_frames_retired(void)
{
	return 0;
}
unsigned long
dock_frames_held(void)
{
	return 0;
}
unsigned long
dock_frames_serviced(void)
{
	return 0;
}
unsigned long
dock_frames_refused(void)
{
	return 0;
}
unsigned long
dock_frames_tiles(void)
{
	return 0;
}
unsigned long
dock_frames_regions(void)
{
	return 0;
}
unsigned long
dock_frames_rectangles(void)
{
	return 0;
}
int
mak4_minimize_active(void)
{
	return 0;
}
const char *
mak4_minimize_status(void)
{
	return "inactive";
}
int
mak4_dock_server_handoff(const char *s, char *o, size_t sz)
{
	(void)s;
	(void)o;
	(void)sz;
	return 0;
}
void
mak4_dock_server_status(char *o, size_t sz)
{
	if (o && sz)
		o[0] = '\0';
}
int
mak4_dock_server_away(void)
{
	return 0;
}
void
mak4_dock_server_on_return(void (*h)(void))
{
	(void)h;
}
void
mak4_dock_server_release(void)
{
}
int
mak4_menubar_fade_active(void)
{
	return 0;
}
int
mak4_menubar_fade_install(void)
{
	return 0;
}
void
mak4_menubar_fade_restore(void)
{
}
const char *
mak4_menubar_fade_error(void)
{
	return "";
}
void
mak4_menubar_fade_stats(struct mak4_menubar_fade_stats *o)
{
	memset(o, 0, sizeof(*o));
}

static void
sublayer_dealloc(id self, SEL cmd)
{
	struct objc_super sup = { self, objc_getClass("CALayer") };

	sublayer_deallocs++;
	if (sublayer_live > 0)
		sublayer_live--;
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&sup, cmd);
}

static void
native_glass_produce(id floor)
{
	static const char *const kind_names[4] = { "material", "shadow", "rim",
	                                           "capture" };
	Ivar iv_sub, iv_mask;
	id view_arr, mask_obj, elem, child, del_arr, env_obj, grp_arr;
	void **slot;
	char *gc_bytes;
	uintptr_t one = 1;
	size_t i;
	CGRect b = MSG(CGRect, floor, "bounds");
	int64_t ori = 0;

	produce_calls++;
	memcpy(&ori,
	       (const char *)floor +
	               ivar_getOffset(class_getInstanceVariable(
			       object_getClass(floor), "orientation")),
	       sizeof(ori));
	if (ori == 0)
		b.origin.y -= 5.0;
	else
		b.origin.x += ori == 1 ? -5.0 : 5.0;
	MSG1(void, mock_root, "setFrame:", CGRect, b);
	MSG1(void, mock_root, "setSublayers:", id, nil);
	del_arr = MSG(id, CLS("NSMutableArray"), "new");
	for (i = 0; i < 4; i++) {
		child = MSG(id, CLS("MAK4NativeFloorSublayer"), "new");
		sublayer_live++;
		MSG1(void, child, "setName:", id, STR(kind_names[i]));
		MSG1(void, child, "setFrame:", CGRect, b);
		MSG1(void, child, "setDelegate:", id, mock_view);
		elem = MSG(id, CLS("MAK4NativeFloorSublayer"), "new");
		sublayer_live++;
		MSG1(void, elem, "setName:", id, STR("sdf-element"));
		MSG1(void, child, "addSublayer:", id, elem);
		MSG(void, elem, "release");
		MSG1(void, mock_root, "addSublayer:", id, child);
		MSG1(void, del_arr, "addObject:", id, child);
		MSG(void, child, "release");
	}
	view_arr = MSG(id, del_arr, "copy");
	MSG(void, del_arr, "release");
	iv_sub = class_getInstanceVariable(object_getClass(mock_view),
	                                   "subviews");
	slot = (void **)((char *)mock_view + ivar_getOffset(iv_sub));
	if (*slot && *slot != &empty_array_sentinel)
		test_bridge_release(*slot);
	*slot = (void *)view_arr;
	iv_mask =
		class_getInstanceVariable(object_getClass(mock_view), "mask");
	mask_obj = object_getIvar(mock_view, iv_mask);
	if (mask_obj)
		test_objc_release(mask_obj);
	mask_obj = MSG(id, CLS("MAK4NativeFloorSublayer"), "new");
	sublayer_live++;
	MSG1(void, mask_obj, "setName:", id, STR("dlview-mask"));
	object_setIvar(mock_view, iv_mask, mask_obj);
	gc_bytes = (char *)mock_gc;
	{
		size_t luma_off = ivar_getOffset(class_getInstanceVariable(
			object_getClass(mock_gc), "backdropLuma"));
		size_t lay_off = ivar_getOffset(class_getInstanceVariable(
			object_getClass(mock_gc), "layoutConfiguration"));
		size_t env_off = ivar_getOffset(class_getInstanceVariable(
			object_getClass(mock_gc), "environment"));
		float luma_val = 0.5f;

		memcpy(gc_bytes + luma_off, &luma_val, sizeof(luma_val));
		gc_bytes[luma_off + 4] = 0;
		slot = (void **)(gc_bytes + lay_off + 0x28);
		if (*slot)
			test_bridge_release(*slot);
		*slot = (void *)MSG(id, CLS("NSMutableArray"), "new");
		slot = (void **)(gc_bytes + env_off + 0x18);
		if ((uintptr_t)*slot != one && *slot)
			test_bridge_release(*slot);
		grp_arr = MSG(id, CLS("NSMutableArray"), "new");
		*slot = (void *)grp_arr;
		slot = (void **)(gc_bytes + env_off + 0x28);
		if (*slot)
			test_objc_release(*slot);
		env_obj = MSG(id, CLS("NSMutableArray"), "new");
		*slot = (void *)env_obj;
	}
}

static void
floor_update_layout(id floor)
{
	int64_t ori = 0;
	CGRect bounds, hf, sf;

	layout_calls++;
	layout_call_trampoline(floor, produce_target);
	memcpy(&ori,
	       (const char *)floor +
	               ivar_getOffset(class_getInstanceVariable(
			       object_getClass(floor), "orientation")),
	       sizeof(ori));
	bounds = MSG(CGRect, floor, "bounds");
	hf = expected_hit_frame(bounds, (int)ori);
	MSG1(void, mock_hit, "setFrame:", CGRect, hf);
	sf = ori == 0 ? CGRectMake(bounds.size.width * 0.5, 8.0, 1.0,
	                           bounds.size.height - 16.0) :
	                CGRectMake(8.0, bounds.size.height * 0.5,
	                           bounds.size.width - 16.0, 1.0);
	MSG1(void, mock_sep, "setFrame:", CGRect, sf);
}

static id
tile_bundle_id(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return STR("com.apple.finder");
}

static id
tx_contents(id self, SEL cmd)
{
	id arr = MSG(id, CLS("NSMutableArray"), "new");
	id dict = MSG(id, CLS("NSMutableDictionary"), "new");

	(void)self;
	(void)cmd;
	MSG2(void, dict, "setObject:forKey:", id, STR("finder"), id,
	     STR("type"));
	MSG2(void, dict, "setObject:forKey:", id, mak4_integer(1), id,
	     STR("id"));
	MSG1(void, arr, "addObject:", id, dict);
	MSG(void, dict, "release");
	return MSG(id, arr, "autorelease");
}

static id
tx_tile_for_id(id self, SEL cmd, int ident)
{
	(void)self;
	(void)cmd;
	return ident == 1 ? mock_tile : nil;
}

static CGRect
bar_floor_frame(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return bar_frame;
}

static void
bar_set_floor_frame(id self, SEL cmd, CGRect r)
{
	(void)self;
	(void)cmd;
	bar_frame = r;
	MSG1(void, mock_floor, "setFrame:", CGRect, r);
	floor_update_layout(mock_floor);
}

static void
bar_set_floor_orientation(id self, SEL cmd, long ori)
{
	Ivar iv = class_getInstanceVariable(object_getClass(mock_floor),
	                                    "orientation");

	(void)self;
	(void)cmd;
	bar_orientation = ori;
	memcpy((char *)mock_floor + ivar_getOffset(iv), &bar_orientation,
	       sizeof(bar_orientation));
	floor_update_layout(mock_floor);
}

static void
bar_appearance(id self, SEL cmd, id app)
{
	(void)self;
	(void)cmd;
	(void)app;
	appear_calls++;
	floor_update_layout(mock_floor);
}

static void
bar_material(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	mat_calls++;
	floor_update_layout(mock_floor);
}

static void
bar_border(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	border_calls++;
	floor_update_layout(mock_floor);
}

static void
bar_scale(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	scale_calls++;
	floor_update_layout(mock_floor);
}

static void
bar_display(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	display_calls++;
	floor_update_layout(mock_floor);
}

static void
bar_force(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	floor_update_layout(mock_floor);
}

static void
bar_activate(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	floor_update_layout(mock_floor);
}

static void
bar_hdr(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	hdr_calls++;
	floor_update_layout(mock_floor);
}

static void
bar_icon_appearance(id self, SEL cmd, id app, BOOL glass_only)
{
	(void)self;
	(void)cmd;
	(void)app;
	(void)glass_only;
	icon_calls++;
	floor_update_layout(mock_floor);
}

static void
add_method(Class cls, const char *name, IMP imp, const char *enc)
{
	CHECK(class_addMethod(cls, sel_registerName(name), imp, enc));
}

static void
setup_trampoline(void)
{
	static const uint32_t code[6] = {
		0xa9bf7bfdu, /* stp x29, x30, [sp, #-16]! */
		0x910003fdu, /* mov x29, sp */
		0x94000003u, /* bl +12 -> [5] */
		0xa8c17bfdu, /* ldp x29, x30, [sp], #16 */
		0xd65f03c0u, /* ret */
		0xd61f0020u, /* br x1 */
	};
	void *signed_fn;

	trampoline_page = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	                       MAP_PRIVATE | MAP_ANON, -1, 0);
	CHECK(trampoline_page != MAP_FAILED);
	memcpy(trampoline_page, code, sizeof(code));
	CHECK(!mprotect(trampoline_page, vm_page_size, PROT_READ | PROT_EXEC));
	sys_icache_invalidate(trampoline_page, vm_page_size);
	signed_fn = ptrauth_sign_unauthenticated(
		(void *)trampoline_page, ptrauth_key_function_pointer, 0);
	layout_call_trampoline = (void (*)(id, uintptr_t))signed_fn;
	produce_target = (uintptr_t)ptrauth_strip(
		(void *)native_glass_produce, ptrauth_key_function_pointer);
}

static void
register_mock_classes(void)
{
	Class layer_cls = objc_getClass("CALayer");
	Class ns_cls = objc_getClass("NSObject");
	Class sub_cls, view_cls, gc_cls, floor_cls, tile_cls, tx_cls, bar_cls;
	id super_root, tile_layer;
	Ivar iv;

	sub_cls = objc_allocateClassPair(layer_cls, "MAK4NativeFloorSublayer",
	                                 0);
	CHECK(sub_cls);
	add_method(sub_cls, "dealloc", (IMP)sublayer_dealloc, "v16@0:8");
	objc_registerClassPair(sub_cls);

	view_cls = objc_allocateClassPair(ns_cls, "MAK4TestDLView", 0);
	CHECK(view_cls &&
	      class_addIvar(view_cls, "subviews", sizeof(void *), 3, "") &&
	      class_addIvar(view_cls, "mask", sizeof(id), 3, "@"));
	objc_registerClassPair(view_cls);

	gc_cls = objc_allocateClassPair(ns_cls, "MAK4TestGlassController", 0);
	CHECK(gc_cls &&
	      class_addIvar(gc_cls, "rootLayer", sizeof(id), 3, "@") &&
	      class_addIvar(gc_cls, "backdropLuma", 5, 0, "") &&
	      class_addIvar(gc_cls, "layoutConfiguration", 0x30, 3, "") &&
	      class_addIvar(gc_cls, "environment", 0x39, 3, "") &&
	      class_addIvar(gc_cls, "rootView", sizeof(id), 3, ""));
	objc_registerClassPair(gc_cls);

	floor_cls = objc_allocateClassPair(
		layer_cls, "_TtC8DockCore16ModernFloorLayer", 0);
	CHECK(floor_cls &&
	      class_addIvar(floor_cls, "orientation", sizeof(int64_t), 3,
	                    "") &&
	      class_addIvar(floor_cls, "glassController", sizeof(id), 3, "") &&
	      class_addIvar(floor_cls, "hitTestLayer", sizeof(id), 3, "") &&
	      class_addIvar(floor_cls, "separatorLayer", sizeof(id), 3, "") &&
	      class_addIvar(floor_cls, "recentSeparatorLayer", sizeof(id), 3,
	                    ""));
	objc_registerClassPair(floor_cls);

	tile_cls = objc_allocateClassPair(ns_cls, "DOCKDesktopTile", 0);
	CHECK(tile_cls &&
	      class_addIvar(tile_cls, "_layer", sizeof(id), 3, "@"));
	add_method(tile_cls, "bundleIdentifier", (IMP)tile_bundle_id,
	           "@16@0:8");
	objc_registerClassPair(tile_cls);

	tx_cls = objc_allocateClassPair(ns_cls, "DOCKInstallTransaction", 0);
	CHECK(tx_cls);
	add_method(tx_cls, "dockContents", (IMP)tx_contents, "@16@0:8");
	add_method(tx_cls, "tileForIdentifer:", (IMP)tx_tile_for_id,
	           "@20@0:8i16");
	objc_registerClassPair(tx_cls);

	bar_cls = objc_allocateClassPair(ns_cls, "DockBar", 0);
	CHECK(bar_cls &&
	      class_addIvar(bar_cls, "floorLayer", sizeof(id), 3, "@"));
	add_method(bar_cls, "floorFrame", (IMP)bar_floor_frame,
	           "{CGRect={CGPoint=dd}{CGSize=dd}}16@0:8");
	add_method(bar_cls, "setFloorFrame:", (IMP)bar_set_floor_frame,
	           "v48@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16");
	add_method(bar_cls,
	           "setFloorOrientation:", (IMP)bar_set_floor_orientation,
	           "v24@0:8q16");
	add_method(bar_cls, "appearanceDidChange:", (IMP)bar_appearance,
	           "v24@0:8@16");
	add_method(bar_cls, "materialStyleChanged", (IMP)bar_material,
	           "v16@0:8");
	add_method(bar_cls, "borderStyleChanged", (IMP)bar_border, "v16@0:8");
	add_method(bar_cls, "floorScaleFactorChanged", (IMP)bar_scale,
	           "v16@0:8");
	add_method(bar_cls, "floorDisplayReconfigured", (IMP)bar_display,
	           "v16@0:8");
	add_method(bar_cls, "forceFloorLayout", (IMP)bar_force, "v16@0:8");
	add_method(bar_cls, "activateFloor", (IMP)bar_activate, "v16@0:8");
	add_method(bar_cls, "maximumHDRHeadroomChanged", (IMP)bar_hdr,
	           "v16@0:8");
	add_method(bar_cls, "iconAppearanceDidChange:glassOnlyNeedsToChange:",
	           (IMP)bar_icon_appearance, "v28@0:8@16B24");
	objc_registerClassPair(bar_cls);

	mock_root = MSG(id, layer_cls, "new");
	mock_view = MSG(id, view_cls, "new");
	{
		void *empty_p = &empty_array_sentinel;
		iv = class_getInstanceVariable(view_cls, "subviews");
		memcpy((char *)mock_view + ivar_getOffset(iv), &empty_p,
		       sizeof(empty_p));
	}
	mock_gc = MSG(id, gc_cls, "new");
	object_setIvar(mock_gc, class_getInstanceVariable(gc_cls, "rootLayer"),
	               mock_root);
	iv = class_getInstanceVariable(gc_cls, "rootView");
	memcpy((char *)mock_gc + ivar_getOffset(iv), &mock_view,
	       sizeof(mock_view));
	{
		size_t luma_off = ivar_getOffset(
			class_getInstanceVariable(gc_cls, "backdropLuma"));
		size_t env_off = ivar_getOffset(
			class_getInstanceVariable(gc_cls, "environment"));
		uintptr_t one = 1;

		((char *)mock_gc)[luma_off + 4] = 1;
		memcpy((char *)mock_gc + env_off + 0x18, &one, sizeof(one));
	}

	mock_hit = MSG(id, layer_cls, "new");
	mock_sep = MSG(id, layer_cls, "new");
	mock_floor = MSG(id, floor_cls, "new");
	object_setIvar(mock_floor,
	               class_getInstanceVariable(floor_cls, "glassController"),
	               mock_gc);
	object_setIvar(mock_floor,
	               class_getInstanceVariable(floor_cls, "hitTestLayer"),
	               mock_hit);
	object_setIvar(mock_floor,
	               class_getInstanceVariable(floor_cls, "separatorLayer"),
	               mock_sep);
	MSG1(void, mock_floor, "addSublayer:", id, mock_hit);
	MSG1(void, mock_floor, "addSublayer:", id, mock_root);
	MSG1(void, mock_floor, "addSublayer:", id, mock_sep);

	super_root = MSG(id, layer_cls, "new");
	MSG1(void, super_root, "addSublayer:", id, mock_floor);

	tile_layer = MSG(id, layer_cls, "new");
	MSG1(void, super_root, "addSublayer:", id, tile_layer);
	mock_tile = MSG(id, tile_cls, "new");
	object_setIvar(mock_tile,
	               class_getInstanceVariable(tile_cls, "_layer"),
	               tile_layer);

	mock_bar = MSG(id, bar_cls, "new");
	object_setIvar(mock_bar,
	               class_getInstanceVariable(bar_cls, "floorLayer"),
	               mock_floor);
}

static int
run_cmd(const char *cmd, const char *arg, char **out_text)
{
	struct mak4_port_buf buf = { NULL, 0, 0 };
	const char *argv[2];
	int rc;

	argv[0] = cmd;
	argv[1] = arg;
	rc = dispatch_cmd(arg ? 2 : 1, argv, &buf);
	if (out_text)
		*out_text = buf.data ? buf.data : strdup("");
	else
		free(buf.data);
	return rc;
}

static void
check_negative_verify(void)
{
	char *gc_bytes = (char *)mock_gc;
	size_t lay_off = ivar_getOffset(class_getInstanceVariable(
		object_getClass(mock_gc), "layoutConfiguration"));
	size_t env_off = ivar_getOffset(class_getInstanceVariable(
		object_getClass(mock_gc), "environment"));
	Ivar iv_sub = class_getInstanceVariable(object_getClass(mock_view),
	                                        "subviews");
	void **slot;
	void *saved_env_tag;
	id stray, bogus_arr;

	CHECK(!verify_state());

	stray = MSG(id, CLS("CALayer"), "new");
	MSG1(void, mock_root, "addSublayer:", id, stray);
	CHECK(verify_state() != 0);
	last_error[0] = '\0';
	MSG(void, stray, "removeFromSuperlayer");
	MSG(void, stray, "release");
	CHECK(!verify_state());

	MSG1(void, mock_root, "setFrame:", CGRect, CGRectMake(0, 0, 10, 10));
	CHECK(verify_state() != 0);
	last_error[0] = '\0';
	MSG1(void, mock_root, "setFrame:", CGRect, CGRectZero);
	CHECK(!verify_state());

	slot = (void **)((char *)mock_view + ivar_getOffset(iv_sub));
	bogus_arr = MSG(id, CLS("NSMutableArray"), "new");
	*slot = (void *)bogus_arr;
	CHECK(verify_state() != 0);
	last_error[0] = '\0';
	*slot = &empty_array_sentinel;
	MSG(void, bogus_arr, "release");
	CHECK(!verify_state());

	slot = (void **)(gc_bytes + lay_off + 0x28);
	bogus_arr = MSG(id, CLS("NSMutableArray"), "new");
	*slot = (void *)bogus_arr;
	CHECK(verify_state() != 0);
	last_error[0] = '\0';
	*slot = NULL;
	MSG(void, bogus_arr, "release");
	CHECK(!verify_state());

	slot = (void **)(gc_bytes + env_off + 0x18);
	saved_env_tag = *slot;
	*slot = NULL;
	CHECK(verify_state() != 0);
	last_error[0] = '\0';
	*slot = saved_env_tag;
	CHECK(!verify_state());
}

int
main(void)
{
	void *pool = objc_autoreleasePoolPush();
	char err[256] = "";
	char *msg = NULL;
	id sublayers;

	test_swift_ops.empty_array = &empty_array_sentinel;
	test_swift_ops.bridge_release = test_bridge_release;
	test_swift_ops.objc_release_fn = test_objc_release;

	setup_trampoline();
	register_mock_classes();

	/* Fail closed on real Dock UUID check outside live Dock. */
	CHECK(mak4_floor_producer_gate_dock(err, sizeof(err)) != 0);
	CHECK(err[0] != '\0' && !mak4_floor_producer_gated());

	/* Stock floor initialization produces all 4 native layer kinds. */
	{
		void *inner = objc_autoreleasePoolPush();

		MSG1(void, mock_bar, "setFloorFrame:", CGRect, bar_frame);
		MSG(void, CLS("CATransaction"), "flush");
		CHECK(produce_calls == 1 && sublayer_live == 9 &&
		      mak4_count(MSG(id, mock_root, "sublayers")) == 4);
		CHECK(CGRectEqualToRect(MSG(CGRect, mock_hit, "frame"),
		                        CGRectMake(0.0, -10.0, 520.0, 69.0)));
		objc_autoreleasePoolPop(inner);
	}

	/* Activate background retirement: disposes native layers and gates. */
	{
		void *inner = objc_autoreleasePoolPush();

		CHECK(run_cmd("set", "assets/panel", &msg) == 0);
		CHECK(strstr(msg, "native floor production retired") != NULL);
		free(msg);
		objc_autoreleasePoolPop(inner);
	}
	CHECK(mak4_floor_producer_gated());
	CHECK(trampoline_page[2] == 0xd503201fu);
	CHECK(produce_calls == 1 && sublayer_live == 0 &&
	      sublayer_deallocs == 9);
	CHECK(bridge_releases >= 2 && objc_releases >= 2);
	CHECK(mak4_count(MSG(id, mock_root, "sublayers")) == 0);
	CHECK(MSG(id, mock_root, "superlayer") == nil);
	sublayers = MSG(id, mock_floor, "sublayers");
	CHECK(mak4_count(sublayers) == 3 &&
	      mak4_at(sublayers, 0) == state.layer &&
	      mak4_at(sublayers, 1) == mock_hit &&
	      mak4_at(sublayers, 2) == mock_sep);

	/* All 11 DockBar triggers update state/siblings with 0 native work. */
	MSG1(void, mock_bar, "setFloorFrame:", CGRect,
	     CGRectMake(80.0, 0.0, 600.0, 64.0));
	CHECK(CGRectEqualToRect(state.frame,
	                        CGRectMake(0.0, -5.0, 600.0, 64.0)));
	CHECK(CGRectEqualToRect(MSG(CGRect, mock_hit, "frame"),
	                        CGRectMake(0.0, -10.0, 600.0, 69.0)));

	MSG1(void, mock_bar, "setFloorOrientation:", long, 1L);
	CHECK(state.orientation == 1 &&
	      CGRectEqualToRect(state.frame,
	                        CGRectMake(-5.0, 0.0, 600.0, 64.0)) &&
	      CGRectEqualToRect(MSG(CGRect, mock_hit, "frame"),
	                        CGRectMake(-10.0, 0.0, 605.0, 64.0)));

	MSG1(void, mock_bar, "setFloorOrientation:", long, 2L);
	CHECK(state.orientation == 2 &&
	      CGRectEqualToRect(state.frame,
	                        CGRectMake(5.0, 0.0, 600.0, 64.0)) &&
	      CGRectEqualToRect(MSG(CGRect, mock_hit, "frame"),
	                        CGRectMake(5.0, 0.0, 605.0, 64.0)));

	MSG1(void, mock_bar, "setFloorOrientation:", long, 0L);
	MSG1(void, mock_bar, "appearanceDidChange:", id, nil);
	MSG(void, mock_bar, "materialStyleChanged");
	MSG(void, mock_bar, "borderStyleChanged");
	MSG(void, mock_bar, "floorScaleFactorChanged");
	MSG(void, mock_bar, "floorDisplayReconfigured");
	MSG(void, mock_bar, "forceFloorLayout");
	MSG(void, mock_bar, "activateFloor");
	MSG(void, mock_bar, "maximumHDRHeadroomChanged");
	MSG2(void, mock_bar,
	     "iconAppearanceDidChange:glassOnlyNeedsToChange:", id, nil, BOOL,
	     YES);

	CHECK(produce_calls == 1 && sublayer_live == 0 && layout_calls >= 14);
	CHECK(appear_calls == 1 && mat_calls == 1 && border_calls == 1 &&
	      scale_calls == 1 && display_calls == 1 && hdr_calls == 1 &&
	      icon_calls == 1);

	/* Round-trip layout test succeeds with zero native production. */
	CHECK(run_cmd("test-layout", "assets/panel", &msg) == 0);
	CHECK(strstr(msg, "zero native floor production") != NULL);
	free(msg);
	CHECK(produce_calls == 1 && sublayer_live == 0);

	/* Negative verification guards catch any leaked native state. */
	check_negative_verify();
	CHECK(run_cmd("verify", "assets/panel", &msg) == 0);
	free(msg);

	/* Restore cleanly unpatches gate, reattaches root and rebuilds. */
	CHECK(run_cmd("restore", "assets/panel", &msg) == 0);
	CHECK(strstr(msg, "original Dock background restored") != NULL);
	free(msg);
	CHECK(!mak4_floor_producer_gated() && hooks_active(0) == 0);
	CHECK(trampoline_page[2] == 0x94000003u);
	CHECK(produce_calls == 2 && sublayer_live == 9);
	sublayers = MSG(id, mock_floor, "sublayers");
	CHECK(mak4_count(sublayers) == 3 &&
	      mak4_at(sublayers, 0) == mock_hit &&
	      mak4_at(sublayers, 1) == mock_root &&
	      mak4_at(sublayers, 2) == mock_sep);
	CHECK(mak4_count(MSG(id, mock_root, "sublayers")) == 4);

	/* Stock updates run native floor production again after restore. */
	MSG1(void, mock_bar, "setFloorFrame:", CGRect,
	     CGRectMake(60.0, 0.0, 540.0, 64.0));
	CHECK(produce_calls == 3 && ready_to_unload());

	CHECK(!munmap(trampoline_page, vm_page_size));
	objc_autoreleasePoolPop(pool);
	puts("PASS: Dock floor production retired, native layers disposed, "
	     "geometry preserved and clean restore rebuilt stock glass");
	return 0;
}
