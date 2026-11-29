#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <stdint.h>
#include <string.h>

#include "../src/dock/lifecycle.c"

extern id objc_alloc(Class class);

static unsigned initialized, destroyed, raw_destroyed;
static Ivar initialized_field;

static uint32_t mock_cid = 42;
static uint32_t last_mask, last_maskonly;
static void *last_region;
static unsigned mask_calls, maskonly_calls;

static uint32_t
mock_conn(void)
{
	return mock_cid;
}

static int
mock_orig_mask(uint32_t cid, uint32_t mask, void *region)
{
	(void)cid;
	mask_calls++;
	last_mask = mask;
	last_region = region;
	return 0;
}

static int
mock_orig_maskonly(uint32_t cid, uint32_t mask)
{
	(void)cid;
	maskonly_calls++;
	last_maskonly = mask;
	return 0;
}

static uint32_t
encode_bl(const uint32_t *from, const uint32_t *to)
{
	return 0x94000000u | ((uint32_t)(to - from) & 0x03ffffffu);
}

static uint32_t
encode_adrp(const uint32_t *from, uintptr_t target, uint32_t rd)
{
	int64_t pages = ((int64_t)(target & ~(uintptr_t)0xfffu) -
	                 (int64_t)((uintptr_t)from & ~(uintptr_t)0xfffu)) >>
	                12;

	return 0x90000000u | (((uint32_t)pages & 3u) << 29) |
	       ((((uint32_t)pages >> 2) & 0x7ffffu) << 5) | (rd & 31u);
}

static uint32_t
encode_ldr_x8(uintptr_t addr)
{
	uint32_t imm12 = (uint32_t)((addr & 0xfffu) >> 3);

	return 0xf9400108u | (imm12 << 10);
}

static uint32_t
encode_add_x8(uintptr_t addr)
{
	uint32_t imm12 = (uint32_t)(addr & 0xfffu);

	return 0x91000108u | (imm12 << 10);
}

static id
initialize_fixture(id self, SEL selector)
{
	(void)selector;
	*((char *)self + ivar_getOffset(initialized_field)) = 1;
	initialized++;
	return self;
}

static void
destroy_fixture(id self, SEL selector)
{
	struct objc_super super = { self, objc_getClass("NSObject") };

	if (!*((char *)self + ivar_getOffset(initialized_field)))
		raw_destroyed++;
	destroyed++;
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super,
	                                                        selector);
}

/* Mock Dock classes for D2 lifecycle verification */
static unsigned win_deallocs, win_inits, floor_deallocs, floor_inits;
static unsigned floor_activates, floor_inserts, tile_removals, layer_removals;
static unsigned dirty_calls, tracking_updates, space_adds, space_shows;
static unsigned next_wid = 100;
static uint32_t last_ordered_wid;
static int last_ordered_place = -1;
static unsigned order_calls;

static int
mock_order(uint32_t cid, uint32_t wid, int place, uint32_t rel)
{
	(void)cid;
	(void)rel;
	order_calls++;
	last_ordered_wid = wid;
	last_ordered_place = place;
	return 0;
}

static CFArrayRef
mock_runningapps(int session, CFIndex max, const void **k, const void **v)
{
	(void)session;
	(void)max;
	(void)k;
	(void)v;
	return NULL;
}

static void
mock_asnparts(CFTypeRef asn, unsigned int *hi, unsigned int *lo)
{
	(void)asn;
	*hi = 0;
	*lo = 0;
}

static id
mock_layer_init(id self, SEL sel)
{
	struct objc_super sup = { self,
	                          class_getSuperclass(object_getClass(self)) };

	(void)sel;
	self = ((id (*)(struct objc_super *, SEL))objc_msgSendSuper)(
		&sup, sel_registerName("init"));
	if (self) {
		Ivar subs = class_getInstanceVariable(object_getClass(self),
		                                      "_sublayers");

		if (subs)
			object_setIvar(self, subs,
			               MSG(id, CLS("NSMutableArray"), "new"));
	}
	return self;
}

static void
mock_layer_dealloc(id self, SEL sel)
{
	Ivar subs =
		class_getInstanceVariable(object_getClass(self), "_sublayers");
	id arr = subs ? object_getIvar(self, subs) : nil;
	struct objc_super sup = { self,
	                          class_getSuperclass(object_getClass(self)) };

	MSG(void, arr, "release");
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&sup, sel);
}

static id
mock_layer_sublayers(id self, SEL sel)
{
	Ivar subs =
		class_getInstanceVariable(object_getClass(self), "_sublayers");

	(void)sel;
	return subs ? object_getIvar(self, subs) : nil;
}

static void
mock_layer_insert(id self, SEL sel, id sub, unsigned int idx)
{
	id subs = mock_layer_sublayers(self, sel);
	Ivar parent_iv =
		class_getInstanceVariable(object_getClass(sub), "_superlayer");

	(void)idx;
	if (subs && sub)
		MSG1(void, subs, "addObject:", id, sub);
	if (parent_iv)
		memcpy((char *)sub + ivar_getOffset(parent_iv), &self,
		       sizeof(self));
}

static void
mock_layer_remove(id self, SEL sel)
{
	Ivar parent_iv = class_getInstanceVariable(object_getClass(self),
	                                           "_superlayer");
	id nil_p = nil;

	(void)sel;
	if (parent_iv)
		memcpy((char *)self + ivar_getOffset(parent_iv), &nil_p,
		       sizeof(nil_p));
}

static id
mock_floor_init(id self, SEL sel)
{
	self = mock_layer_init(self, sel);
	floor_inits++;
	return self;
}

static void
mock_floor_dealloc(id self, SEL sel)
{
	floor_deallocs++;
	mock_layer_dealloc(self, sel);
}

static id
mock_win_init(id self, SEL sel, CGRect f, uint32_t cid, uint32_t did,
              uint64_t tags, int lvl)
{
	struct objc_super sup = { self,
	                          class_getSuperclass(object_getClass(self)) };
	Ivar wid_iv, layer_iv;
	uint32_t wid;

	(void)sel;
	(void)f;
	(void)cid;
	(void)did;
	(void)tags;
	(void)lvl;
	self = ((id (*)(struct objc_super *, SEL))objc_msgSendSuper)(
		&sup, sel_registerName("init"));
	if (self) {
		win_inits++;
		wid = next_wid++;
		wid_iv = class_getInstanceVariable(object_getClass(self),
		                                   "_wid");
		layer_iv = class_getInstanceVariable(object_getClass(self),
		                                     "_layer");
		memcpy((char *)self + ivar_getOffset(wid_iv), &wid,
		       sizeof(wid));
		memcpy((char *)self + ivar_getOffset(layer_iv),
		       &(id){ MSG(id, CLS("CALayer"), "new") }, sizeof(id));
	}
	return self;
}

static void
mock_win_dealloc(id self, SEL sel)
{
	Ivar layer_iv =
		class_getInstanceVariable(object_getClass(self), "_layer");
	id layer = nil;
	struct objc_super sup = { self,
	                          class_getSuperclass(object_getClass(self)) };

	memcpy(&layer, (char *)self + ivar_getOffset(layer_iv), sizeof(layer));
	MSG(void, layer, "release");
	win_deallocs++;
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&sup, sel);
}

static uint32_t
mock_win_wid(id self, SEL sel)
{
	Ivar wid_iv = class_getInstanceVariable(object_getClass(self), "_wid");
	uint32_t wid = 0;

	(void)sel;
	memcpy(&wid, (char *)self + ivar_getOffset(wid_iv), sizeof(wid));
	return wid;
}

static id
mock_win_layer(id self, SEL sel)
{
	Ivar layer_iv =
		class_getInstanceVariable(object_getClass(self), "_layer");
	id layer = nil;

	(void)sel;
	memcpy(&layer, (char *)self + ivar_getOffset(layer_iv), sizeof(layer));
	return layer;
}

static CGRect
mock_disp_bounds(id self, SEL sel)
{
	(void)self;
	(void)sel;
	return CGRectMake(0, 0, 1440, 900);
}

static uint32_t
mock_disp_id(id self, SEL sel)
{
	(void)self;
	(void)sel;
	return 1;
}

static void
mock_space_add(id self, SEL sel, uint32_t wid, uint32_t cid)
{
	(void)self;
	(void)sel;
	(void)wid;
	(void)cid;
	space_adds++;
}

static void
mock_space_show(id self, SEL sel)
{
	(void)self;
	(void)sel;
	space_shows++;
}

static id
mock_tile_init_dock(id self, SEL sel, id d)
{
	struct objc_super sup = { self,
	                          class_getSuperclass(object_getClass(self)) };

	(void)sel;
	(void)d;
	return ((id (*)(struct objc_super *, SEL))objc_msgSendSuper)(
		&sup, sel_registerName("init"));
}

static id
mock_tile_init_psn_url(id self, SEL sel, id d, Psn psn, id u, id b)
{
	(void)psn;
	(void)u;
	(void)b;
	return mock_tile_init_dock(self, sel, d);
}

static id
mock_tile_init_proc(id self, SEL sel, id d, Psn psn, id u, id b, id n)
{
	(void)psn;
	(void)u;
	(void)b;
	(void)n;
	return mock_tile_init_dock(self, sel, d);
}

static id
mock_tile_init_folder(id self, SEL sel, id d, id pl, unsigned guid,
                      unsigned char st, unsigned char dl, unsigned char as,
                      unsigned char rc, unsigned char sh)
{
	(void)pl;
	(void)guid;
	(void)st;
	(void)dl;
	(void)as;
	(void)rc;
	(void)sh;
	return mock_tile_init_dock(self, sel, d);
}

static id
mock_tile_init_url(id self, SEL sel, id d, id u, id l, unsigned guid)
{
	(void)u;
	(void)l;
	(void)guid;
	return mock_tile_init_dock(self, sel, d);
}

static id
mock_tile_init_plist(id self, SEL sel, id d, id pl)
{
	(void)pl;
	return mock_tile_init_dock(self, sel, d);
}

static id
mock_drag_init(id self, SEL sel, CGRect f, id t, id disp, double px, double py)
{
	(void)f;
	(void)t;
	(void)disp;
	(void)px;
	(void)py;
	return mock_tile_init_dock(self, sel, nil);
}

static unsigned char
mock_tile_valid(id self, SEL sel)
{
	(void)self;
	(void)sel;
	return 1;
}

static void
mock_tile_set_recent(id self, SEL sel, unsigned char r)
{
	(void)self;
	(void)sel;
	(void)r;
}

static void
mock_tile_removed(id self, SEL sel)
{
	(void)self;
	(void)sel;
	tile_removals++;
}

static void
mock_tile_remove_layer(id self, SEL sel)
{
	(void)self;
	(void)sel;
	layer_removals++;
}

static void
mock_void_noop(id self, SEL sel)
{
	(void)self;
	(void)sel;
}

static void
mock_void_obj_noop(id self, SEL sel, id a)
{
	(void)self;
	(void)sel;
	(void)a;
}

static void
mock_void_obj_b_noop(id self, SEL sel, id a, unsigned char b)
{
	(void)self;
	(void)sel;
	(void)a;
	(void)b;
}

static void
mock_void_q_noop(id self, SEL sel, int64_t a)
{
	(void)self;
	(void)sel;
	(void)a;
}

static void
mock_void_rect_noop(id self, SEL sel, CGRect r)
{
	(void)self;
	(void)sel;
	(void)r;
}

static void
mock_void_dd_noop(id self, SEL sel, double a, double b)
{
	(void)self;
	(void)sel;
	(void)a;
	(void)b;
}

static void
mock_void_ptr_noop(id self, SEL sel, void *p)
{
	(void)self;
	(void)sel;
	(void)p;
}

static id
mock_ivar_get(id self, SEL sel)
{
	Ivar iv = class_getInstanceVariable(object_getClass(self),
	                                    sel_getName(sel));

	return iv ? object_getIvar(self, iv) : nil;
}

static void
mock_ivar_set(id self, SEL sel, id v)
{
	const char *name = sel_getName(sel);
	char key[64];
	size_t len;
	Ivar iv;

	if (strncmp(name, "set", 3))
		return;
	len = strlen(name + 3);
	if (!len || len >= sizeof(key))
		return;
	memcpy(key, name + 3, len);
	key[len - 1] = '\0';
	if (key[0] >= 'A' && key[0] <= 'Z')
		key[0] = (char)(key[0] - 'A' + 'a');
	iv = class_getInstanceVariable(object_getClass(self), key);
	if (iv)
		object_setIvar(self, iv, v);
}

static void
mock_set_fshown(id self, SEL sel, unsigned char v)
{
	(void)self;
	(void)sel;
	(void)v;
}

static unsigned char
mock_show_recents(id self, SEL sel)
{
	(void)self;
	(void)sel;
	return 0;
}

static int64_t
mock_show_recent_count(id self, SEL sel)
{
	(void)self;
	(void)sel;
	return 0;
}

static CGRect
mock_floor_frame(id self, SEL sel)
{
	(void)self;
	(void)sel;
	return CGRectMake(10, 20, 400, 60);
}

static void
mock_insert_floor(id self, SEL sel, id superlayer, int64_t idx)
{
	Ivar fl_iv =
		class_getInstanceVariable(object_getClass(self), "floorLayer");
	id fl = fl_iv ? object_getIvar(self, fl_iv) : nil;

	(void)sel;
	(void)idx;
	floor_inserts++;
	if (fl && superlayer)
		MSG2(void, superlayer, "insertSublayer:atIndex:", id, fl,
		     unsigned int, 0U);
}

static void
mock_activate_floor(id self, SEL sel)
{
	(void)self;
	(void)sel;
	floor_activates++;
}

static void
mock_make_dirty(id self, SEL sel)
{
	(void)self;
	(void)sel;
	dirty_calls++;
}

static void
mock_tracking(id self, SEL sel)
{
	(void)self;
	(void)sel;
	tracking_updates++;
}

static id
mock_lazy_tile(id self, SEL sel)
{
	const char *n = sel_getName(sel);
	Ivar iv = class_getInstanceVariable(object_getClass(self), n);
	id t;

	if (!iv)
		return nil;
	t = object_getIvar(self, iv);
	if (!t) {
		Class sep = objc_getClass("DOCKSeparatorTile");

		t = MSG1(id, MSG1(id, (id)sep, "allocWithZone:", void *, NULL),
		         "initWithDock:", id, self);
		object_setIvar(self, iv, t);
		MSG(id, t, "autorelease");
	}
	return t;
}

static void
mock_add_tile(id self, SEL sel, id t, id r)
{
	id arr = mock_ivar_get(self, sel_registerName("tiles"));

	(void)sel;
	(void)r;
	if (arr && t)
		MSG1(void, arr, "addObject:", id, t);
}

static void
mock_insert_tile(id self, SEL sel, id t, int64_t idx, id r)
{
	id arr = mock_ivar_get(self, sel_registerName("tiles"));

	(void)sel;
	(void)r;
	CHECK(idx >= 0 &&
	      (unsigned long)idx <= MSG(unsigned long, arr, "count"));
	MSG2(void, arr, "insertObject:atIndex:", id, t, unsigned long,
	     (unsigned long)idx);
}

static void
mock_replace_tile(id self, SEL sel, int64_t idx, id t, id r)
{
	(void)self;
	(void)sel;
	(void)idx;
	(void)t;
	(void)r;
}

static void
mock_move_tile(id self, SEL sel, id t, int64_t idx, id r)
{
	(void)self;
	(void)sel;
	(void)t;
	(void)idx;
	(void)r;
}

static void
mock_remove_tile_idx(id self, SEL sel, int64_t idx, id r)
{
	id arr = mock_ivar_get(self, sel_registerName("tiles"));

	(void)sel;
	(void)r;
	MSG1(void, arr, "removeObjectAtIndex:", unsigned long,
	     (unsigned long)idx);
}

static void
mock_remove_tiles_idxset(id self, SEL sel, id idxset, id r)
{
	id arr = mock_ivar_get(self, sel_registerName("tiles"));

	(void)sel;
	(void)r;
	MSG1(void, arr, "removeObjectsAtIndexes:", id, idxset);
}

static void
mock_remove_tiles_ident(id self, SEL sel, id obj, id r)
{
	id arr = mock_ivar_get(self, sel_registerName("tiles"));

	(void)sel;
	(void)r;
	MSG1(void, arr, "removeObjectIdenticalTo:", id, obj);
}

static uint64_t
mock_add_recent_sep(id self, SEL sel, uint64_t idx)
{
	(void)self;
	(void)sel;
	return idx;
}

static id
mock_create_app_tile(id self, SEL sel, id pl, unsigned char s,
                     unsigned char dl, unsigned char as, unsigned char rc,
                     unsigned char sh)
{
	(void)self;
	(void)sel;
	(void)pl;
	(void)s;
	(void)dl;
	(void)as;
	(void)rc;
	(void)sh;
	return nil;
}

static id
mock_create_other_tile(id self, SEL sel, id pl, unsigned char s,
                       unsigned char dl, unsigned char as)
{
	(void)self;
	(void)sel;
	(void)pl;
	(void)s;
	(void)dl;
	(void)as;
	return nil;
}

static unsigned long long
mock_add_process(id self, SEL sel, CFTypeRef asn, unsigned long long idx,
                 unsigned char ud, unsigned char al, unsigned char lk)
{
	(void)self;
	(void)sel;
	(void)asn;
	(void)ud;
	(void)al;
	(void)lk;
	return idx;
}

static void
add_m(Class cls, const char *name, IMP impl, const char *enc)
{
	CHECK(class_addMethod(cls, sel_registerName(name), impl, enc));
}

static void
add_tile_cls(const char *name, const char *init_sel, IMP init_imp,
             const char *init_enc)
{
	Class base = objc_getClass("NSObject");
	Class cls = objc_allocateClassPair(base, name, 0);

	CHECK(cls);
	add_m(cls, init_sel, init_imp, init_enc);
	add_m(cls, "willBeRemovedFromDock", (IMP)mock_tile_removed, "v16@0:8");
	add_m(cls, "removeLayer", (IMP)mock_tile_remove_layer, "v16@0:8");
	add_m(cls, "valid", (IMP)mock_tile_valid, "B16@0:8");
	add_m(cls, "setIsRecent:", (IMP)mock_tile_set_recent, "v20@0:8B16");
	objc_registerClassPair(cls);
}

static void
test_mask_stripping(void)
{
	int (*new_er)(void **) = dlsym(RTLD_DEFAULT, "CGSNewEmptyRegion");
	int (*rel_er)(void *) = dlsym(RTLD_DEFAULT, "CGSReleaseRegion");
	void *er = NULL;
	id reg_a = MSG(id, CLS("NSObject"), "new");
	id reg_b = MSG(id, CLS("NSObject"), "new");
	uint32_t non_mouse = 0x60004400u;
	uint32_t all_bits = non_mouse | STRIP_MOUSE_MASK;

	CHECK(new_er && rel_er && !new_er(&er) && er);
	connection = mock_conn;
	originalmask = mock_orig_mask;
	originalmaskonly = mock_orig_maskonly;
	releaseregion = rel_er;
	empty_region = er;
	__atomic_store_n(&active, 0, __ATOMIC_RELEASE);

	CHECK(!maskregioncall(mock_cid, all_bits, reg_a));
	CHECK(captured_mask && native_mask == all_bits &&
	      native_region == reg_a && last_mask == all_bits &&
	      last_region == reg_a && dock_lifecycle_regions() == 0);

	__atomic_store_n(&active, 1, __ATOMIC_RELEASE);
	CHECK(!maskregioncall(mock_cid, all_bits, reg_b));
	CHECK(dock_lifecycle_regions() == 1 && last_mask == non_mouse &&
	      last_region == er && last_region != reg_b &&
	      native_mask == all_bits && native_region == reg_b);

	CHECK(!maskonlycall(mock_cid, all_bits));
	CHECK(dock_lifecycle_regions() == 2 && last_maskonly == non_mouse &&
	      native_mask == all_bits);

	CHECK(!maskregioncall(mock_cid + 1, all_bits, reg_a));
	CHECK(last_mask == all_bits && dock_lifecycle_regions() == 2);

	__atomic_store_n(&active, 0, __ATOMIC_RELEASE);
	clear_mask_state();
	release_empty_region();
	MSG(void, reg_a, "release");
	MSG(void, reg_b, "release");
}

static void
test_floor_init_decoder(void)
{
	static ptrdiff_t syn_off = 0x1238;
	static const int syn_witness[2] = { 7, 9 };
	static uint32_t syn_code[64];
	uint32_t *thunk = &syn_code[0];
	uint32_t *body = &syn_code[16];
	uint32_t *floor_ctor = &syn_code[48];
	FloorInit fn;

	memset(syn_code, 0, sizeof(syn_code));
	thunk[0] = 0xd503237fu;
	thunk[1] = encode_bl(&thunk[1], body);
	thunk[2] = 0xd65f0fffu;
	body[0] = encode_bl(&body[0], floor_ctor);
	body[1] = encode_adrp(&body[1], (uintptr_t)&syn_off, 8);
	body[2] = encode_ldr_x8((uintptr_t)&syn_off);
	body[3] = 0x8b0802e9u;
	body[4] = encode_adrp(&body[4], (uintptr_t)syn_witness, 8);
	body[5] = encode_add_x8((uintptr_t)syn_witness);
	body[6] = 0xa9002120u;

	fn = decode_floor_init(thunk, syn_code, syn_code + 64, syn_off,
	                       syn_witness);
	CHECK(fn && ptrauth_strip((void *)fn, ptrauth_key_asia) == floor_ctor);
	CHECK(!decode_floor_init(thunk, syn_code, syn_code + 64, syn_off + 8,
	                         syn_witness));
	CHECK(!decode_floor_init(thunk, syn_code, syn_code + 64, syn_off,
	                         &syn_witness[1]));
	body[6] = 0xd503201fu;
	CHECK(!decode_floor_init(thunk, syn_code, syn_code + 64, syn_off,
	                         syn_witness));
}

static Class
register_mock_classes(void)
{
	Class ns = objc_getClass("NSObject");
	Class layer_cls = objc_getClass("CALayer");
	Class bar_cls, win_cls, disp_cls, space_cls, bg_cls, wtile_cls,
		lbl_cls;

	if (!layer_cls) {
		layer_cls = objc_allocateClassPair(ns, "CALayer", 0);
		CHECK(layer_cls);
		CHECK(class_addIvar(layer_cls, "_sublayers", sizeof(id), 3,
		                    "@") &&
		      class_addIvar(layer_cls, "_superlayer", sizeof(id), 3,
		                    "@"));
		add_m(layer_cls, "init", (IMP)mock_layer_init, "@16@0:8");
		add_m(layer_cls, "dealloc", (IMP)mock_layer_dealloc,
		      "v16@0:8");
		add_m(layer_cls, "sublayers", (IMP)mock_layer_sublayers,
		      "@16@0:8");
		add_m(layer_cls,
		      "insertSublayer:atIndex:", (IMP)mock_layer_insert,
		      "v28@0:8@16I24");
		add_m(layer_cls, "removeFromSuperlayer",
		      (IMP)mock_layer_remove, "v16@0:8");
		add_m(layer_cls,
		      "setAllowsGroupBlending:", (IMP)mock_set_fshown,
		      "v20@0:8B16");
		objc_registerClassPair(layer_cls);
	}
	floor_cls = objc_allocateClassPair(
		layer_cls, "_TtC8DockCore16ModernFloorLayer", 0);
	CHECK(floor_cls);
	add_m(floor_cls, "init", (IMP)mock_floor_init, "@16@0:8");
	add_m(floor_cls, "dealloc", (IMP)mock_floor_dealloc, "v16@0:8");
	objc_registerClassPair(floor_cls);

	win_cls = objc_allocateClassPair(ns, "WALayerKitWindow", 0);
	CHECK(win_cls &&
	      class_addIvar(win_cls, "_wid", sizeof(uint32_t), 2, "I") &&
	      class_addIvar(win_cls, "_layer", sizeof(id), 3, "@"));
	add_m(win_cls, "initWithFrame:connection:display:tags:level:",
	      (IMP)mock_win_init,
	      "@68@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16I48I52Q56i64");
	add_m(win_cls, "dealloc", (IMP)mock_win_dealloc, "v16@0:8");
	add_m(win_cls, "wid", (IMP)mock_win_wid, "I16@0:8");
	add_m(win_cls, "layer", (IMP)mock_win_layer, "@16@0:8");
	objc_registerClassPair(win_cls);

	disp_cls = objc_allocateClassPair(ns, "MAK4MockDisplay", 0);
	CHECK(disp_cls);
	add_m(disp_cls, "screenBoundsIncludingMenuBar", (IMP)mock_disp_bounds,
	      "{CGRect={CGPoint=dd}{CGSize=dd}}16@0:8");
	add_m(disp_cls, "identifier", (IMP)mock_disp_id, "I16@0:8");
	objc_registerClassPair(disp_cls);

	space_cls = objc_allocateClassPair(ns, "MAK4MockSpace", 0);
	CHECK(space_cls);
	add_m(space_cls, "addWindow:usingConnection:", (IMP)mock_space_add,
	      "v24@0:8I16I20");
	add_m(space_cls, "show", (IMP)mock_space_show, "v16@0:8");
	objc_registerClassPair(space_cls);

	bg_cls = objc_allocateClassPair(ns, "BackgroundEventsController", 0);
	CHECK(bg_cls);
	add_m(bg_cls, "setMaskWithCachedShape:", (IMP)mock_space_show,
	      "v20@0:8I16");
	objc_registerClassPair(bg_cls);

	add_tile_cls("DOCKFileTile", "initWithDock:psn:url:bookmark:",
	             (IMP)mock_tile_init_psn_url,
	             "@48@0:8@16{CPSProcessSerNum=II}24@32@40");
	add_tile_cls("DOCKProcessTile", "initWithDock:psn:url:bookmark:name:",
	             (IMP)mock_tile_init_proc,
	             "@56@0:8@16{CPSProcessSerNum=II}24@32@40@48");
	add_tile_cls("DOCKFolderTile",
	             "initWithDock:plist:GUID:isStatic:differentLocalization:"
	             "anyStaticsEver:regionCodeChanged:systemHiddenChanged:",
	             (IMP)mock_tile_init_folder,
	             "@56@0:8@16@24I32B36B40B44B48B52");
	add_tile_cls("DOCKURLTile",
	             "initWithDock:url:label:GUID:", (IMP)mock_tile_init_url,
	             "@44@0:8@16@24@32I40");
	add_tile_cls("DOCKSpacerTile",
	             "initWithDock:", (IMP)mock_tile_init_dock, "@24@0:8@16");
	add_tile_cls("DOCKSmartFolderTile",
	             "initWithDock:plist:", (IMP)mock_tile_init_plist,
	             "@32@0:8@16@24");
	add_tile_cls("DOCKScreenSharingTile",
	             "initWithDock:plist:", (IMP)mock_tile_init_plist,
	             "@32@0:8@16@24");
	add_tile_cls("DockWindowCopy",
	             "initWithDock:", (IMP)mock_tile_init_dock, "@24@0:8@16");
	add_tile_cls("TileDragWindow",
	             "initWithFrame:tile:display:press:", (IMP)mock_drag_init,
	             "@80@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16@48@56"
	             "{DOCKTilePress=dd}64");
	add_tile_cls("DOCKSeparatorTile",
	             "initWithDock:", (IMP)mock_tile_init_dock, "@24@0:8@16");

	wtile_cls = objc_allocateClassPair(ns, "DOCKWindowTile", 0);
	CHECK(wtile_cls);
	add_m(wtile_cls, "willBeRemovedFromDock", (IMP)mock_tile_removed,
	      "v16@0:8");
	add_m(wtile_cls, "removeLayer", (IMP)mock_tile_remove_layer,
	      "v16@0:8");
	objc_registerClassPair(wtile_cls);

	lbl_cls = objc_allocateClassPair(ns, "DOCKLabelLayer", 0);
	CHECK(lbl_cls);
	add_m(lbl_cls, "detach", (IMP)mock_void_noop, "v16@0:8");
	objc_registerClassPair(lbl_cls);

	bar_cls = objc_allocateClassPair(ns, "DockBar", 0);
	CHECK(bar_cls &&
	      class_addIvar(bar_cls, "floorLayer", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "fLastBarRect", sizeof(CGRect), 3,
	                    "{CGRect={CGPoint=dd}{CGSize=dd}}") &&
	      class_addIvar(bar_cls, "barOrientation", sizeof(int64_t), 3,
	                    "q") &&
	      class_addIvar(bar_cls, "window", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "windowCopy", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "tileDragWindow", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "display", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "space", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "backgroundEventsController", sizeof(id),
	                    3, "@") &&
	      class_addIvar(bar_cls, "labelLayer", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "writeTimer", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "fTileGUIDS", sizeof(CFTypeRef), 3,
	                    "^{__CFSet=}") &&
	      class_addIvar(bar_cls, "tiles", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "tilesToDelete", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "freeTiles", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "miniWindowTiles", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "trashTile", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "desktopTile", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "separatorTile", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "continuityTile", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "dummyTile", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "recentSeparatorTile", sizeof(id), 3,
	                    "@") &&
	      class_addIvar(bar_cls, "menuTile", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "rollTile", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "currentDraggedTile", sizeof(id), 3,
	                    "@") &&
	      class_addIvar(bar_cls, "currentSprungTile", sizeof(id), 3,
	                    "@") &&
	      class_addIvar(bar_cls, "currentOverTile", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "pressScaleTile", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "externalFishTile", sizeof(id), 3, "@") &&
	      class_addIvar(bar_cls, "appsDockletTile", sizeof(id), 3, "@"));

	add_m(bar_cls, "makeDirty", (IMP)mock_make_dirty, "v16@0:8");
	add_m(bar_cls, "floorFrame", (IMP)mock_floor_frame,
	      "{CGRect={CGPoint=dd}{CGSize=dd}}16@0:8");
	add_m(bar_cls, "setFloorFrame:", (IMP)mock_void_rect_noop,
	      "v48@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16");
	add_m(bar_cls, "setFloorOrientation:", (IMP)mock_void_q_noop,
	      "v24@0:8q16");
	add_m(bar_cls, "setFloorGlobalSeparatorPosition:recentPosition:",
	      (IMP)mock_void_dd_noop, "v32@0:8d16d24");
	add_m(bar_cls, "forceFloorLayout", (IMP)mock_void_noop, "v16@0:8");
	add_m(bar_cls, "addFloorRecentSeparator", (IMP)mock_void_noop,
	      "v16@0:8");
	add_m(bar_cls, "removeFloorRecentSeparator", (IMP)mock_void_noop,
	      "v16@0:8");
	add_m(bar_cls, "activateFloor", (IMP)mock_activate_floor, "v16@0:8");
	add_m(bar_cls, "floorDisplayReconfigured", (IMP)mock_void_noop,
	      "v16@0:8");
	add_m(bar_cls, "floorScaleFactorChanged", (IMP)mock_void_noop,
	      "v16@0:8");
	add_m(bar_cls, "maximumHDRHeadroomChanged", (IMP)mock_void_noop,
	      "v16@0:8");
	add_m(bar_cls, "materialStyleChanged", (IMP)mock_void_noop, "v16@0:8");
	add_m(bar_cls, "borderStyleChanged", (IMP)mock_void_noop, "v16@0:8");
	add_m(bar_cls,
	      "insertFloorIntoSuperlayer:atIndex:", (IMP)mock_insert_floor,
	      "v32@0:8@16q24");
	add_m(bar_cls, "appearanceDidChange:", (IMP)mock_void_obj_noop,
	      "v24@0:8@16");
	add_m(bar_cls, "iconAppearanceDidChange:glassOnlyNeedsToChange:",
	      (IMP)mock_void_obj_b_noop, "v28@0:8@16B24");
	add_m(bar_cls, "trashTile", (IMP)mock_lazy_tile, "@16@0:8");
	add_m(bar_cls, "desktopTile", (IMP)mock_lazy_tile, "@16@0:8");
	add_m(bar_cls, "separatorTile", (IMP)mock_lazy_tile, "@16@0:8");
	add_m(bar_cls, "continuityTile", (IMP)mock_lazy_tile, "@16@0:8");
	add_m(bar_cls, "dummyTile", (IMP)mock_lazy_tile, "@16@0:8");
	add_m(bar_cls, "addTile:forReason:", (IMP)mock_add_tile,
	      "v32@0:8@16@24");
	add_m(bar_cls, "insertTile:atIndex:forReason:", (IMP)mock_insert_tile,
	      "v40@0:8@16q24@32");
	add_m(bar_cls,
	      "replaceTileAtIndex:withTile:forReason:", (IMP)mock_replace_tile,
	      "v40@0:8q16@24@32");
	add_m(bar_cls,
	      "moveTileIdenticalTo:toIndex:forReason:", (IMP)mock_move_tile,
	      "v40@0:8@16q24@32");
	add_m(bar_cls,
	      "removeTileAtIndex:forReason:", (IMP)mock_remove_tile_idx,
	      "v32@0:8q16@24");
	add_m(bar_cls,
	      "removeTilesAtIndexes:forReason:", (IMP)mock_remove_tiles_idxset,
	      "v32@0:8@16@24");
	add_m(bar_cls, "removeTilesIdenticalTo:forReason:",
	      (IMP)mock_remove_tiles_ident, "v32@0:8@16@24");
	add_m(bar_cls, "addRecentSeparatorAtIndexIfNecessary:",
	      (IMP)mock_add_recent_sep, "Q24@0:8Q16");
	add_m(bar_cls, "updateDigTrackingRects", (IMP)mock_tracking,
	      "v16@0:8");
	add_m(bar_cls, "updateDigTrackingRectsDeferred", (IMP)mock_void_noop,
	      "v16@0:8");
	add_m(bar_cls,
	      "showAllWindowsWithTransaction:", (IMP)mock_void_ptr_noop,
	      "v24@0:8^{_SLSTransaction=}16");
	add_m(bar_cls, "showAllWindowsIfNecessaryWithTransaction:",
	      (IMP)mock_void_ptr_noop, "v24@0:8^{_SLSTransaction=}16");
	add_m(bar_cls, "window", (IMP)mock_ivar_get, "@16@0:8");
	add_m(bar_cls, "windowCopy", (IMP)mock_ivar_get, "@16@0:8");
	add_m(bar_cls, "setWindowCopy:", (IMP)mock_ivar_set, "v24@0:8@16");
	add_m(bar_cls, "tileDragWindow", (IMP)mock_ivar_get, "@16@0:8");
	add_m(bar_cls, "setTileDragWindow:", (IMP)mock_ivar_set, "v24@0:8@16");
	add_m(bar_cls, "display", (IMP)mock_ivar_get, "@16@0:8");
	add_m(bar_cls, "space", (IMP)mock_ivar_get, "@16@0:8");
	add_m(bar_cls, "backgroundEventsController", (IMP)mock_ivar_get,
	      "@16@0:8");
	add_m(bar_cls, "labelLayer", (IMP)mock_ivar_get, "@16@0:8");
	add_m(bar_cls, "writeTimer", (IMP)mock_ivar_get, "@16@0:8");
	add_m(bar_cls, "setWriteTimer:", (IMP)mock_ivar_set, "v24@0:8@16");
	add_m(bar_cls, "fTileGUIDS", (IMP)mock_ivar_get, "^{__CFSet=}16@0:8");
	add_m(bar_cls, "tiles", (IMP)mock_ivar_get, "@16@0:8");
	add_m(bar_cls, "tilesToDelete", (IMP)mock_ivar_get, "@16@0:8");
	add_m(bar_cls, "freeTiles", (IMP)mock_ivar_get, "@16@0:8");
	add_m(bar_cls, "miniWindowTiles", (IMP)mock_ivar_get, "@16@0:8");
	add_m(bar_cls, "setTrashTile:", (IMP)mock_ivar_set, "v24@0:8@16");
	add_m(bar_cls, "setDesktopTile:", (IMP)mock_ivar_set, "v24@0:8@16");
	add_m(bar_cls, "setSeparatorTile:", (IMP)mock_ivar_set, "v24@0:8@16");
	add_m(bar_cls, "setContinuityTile:", (IMP)mock_ivar_set, "v24@0:8@16");
	add_m(bar_cls, "setDummyTile:", (IMP)mock_ivar_set, "v24@0:8@16");
	add_m(bar_cls, "recentSeparatorTile", (IMP)mock_ivar_get, "@16@0:8");
	add_m(bar_cls, "setRecentSeparatorTile:", (IMP)mock_ivar_set,
	      "v24@0:8@16");
	add_m(bar_cls, "setMenuTile:", (IMP)mock_ivar_set, "v24@0:8@16");
	add_m(bar_cls, "setRollTile:", (IMP)mock_ivar_set, "v24@0:8@16");
	add_m(bar_cls, "setCurrentDraggedTile:", (IMP)mock_ivar_set,
	      "v24@0:8@16");
	add_m(bar_cls, "setCurrentSprungTile:", (IMP)mock_ivar_set,
	      "v24@0:8@16");
	add_m(bar_cls, "setCurrentOverTile:", (IMP)mock_ivar_set,
	      "v24@0:8@16");
	add_m(bar_cls, "setPressScaleTile:", (IMP)mock_ivar_set, "v24@0:8@16");
	add_m(bar_cls, "setExternalFishTile:", (IMP)mock_ivar_set,
	      "v24@0:8@16");
	add_m(bar_cls, "setAppsDockletTile:", (IMP)mock_ivar_set,
	      "v24@0:8@16");
	add_m(bar_cls, "setFBarWindowShown:", (IMP)mock_set_fshown,
	      "v20@0:8B16");
	add_m(bar_cls, "setFBarWindowNeedsToBeShown:", (IMP)mock_set_fshown,
	      "v20@0:8B16");
	add_m(bar_cls, "showRecents", (IMP)mock_show_recents, "B16@0:8");
	add_m(bar_cls, "showRecentCount", (IMP)mock_show_recent_count,
	      "q16@0:8");
	add_m(bar_cls,
	      "createAppTileFromPlist:isStatic:differentLocalization:"
	      "anyStaticsEver:regionCodeChanged:systemHiddenChanged:",
	      (IMP)mock_create_app_tile, "@44@0:8@16B24B28B32B36B40");
	add_m(bar_cls,
	      "createOtherTileFromPlist:isStatic:differentLocalization:"
	      "anyStaticsEver:",
	      (IMP)mock_create_other_tile, "@36@0:8@16B24B28B32");
	add_m(bar_cls,
	      "addProcessForASN:separatorIndex:updateDirect:atLaunch:"
	      "isLocked:",
	      (IMP)mock_add_process, "Q44@0:8@16Q24B32B36B40");
	objc_registerClassPair(bar_cls);
	return bar_cls;
}

static void
set_ivar_obj(id obj, const char *name, id val)
{
	Ivar iv = class_getInstanceVariable(object_getClass(obj), name);

	CHECK(iv);
	object_setIvar(obj, iv, val);
}

static void
test_bar_disposal_and_restore(void)
{
	Class bar_cls = register_mock_classes();
	id bar = MSG(id, bar_cls, "new");
	id disp = MSG(id, CLS("MAK4MockDisplay"), "new");
	id space = MSG(id, CLS("MAK4MockSpace"), "new");
	id bg = MSG(id, CLS("BackgroundEventsController"), "new");
	id lbl = MSG(id, CLS("DOCKLabelLayer"), "new");
	id w = ((id (*)(id, SEL, CGRect, uint32_t, uint32_t, uint64_t,
	                int))objc_msgSend)(
		MSG1(id, CLS("WALayerKitWindow"), "allocWithZone:", void *,
		     NULL),
		sel_registerName(
			"initWithFrame:connection:display:tags:level:"),
		CGRectZero, mock_cid, 1U, 0x20000000000ULL, 0x14);
	id copy = MSG(id, CLS("DockWindowCopy"), "new");
	id drag = MSG(id, CLS("TileDragWindow"), "new");
	id fl = MSG(id, floor_cls, "new");
	id t_arr = MSG(id, CLS("NSMutableArray"), "new");
	id del_arr = MSG(id, CLS("NSMutableArray"), "new");
	id free_arr = MSG(id, CLS("NSMutableArray"), "new");
	id mini_arr = MSG(id, CLS("NSMutableArray"), "new");
	Psn f1_psn = { 0, 1 };
	id f1 = ((id (*)(id, SEL, id, Psn, id, id))objc_msgSend)(
		MSG1(id, CLS("DOCKFileTile"), "allocWithZone:", void *, NULL),
		sel_registerName("initWithDock:psn:url:bookmark:"), bar,
		f1_psn, nil, nil);
	id p1 = MSG(id, CLS("DOCKProcessTile"), "new");
	id w1 = MSG(id, CLS("DOCKWindowTile"), "new");
	CFMutableSetRef guids = CFSetCreateMutable(NULL, 0, NULL);
	dispatch_source_t timer = dispatch_source_create(
		DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
	const char *err = NULL;
	unsigned i;
	uint32_t old_wid;

	CFSetAddValue(guids, (const void *)1);
	dispatch_resume(timer);
	MSG1(void, t_arr, "addObject:", id, f1);
	MSG1(void, t_arr, "addObject:", id, p1);
	MSG1(void, t_arr, "addObject:", id, w1);
	MSG1(void, mini_arr, "addObject:", id, w1);
	MSG1(void, del_arr, "addObject:", id, f1);
	MSG1(void, free_arr, "addObject:", id, p1);

	dock = bar;
	floor_layer = class_getInstanceVariable(bar_cls, "floorLayer");
	bar_rect = class_getInstanceVariable(bar_cls, "fLastBarRect");
	bar_orientation = class_getInstanceVariable(bar_cls, "barOrientation");
	bar_window = class_getInstanceVariable(bar_cls, "window");
	window_cls = objc_getClass("WALayerKitWindow");
	sep_cls = objc_getClass("DOCKSeparatorTile");
	connection = mock_conn;
	originalorder = mock_order;
	runningapps = mock_runningapps;
	asnparts = mock_asnparts;
	applicationtype = (const void **)&err;
	foregroundtype = (const void **)&err;

	set_ivar_obj(bar, "floorLayer", fl);
	set_ivar_obj(bar, "window", w);
	set_ivar_obj(bar, "windowCopy", copy);
	set_ivar_obj(bar, "tileDragWindow", drag);
	set_ivar_obj(bar, "display", disp);
	set_ivar_obj(bar, "space", space);
	set_ivar_obj(bar, "backgroundEventsController", bg);
	set_ivar_obj(bar, "labelLayer", lbl);
	set_ivar_obj(bar, "writeTimer", (id)timer);
	memcpy((char *)bar + ivar_getOffset(class_getInstanceVariable(
				     bar_cls, "fTileGUIDS")),
	       &guids, sizeof(guids));
	set_ivar_obj(bar, "tiles", t_arr);
	set_ivar_obj(bar, "tilesToDelete", del_arr);
	set_ivar_obj(bar, "freeTiles", free_arr);
	set_ivar_obj(bar, "miniWindowTiles", mini_arr);
	set_ivar_obj(bar, "trashTile", f1);
	set_ivar_obj(bar, "desktopTile", p1);
	set_ivar_obj(bar, "separatorTile", f1);

	for (i = 0; i < NHOOKS; i++) {
		Class hc = objc_getClass(hooks[i].class);

		hooks[i].method =
			dock_method(hc, hooks[i].selector, hooks[i].encoding);
		CHECK(hooks[i].method);
		hooks[i].metaclass = object_getClass((id)hc);
		hooks[i].method = class_getClassMethod(
			hc, sel_registerName("allocWithZone:"));
		CHECK(hooks[i].method &&
		      !strcmp(method_getTypeEncoding(hooks[i].method),
		              "@24@0:8^{_NSZone=}16"));
		hooks[i].original = method_getImplementation(hooks[i].method);
	}
	CHECK(!prepare_methods(bar_cls, &err));
	old_wid = windowid(w);

	MSG(void, f1, "release");
	MSG(void, p1, "release");
	MSG(void, w1, "release");
	dispatch_release(timer);

	__atomic_store_n(&tiles, 0, __ATOMIC_RELAXED);
	dispose_native();
	MSG(void, copy, "release");
	MSG(void, drag, "release");

	CHECK(dock_lifecycle_retired() && !bar_window_get() && !floorlayer());
	CHECK(win_deallocs == 1 && floor_deallocs == 1 && order_calls == 1 &&
	      last_ordered_wid == old_wid && last_ordered_place == 0);
	CHECK(tile_removals == 2 && layer_removals == 3);
	CHECK(!MSG(unsigned long, t_arr, "count") &&
	      !MSG(unsigned long, del_arr, "count") &&
	      !MSG(unsigned long, free_arr, "count") &&
	      MSG(unsigned long, mini_arr, "count") == 1);
	CHECK(CFSetGetCount(guids) == 0 && !object(bar, "writeTimer") &&
	      !dirty_calls);

	/* Verify retired floor/lazy/mutator/allocator hooks are safe no-ops */
	CHECK(!objc_alloc(objc_getClass("DOCKProcessTile")) &&
	      !objc_alloc(objc_getClass("DOCKFolderTile")) &&
	      !objc_alloc(objc_getClass("DOCKURLTile")) &&
	      !objc_alloc(objc_getClass("DOCKSpacerTile")) &&
	      !objc_alloc(objc_getClass("DOCKSmartFolderTile")) &&
	      !objc_alloc(objc_getClass("DOCKScreenSharingTile")) &&
	      !objc_alloc(objc_getClass("DockWindowCopy")) &&
	      !objc_alloc(objc_getClass("TileDragWindow")) &&
	      dock_lifecycle_tiles() == 8);
	CHECK(CGRectEqualToRect(MSG(CGRect, bar, "floorFrame"), CGRectZero));
	send(bar, "makeDirty");
	send(bar, "forceFloorLayout");
	send(bar, "activateFloor");
	MSG1(void, bar, "setFloorOrientation:", int64_t, 0);
	CHECK(!object(bar, "trashTile") && !object(bar, "desktopTile") &&
	      !object(bar, "separatorTile") &&
	      !object(bar, "continuityTile") && !object(bar, "dummyTile"));
	MSG3(void, bar, "insertTile:atIndex:forReason:", id, nil, int64_t, -1,
	     id, STR("noop"));
	MSG2(void, bar, "removeTilesIdenticalTo:forReason:", id, w1, id,
	     STR("noop"));
	CHECK(MSG1(uint64_t, bar, "addRecentSeparatorAtIndexIfNecessary:",
	           uint64_t, 5ULL) == 5ULL);
	CHECK(!dirty_calls && floor_activates == 0 && floor_inserts == 0);

	/* Restore window, floorLayer, and tiles */
	restore_native(0);
	__atomic_store_n(&active, 0, __ATOMIC_RELEASE);
	CHECK(!dock_lifecycle_retired() && !dirty_calls);
	CHECK(win_inits == 2 && bar_window_get() &&
	      windowid(bar_window_get()) != old_wid);
	CHECK(floor_inits == 2 && floorlayer() && floor_inserts == 1 &&
	      floor_activates == 1 && space_adds == 1 && space_shows == 1);
	/* desktopTile + separatorTile + miniWindowTiles(1) + trashTile */
	CHECK(MSG(unsigned long, t_arr, "count") == 4 &&
	      array_contains_identical(t_arr, w1));
	send(bar, "makeDirty");
	CHECK(dirty_calls == 1);

	/* Verify restored allocators work again and cleanup cleanly */
	w = bar_window_get();
	fl = floorlayer();
	bar_window_set(nil);
	set_floor_layer(nil);
	MSG(void, w, "release");
	MSG(void, fl, "release");
	CHECK(win_deallocs == 2 && floor_deallocs == 2);
	CFRelease(guids);
	MSG(void, t_arr, "release");
	MSG(void, del_arr, "release");
	MSG(void, free_arr, "release");
	MSG(void, mini_arr, "release");
	MSG(void, disp, "release");
	MSG(void, space, "release");
	MSG(void, bg, "release");
	MSG(void, lbl, "release");
	MSG(void, bar, "release");
	dock = nil;
}

int
main(void)
{
	id pool = MSG(id, CLS("NSAutoreleasePool"), "new"), object, unrelated;
	Class cls = objc_allocateClassPair(objc_getClass("NSObject"),
	                                   "MAK4DockAllocationFixture", 0);
	Class child;
	struct hook hook = { 0 };
	unsigned i;

	CHECK(cls && class_addIvar(cls, "initialized", 1, 0, "c") &&
	      class_addMethod(cls, sel_registerName("init"),
	                      (IMP)initialize_fixture, "@16@0:8") &&
	      class_addMethod(cls, sel_registerName("dealloc"),
	                      (IMP)destroy_fixture, "v16@0:8"));
	objc_registerClassPair(cls);
	initialized_field = class_getInstanceVariable(cls, "initialized");
	child = objc_allocateClassPair(cls, "MAK4DockAllocationChild", 0);
	CHECK(child);
	objc_registerClassPair(child);
	hook.metaclass = object_getClass((id)cls);
	hook.method =
		class_getClassMethod(cls, sel_registerName("allocWithZone:"));
	CHECK(hook.method && !strcmp(method_getTypeEncoding(hook.method),
	                             "@24@0:8^{_NSZone=}16"));
	hook.original = method_getImplementation(hook.method);
	hook.replacement = (IMP)refuseallocation;
	for (i = 0; i < 4; i++) {
		installallocation(&hook);
		CHECK(!objc_alloc(cls) && !MSG(id, (id)cls, "alloc") &&
		      !MSG1(id, (id)cls, "allocWithZone:", void *, NULL) &&
		      !objc_alloc(child) && !MSG(id, (id)cls, "new") &&
		      !initialized && !destroyed && !raw_destroyed);
		unrelated = MSG(id, CLS("NSObject"), "new");
		CHECK(unrelated);
		MSG(void, unrelated, "release");
		method_setImplementation(hook.method, hook.original);
	}
	CHECK(dock_lifecycle_tiles() == 20);
	object = MSG(id, objc_alloc(cls), "init");
	CHECK(object && initialized == 1);
	MSG(void, object, "release");
	CHECK(destroyed == 1 && !raw_destroyed);

	test_mask_stripping();
	test_floor_init_decoder();
	test_bar_disposal_and_restore();

	CHECK(!dispatch_group_wait(mak4_calls(), DISPATCH_TIME_NOW));
	MSG(void, pool, "drain");
	puts("PASS: Dock allocation gates, selective mask/empty region, "
	     "floor decoder and tile/floor/window lifecycle pass");
	return 0;
}
