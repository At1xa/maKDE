#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <stdint.h>
#include <string.h>

#include "../src/dock/lifecycle.c"

#define UN __attribute__((unused))
#define K(s) objc_getClass(s)
#define NEW(c) MID((id)(c), "new")
#define SUP_I(s, c)                                            \
        ((id (*)(struct objc_super *, SEL))objc_msgSendSuper)( \
                &(struct objc_super){ s, c }, sel_registerName("init"))
#define SUP_V(s, c, sel)                                         \
        ((void (*)(struct objc_super *, SEL))objc_msgSendSuper)( \
                &(struct objc_super){ s, c }, sel)
#define TILES(s) mock_iv_get(s, sel_registerName("tiles"))
#define IV(c, n) class_getInstanceVariable(c, n)
#define RET_FN(R, n, val)             \
        static R n(id s UN, SEL c UN) \
        {                             \
                return (val);         \
        }

extern id objc_alloc(Class);

static unsigned initd, destd, raw_destd, ord_calls, w_deal, w_init, fl_deal;
static unsigned fl_init, fl_act, fl_ins, t_rem, l_rem, dirty, trk_upd, sp_add;
static unsigned sp_show, next_wid = 100, sw_calls, sw_seen, sw_deallocs;
static unsigned sw_rest_seen;
static id sw_test_bar;
static void (*sw_orig_dealloc)(id, SEL);
static CFStringRef sw_disp_key = CFSTR("LSDisplayName"),
		   sw_path_key = CFSTR("LSBundlePath");
static CGImageRef sw_cg_img;
static Ivar init_iv;
static uint32_t mcid = 42, l_mask, l_maskonly, l_wid;
static void *l_reg;
static int l_place = -1;

struct mspec {
	const char *sel;
	IMP imp;
	const char *enc;
};

static uint32_t
mock_conn(void)
{
	return mcid;
}
static int
mock_orig_mask(uint32_t c UN, uint32_t m, void *r)
{
	l_mask = m;
	l_reg = r;
	return 0;
}
static int
mock_orig_maskonly(uint32_t c UN, uint32_t m)
{
	l_maskonly = m;
	return 0;
}
static int
mock_order(uint32_t c UN, uint32_t w, int p, uint32_t r UN)
{
	ord_calls++;
	l_wid = w;
	l_place = p;
	return 0;
}
static CFArrayRef
mock_apps(int s UN, CFIndex m UN, const void **k UN, const void **v UN)
{
	return NULL;
}
static unsigned char
mock_asn(CFTypeRef a, unsigned int *h, unsigned int *l)
{
	unsigned int lo;

	if (!a || CFGetTypeID(a) != CFNumberGetTypeID() ||
	    !CFNumberGetValue((CFNumberRef)a, kCFNumberIntType, &lo))
		return 0;
	*h = 1;
	*l = lo;
	return 1;
}
static CFDictionaryRef
mock_copyappinfo(int sid UN, CFTypeRef a, CFTypeRef attrs UN)
{
	unsigned int h, l;
	const void *ks[3], *vs[3];
	CFIndex n;

	if (!mock_asn(a, &h, &l))
		return NULL;
	if (l == 101) {
		ks[0] = sw_disp_key;
		vs[0] = CFSTR("AlphaApp");
		ks[1] = kCFBundleIdentifierKey;
		vs[1] = CFSTR("com.example.alpha");
		ks[2] = sw_path_key;
		vs[2] = CFSTR("/Applications/Alpha.app");
		n = 3;
	} else {
		ks[0] = kCFBundleNameKey;
		vs[0] = CFSTR("BetaApp");
		ks[1] = kCFBundleIdentifierKey;
		vs[1] = CFSTR("com.example.beta");
		n = 2;
	}
	return CFDictionaryCreate(NULL, ks, vs, n,
	                          &kCFTypeDictionaryKeyCallBacks,
	                          &kCFTypeDictionaryValueCallBacks);
}
static void
mock_sw_dealloc(id s, SEL c)
{
	sw_deallocs++;
	sw_orig_dealloc(s, c);
}
static void
mock_sw_verify(id as_obj, int reenter)
{
	static const char *const exp_lbl[2] = { "AlphaApp", "BetaApp" };
	static const char *const exp_bid[2] = { "com.example.alpha",
	                                        "com.example.beta" };
	id cur = MID(sw_test_bar, "tiles");
	unsigned long i;

	if (!LOAD(active)) {
		CHECK(mak4_count(cur) == 4);
		sw_rest_seen++;
		if (reenter)
			MV(as_obj, "_performAction");
		return;
	}
	sw_calls++;
	CHECK(mak4_count(cur) == 2);
	for (i = 0; i < 2; i++) {
		id t = mak4_at(cur, i), flt = sw_test_bar;
		unsigned char ug = 1;
		Psn *p;
		char buf[64];

		CHECK(!*(void **)((char *)t + 0x60));
		CHECK(!strcmp(class_getName(object_getClass(t)),
		              "MAK4SwitcherTile"));
		p = MSG(Psn *, t, "psn");
		CHECK(p && p->high == 1 && p->low == 101U + (unsigned)i);
		CHECK(CFStringGetCString((CFStringRef)MID(t, "label"), buf,
		                         sizeof(buf), kCFStringEncodingUTF8) &&
		      !strcmp(buf, exp_lbl[i]));
		CHECK(CFStringGetCString(
			      (CFStringRef)MID(t, "bundleIdentifier"), buf,
			      sizeof(buf), kCFStringEncodingUTF8) &&
		      !strcmp(buf, exp_bid[i]));
		CHECK(MSG(float, t, "progress") == -1.0f);
		CHECK(MSG(int64_t, t, "screenTimeRestriction") == 0);
		CHECK(MSG(unsigned char, t, "supportsExpose") == 1);
		CHECK(MSG2(id, t,
		           "getImage:glassCompositingFilter:", unsigned char *,
		           &ug, id *, &flt) == (id)sw_cg_img &&
		      !ug && !flt);
		sw_seen++;
	}
	if (reenter)
		MV(as_obj, "_performAction");
}
static id
mock_is_init1(id s, SEL c UN, id arg UN)
{
	return s;
}
static id
mock_is_desc(id s, SEL c UN, CGSize sz UN, double sc UN)
{
	return s;
}
static id
mock_is_prep(id s UN, SEL c UN, id desc)
{
	return desc ? MID(NEW(K("IFImage")), "autorelease") : nil;
}
static CGImageRef
mock_if_cgimage(id s UN, SEL c UN)
{
	return sw_cg_img;
}
static void
mock_sw_show(id s, SEL c UN, unsigned char anim UN)
{
	mock_sw_verify(s, 1);
}
static void
mock_sw_key(id s, SEL c UN, id list UN, id ev UN)
{
	mock_sw_verify(s, 0);
}
static void
mock_sw_act(id s, SEL c UN)
{
	mock_sw_verify(s, 0);
}
static id
init_fix(id self, SEL sel UN)
{
	*((char *)self + ivar_getOffset(init_iv)) = 1;
	initd++;
	return self;
}
static void
destroy_fix(id self, SEL sel)
{
	if (!*((char *)self + ivar_getOffset(init_iv)))
		raw_destd++;
	destd++;
	SUP_V(self, K("NSObject"), sel);
}
static void
mock_noop(id s UN, SEL c UN)
{
}
RET_FN(uint64_t, mock_zero, 0)
RET_FN(uint32_t, mock_one, 1)
RET_FN(CGRect, mock_disp_b, CGRectMake(0, 0, 1440, 900))
RET_FN(CGRect, mock_fl_frame, CGRectMake(10, 20, 400, 60))
static void
mock_bump(id s UN, SEL sel)
{
	static const struct {
		const char *sel;
		unsigned *cnt;
	} m[8] = { { "addWindow:usingConnection:", &sp_add },
	           { "show", &sp_show },
	           { "setMaskWithCachedShape:", &sp_show },
	           { "willBeRemovedFromDock", &t_rem },
	           { "removeLayer", &l_rem },
	           { "activateFloor", &fl_act },
	           { "makeDirty", &dirty },
	           { "updateDigTrackingRects", &trk_upd } };
	const char *n = sel_getName(sel);
	size_t i;

	for (i = 0; i < 8; i++)
		if (!strcmp(n, m[i].sel)) {
			(*m[i].cnt)++;
			return;
		}
}
static id
mock_iv_get(id self, SEL sel)
{
	Ivar iv = IV(object_getClass(self), sel_getName(sel));

	return iv ? object_getIvar(self, iv) : nil;
}
static void
mock_iv_set(id self, SEL sel, id v)
{
	const char *n = sel_getName(sel);
	char k[64];
	size_t len;
	Ivar iv;

	if (strncmp(n, "set", 3) || !(len = strlen(n + 3)) || len >= sizeof(k))
		return;
	memcpy(k, n + 3, len);
	k[len - 1] = '\0';
	if (k[0] >= 'A' && k[0] <= 'Z')
		k[0] = (char)(k[0] - 'A' + 'a');
	if ((iv = IV(object_getClass(self), k)))
		object_setIvar(self, iv, v);
}
static id
mock_fl_init(id s, SEL c UN)
{
	fl_init++;
	return SUP_I(s, K("CALayer"));
}
static void
mock_fl_deal(id s, SEL c)
{
	fl_deal++;
	SUP_V(s, K("CALayer"), c);
}
static id
mock_ly_init(id s, SEL c UN)
{
	Ivar subs;

	if ((s = SUP_I(s, K("NSObject"))) &&
	    (subs = IV(object_getClass(s), "sublayers")))
		object_setIvar(s, subs, NEW(K("NSMutableArray")));
	return s;
}
static void
mock_ly_deal(id s, SEL c)
{
	MV(mock_iv_get(s, sel_registerName("sublayers")), "release");
	SUP_V(s, K("NSObject"), c);
}
static void
mock_ly_ins(id s, SEL c UN, id sub, unsigned idx UN)
{
	id subs = mock_iv_get(s, sel_registerName("sublayers"));
	Ivar piv = IV(object_getClass(sub), "superlayer");

	if (subs && sub)
		MV1(subs, "addObject:", id, sub);
	if (piv)
		memcpy((char *)sub + ivar_getOffset(piv), &s, sizeof(s));
}
static void
mock_ly_rm(id s, SEL c UN)
{
	Ivar piv = IV(object_getClass(s), "superlayer");
	id np = nil;

	if (piv)
		memcpy((char *)s + ivar_getOffset(piv), &np, sizeof(np));
}
static id
mock_win_init(id s, SEL c UN, CGRect f UN, uint32_t cn UN, uint32_t d UN,
              uint64_t t UN, int l UN)
{
	Class cls;
	uint32_t wid;

	if ((s = SUP_I(s, class_getSuperclass(object_getClass(s))))) {
		cls = object_getClass(s);
		w_init++;
		wid = next_wid++;
		memcpy((char *)s + ivar_getOffset(IV(cls, "wid")), &wid,
		       sizeof(wid));
		memcpy((char *)s + ivar_getOffset(IV(cls, "layer")),
		       &(id){ NEW(K("CALayer")) }, sizeof(id));
	}
	return s;
}
static void
mock_win_deal(id s, SEL c)
{
	MV(mock_iv_get(s, sel_registerName("layer")), "release");
	w_deal++;
	SUP_V(s, class_getSuperclass(object_getClass(s)), c);
}
static uint32_t
mock_win_wid(id s, SEL c UN)
{
	uint32_t w = 0;

	memcpy(&w, (char *)s + ivar_getOffset(IV(object_getClass(s), "wid")),
	       sizeof(w));
	return w;
}
static id
mock_tile_init(id s, SEL c UN)
{
	return SUP_I(s, class_getSuperclass(object_getClass(s)));
}
static void
mock_ins_fl(id s, SEL c UN, id sup, int64_t idx UN)
{
	id fl = mock_iv_get(s, sel_registerName("floorLayer"));

	fl_ins++;
	if (fl && sup)
		MV2(sup, "insertSublayer:atIndex:", id, fl, unsigned, 0U);
}
static id
mock_lazy(id s, SEL sel)
{
	Ivar iv = IV(object_getClass(s), sel_getName(sel));
	id t = iv ? object_getIvar(s, iv) : nil;

	if (iv && !t) {
		t = MSG1(id,
		         MSG1(id, (id)K("DOCKSeparatorTile"),
		              "allocWithZone:", void *, NULL),
		         "initWithDock:", id, s);
		object_setIvar(s, iv, t);
		MID(t, "autorelease");
	}
	return t;
}
static void
mock_arr(id s, SEL sel, id arg, id r UN)
{
	const char *n = sel_getName(sel);
	const char *m = n[0] == 'a'  ? "addObject:" :
	                n[11] == 'A' ? "removeObjectsAtIndexes:" :
	                               "removeObjectIdenticalTo:";

	if (TILES(s) && arg)
		MV1(TILES(s), m, id, arg);
}
static void
mock_ins_tile(id s, SEL c UN, id t, int64_t idx, id r UN)
{
	id a = TILES(s);

	CHECK(idx >= 0 && (unsigned long)idx <= mak4_count(a));
	MV2(a, "insertObject:atIndex:", id, t, unsigned long,
	    (unsigned long)idx);
}
static void
mock_rm_idx(id s, SEL c UN, int64_t idx, id r UN)
{
	MV1(TILES(s), "removeObjectAtIndex:", unsigned long,
	    (unsigned long)idx);
}
static uint64_t
mock_add_sep(id s UN, SEL c UN, uint64_t idx)
{
	return idx;
}
static Class
make_cls(Class base, const char *n, const struct mspec *ms, size_t nm)
{
	Class c = objc_allocateClassPair(base, n, 0);
	size_t i;

	CHECK(c);
	for (i = 0; i < nm; i++)
		CHECK(class_addMethod(c, sel_registerName(ms[i].sel),
		                      ms[i].imp, ms[i].enc));
	return c;
}
static void
add_tile_cls(const char *n, const char *sel, const char *enc)
{
	struct mspec ms[5] = { { sel, (IMP)mock_tile_init, enc },
	                       { "willBeRemovedFromDock", (IMP)mock_bump, EV },
	                       { "removeLayer", (IMP)mock_bump, EV },
	                       { "valid", (IMP)mock_one, "B16@0:8" },
	                       { "setIsRecent:", (IMP)mock_noop, EVB } };

	objc_registerClassPair(make_cls(K("NSObject"), n, ms, 5));
}

static Class
register_mock_classes(void)
{
	static const char bar_ids[] =
		"floorLayer\0window\0windowCopy\0tileDragWindow\0display\0spac"
		"e\0"
		"backgroundEventsController\0labelLayer\0writeTimer\0tiles\0"
		"tilesToDelete\0freeTiles\0miniWindowTiles\0trashTile\0desktop"
		"Tile"
		"\0separatorTile\0continuityTile\0dummyTile\0recentSeparatorTi"
		"l"
		"e\0menuTile\0rollTile\0currentDraggedTile\0currentSprungTile"
		"\0"
		"currentOverTile\0pressScaleTile\0externalFishTile\0"
		"appsDockletTile\0";
	static const struct mspec bar_ov[] = {
		{ "makeDirty", (IMP)mock_bump, NULL },
		{ "floorFrame", (IMP)mock_fl_frame, NULL },
		{ "activateFloor", (IMP)mock_bump, NULL },
		{ "insertFloorIntoSuperlayer:atIndex:", (IMP)mock_ins_fl,
		  NULL },
		{ "trashTile", (IMP)mock_lazy, NULL },
		{ "desktopTile", (IMP)mock_lazy, NULL },
		{ "separatorTile", (IMP)mock_lazy, NULL },
		{ "continuityTile", (IMP)mock_lazy, NULL },
		{ "dummyTile", (IMP)mock_lazy, NULL },
		{ "addTile:forReason:", (IMP)mock_arr, NULL },
		{ "insertTile:atIndex:forReason:", (IMP)mock_ins_tile, NULL },
		{ "removeTileAtIndex:forReason:", (IMP)mock_rm_idx, NULL },
		{ "removeTilesAtIndexes:forReason:", (IMP)mock_arr, NULL },
		{ "removeTilesIdenticalTo:forReason:", (IMP)mock_arr, NULL },
		{ "addRecentSeparatorAtIndexIfNecessary:", (IMP)mock_add_sep,
		  NULL },
		{ "updateDigTrackingRects", (IMP)mock_bump, NULL }
	};
	static const struct mspec bar_ex[] = {
		{ "setWindowCopy:", (IMP)mock_iv_set, EVO },
		{ "setTileDragWindow:", (IMP)mock_iv_set, EVO },
		{ "setWriteTimer:", (IMP)mock_iv_set, EVO },
		{ "fTileGUIDS", (IMP)mock_iv_get, "^{__CFSet=}16@0:8" },
		{ "setFBarWindowShown:", (IMP)mock_noop, EVB },
		{ "setFBarWindowNeedsToBeShown:", (IMP)mock_noop, EVB },
		{ "showRecents", (IMP)mock_zero, "B16@0:8" },
		{ "showRecentCount", (IMP)mock_zero, "q16@0:8" },
		{ "createAppTileFromPlist:isStatic:differentLocalization:"
		  "anyStaticsEver:regionCodeChanged:systemHiddenChanged:",
		  (IMP)mock_zero, "@44@0:8@16B24B28B32B36B40" },
		{ "createOtherTileFromPlist:isStatic:differentLocalization:"
		  "anyStaticsEver:",
		  (IMP)mock_zero, "@36@0:8@16B24B28B32" },
		{ "addProcessForASN:separatorIndex:updateDirect:atLaunch:"
		  "isLocked:",
		  (IMP)mock_zero, "Q44@0:8@16Q24B32B36B40" }
	};
	static const struct mspec lms[] = {
		{ "init", (IMP)mock_ly_init, EO },
		{ "dealloc", (IMP)mock_ly_deal, EV },
		{ "sublayers", (IMP)mock_iv_get, EO },
		{ "insertSublayer:atIndex:", (IMP)mock_ly_ins,
		  "v28@0:8@16I24" },
		{ "removeFromSuperlayer", (IMP)mock_ly_rm, EV },
		{ "setAllowsGroupBlending:", (IMP)mock_noop, EVB }
	};
	static const struct mspec wms[] = {
		{ "initWithFrame:connection:display:tags:level:",
		  (IMP)mock_win_init, "@68@0:8" ERECT "16I48I52Q56i64" },
		{ "dealloc", (IMP)mock_win_deal, EV },
		{ "wid", (IMP)mock_win_wid, "I16@0:8" },
		{ "layer", (IMP)mock_iv_get, EO }
	};
	static const struct {
		const char *cls, *sel;
		IMP imp;
		const char *enc;
	} aux[] = {
		{ "MAK4MockDisplay", "screenBoundsIncludingMenuBar",
		  (IMP)mock_disp_b, ERECT "16@0:8" },
		{ "MAK4MockDisplay", "identifier", (IMP)mock_one, "I16@0:8" },
		{ "MAK4MockSpace", "addWindow:usingConnection:",
		  (IMP)mock_bump, "v24@0:8I16I20" },
		{ "MAK4MockSpace", "show", (IMP)mock_bump, EV },
		{ "BackgroundEventsController",
		  "setMaskWithCachedShape:", (IMP)mock_bump, "v20@0:8I16" },
		{ "DOCKWindowTile", "willBeRemovedFromDock", (IMP)mock_bump,
		  EV },
		{ "DOCKWindowTile", "removeLayer", (IMP)mock_bump, EV },
		{ "DOCKLabelLayer", "detach", (IMP)mock_noop, EV },
		{ "IFImage", "CGImage", (IMP)mock_if_cgimage,
		  "^{CGImage=}16@0:8" },
		{ "ISImageDescriptor", "initWithSize:scale:",
		  (IMP)mock_is_desc, "@40@0:8{CGSize=dd}16d32" },
		{ "ISIcon", "initWithURL:", (IMP)mock_is_init1, "@24@0:8@16" },
		{ "ISIcon", "initWithBundleIdentifier:", (IMP)mock_is_init1,
		  "@24@0:8@16" },
		{ "ISIcon", "prepareImageForDescriptor:", (IMP)mock_is_prep,
		  "@24@0:8@16" }
	};
	static const struct mspec fms[2] = { { "init", (IMP)mock_fl_init, EO },
	                                     { "dealloc", (IMP)mock_fl_deal,
		                               EV } };
	Class ns = K("NSObject"), lc = K("CALayer"), bc, wc, tc, ac, cur = Nil;
	static const struct mspec swms[3] = {
		{ "show:", (IMP)mock_sw_show, EVB },
		{ "bezelIconList:handleKeyboardEvent:", (IMP)mock_sw_key,
		  EVOO },
		{ "_performAction", (IMP)mock_sw_act, EV }
	};
	const char *p;
	size_t i, j;

	if (!lc) {
		lc = make_cls(ns, "CALayer", lms, TEST_LEN(lms));
		CHECK(class_addIvar(lc, "sublayers", sizeof(id), 3, "@") &&
		      class_addIvar(lc, "superlayer", sizeof(id), 3, "@"));
		objc_registerClassPair(lc);
	}
	floor_cls = make_cls(lc, "_TtC8DockCore16ModernFloorLayer", fms, 2);
	objc_registerClassPair(floor_cls);
	wc = make_cls(ns, "WALayerKitWindow", wms, TEST_LEN(wms));
	CHECK(class_addIvar(wc, "wid", sizeof(uint32_t), 2, "I") &&
	      class_addIvar(wc, "layer", sizeof(id), 3, "@"));
	objc_registerClassPair(wc);
	tc = objc_allocateClassPair(ns, "Tile", 0);
	CHECK(tc && class_addIvar(tc, "_pad", 0x58, 3, "[88c]") &&
	      class_addIvar(tc, "_layer", sizeof(id), 3, "@\"CALayer\""));
	objc_registerClassPair(tc);
	CHECK(ivar_getOffset(IV(tc, "_layer")) == 0x60);
	ac = make_cls(ns, "ASAppSwitcher", swms, 3);
	CHECK(class_addIvar(ac, "_processes", sizeof(id), 3, "@"));
	objc_registerClassPair(ac);
	for (i = 0; i < TEST_LEN(aux); i++) {
		if (!cur || strcmp(class_getName(cur), aux[i].cls)) {
			if (cur)
				objc_registerClassPair(cur);
			CHECK((cur = objc_allocateClassPair(ns, aux[i].cls,
			                                    0)));
		}
		CHECK(class_addMethod(cur, sel_registerName(aux[i].sel),
		                      aux[i].imp, aux[i].enc));
	}
	if (cur)
		objc_registerClassPair(cur);
	for (i = 0; i < NHOOKS; i++)
		add_tile_cls(hook_specs[i].cls, hook_specs[i].sel,
		             hook_specs[i].enc);
	add_tile_cls("DOCKSeparatorTile", "initWithDock:", "@24@0:8@16");
	bc = make_cls(ns, "DockBar", bar_ex, TEST_LEN(bar_ex));
	for (p = bar_ids; *p; p += strlen(p) + 1)
		CHECK(class_addIvar(
			bc, p, sizeof(id), 3,
			!strcmp(p, "window") ? "@\"WALayerKitWindow\"" : "@"));
	CHECK(class_addIvar(bc, "fLastBarRect", sizeof(CGRect), 3, ERECT) &&
	      class_addIvar(bc, "barOrientation", sizeof(int64_t), 3, "q") &&
	      class_addIvar(bc, "fTileGUIDS", sizeof(CFTypeRef), 3,
	                    "^{__CFSet=}"));
	for (i = 0; i < NBAR_HOOKS; i++) {
		IMP imp = (IMP)mock_noop;

		for (j = 0; j < TEST_LEN(bar_ov); j++)
			if (!strcmp(bar_specs[i].sel, bar_ov[j].sel)) {
				imp = bar_ov[j].imp;
				break;
			}
		CHECK(class_addMethod(bc, sel_registerName(bar_specs[i].sel),
		                      imp, bar_specs[i].enc));
	}
	for (i = 0; i < NGETTERS; i++)
		CHECK(class_addMethod(bc, sel_registerName(bar_getters[i]),
		                      (IMP)mock_iv_get, EO));
	for (i = 0; i < NSETTERS; i++)
		CHECK(class_addMethod(bc, sel_registerName(tile_setters[i]),
		                      (IMP)mock_iv_set, EVO));
	objc_registerClassPair(bc);
	return bc;
}

static void
test_mask_stripping(void)
{
	int (*new_er)(void **) = dlsym(RTLD_DEFAULT, "CGSNewEmptyRegion");
	int (*rel_er)(void *) = dlsym(RTLD_DEFAULT, "CGSReleaseRegion");
	void *er = NULL;
	id ra = NEW(CLS("NSObject")), rb = NEW(CLS("NSObject"));
	uint32_t non_mouse = 0x60004400u, all = non_mouse | STRIP_MOUSE_MASK;

	CHECK(new_er && rel_er && !new_er(&er) && er);
	connection = mock_conn;
	main_cid = mcid;
	imp_s[0].original = (void *)mock_orig_mask;
	imp_s[1].original = (void *)mock_orig_maskonly;
	releaseregion = rel_er;
	empty_region = er;
	STORE(active, 0);

	CHECK(!maskregion(mcid, all, ra) && captured_mask &&
	      native_mask == all && native_region == ra && l_mask == all &&
	      l_reg == ra && !dock_lifecycle_regions());
	STORE(active, 1);
	CHECK(!maskregion(mcid, all, rb) && dock_lifecycle_regions() == 1 &&
	      l_mask == non_mouse && l_reg == er && l_reg != rb &&
	      native_mask == all && native_region == rb);
	CHECK(!maskonly(mcid, all) && dock_lifecycle_regions() == 2 &&
	      l_maskonly == non_mouse && native_mask == all);
	CHECK(!maskregion(mcid + 1, all, ra) && l_mask == all &&
	      dock_lifecycle_regions() == 2);

	STORE(active, 0);
	clear_mask_state();
	release_empty_region();
	MV(ra, "release");
	MV(rb, "release");
}

static uint32_t
enc_adrp(const uint32_t *from, const void *tgt)
{
	int64_t dp = ((int64_t)((uintptr_t)tgt & ~(uintptr_t)0xfffu) -
	              (int64_t)((uintptr_t)from & ~(uintptr_t)0xfffu)) >>
	             12;

	return 0x90000008u | (((uint32_t)dp & 3u) << 29) |
	       ((((uint32_t)dp >> 2) & 0x7ffffu) << 5);
}

static void
test_floor_init_decoder(void)
{
	static ptrdiff_t syn_off = 0x1238;
	static const int syn_w[2] = { 7, 9 };
	static uint32_t sc[64];
	uint32_t *th = &sc[0], *bd = &sc[16], *ct = &sc[48];
	FloorInit fn;

	memset(sc, 0, sizeof(sc));
	th[0] = 0xd503237fu;
	th[1] = 0x94000000u | ((uint32_t)(bd - &th[1]) & 0x03ffffffu);
	th[2] = 0xd65f0fffu;
	bd[0] = 0x94000000u | ((uint32_t)(ct - &bd[0]) & 0x03ffffffu);
	bd[1] = enc_adrp(&bd[1], &syn_off);
	bd[2] = 0xf9400108u |
	        ((uint32_t)(((uintptr_t)&syn_off & 0xfffu) >> 3) << 10);
	bd[3] = 0x8b0802e9u;
	bd[4] = enc_adrp(&bd[4], syn_w);
	bd[5] = 0x91000108u | ((uint32_t)((uintptr_t)syn_w & 0xfffu) << 10);
	bd[6] = 0xa9002120u;

	fn = decode_floor_init(th, sc, sc + 64, syn_off, syn_w);
	CHECK(fn && ptrauth_strip((void *)fn, ptrauth_key_asia) == ct);
	CHECK(!decode_floor_init(th, sc, sc + 64, syn_off + 8, syn_w));
	CHECK(!decode_floor_init(th, sc, sc + 64, syn_off, &syn_w[1]));
	bd[6] = 0xd503201fu;
	CHECK(!decode_floor_init(th, sc, sc + 64, syn_off, syn_w));
}

static void
test_bar_disposal_and_restore(void)
{
	static const char *const lazy[5] = { "trashTile", "desktopTile",
	                                     "separatorTile", "continuityTile",
	                                     "dummyTile" };
	Class bc = register_mock_classes();
	id bar = NEW(bc), disp = NEW(CLS("MAK4MockDisplay")),
	   space = NEW(CLS("MAK4MockSpace")),
	   bg = NEW(CLS("BackgroundEventsController")),
	   lbl = NEW(CLS("DOCKLabelLayer")), fl = NEW(floor_cls),
	   copy = NEW(CLS("DockWindowCopy")),
	   drag = NEW(CLS("TileDragWindow")), t_a = NEW(CLS("NSMutableArray")),
	   d_a = NEW(CLS("NSMutableArray")), f_a = NEW(CLS("NSMutableArray")),
	   m_a = NEW(CLS("NSMutableArray")), p1 = NEW(CLS("DOCKProcessTile")),
	   w1 = NEW(CLS("DOCKWindowTile")), as_obj = NEW(K("ASAppSwitcher")),
	   procs = NEW(K("NSMutableArray"));
	unsigned int v1 = 101, v2 = 102;
	CFNumberRef asn1 = CFNumberCreate(NULL, kCFNumberIntType, &v1),
		    asn2 = CFNumberCreate(NULL, kCFNumberIntType, &v2);
	Method dm;
	id w = ((id (*)(id, SEL, CGRect, uint32_t, uint32_t, uint64_t,
	                int))objc_msgSend)(
		MSG1(id, CLS("WALayerKitWindow"), "allocWithZone:", void *,
		     NULL),
		sel_registerName(
			"initWithFrame:connection:display:tags:level:"),
		CGRectZero, mcid, 1U, 0x20000000000ULL, 0x14);
	id f1 = ((id (*)(id, SEL, id, Psn, id, id))objc_msgSend)(
		MSG1(id, CLS("DOCKFileTile"), "allocWithZone:", void *, NULL),
		sel_registerName("initWithDock:psn:url:bookmark:"), bar,
		(Psn){ 0, 1 }, nil, nil);
	CFMutableSetRef guids = CFSetCreateMutable(NULL, 0, NULL);
	dispatch_source_t timer = dispatch_source_create(
		DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
	const char *err = NULL;
	unsigned i;
	uint32_t old_wid;
	id rel[9] = { t_a, d_a, f_a, m_a, disp, space, bg, lbl, bar };
	id rel2[3] = { f1, p1, w1 };
	struct {
		const char *iv;
		id val;
	} init_ivs[16] = { { "floorLayer", fl },
	                   { "window", w },
	                   { "windowCopy", copy },
	                   { "tileDragWindow", drag },
	                   { "display", disp },
	                   { "space", space },
	                   { "backgroundEventsController", bg },
	                   { "labelLayer", lbl },
	                   { "writeTimer", (id)timer },
	                   { "tiles", t_a },
	                   { "tilesToDelete", d_a },
	                   { "freeTiles", f_a },
	                   { "miniWindowTiles", m_a },
	                   { "trashTile", f1 },
	                   { "desktopTile", p1 },
	                   { "separatorTile", f1 } };

	CFSetAddValue(guids, (const void *)1);
	dispatch_resume(timer);
	MV1(t_a, "addObject:", id, f1);
	MV1(t_a, "addObject:", id, p1);
	MV1(t_a, "addObject:", id, w1);
	MV1(m_a, "addObject:", id, w1);
	MV1(d_a, "addObject:", id, f1);
	MV1(f_a, "addObject:", id, p1);

	dock = bar;
	CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
	CGContextRef ctx = CGBitmapContextCreate(
		NULL, 1, 1, 8, 4, cs, kCGImageAlphaPremultipliedLast);
	CHECK(cs && ctx && (sw_cg_img = CGBitmapContextCreateImage(ctx)));
	CGContextRelease(ctx);
	CGColorSpaceRelease(cs);
	sw_test_bar = bar;
	floor_layer = IV(bc, "floorLayer");
	bar_rect = IV(bc, "fLastBarRect");
	bar_orientation = IV(bc, "barOrientation");
	bar_window = IV(bc, "window");
	CHECK(ivar_getTypeEncoding(bar_window)[0] == '@' &&
	      !strcmp(ivar_getTypeEncoding(bar_window),
	              "@\"WALayerKitWindow\""));
	window_cls = K("WALayerKitWindow");
	sep_cls = K("DOCKSeparatorTile");
	connection = mock_conn;
	main_cid = mcid;
	order_window = mock_order;
	runningapps = mock_apps;
	asnparts = mock_asn;
	copyappinfo = mock_copyappinfo;
	displaynamekey = &sw_disp_key;
	bundlepathkey = &sw_path_key;
	applicationtype = foregroundtype = (const void **)&err;
	MV1(procs, "addObject:", id, (id)asn1);
	MV1(procs, "addObject:", id, (id)asn2);
	object_setIvar(as_obj, IV(K("ASAppSwitcher"), "_processes"), procs);
	for (i = 0; i < 16; i++)
		object_setIvar(bar, IV(bc, init_ivs[i].iv), init_ivs[i].val);
	memcpy((char *)bar + ivar_getOffset(IV(bc, "fTileGUIDS")), &guids,
	       sizeof(guids));
	for (i = 0; i < NHOOKS; i++) {
		Class hc = K(hook_specs[i].cls);

		CHECK(dock_method(hc, hook_specs[i].sel, hook_specs[i].enc));
		hook_s[i].metaclass = object_getClass((id)hc);
		hook_s[i].method = class_getClassMethod(
			hc, sel_registerName("allocWithZone:"));
		CHECK(hook_s[i].method &&
		      !strcmp(method_getTypeEncoding(hook_s[i].method),
		              "@24@0:8^{_NSZone=}16"));
		hook_s[i].original =
			method_getImplementation(hook_s[i].method);
	}
	CHECK(!prepare_methods(bc, &err));
	CHECK((dm = class_getInstanceMethod(K("MAK4SwitcherTile"),
	                                    sel_registerName("dealloc"))));
	sw_orig_dealloc = (void (*)(id, SEL))method_setImplementation(
		dm, (IMP)mock_sw_dealloc);
	old_wid = MSG(uint32_t, w, "wid");
	for (i = 0; i < 3; i++)
		MV(rel2[i], "release");
	dispatch_release(timer);

	__atomic_store_n(&tiles, 0, __ATOMIC_RELAXED);
	dispose_native();
	MV(copy, "release");
	MV(drag, "release");
	CHECK(dock_lifecycle_retired() && !bar_ivar(bar_window) &&
	      !floorlayer());
	CHECK(w_deal == 1 && fl_deal == 1 && ord_calls == 1 &&
	      l_wid == old_wid && !l_place && t_rem == 2 && l_rem == 3);
	CHECK(!mak4_count(t_a) && !mak4_count(d_a) && !mak4_count(f_a) &&
	      mak4_count(m_a) == 1 && !CFSetGetCount(guids) &&
	      !MID(bar, "writeTimer") && !dirty);

	MV1(as_obj, "show:", unsigned char, 1);
	MV2(as_obj, "bezelIconList:handleKeyboardEvent:", id, nil, id, nil);
	MV(as_obj, "_performAction");
	CHECK(sw_calls == 4 && sw_seen == 8 && sw_deallocs == 6 &&
	      !mak4_count(MID(bar, "tiles")));

	for (i = 1; i < NHOOKS; i++)
		CHECK(!objc_alloc(K(hook_specs[i].cls)));
	CHECK(dock_lifecycle_tiles() == 8 &&
	      CGRectEqualToRect(MSG(CGRect, bar, "floorFrame"), CGRectZero));
	MV(bar, "makeDirty");
	MV(bar, "forceFloorLayout");
	MV(bar, "activateFloor");
	MV1(bar, "setFloorOrientation:", int64_t, 0);
	for (i = 0; i < 5; i++)
		CHECK(!MID(bar, lazy[i]));
	MSG3(void, bar, "insertTile:atIndex:forReason:", id, nil, int64_t, -1,
	     id, STR("noop"));
	MV2(bar, "removeTilesIdenticalTo:forReason:", id, w1, id, STR("noop"));
	CHECK(MSG1(uint64_t, bar, "addRecentSeparatorAtIndexIfNecessary:",
	           uint64_t, 5ULL) == 5ULL);
	CHECK(!dirty && !fl_act && !fl_ins);

	restore_native(0);
	STORE(active, 0);
	CHECK(!K("MAK4SwitcherTile"));
	MV1(as_obj, "show:", unsigned char, 0);
	CHECK(sw_rest_seen == 2);
	CHECK(!dock_lifecycle_retired() && !dirty && w_init == 2 &&
	      bar_ivar(bar_window) &&
	      MSG(uint32_t, bar_ivar(bar_window), "wid") != old_wid);
	CHECK(fl_init == 2 && floorlayer() && fl_ins == 1 && fl_act == 1 &&
	      sp_add == 1 && sp_show == 1);
	CHECK(mak4_count(t_a) == 4 && array_contains_identical(t_a, w1));
	MV(bar, "makeDirty");
	CHECK(dirty == 1);

	w = bar_ivar(bar_window);
	fl = floorlayer();
	set_bar_ivar(bar_window, nil);
	set_floor_layer(nil);
	MV(w, "release");
	MV(fl, "release");
	CHECK(w_deal == 2 && fl_deal == 2);
	CFRelease(guids);
	CFRelease(asn1);
	CFRelease(asn2);
	MV(procs, "release");
	MV(as_obj, "release");
	for (i = 0; i < 9; i++)
		MV(rel[i], "release");
	dock = nil;
	sw_test_bar = nil;
	CGImageRelease(sw_cg_img);
	sw_cg_img = NULL;
}

int
main(void)
{
	id pool = NEW(CLS("NSAutoreleasePool")), obj, unrel;
	Class cls = objc_allocateClassPair(K("NSObject"),
	                                   "MAK4DockAllocationFixture", 0);
	Class child;
	struct hook_state hs = { 0 };
	unsigned i;

	CHECK(cls && class_addIvar(cls, "initialized", 1, 0, "c") &&
	      class_addMethod(cls, sel_registerName("init"), (IMP)init_fix,
	                      EO) &&
	      class_addMethod(cls, sel_registerName("dealloc"),
	                      (IMP)destroy_fix, EV));
	objc_registerClassPair(cls);
	init_iv = IV(cls, "initialized");
	CHECK((child = objc_allocateClassPair(cls, "MAK4DockAllocationChild",
	                                      0)));
	objc_registerClassPair(child);
	hs.metaclass = object_getClass((id)cls);
	hs.method =
		class_getClassMethod(cls, sel_registerName("allocWithZone:"));
	CHECK(hs.method && !strcmp(method_getTypeEncoding(hs.method),
	                           "@24@0:8^{_NSZone=}16"));
	hs.original = method_getImplementation(hs.method);
	for (i = 0; i < 4; i++) {
		installallocation(&hs);
		CHECK(!objc_alloc(cls) && !MID((id)cls, "alloc") &&
		      !MSG1(id, (id)cls, "allocWithZone:", void *, NULL) &&
		      !objc_alloc(child) && !NEW(cls) && !initd && !destd &&
		      !raw_destd);
		CHECK((unrel = NEW(CLS("NSObject"))));
		MV(unrel, "release");
		method_setImplementation(hs.method, hs.original);
	}
	CHECK(dock_lifecycle_tiles() == 20);
	CHECK((obj = MID(objc_alloc(cls), "init")) && initd == 1);
	MV(obj, "release");
	CHECK(destd == 1 && !raw_destd);

	test_mask_stripping();
	test_floor_init_decoder();
	test_bar_disposal_and_restore();
	CHECK(!dispatch_group_wait(mak4_calls(), DISPATCH_TIME_NOW));
	MV(pool, "drain");
	puts("PASS: Dock allocation gates, selective mask/empty region, "
	     "floor decoder and tile/floor/window lifecycle pass");
	return 0;
}
