#define TEST_FOUNDATION
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dirent.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "helpers.h"
#include "../src/objc.h"
#include "../src/panel/icon-highlight.h"
#include "../src/panel/tray-applets.h"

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
	CGColorRef white, black;

	CHECK(tray_applets_known("battery") && tray_applets_known("sound"));
	CHECK(tray_applets_known("nowplaying") && tray_applets_known("wifi"));
	CHECK(tray_applets_known("bluetooth") &&
	      tray_applets_known("controlcenter") &&
	      !tray_applets_known("clock"));
	CHECK(tray_applets_active("controlcenter") &&
	      !tray_applets_active("keyboard") &&
	      !tray_applets_active("clock"));
	white = CGColorCreateSRGB(1, 1, 1, 1);
	black = CGColorCreateSRGB(0, 0, 0, 1);
	CHECK((cell = tray_cell_new()) && !strcmp(tray_cell_icon(cell), ""));
	CHECK(!drew(tray_cell_draw(cell, "battery", NULL, NULL, 30, 48, 2, 0,
	                           white)));
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", NULL,
	                          30, 48, 2, 0, white)));
	CHECK(!strcmp(tray_cell_icon(cell), "network-wireless-off"));
	CHECK(!drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "",
	                           30, 48, 2, 0, white)));
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "", 30,
	                          48, 2, 1, white)));
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "", 30,
	                          48, 2, 1, black)));
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "", 30,
	                          56, 2, 1, black)));
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "x",
	                          30, 56, 2, 1, black)));
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-bluetooth", "x", 30,
	                          56, 2, 1, black)));
	CHECK(!strcmp(tray_cell_icon(cell), "network-bluetooth"));
	CHECK(tray_applets_known("keyboard"));
	CHECK(drew(tray_cell_draw(cell, "keyboard", "", "en", 30, 56, 2, 1,
	                          black)));
	CHECK(!strcmp(tray_cell_icon(cell), "en"));
	CHECK(!drew(tray_cell_draw(cell, "keyboard", "", "", 30, 56, 2, 1,
	                           black)));
	tray_cell_free(cell);
	CGColorRelease(white);
	CGColorRelease(black);
}

static void
test_battery_and_art(const char *art_root)
{
	char icon[32], label[16];
	CGImageRef plain, active, cell;
	CGColorRef color;
	DIR *directory;
	struct dirent *entry;
	unsigned loaded = 0;

	tray_battery_read(icon, sizeof(icon), label, sizeof(label));
	CHECK(!strncmp(icon, "battery-", 8));
	plain = tray_art(icon, 1, 0);
	active = tray_art(icon, 1, 1);
	CHECK(plain && CGImageGetWidth(plain) == 44);
	CHECK(active && active != plain && tray_art(icon, 1, 1) == active);
	CHECK(!tray_art("no-such-icon", 1, 0));
	directory = opendir(art_root);
	CHECK(directory);
	while ((entry = readdir(directory))) {
		if (entry->d_name[0] == '.' || !tray_art(entry->d_name, 1, 0))
			continue;
		CHECK(tray_art(entry->d_name, 0, 0) &&
		      tray_art(entry->d_name, 1, 1));
		loaded++;
	}
	closedir(directory);
	CHECK(loaded > 0 && tray_art(icon, 1, 0) == plain);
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
}

static int
has_report(void *ctx)
{
	(void)ctx;
	return cb_reports > 0;
}

static void
test_sound_and_playing(void)
{
	int seen;

	CHECK(!strcmp(tray_sound_icon(1, 1), "audio-volume-muted"));
	CHECK(!strcmp(tray_sound_icon(0, 0.004), "audio-volume-muted"));
	CHECK(!strcmp(tray_sound_icon(0, 0.25), "audio-volume-low"));
	CHECK(!strcmp(tray_sound_icon(0, 0.26), "audio-volume-medium"));
	CHECK(!strcmp(tray_sound_icon(0, 0.75), "audio-volume-medium"));
	CHECK(!strcmp(tray_sound_icon(0, 0.76), "audio-volume-high"));
	CHECK(!strcmp(tray_playing_icon(1), "media-playback-playing"));
	CHECK(!strcmp(tray_playing_icon(0), "media-playback-paused"));

	cb_reports = cb_repeats = 0;
	cb_last = NULL;
	tray_sound_start(applet_changed, NULL);
	CHECK(cb_reports == 0);
	CHECK(test_pump_runloop_until(has_report, NULL, 2.0));
	CHECK(cb_reports == 1 && !strncmp(cb_last, "audio-volume-", 13));
	tray_sound_start(applet_changed, NULL);
	tray_sound_stop();
	test_pump_runloop_for(0.05);
	CHECK(cb_reports == 1);
	tray_sound_stop();

	cb_reports = cb_repeats = 0;
	cb_last = NULL;
	tray_playing_start(applet_changed, NULL);
	CHECK(test_pump_runloop_until(has_report, NULL, 2.0));
	CHECK(cb_reports >= 1 && !strncmp(cb_last, "media-playback-", 15));
	CHECK(!cb_repeats);
	tray_playing_start(applet_changed, NULL);
	tray_playing_stop();
	seen = cb_reports;
	test_pump_runloop_for(0.05);
	CHECK(cb_reports == seen);
	tray_playing_stop();
}

int
main(int argc, char **argv)
{
	CHECK(argc == 2);
	tray_art_root(argv[1]);
	test_cells();
	test_battery_and_art(argv[1]);
	test_expander();
	test_keyboard();
	test_sound_and_playing();
	puts("PASS: tray applets, artwork, highlight, expander, keyboard, "
	     "sound and now-playing");
	return 0;
}
