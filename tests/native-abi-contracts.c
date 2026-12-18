/* Consolidated native ABI contract tests:
 *  1. buttons-contract: AppKit button visual provider ABI, exhaustive
 *     mkd_button_contents_scale branches + homogeneity, and every-token
 *     updateLayerWithFrame:inView: encoding mutation proof.
 *  2. finder-contract: IconServices URL factory hooks + restoration and
 *     {1x,2x} x {opaque,translucent,zero-alpha,max-premul} IFImage round-trip.
 *  3. work-area: all 17 notification-padding instruction word mutations and
 *     mkd_work_area_notifications clamping + exact IMP restoration. */
#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>

#include "helpers.h"
#include "../src/buttons/contract.h"
#include "../src/buttons/metrics.h"
#include "../src/finder/preview.h"
#include "../src/icon-bitmap.h"
#include "../src/menubar/notification-padding.h"
#include "../src/menubar/work-area.h"
#include "../src/objc.h"

/* =========================================================================
 * 1. Buttons contract
 * ========================================================================= */

static void
btn_fixture(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
}

static double
ref_button_scale(double px, double bw, double bh, double bs)
{
	double s = bw < bh ? bw : bh;
	double t = (s > 0.0 ? s : 14.0) * (22.0 / 14.0);

	return px > 0.0 && t > 0.0 ? px / t : (bs > 1.0 ? 2.0 : 1.0);
}

static void
check_button_scale_point(double px, double bw, double bh, double bs)
{
	double got = mkd_button_contents_scale(px, bw, bh, bs);
	double exp = ref_button_scale(px, bw, bh, bs);

	CHECK(fabs(got - exp) < 1e-12);
	if (isfinite(bw) && isfinite(bh)) {
		double sym = mkd_button_contents_scale(px, bh, bw, bs);

		CHECK(fabs(got - sym) < 1e-12);
	}
}

static size_t
test_buttons_contract(void)
{
	static const double pxs[] = { -4.0, 0.0, 14.0, 22.0, 40.0, 44.0, NAN };
	static const double dims[] = { -2.0, 0.0, 7.0, 14.0, 20.0, 28.0, NAN };
	static const double bss[] = { 0.0, 0.5, 1.0, 1.001, 2.0, 3.0, NAN };
	static const double ks[] = { 0.25, 0.5, 1.0, 2.0, 3.5, 10.0 };
	static const char base[] = "v@:{CGRect={CGPoint=dd}{CGSize=dd}}@";
	const size_t base_len = sizeof(base) - 1;
	struct mkd_buttons_vp_contract vp;
	Class cls;
	SEL sel;
	Method m;
	char buf[128], mname[48];
	size_t i, j, k, b, checks = 0;

	CHECK(mkd_buttons_update_method());
	CHECK(!mkd_buttons_update_matches(NULL));
	CHECK(!mkd_buttons_vp_contract(NULL));
	CHECK(!mkd_buttons_vp_named_contract("NoSuchButtonProvider", &vp));
	CHECK(mkd_buttons_vp_named_contract(
		"NSThemeWidgetAppearanceBasedVisualProvider", &vp));
	if (objc_getClass("NSThemeWidgetAquaduckVisualProvider")) {
		CHECK(mkd_buttons_vp_contract(&vp));
		CHECK(vp.layout && vp.layout_anim && vp.update_layer &&
		      vp.update_subviews && vp.update_subviews_anim &&
		      vp.remove_subviews && vp.has_subviews && vp.button_cell);
	}

	/* Exhaustive mkd_button_contents_scale branch & symmetry sweep. */
	for (i = 0; i < TEST_LEN(pxs); i++) {
		for (j = 0; j < TEST_LEN(dims); j++) {
			for (k = 0; k < TEST_LEN(dims); k++) {
				for (b = 0; b < TEST_LEN(bss); b++) {
					check_button_scale_point(
						pxs[i], dims[j], dims[k],
						bss[b]);
					checks++;
				}
			}
		}
	}

	/* Homogeneity: f(k*px, k*bw, k*bh, bs) == f(px, bw, bh, bs) for k>0.
	 */
	for (i = 0; i < TEST_LEN(pxs); i++) {
		if (!(pxs[i] > 0.0))
			continue;
		for (j = 0; j < TEST_LEN(dims); j++) {
			if (!(dims[j] > 0.0))
				continue;
			for (k = 0; k < TEST_LEN(dims); k++) {
				double f0;
				size_t ki;

				if (!(dims[k] > 0.0))
					continue;
				f0 = mkd_button_contents_scale(pxs[i], dims[j],
				                               dims[k], 2.0);
				for (ki = 0; ki < TEST_LEN(ks); ki++) {
					double fk = mkd_button_contents_scale(
						ks[ki] * pxs[i],
						ks[ki] * dims[j],
						ks[ki] * dims[k], 2.0);

					CHECK(fabs(fk - f0) < 1e-12);
					checks++;
				}
			}
		}
	}

	/* Every-token mutation proof for updateLayerWithFrame:inView:. */
	cls = objc_allocateClassPair(objc_getClass("NSObject"),
	                             "MKDAbiButtonFixture", 0);
	CHECK(cls);
	sel = sel_registerName("updateLayerWithFrame:inView:");
	CHECK(class_addMethod(cls, sel, (IMP)btn_fixture,
	                      "v56@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16@48"));
	objc_registerClassPair(cls);
	m = class_getInstanceMethod(cls, sel);
	CHECK(mkd_buttons_update_matches(m));

	sel = sel_registerName("plainEncoding:inView:");
	CHECK(class_addMethod(cls, sel, (IMP)btn_fixture, base));
	CHECK(mkd_buttons_update_matches(class_getInstanceMethod(cls, sel)));

	for (i = 0; i < base_len; i++) {
		char sub = base[i] == 'd' ? 'f' : (base[i] == '@' ? 'i' : 'X');

		/* (a) Single-character substitution at index i -> reject. */
		memcpy(buf, base, base_len + 1);
		buf[i] = sub;
		snprintf(mname, sizeof(mname), "mutSub%zu", i);
		sel = sel_registerName(mname);
		CHECK(class_addMethod(cls, sel, (IMP)btn_fixture, buf));
		CHECK(!mkd_buttons_update_matches(
			class_getInstanceMethod(cls, sel)));

		/* (b) Single-character deletion at index i -> reject. */
		memcpy(buf, base, i);
		memcpy(buf + i, base + i + 1, base_len - i);
		snprintf(mname, sizeof(mname), "mutDel%zu", i);
		sel = sel_registerName(mname);
		CHECK(class_addMethod(cls, sel, (IMP)btn_fixture, buf));
		CHECK(!mkd_buttons_update_matches(
			class_getInstanceMethod(cls, sel)));

		/* (c) Non-digit insertion at index i -> reject. */
		memcpy(buf, base, i);
		buf[i] = 'q';
		memcpy(buf + i + 1, base + i, base_len - i + 1);
		snprintf(mname, sizeof(mname), "mutIns%zu", i);
		sel = sel_registerName(mname);
		CHECK(class_addMethod(cls, sel, (IMP)btn_fixture, buf));
		CHECK(!mkd_buttons_update_matches(
			class_getInstanceMethod(cls, sel)));

		/* (d) Digit insertion at index i -> accept (frame offsets). */
		memcpy(buf, base, i);
		buf[i] = (char)('0' + (i % 10));
		memcpy(buf + i + 1, base + i, base_len - i + 1);
		snprintf(mname, sizeof(mname), "mutDig%zu", i);
		sel = sel_registerName(mname);
		CHECK(class_addMethod(cls, sel, (IMP)btn_fixture, buf));
		CHECK(mkd_buttons_update_matches(
			class_getInstanceMethod(cls, sel)));
		checks += 4;
	}
	/* Trailing non-digit token -> reject. */
	snprintf(buf, sizeof(buf), "%s@", base);
	sel = sel_registerName("mutTrail");
	CHECK(class_addMethod(cls, sel, (IMP)btn_fixture, buf));
	CHECK(!mkd_buttons_update_matches(class_getInstanceMethod(cls, sel)));
	return checks;
}

/* =========================================================================
 * 2. Finder contract: ISIcon URL factory + {1x,2x} x 4-pattern IFImage
 * ========================================================================= */

static unsigned finder_replaced;

static id
finder_replace(id icon, id url)
{
	(void)url;
	finder_replaced++;
	return icon;
}

static void
fill_ifimage_pattern(unsigned char *px, size_t nbytes, int pat)
{
	size_t i;

	for (i = 0; i < nbytes; i += 4) {
		unsigned idx = (unsigned)(i / 4);

		switch (pat) {
		case 0: /* opaque */
			px[i] = (unsigned char)((27u + idx) & 255u);
			px[i + 1] = 53;
			px[i + 2] = 109;
			px[i + 3] = 255;
			break;
		case 1: /* translucent premultiplied (rgb <= a) */
			px[i] = 37;
			px[i + 1] = 61;
			px[i + 2] = 89;
			px[i + 3] = 127;
			break;
		case 2: /* zero-alpha */
			px[i] = px[i + 1] = px[i + 2] = px[i + 3] = 0;
			break;
		default: { /* max-premul across alpha ramp */
			static const unsigned char alphas[] = { 0,   1,   64,
			                                        127, 128, 254,
			                                        255 };
			unsigned char a = alphas[idx % TEST_LEN(alphas)];

			px[i] = a;
			px[i + 1] = a;
			px[i + 2] = a;
			px[i + 3] = a;
			break;
		}
		}
	}
}

static size_t
test_finder_contract(void)
{
	static const double scales[] = { 1.0, 2.0 };
	CGColorSpaceRef colors;
	char path[PATH_MAX];
	dispatch_group_t group;
	id url, icon;
	size_t si, pat, roundtrips = 0;

	CHECK(dlopen("/System/Library/PrivateFrameworks/"
	             "IconServices.framework/IconServices",
	             RTLD_NOW));
	group = dispatch_group_create();
	test_mkdtemp(path, sizeof(path), "mkd-abi-finder");
	url = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id, STR(path));
	finder_replaced = 0;

	CHECK(mkd_folder_factory_install(finder_replace, group) &&
	      mkd_folder_factory_active());
	icon = MSG1(id, MSG(id, CLS("ISIcon"), "alloc"), "initWithURL:", id,
	            url);
	CHECK(icon && finder_replaced == 1);
	MSG(void, icon, "release");
	icon = MSG2(id, MSG(id, CLS("ISIcon"), "alloc"),
	            "initWithURL:options:", id, url, unsigned long long, 0ULL);
	CHECK(icon && finder_replaced == 2);
	MSG(void, icon, "release");
	icon = MSG2(id, MSG(id, CLS("ISIcon"), "alloc"),
	            "initWithURL:iconConfiguration:", id, url, id, nil);
	CHECK(icon && finder_replaced == 3);
	MSG(void, icon, "release");
	mkd_folder_factory_restore();
	CHECK(!mkd_folder_factory_active());

	icon = MSG1(id, MSG(id, CLS("ISTypeIcon"), "alloc"),
	            "initWithType:", id, STR("public.folder"));
	CHECK(mkd_folder_factory_generic(icon));
	MSG(void, icon, "release");
	icon = MSG1(id, MSG(id, CLS("ISTypeIcon"), "alloc"),
	            "initWithType:", id, STR("public.png"));
	CHECK(!mkd_folder_factory_generic(icon));
	MSG(void, icon, "release");
	icon = MSG1(id, MSG(id, CLS("ISIcon"), "alloc"), "initWithURL:", id,
	            url);
	CHECK(icon && finder_replaced == 3);
	MSG(void, icon, "release");
	test_rmtree(path);
	dispatch_release(group);

	/* {1x, 2x} x {opaque, translucent, zero-alpha, max-premul}. */
	colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	for (si = 0; si < TEST_LEN(scales); si++) {
		size_t dim = (size_t)(16.0 * scales[si]);
		size_t stride = dim * 4;
		size_t nbytes = dim * stride;
		unsigned char *seed = malloc(nbytes);
		unsigned char *pixels = malloc(nbytes);
		unsigned char *result = malloc(nbytes);
		CGContextRef ctx;
		CGImageRef image;
		id native, data;
		uint32_t version;
		size_t length;
		unsigned char *bytes;
		struct mkd_icon_bitmap h;

		CHECK(seed && pixels && result);
		fill_ifimage_pattern(seed, nbytes, 0);
		ctx = CGBitmapContextCreate(
			seed, dim, dim, 8, stride, colors,
			(CGBitmapInfo)kCGImageAlphaPremultipliedLast);
		CHECK(ctx);
		image = CGBitmapContextCreateImage(ctx);
		CGContextRelease(ctx);
		native = MSG2(id, MSG(id, CLS("IFImage"), "alloc"),
		              "initWithCGImage:scale:", CGImageRef, image,
		              double, scales[si]);
		data = MSG(id, native, "bitmapData");
		CHECK(data);
		memcpy(&version, MSG(const void *, data, "bytes"), 4);
		length = (version == 9 ? 48 : 36) + nbytes;
		CHECK(MSG(size_t, data, "length") >= length);
		bytes = malloc(length);
		CHECK(bytes != NULL);
		memcpy(bytes, MSG(const void *, data, "bytes"), length);
		CHECK(mkd_icon_bitmap_read(bytes, length, &h));
		CHECK((size_t)h.width * h.scale == dim &&
		      (size_t)h.height * h.scale == dim &&
		      h.scale == (uint32_t)scales[si]);

		for (pat = 0; pat < 4; pat++) {
			CGImageRef decoded = NULL;
			id repacked, img_obj;
			size_t bi;

			fill_ifimage_pattern(pixels, nbytes, (int)pat);
			memcpy(bytes + h.offset, pixels, nbytes);
			repacked = MSG2(id, CLS("NSData"),
			                "dataWithBytes:length:", const void *,
			                bytes, size_t, length);
			img_obj =
				MSG3(id, MSG(id, CLS("IFImage"), "alloc"),
				     "initWithData:uuid:validationToken:", id,
				     repacked, id, nil, id, nil);
			CHECK(img_obj &&
			      (decoded = MSG(CGImageRef, img_obj, "CGImage")));
			CHECK(CGImageGetWidth(decoded) == dim &&
			      CGImageGetHeight(decoded) == dim);
			memset(result, 0xaa, nbytes);
			ctx = CGBitmapContextCreate(
				result, dim, dim, 8, stride, colors,
				(CGBitmapInfo)kCGImageAlphaPremultipliedLast);
			CHECK(ctx);
			CGContextSetBlendMode(ctx, kCGBlendModeCopy);
			CGContextDrawImage(
				ctx,
				CGRectMake(0, 0, (CGFloat)dim, (CGFloat)dim),
				decoded);
			for (bi = 0; bi < nbytes; bi++)
				CHECKF(result[bi] == pixels[bi],
				       "scale=%.0f pat=%zu byte=%zu got=%u "
				       "want=%u",
				       scales[si], pat, bi, result[bi],
				       pixels[bi]);
			CGContextRelease(ctx);
			MSG(void, img_obj, "release");
			roundtrips++;
		}
		free(bytes);
		free(seed);
		free(pixels);
		free(result);
		CGImageRelease(image);
		MSG(void, native, "release");
	}
	CGColorSpaceRelease(colors);
	return roundtrips;
}

/* =========================================================================
 * 3. Work-area contract: all 17 instruction words + clamping + restoration
 * ========================================================================= */

SEL mkd_test_thickness_selector, mkd_test_revealed_selector;
extern double mkd_test_notification_padding(id screen, id bar);
extern const uint32_t mkd_test_padding_sequence[];

static void
test_work_area_contract(void)
{
	static const double tops[] = { -100.0, -1.0, -0.0,  0.0, 0.5,
	                               24.0,   48.0, 512.0, NAN };
	id screen, bar;
	Method revealed, thickness;
	IMP orig_rev, orig_thick;
	CGRect native;
	double orig_pad, nat_rev, nat_thick;
	uint32_t cand[34];
	size_t i, w;

	screen = MSG(id, CLS("NSScreen"), "mainScreen");
	bar = MSG(id, CLS("NSStatusBar"), "systemStatusBar");
	CHECK(screen && bar);
	revealed = class_getInstanceMethod(
		object_getClass(screen),
		sel_registerName("_revealedMenuBarHeight"));
	thickness = class_getInstanceMethod(object_getClass(bar),
	                                    sel_registerName("thickness"));
	orig_rev = method_getImplementation(revealed);
	orig_thick = method_getImplementation(thickness);
	mkd_test_thickness_selector = sel_registerName("thickness");
	mkd_test_revealed_selector =
		sel_registerName("_revealedMenuBarHeight");

	/* Exact match, all truncations 0..16, duplicate rejection. */
	memcpy(cand, mkd_test_padding_sequence, 17 * sizeof(*cand));
	CHECK(mkd_notification_padding(cand, 17) == 5);
	for (i = 0; i < 17; i++)
		CHECK(!mkd_notification_padding(cand, i));
	memcpy(cand + 17, cand, 17 * sizeof(*cand));
	CHECK(!mkd_notification_padding(cand, 34));

	/* All 17 instruction words: exact mutations vs BL target invariance.
	 */
	for (w = 0; w < 17; w++) {
		uint32_t orig = cand[w];

		if (w == 2 || w == 4) {
			/* BL opcode mask (0xfc000000 == 0x94000000): target
			 * bits stay valid, opcode flips must reject. */
			cand[w] = orig ^ 1u;
			CHECK(mkd_notification_padding(cand, 17) == 5);
			cand[w] = orig ^ 0x03ffffffu;
			CHECK(mkd_notification_padding(cand, 17) == 5);
			cand[w] = orig ^ 0x04000000u;
			CHECK(!mkd_notification_padding(cand, 17));
			cand[w] = orig ^ 0x80000000u;
			CHECK(!mkd_notification_padding(cand, 17));
		} else {
			cand[w] = orig ^ 1u;
			CHECK(!mkd_notification_padding(cand, 17));
			cand[w] = orig ^ 0x80000000u;
			CHECK(!mkd_notification_padding(cand, 17));
		}
		cand[w] = orig;
	}
	CHECK(mkd_notification_padding(cand, 17) == 5);

	/* Clamping invariant & exact IMP restoration across cycles. */
	orig_pad = mkd_test_notification_padding(screen, bar);
	nat_rev = MSG(double, screen, "_revealedMenuBarHeight");
	nat_thick = MSG(double, bar, "thickness");
	native = MSG(CGRect, screen, "visibleFrame");

	for (i = 0; i < 2; i++) {
		size_t ti;

		for (ti = 0; ti < TEST_LEN(tops); ti++) {
			double expected = tops[ti] > 0.0 ? tops[ti] : 0.0;

			CHECK(mkd_work_area_notifications(tops[ti]));
			CHECK(mkd_test_notification_padding(screen, bar) ==
			      expected);
			CHECK(MSG(double, bar, "thickness") == nat_thick);
			CHECK(MSG(double, screen, "_revealedMenuBarHeight") ==
			      nat_rev);
			CHECK(CGRectEqualToRect(
				native, MSG(CGRect, screen, "visibleFrame")));
		}
		mkd_work_area_notifications_restore();
		mkd_work_area_notifications_restore();
		CHECK(method_getImplementation(revealed) == orig_rev &&
		      method_getImplementation(thickness) == orig_thick &&
		      mkd_test_notification_padding(screen, bar) == orig_pad);
	}
}

typedef const char *(*btn_call_fn)(const char *, const char *);

static void
draw_btn_view(id view)
{
	CGRect b = MSG(CGRect, view, "bounds");
	id rep = MSG1(id, view,
	              "bitmapImageRepForCachingDisplayInRect:", CGRect, b);

	CHECK(rep);
	MSG2(void, view, "cacheDisplayInRect:toBitmapImageRep:", CGRect, b, id,
	     rep);
}

static void
check_button_contents(id *btns)
{
	unsigned i;

	for (i = 0; i < 3; i++) {
		id lay, cnt;

		draw_btn_view(btns[i]);
		lay = MSG(id, btns[i], "layer");
		cnt = lay ? MSG(id, lay, "contents") : nil;
		CHECK(lay && cnt &&
		      CFGetTypeID((CFTypeRef)cnt) == CGImageGetTypeID() &&
		      !MSG(BOOL, btns[i], "isHidden"));
	}
}

static void
check_hidden_titlebar_cycle(void)
{
	char path[PATH_MAX];
	void *dl;
	btn_call_fn call;
	id app, win, btns[3], cont, cur;
	unsigned i;

	CHECK(realpath("build/window-buttons.dylib", path) &&
	      !access("build/assets/buttons/close_active@2x.png", R_OK));
	dl = dlopen(path, RTLD_LOCAL | RTLD_NOW);
	CHECK(dl);
	call = (btn_call_fn)dlsym(dl, "mkd_buttons_call");
	CHECK(call &&
	      !strncmp(call("set", "build/assets/buttons"), "PASS", 4));

	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, app, "setActivationPolicy:", long, 2L);
	win = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	           "initWithContentRect:styleMask:backing:defer:", CGRect,
	           CGRectMake(0.0, 0.0, 320.0, 200.0), unsigned long,
	           1UL | 2UL | 4UL | 8UL | (1UL << 15), unsigned long, 2UL,
	           BOOL, YES);
	CHECK(win);
	MSG1(void, win, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, win, "setTitlebarAppearsTransparent:", BOOL, YES);
	for (i = 0; i < 3; i++) {
		btns[i] = MSG1(id, win, "standardWindowButton:", unsigned long,
		               (unsigned long)i);
		CHECK(btns[i]);
	}
	check_button_contents(btns);

	cont = nil;
	for (cur = MSG(id, btns[0], "superview"); cur;
	     cur = MSG(id, cur, "superview")) {
		if (!strcmp(class_getName(object_getClass(cur)),
		            "NSTitlebarContainerView")) {
			cont = cur;
			break;
		}
	}
	CHECK(cont);
	/* Mirror Electron WindowButtonsProxy setVisible:NO -> YES across
	 * miniaturize / deminiaturize. */
	MSG1(void, cont, "setHidden:", BOOL, YES);
	MSG1(void, cont, "setHidden:", BOOL, NO);
	for (i = 0; i < 3; i++)
		MSG1(void, btns[i], "setNeedsDisplay:", BOOL, YES);
	check_button_contents(btns);

	CHECK(!strncmp(call("restore", ""), "PASS", 4));
	MSG(void, win, "close");
	MSG(void, win, "release");
	CHECK(dlclose(dl) == 0);
}

int
main(void)
{
	void *pool = objc_autoreleasePoolPush();
	size_t btn_checks, finder_rts;

	MSG(id, CLS("NSApplication"), "sharedApplication");
	btn_checks = test_buttons_contract();
	check_hidden_titlebar_cycle();
	finder_rts = test_finder_contract();
	test_work_area_contract();
	objc_autoreleasePoolPop(pool);
	printf("PASS: native-abi-contracts (buttons=%zu, finder=%zu, "
	       "work-area=17w)\n",
	       btn_checks, finder_rts);
	return 0;
}
