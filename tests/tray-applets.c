#define TEST_FOUNDATION
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <QuartzCore/CATransform3D.h>
#include <dispatch/dispatch.h>
#include <dirent.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "helpers.h"
#include "../src/image.h"
#include "../src/menubar/menubar-items.h"
#include "../src/objc.h"
#include "../src/panel/icon-highlight.h"
#include "../src/panel/tray-applets.h"
#include "../src/panel/tray-highlight.h"
#include "../src/panel/tray-item-view.h"

static int
drew(CGImageRef image)
{
	if (!image)
		return 0;
	CGImageRelease(image);
	return 1;
}

static id
named_sublayer(id layer, const char *name)
{
	id subs = MID(layer, "sublayers"), g, gname;
	unsigned long i, n = mkd_count(subs);

	for (i = 0; i < n; i++) {
		g = mkd_at(subs, i);
		gname = MID(g, "name");
		if (mkd_kind(gname, "NSString") &&
		    !strcmp(MSG(const char *, gname, "UTF8String"), name))
			return g;
	}
	return nil;
}

static void
check_highlight(void)
{
	unsigned char pixels[256][4];
	int alpha, value;

	for (alpha = 0; alpha < 256; alpha++) {
		double amount = 0.7 * (alpha / 255.0);
		double gamma = 1.0 / (2 * fmax(0.25, amount) + 0.5);

		for (value = 0; value < 256; value++) {
			memset(pixels[value], value, 3);
			pixels[value][3] = (unsigned char)alpha;
		}
		mkd_icon_highlight(&pixels[0][0], 256);
		for (value = 0; value < 256; value++) {
			int expected =
				(int)lround(pow(value / 255.0, gamma) * 255);

			CHECK(pixels[value][0] == expected &&
			      pixels[value][1] == expected &&
			      pixels[value][2] == expected &&
			      pixels[value][3] == alpha);
		}
	}
}

static void
test_cells(void)
{
	TrayCell *cell;
	CGColorRef white, white2, black;

	CHECK(tray_applets_known("battery") && tray_applets_known("sound"));
	CHECK(tray_applets_known("nowplaying") && tray_applets_known("wifi"));
	CHECK(tray_applets_known("bluetooth") &&
	      tray_applets_known("controlcenter") &&
	      !tray_applets_known("clock"));
	CHECK(tray_applets_active("controlcenter") &&
	      !tray_applets_active("keyboard") &&
	      !tray_applets_active("clock"));
	white = CGColorCreateSRGB(1, 1, 1, 1);
	white2 = CGColorCreateSRGB(1, 1, 1, 1);
	black = CGColorCreateSRGB(0, 0, 0, 1);
	CHECK((cell = tray_cell_new()) && !strcmp(tray_cell_icon(cell), ""));
	CHECK(!drew(tray_cell_draw(cell, "battery", NULL, NULL, 30, 48, 2, 0,
	                           white)));
	/* Baseline draw and clean-hit invariants (NULL == "", color value
	 * equality). */
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", NULL,
	                          30, 48, 2, 0, white)));
	CHECK(!strcmp(tray_cell_icon(cell), "network-wireless-off"));
	CHECK(!drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "",
	                           30, 48, 2, 0, white)));
	CHECK(!drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "",
	                           30, 48, 2, 0, white2)));

	/* Exhaustive single-field dirty predicate proof across all 7 key
	 * fields: icon, label, width, height, scale, hover, color. */
	/* 1. icon */
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-bluetooth", "", 30,
	                          48, 2, 0, white)));
	CHECK(!strcmp(tray_cell_icon(cell), "network-bluetooth"));
	CHECK(!drew(tray_cell_draw(cell, "wifi", "network-bluetooth", "", 30,
	                           48, 2, 0, white)));
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "", 30,
	                          48, 2, 0, white)));
	/* 2. label */
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "x",
	                          30, 48, 2, 0, white)));
	CHECK(!drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "x",
	                           30, 48, 2, 0, white)));
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "", 30,
	                          48, 2, 0, white)));
	/* 3. width */
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "", 36,
	                          48, 2, 0, white)));
	CHECK(!drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "",
	                           36, 48, 2, 0, white)));
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "", 30,
	                          48, 2, 0, white)));
	/* 4. height */
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "", 30,
	                          56, 2, 0, white)));
	CHECK(!drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "",
	                           30, 56, 2, 0, white)));
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "", 30,
	                          48, 2, 0, white)));
	/* 5. scale */
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "", 30,
	                          48, 1, 0, white)));
	CHECK(!drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "",
	                           30, 48, 1, 0, white)));
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "", 30,
	                          48, 2, 0, white)));
	/* 6. hovered */
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "", 30,
	                          48, 2, 1, white)));
	CHECK(!drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "",
	                           30, 48, 2, 1, white)));
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "", 30,
	                          48, 2, 0, white)));
	/* 7. color (value change and NULL) */
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "", 30,
	                          48, 2, 0, black)));
	CHECK(!drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "",
	                           30, 48, 2, 0, black)));
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "", 30,
	                          48, 2, 0, NULL)));
	CHECK(!drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "",
	                           30, 48, 2, 0, NULL)));

	CHECK(tray_applets_known("keyboard"));
	CHECK(drew(tray_cell_draw(cell, "keyboard", "", "en", 30, 56, 2, 1,
	                          black)));
	CHECK(!strcmp(tray_cell_icon(cell), "en"));
	CHECK(!drew(tray_cell_draw(cell, "keyboard", "", "", 30, 56, 2, 1,
	                           black)));
	mkd_tray_applets_trim_caches();
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "", 30,
	                          48, 2, 0, white)));
	tray_cell_free(cell);
	CGColorRelease(white);
	CGColorRelease(white2);
	CGColorRelease(black);
}

static void
test_battery_and_art(const char *art_root)
{
	char icon[32], label[16], path[PATH_MAX];
	const char *reps[3];
	CGImageRef plain, active, cell;
	CGColorRef color;
	DIR *directory;
	struct dirent *entry;
	struct stat st;
	unsigned assets = 0;
	size_t i;

	tray_battery_read(icon, sizeof(icon), label, sizeof(label));
	CHECK(!strncmp(icon, "battery-", 8));
	plain = tray_art(icon, 1, 0);
	active = tray_art(icon, 1, 1);
	CHECK(plain && CGImageGetWidth(plain) == 44);
	CHECK(active && active != plain && tray_art(icon, 1, 1) == active);
	CHECK(!tray_art("no-such-icon", 1, 0));
	/* Verify existence of all tray assets (22.png + 44.png). */
	directory = opendir(art_root);
	CHECK(directory);
	while ((entry = readdir(directory))) {
		if (entry->d_name[0] == '.')
			continue;
		CHECK(snprintf(path, sizeof(path), "%s/%s", art_root,
		               entry->d_name) < (int)sizeof(path));
		if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode))
			continue;
		CHECK(snprintf(path, sizeof(path), "%s/%s/22.png", art_root,
		               entry->d_name) < (int)sizeof(path) &&
		      stat(path, &st) == 0 && S_ISREG(st.st_mode) &&
		      st.st_size > 0);
		CHECK(snprintf(path, sizeof(path), "%s/%s/44.png", art_root,
		               entry->d_name) < (int)sizeof(path) &&
		      stat(path, &st) == 0 && S_ISREG(st.st_mode) &&
		      st.st_size > 0);
		assets++;
	}
	closedir(directory);
	/* Full 3-variant decode/highlight on 3 representative icons. */
	reps[0] = icon;
	reps[1] = "network-wireless-off";
	reps[2] = "audio-volume-high";
	for (i = 0; i < TEST_LEN(reps); i++) {
		CGImageRef p2 = tray_art(reps[i], 1, 0);
		CGImageRef p1 = tray_art(reps[i], 0, 0);
		CGImageRef hi = tray_art(reps[i], 1, 1);

		CHECK(p2 && p1 && hi && hi != p2 &&
		      tray_art(reps[i], 1, 1) == hi);
	}
	CHECK(assets > 0 && tray_art(icon, 1, 0) == plain);
	cell = tray_art_create_cell(30, 48, 2, plain, "", NULL);
	CHECK(cell && CGImageGetWidth(cell) == 60 &&
	      CGImageGetHeight(cell) == 96);
	CGImageRelease(cell);
	color = CGColorCreateSRGB(1, 1, 1, 1);
	cell = tray_art_create_cell(60, 48, 2, plain, "100%", color);
	CHECK(cell && CGImageGetWidth(cell) == 120);
	CGImageRelease(cell);
	CGColorRelease(color);
	check_highlight();
	CGImageRetain(plain);
	tray_art_root("/nonexistent/mkd-artwork");
	CHECK(!tray_art(icon, 1, 0) && CGImageGetWidth(plain) == 44);
	CGImageRelease(plain);
	tray_art_root(art_root);
	CHECK(tray_art(icon, 1, 0));
}

static void
test_expander(void)
{
	id layer, down, up, turn, rot;
	void *pool = objc_autoreleasePoolPush();

	layer = MID(CLS("CALayer"), "layer");
	tray_expander_show(layer, 30, 48, 2, 0, 0);
	CHECK(mkd_count(MID(layer, "sublayers")) == 2);
	down = named_sublayer(layer, "down");
	up = named_sublayer(layer, "up");
	CHECK(MID(down, "contents") && MID(up, "contents") &&
	      MSG(float, down, "opacity") == 1.0f);
	CHECK(MSG(float, up, "opacity") == 0.0f &&
	      !mkd_count(MID(down, "animationKeys")));
	CHECK(CGPointEqualToPoint(MSG(CGPoint, down, "position"),
	                          CGPointMake(15, 24)));
	tray_expander_show(layer, 30, 48, 2, 1, 0);
	CHECK(MSG(float, down, "opacity") == 0.0f &&
	      MSG(float, up, "opacity") == 1.0f);
	turn = MSG1(id, down, "animationForKey:", id, STR("rotation"));
	CHECK(turn && fabs(MSG(double, turn, "duration") - 0.1) < 1e-9);
	CHECK(fabs(mkd_double(MID(turn, "toValue")) - M_PI) < 1e-9);
	rot = MSG1(id, up, "valueForKeyPath:", id,
	           STR("transform.rotation.z"));
	CHECK(mkd_double(rot) == 0);
	MV(down, "removeAllAnimations");
	tray_expander_show(layer, 30, 48, 2, 1, 1);
	CHECK(!mkd_count(MID(down, "animationKeys")) &&
	      mkd_count(MID(layer, "sublayers")) == 2);
	tray_expander_show(layer, 30, 48, 2, 0, 0);
	CHECK(MSG(float, down, "opacity") == 1.0f &&
	      MSG(float, up, "opacity") == 0.0f &&
	      MSG1(id, down, "animationForKey:", id, STR("rotation")));
	tray_expander_clear(layer);
	CHECK(!named_sublayer(layer, "down") && !named_sublayer(layer, "up"));
	objc_autoreleasePoolPop(pool);
}

static int kb_reports;
static char kb_icon[32], kb_label[16];

static void
kb_changed(const char *icon, const char *label, void *context)
{
	(void)context;
	kb_reports++;
	snprintf(kb_icon, sizeof(kb_icon), "%s", icon);
	snprintf(kb_label, sizeof(kb_label), "%s", label);
}

static void
test_keyboard(void)
{
	char icon[32], label[16];
	size_t count;

	tray_keyboard_format(0, "en-US", icon, sizeof(icon), label,
	                     sizeof(label));
	CHECK(!*icon && !*label);
	tray_keyboard_format(1, "tr", icon, sizeof(icon), label,
	                     sizeof(label));
	CHECK(!*icon && !*label);
	tray_keyboard_format(2, "en-US", icon, sizeof(icon), label,
	                     sizeof(label));
	CHECK(!*icon && !strcmp(label, "en"));
	tray_keyboard_format(2, "tr", icon, sizeof(icon), label,
	                     sizeof(label));
	CHECK(!*icon && !strcmp(label, "tr"));
	tray_keyboard_format(2, "", icon, sizeof(icon), label, sizeof(label));
	CHECK(!strcmp(icon, "input-keyboard") && !*label);
	tray_keyboard_format(2, NULL, icon, sizeof(icon), label,
	                     sizeof(label));
	CHECK(!strcmp(icon, "input-keyboard") && !*label);
	count = tray_keyboard_count();
	tray_keyboard_read(icon, sizeof(icon), label, sizeof(label));
	if (count <= 1) {
		CHECK(!*icon && !*label);
	} else {
		CHECK(!*label != !*icon && !strchr(label, '-'));
		CHECK(!*icon || !strcmp(icon, "input-keyboard"));
	}
	tray_keyboard_start(kb_changed, NULL);
	CHECK(kb_reports == 1 && !strcmp(kb_icon, icon) &&
	      !strcmp(kb_label, label));
	tray_keyboard_stop();
	tray_keyboard_stop();
}

static int cb_reports, cb_repeats;
static const char *cb_last;

static void
applet_changed(const char *icon, const char *label, void *context)
{
	(void)label;
	(void)context;
	if (cb_last && !strcmp(cb_last, icon))
		cb_repeats++;
	cb_reports++;
	cb_last = icon;
	test_runloop_signal();
}

static int
has_report(void *ctx)
{
	(void)ctx;
	return cb_reports > 0;
}

static void
mark_drained(void *ctx)
{
	*(int *)ctx = 1;
	test_runloop_signal();
}

static int
is_drained(void *ctx)
{
	return *(int *)ctx;
}

static void
drain_main_fence(void)
{
	int done = 0;

	dispatch_async_f(dispatch_get_main_queue(), &done, mark_drained);
	CHECK(test_drain_runloop_until(is_drained, &done, 1.0));
}

static int
sound_rank(const char *icon)
{
	if (!strcmp(icon, "audio-volume-muted"))
		return 0;
	if (!strcmp(icon, "audio-volume-low"))
		return 1;
	if (!strcmp(icon, "audio-volume-medium"))
		return 2;
	if (!strcmp(icon, "audio-volume-high"))
		return 3;
	return -1;
}

static void
test_sound_and_playing(void)
{
	static const double edge_nonfinite[] = { NAN, INFINITY, -INFINITY,
	                                         -0.0, 0.0 };
	int seen, step, prev_rank = -1;
	size_t i;

	/* Exhaustive tray_sound_icon sweep across [-0.1, 1.1] with
	 * monotonicity and mute-dominance invariants. */
	for (step = -100; step <= 1100; step++) {
		double v = step / 1000.0;
		const char *unmuted = tray_sound_icon(0, v);
		const char *muted = tray_sound_icon(1, v);
		long pct = v > 0.0 ? lround(v * 100.0) : 0;
		int rank = sound_rank(unmuted);
		int exp_rank = pct <= 0  ? 0 :
		               pct <= 25 ? 1 :
		               pct <= 75 ? 2 :
		                           3;

		CHECK(!strcmp(muted, "audio-volume-muted"));
		CHECK(rank == exp_rank && rank >= prev_rank);
		prev_rank = rank;
	}
	for (i = 0; i < TEST_LEN(edge_nonfinite); i++) {
		CHECK(!strcmp(tray_sound_icon(0, edge_nonfinite[i]),
		              "audio-volume-muted"));
		CHECK(!strcmp(tray_sound_icon(1, edge_nonfinite[i]),
		              "audio-volume-muted"));
	}
	/* Exact lround rounding boundaries (0.005, 0.255, 0.755). */
	CHECK(!strcmp(tray_sound_icon(0, nextafter(0.005, 0.0)),
	              "audio-volume-muted"));
	CHECK(!strcmp(tray_sound_icon(0, 0.005), "audio-volume-low"));
	CHECK(!strcmp(tray_sound_icon(0, nextafter(0.255, 0.0)),
	              "audio-volume-low"));
	CHECK(!strcmp(tray_sound_icon(0, 0.255), "audio-volume-medium"));
	CHECK(!strcmp(tray_sound_icon(0, nextafter(0.755, 0.0)),
	              "audio-volume-medium"));
	CHECK(!strcmp(tray_sound_icon(0, 0.755), "audio-volume-high"));
	CHECK(!strcmp(tray_playing_icon(1), "media-playback-playing"));
	CHECK(!strcmp(tray_playing_icon(2), "media-playback-playing"));
	CHECK(!strcmp(tray_playing_icon(-1), "media-playback-playing"));
	CHECK(!strcmp(tray_playing_icon(0), "media-playback-paused"));

	/* Deterministic callback & stop-suppression fences (zero sleeps). */
	cb_reports = cb_repeats = 0;
	cb_last = NULL;
	tray_sound_start(applet_changed, NULL);
	CHECK(cb_reports == 0);
	CHECK(test_drain_runloop_until(has_report, NULL, 2.0));
	CHECK(cb_reports == 1 && !strncmp(cb_last, "audio-volume-", 13));
	tray_sound_start(applet_changed, NULL);
	tray_sound_stop();
	drain_main_fence();
	CHECK(cb_reports == 1);
	tray_sound_stop();

	cb_reports = cb_repeats = 0;
	cb_last = NULL;
	tray_playing_start(applet_changed, NULL);
	CHECK(test_drain_runloop_until(has_report, NULL, 2.0));
	CHECK(cb_reports >= 1 && !strncmp(cb_last, "media-playback-", 15));
	CHECK(!cb_repeats);
	tray_playing_start(applet_changed, NULL);
	tray_playing_stop();
	seen = cb_reports;
	drain_main_fence();
	CHECK(cb_reports == seen);
	tray_playing_stop();
}

static void
write_rgba_png(const char *path, size_t w, size_t h, unsigned char r,
               unsigned char g, unsigned char b, unsigned char a)
{
	unsigned char *px = calloc(w * h, 4);
	CGContextRef ctx;
	CGImageRef img;
	size_t i;

	CHECK(px != NULL);
	for (i = 0; i < w * h; i++) {
		px[i * 4 + 0] = r;
		px[i * 4 + 1] = g;
		px[i * 4 + 2] = b;
		px[i * 4 + 3] = a;
	}
	ctx = mkd_image_rgba_ctx(px, w, h);
	CHECK(ctx != NULL);
	img = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	free(px);
	CHECK(img != NULL && mkd_image_write_png(img, path) == 0);
	CGImageRelease(img);
}

static void
test_tray_highlight_rect_and_update(const char *root)
{
	char tabbar[PATH_MAX], tmpdir[PATH_MAX], path[PATH_MAX];
	static const char *const pieces[5] = { "center", "top", "bottom",
	                                       "left", "right" };
	static const size_t pw[5] = { 4, 4, 4, 10, 10 };
	static const size_t ph[5] = { 4, 3, 1, 4, 4 };
	CGRect comp = CGRectMake(0, 0, 200, 48);
	CGRect r;
	id host, layer;
	struct mkd_tray_highlight *hl;
	FILE *fp;
	size_t i;
	void *pool = objc_autoreleasePoolPush();

	/* Pure 1-row expansion vs 2-row exact cell rect. */
	r = mkd_tray_highlight_rect(CGRectMake(10, 0, 30, 48), comp, 6, 6);
	CHECK(CGRectEqualToRect(r, CGRectMake(4, 0, 42, 48)));
	r = mkd_tray_highlight_rect(CGRectMake(10, 0, 18, 48), comp, 4, 4);
	CHECK(CGRectEqualToRect(r, CGRectMake(6, 0, 26, 48)));
	r = mkd_tray_highlight_rect(CGRectMake(10, 0, 28, 24), comp, 6, 6);
	CHECK(CGRectEqualToRect(r, CGRectMake(10, 0, 28, 24)));
	r = mkd_tray_highlight_rect(CGRectZero, comp, 6, 6);
	CHECK(CGRectIsEmpty(r));

	host = MID(CLS("CALayer"), "layer");
	hl = mkd_tray_highlight_new(host);
	CHECK(hl != NULL);
	layer = mkd_tray_highlight_layer(hl);
	CHECK(layer != nil);

	/* Oxygen 1-row (30->42) and 2-row (28->28) update. */
	if (snprintf(tabbar, sizeof(tabbar), "%s/build/assets/tabbar", root) <
	            (int)sizeof(tabbar) &&
	    test_is_filef(tabbar, "pieces.tsv")) {
		mkd_tray_highlight_set_theme(hl, tabbar, 1, 2.0);
		r = mkd_tray_highlight_rect(CGRectMake(10, 0, 30, 48), comp, 6,
		                            6);
		mkd_tray_highlight_update(hl, r, 1, 0);
		CHECK(MID(layer, "contents") != nil &&
		      fabs(MSG(CGRect, layer, "bounds").size.width - 42.0) <
		              1e-4);
		r = mkd_tray_highlight_rect(CGRectMake(10, 0, 28, 24), comp, 6,
		                            6);
		mkd_tray_highlight_update(hl, r, 1, 0);
		CHECK(MID(layer, "contents") != nil &&
		      fabs(MSG(CGRect, layer, "bounds").size.width - 28.0) <
		              1e-4 &&
		      fabs(MSG(CGRect, layer, "bounds").size.height - 24.0) <
		              1e-4);
	}

	/* Breeze-like 10+10 borders: raw 18 fails, expanded 18->26 succeeds.
	 */
	test_mkdtemp(tmpdir, sizeof(tmpdir), "mkd-tray-hl");
	CHECK(snprintf(path, sizeof(path), "%s/pieces.tsv", tmpdir) <
	      (int)sizeof(path));
	fp = fopen(path, "w");
	CHECK(fp != NULL);
	fputs("frame\tnorth-active-tab\t0\n", fp);
	for (i = 0; i < 5; i++) {
		fprintf(fp, "north-active-tab-%s\t%zu\t%zu\n", pieces[i],
		        pw[i], ph[i]);
		CHECK(snprintf(path, sizeof(path),
		               "%s/north-active-tab-%s.png", tmpdir,
		               pieces[i]) < (int)sizeof(path));
		write_rgba_png(path, pw[i] * 2, ph[i] * 2, 60, 140, 220, 200);
	}
	fclose(fp);
	mkd_tray_highlight_set_theme(hl, tmpdir, 1, 2.0);
	mkd_tray_highlight_update(hl, CGRectMake(10, 0, 18, 48), 1, 0);
	CHECK(MID(layer, "contents") == nil);
	r = mkd_tray_highlight_rect(CGRectMake(10, 0, 18, 48), comp, 4, 4);
	mkd_tray_highlight_update(hl, r, 1, 0);
	CHECK(MID(layer, "contents") != nil &&
	      fabs(MSG(CGRect, layer, "bounds").size.width - 26.0) < 1e-4);
	mkd_tray_highlight_free(hl);
	for (i = 0; i < 5; i++) {
		snprintf(path, sizeof(path), "%s/north-active-tab-%s.png",
		         tmpdir, pieces[i]);
		unlink(path);
	}
	snprintf(path, sizeof(path), "%s/pieces.tsv", tmpdir);
	unlink(path);
	rmdir(tmpdir);
	objc_autoreleasePoolPop(pool);
}

static id
make_mouse_event(unsigned long type, CGPoint pt)
{
	typedef id (*ev_fn)(id, SEL, unsigned long, CGPoint, unsigned long,
	                    double, long, id, long, long, float);
	ev_fn fn = (ev_fn)objc_msgSend;

	return fn(CLS("NSEvent"),
	          MKD_SEL("mouseEventWithType:location:modifierFlags:"
	                  "timestamp:windowNumber:context:eventNumber:"
	                  "clickCount:pressure:"),
	          type, pt, 0UL, 1.0, 0L, nil, 1L, 1L, 1.0f);
}

static void
test_controlcenter_expander_view(void)
{
	Class rv_cls = mkd_tray_item_view_class();
	id cc, wifi, cfg, down, before, after, ev;
	CGImageRef before_img;
	CATransform3D xf;
	void *pool = objc_autoreleasePoolPush();

	/* controlcenter expander: identical pixels on hover, identity on
	 * press. */
	cc = MSG1(id, MID((id)rv_cls, "alloc"), "initWithFrame:", CGRect,
	          CGRectMake(0, 0, 30, 48));
	cfg = mkd_dict();
	mkd_put(cfg, "applet", STR("controlcenter"));
	mkd_put(cfg, "icon", STR("arrow-down"));
	mkd_put(cfg, "interactive", mkd_boolean(1));
	mkd_put(cfg, "scale", mkd_number(2.0));
	MV2(cc, "configureTrayItem:pixels:", id, cfg, id, nil);
	MV(cc, "drawApplet");
	down = named_sublayer(MID(cc, "layer"), "down");
	CHECK(down != nil && MID(down, "contents") != nil);
	before = MID(down, "contents");
	before_img = CGImageRetain((CGImageRef)before);
	MV1(cc, "mouseEntered:", id, nil);
	after = MID(down, "contents");
	CHECK(after != nil && mkd_image_equal(before_img, (CGImageRef)after));
	CGImageRelease(before_img);
	ev = make_mouse_event(1UL, CGPointMake(15, 24));
	MV1(cc, "mouseDown:", id, ev);
	xf = MSG(CATransform3D, MID(cc, "layer"), "transform");
	CHECK(CATransform3DEqualToTransform(xf, CATransform3DIdentity));
	CFRelease(cc);

	/* Contrast: regular wifi applet DOES shrink on press. */
	wifi = MSG1(id, MID((id)rv_cls, "alloc"), "initWithFrame:", CGRect,
	            CGRectMake(0, 0, 30, 48));
	cfg = mkd_dict();
	mkd_put(cfg, "applet", STR("wifi"));
	mkd_put(cfg, "icon", STR("network-wireless-off"));
	mkd_put(cfg, "interactive", mkd_boolean(1));
	mkd_put(cfg, "scale", mkd_number(2.0));
	MV2(wifi, "configureTrayItem:pixels:", id, cfg, id, nil);
	MV1(wifi, "mouseDown:", id, ev);
	xf = MSG(CATransform3D, MID(wifi, "layer"), "transform");
	CHECK(!CATransform3DEqualToTransform(xf, CATransform3DIdentity));
	CFRelease(wifi);
	objc_autoreleasePoolPop(pool);
}

static int
image_has_visible_pixels(CGImageRef img)
{
	size_t w, h, i, n;
	CGContextRef cx;
	const unsigned char *px;
	int visible = 0;

	if (!img)
		return 0;
	w = CGImageGetWidth(img);
	h = CGImageGetHeight(img);
	if (!w || !h || !(cx = mkd_bitmap_ctx(w, h, 0, 0)))
		return 0;
	CGContextDrawImage(cx, CGRectMake(0, 0, (CGFloat)w, (CGFloat)h), img);
	px = CGBitmapContextGetData(cx);
	for (i = 0, n = w * h; px && i < n; i++)
		if (px[i * 4 + 3] > 16) {
			visible = 1;
			break;
		}
	CGContextRelease(cx);
	return visible;
}

static void
test_late_art_and_timer_width(const char *art_root)
{
	static const char *const ticks[] = { "00:00", "01:11", "04:58",
	                                     "12:34", "59:59", "88:88" };
	TrayCell *cell;
	CGColorRef white;
	CGImageRef img;
	double w0, wt, h1, h2;
	size_t i;

	white = CGColorCreateSRGB(1, 1, 1, 1);
	cell = tray_cell_new();
	CHECK(cell != NULL && white != NULL);

	/* Startup before tray_art_root must never cache a blank image. */
	tray_art_root("/nonexistent/mkd-startup-race");
	CHECK(!tray_cell_draw(cell, "spotlight", NULL, NULL, 30, 48, 2, 0,
	                      white));
	/* Labeled fallback draws text but stays uncached until art loads. */
	img = tray_cell_draw(cell, "timer", "chronometer", "04:58", 66, 48, 2,
	                     0, white);
	CHECK(img != NULL);
	CGImageRelease(img);
	tray_art_root(art_root);
	img = tray_cell_draw(cell, "spotlight", NULL, NULL, 30, 48, 2, 0,
	                     white);
	CHECK(img != NULL && image_has_visible_pixels(img));
	CGImageRelease(img);
	CHECK(!tray_cell_draw(cell, "spotlight", NULL, NULL, 30, 48, 2, 0,
	                      white));
	/* Reloading tray_art_root must invalidate already-drawn cells. */
	tray_art_root(art_root);
	img = tray_cell_draw(cell, "spotlight", NULL, NULL, 30, 48, 2, 0,
	                     white);
	CHECK(img != NULL && image_has_visible_pixels(img));
	CGImageRelease(img);

	/* Tabular numerals keep timer width identical across every tick and
	 * KDE timer state icons (idle/running/paused) all render cleanly. */
	{
		static const char *const timer_icons[] = {
			"chronometer", "chronometer-pause", "chronometer-start"
		};

		for (i = 0; i < TEST_LEN(timer_icons); i++) {
			CGImageRef ti = tray_art(timer_icons[i], 1, 0);

			CHECK(ti != NULL && image_has_visible_pixels(ti));
		}
	}
	w0 = tray_art_measure_width("chronometer", ticks[0], 30.0);
	CHECK(w0 > 50.0);
	for (i = 1; i < TEST_LEN(ticks); i++) {
		wt = tray_art_measure_width("chronometer-pause", ticks[i],
		                            30.0);
		CHECK(fabs(wt - w0) < 1e-6);
	}
	h1 = tray_art_measure_width("chronometer", "1:01:11", 30.0);
	h2 = tray_art_measure_width("chronometer", "8:58:58", 30.0);
	CHECK(fabs(h1 - h2) < 1e-6 && h1 > w0);

	tray_cell_free(cell);
	CGColorRelease(white);
}

static void
test_expanded_applets_and_assets(const char *art_root)
{
	const char *const *icons;
	size_t nicons = 0, i;
	char icon[48], label[32], path[PATH_MAX];
	CGImageRef img, cell;
	CGColorRef white;
	double w0, w1;

	/* Catalog applets are known; only panel-monitored ones report
	 * monitored. */
	CHECK(tray_applets_known("spotlight") &&
	      !tray_applets_monitored("spotlight"));
	CHECK(tray_applets_known("weather") &&
	      !tray_applets_monitored("weather"));
	CHECK(tray_applets_known("timemachine") && tray_applets_known("vpn") &&
	      tray_applets_known("focus") && tray_applets_known("passwords") &&
	      tray_applets_known("siri") &&
	      tray_applets_known("stagemanager") &&
	      tray_applets_known("timer"));
	CHECK(tray_applets_monitored("battery") &&
	      tray_applets_monitored("energymode") &&
	      tray_applets_monitored("userswitcher") &&
	      tray_applets_monitored("wifi"));

	/* Energy mode & Fast User Switching formatters. */
	CHECK(!strcmp(tray_energy_icon(0), "speedometer"));
	CHECK(!strcmp(tray_energy_icon(1), "battery-profile-powersave"));
	tray_user_format(0, "Alice Example", "alice", icon, sizeof(icon),
	                 label, sizeof(label));
	CHECK(!strcmp(icon, "user-identity") &&
	      !strcmp(label, "Alice Example"));
	tray_user_format(1, "Alice Example", "alice", icon, sizeof(icon),
	                 label, sizeof(label));
	CHECK(!strcmp(icon, "user-identity") && !strcmp(label, "alice"));
	tray_user_format(2, "Alice Example", "alice", icon, sizeof(icon),
	                 label, sizeof(label));
	CHECK(!strcmp(icon, "user-identity") && !label[0]);

	/* Explicit keyboard display never returns empty icon+label. */
	tray_keyboard_display(icon, sizeof(icon), label, sizeof(label));
	CHECK(icon[0] || label[0]);

	/* Dynamic width measurement and icon-first cell drawing. */
	w0 = tray_art_measure_width("weather-many-clouds", "", 30.0);
	w1 = tray_art_measure_width("weather-many-clouds",
	                            "10\xc2\xb0"
	                            "C",
	                            30.0);
	CHECK(w0 == 30.0 && w1 > 45.0);
	white = CGColorCreateSRGB(1, 1, 1, 1);
	img = tray_art("weather-many-clouds", 1, 0);
	CHECK(img != NULL);
	cell = tray_art_create_cell_ordered(w1, 48, 2, img,
	                                    "10\xc2\xb0"
	                                    "C",
	                                    white, 1);
	CHECK(cell && CGImageGetWidth(cell) == (size_t)ceil(w1 * 2));
	CGImageRelease(cell);
	CGColorRelease(white);

	/* Every icon listed in the shared catalog must exist at 1x and 2x and
	 * render visible non-empty pixels. */
	icons = mkd_menubar_tray_icons(&nicons);
	CHECK(icons && nicons >= 90);
	for (i = 0; i < nicons; i++) {
		CGImageRef ic_img;

		CHECK(snprintf(path, sizeof(path), "%s/%s/22.png", art_root,
		               icons[i]) < (int)sizeof(path));
		CHECK(test_is_file(path));
		CHECK(snprintf(path, sizeof(path), "%s/%s/44.png", art_root,
		               icons[i]) < (int)sizeof(path));
		CHECK(test_is_file(path));
		ic_img = mkd_image_load(path);
		CHECK(ic_img != NULL && image_has_visible_pixels(ic_img));
		CGImageRelease(ic_img);
	}
	test_late_art_and_timer_width(art_root);
}

static int watch_hits;

static void
watch_changed(void *ctx)
{
	(void)ctx;
	watch_hits++;
}

static void
test_watch_pause_resume(const char *art_root)
{
	const char *ic = NULL, *lb = NULL;
	char bat_ic[48], eng_ic[48];

	watch_hits = 0;
	tray_applets_watch(art_root, watch_changed, NULL);
	CHECK(tray_applet_state("controlcenter", &ic, &lb) &&
	      !strcmp(ic, "arrow-down"));
	CHECK(tray_applet_state("battery", &ic, &lb) && ic && *ic);
	strlcpy(bat_ic, ic, sizeof(bat_ic));
	CHECK(tray_applet_state("energymode", &ic, &lb) && ic && *ic);
	strlcpy(eng_ic, ic, sizeof(eng_ic));

	/* Pausing stops monitors without wiping cached applet icons. */
	tray_applets_pause();
	tray_applets_pause();
	CHECK(tray_applet_state("battery", &ic, &lb) && !strcmp(ic, bat_ic));
	CHECK(tray_applet_state("energymode", &ic, &lb) &&
	      !strcmp(ic, eng_ic));

	/* Resuming restarts monitors cleanly without losing valid state. */
	tray_applets_resume();
	tray_applets_resume();
	CHECK(tray_applet_state("battery", &ic, &lb) && ic && *ic);
	CHECK(tray_applet_state("energymode", &ic, &lb) && ic && *ic);

	tray_applets_unwatch();
	CHECK(tray_applet_state("battery", &ic, &lb) && !*ic && !*lb);
	CHECK(tray_applet_state("controlcenter", &ic, &lb) &&
	      !strcmp(ic, "arrow-down"));

	/* On-demand monitor masks start only requested applets and stop
	 * removed ones cleanly. */
	CHECK(tray_applet_mon_bit("battery") == TRAY_MON_BATTERY &&
	      tray_applet_mon_bit("wifi") == TRAY_MON_WIFI &&
	      tray_applet_mon_bit("bluetooth") == TRAY_MON_BLUETOOTH &&
	      tray_applet_mon_bit("controlcenter") == 0);
	tray_applets_watch_mask(art_root, TRAY_MON_BATTERY, watch_changed,
	                        NULL);
	CHECK(tray_applet_state("battery", &ic, &lb) && ic && *ic);
	CHECK(tray_applet_state("energymode", &ic, &lb) && !*ic && !*lb);
	tray_applets_set_wanted(TRAY_MON_ENERGYMODE);
	CHECK(tray_applet_state("battery", &ic, &lb) && !*ic && !*lb);
	CHECK(tray_applet_state("energymode", &ic, &lb) && ic && *ic);
	tray_applets_unwatch();
}

static int
run_tray_applets(const char *arg)
{
	char art_root[PATH_MAX];

	if (test_is_filef(arg, "colors")) {
		CHECK(snprintf(art_root, sizeof(art_root), "%s", arg) <
		      (int)sizeof(art_root));
	} else {
		CHECK(snprintf(art_root, sizeof(art_root),
		               "%s/build/assets/tray",
		               arg) < (int)sizeof(art_root));
	}
	kb_reports = 0;
	tray_art_root(art_root);
	test_cells();
	test_battery_and_art(art_root);
	test_expanded_applets_and_assets(art_root);
	test_expander();
	test_tray_highlight_rect_and_update(arg);
	test_controlcenter_expander_view();
	test_keyboard();
	test_sound_and_playing();
	test_watch_pause_resume(art_root);
	puts("PASS: tray applets, artwork, highlight, expander, keyboard, "
	     "sound and now-playing");
	return 0;
}

int
test_tray_applets(const char *root)
{
	return run_tray_applets(root ? root : ".");
}
