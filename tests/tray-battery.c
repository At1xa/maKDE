#include <CoreGraphics/CoreGraphics.h>
#include <dirent.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "../src/panel/icon-highlight.h"
#include "../src/panel/tray-applets.h"

#define CHECK(e) do { if (!(e)) { printf("%s:%d: failed %s\n", __FILE__, \
    __LINE__, #e); return 1; } } while (0)

static int
check_highlight(void)
{
	unsigned char pixels[256][4];
	int alpha, value;

	for (alpha = 0; alpha < 256; alpha++) {
		double amount = 0.7 * (alpha / 255.0);
		double gamma = 1.0 / (2 * fmax(0.25, amount) + 0.5);

		for (value = 0; value < 256; value++) {
			memset(pixels[value], value, 3);
			pixels[value][3] = alpha;
		}
		mak4_icon_highlight(&pixels[0][0], 256);
		for (value = 0; value < 256; value++) {
			int expected = lround(pow(value / 255.0, gamma) * 255);

			CHECK(pixels[value][0] == expected && pixels[value][1] == expected &&
			    pixels[value][2] == expected && pixels[value][3] == alpha);
		}
	}
	return 0;
}

int
main(int argc, char **argv)
{
	unsigned char px[8] = {64, 128, 255, 255, 0, 0, 0, 0};
	char icon[32], label[16];
	CGImageRef plain, active, cell;
	CGColorRef color;
	DIR *directory;
	struct dirent *entry;
	unsigned variants = 0;
	int retina, highlighted;

	CHECK(argc == 2);
	tray_battery_read(icon, sizeof(icon), label, sizeof(label));
	CHECK(!strncmp(icon, "battery-", 8));
	tray_art_root(argv[1]);
	plain = tray_art(icon, 1, 0);
	active = tray_art(icon, 1, 1);
	CHECK(plain && CGImageGetWidth(plain) == 44);
	CHECK(active && active != plain && tray_art(icon, 1, 1) == active);
	CHECK(!tray_art("no-such-icon", 1, 0));
	directory = opendir(argv[1]);
	CHECK(directory);
	while ((entry = readdir(directory))) {
		if (entry->d_name[0] == '.' ||
		    !tray_art(entry->d_name, 1, 0))
			continue;
		for (retina = 0; retina < 2; retina++)
			for (highlighted = 0; highlighted < 2; highlighted++) {
				CHECK(tray_art(entry->d_name, retina, highlighted));
				variants++;
			}
	}
	closedir(directory);
	CHECK(variants > 96 && tray_art(icon, 1, 0) == plain);
	/* A 30 by 48 pt cell at 2x, icon alone and with a label. */
	cell = tray_art_create_cell(30, 48, 2, plain, "", NULL);
	CHECK(cell && CGImageGetWidth(cell) == 60);
	CHECK(CGImageGetHeight(cell) == 96);
	CGImageRelease(cell);
	color = CGColorCreateSRGB(1, 1, 1, 1);
	cell = tray_art_create_cell(60, 48, 2, plain, "100%", color);
	CHECK(cell && CGImageGetWidth(cell) == 120);
	CGImageRelease(cell);
	CGColorRelease(color);
	/* Icon.active brightens colour, keeps alpha, skips transparent. */
	CHECK(!check_highlight());
	mak4_icon_highlight(px, 2);
	CHECK(px[0] > 64 && px[1] > 128 && px[2] == 255 && px[3] == 255);
	CHECK(!px[4] && !px[7]);
	CGImageRetain(plain);
	tray_art_root("/nonexistent/mak4-artwork");
	CHECK(!tray_art(icon, 1, 0) && CGImageGetWidth(plain) == 44);
	CGImageRelease(plain);
	tray_art_root(argv[1]);
	CHECK(tray_art(icon, 1, 0));
	printf("PASS: battery %s%s%s: tray artwork loads and highlights\n",
	    icon, *label ? " " : "", label);
	return 0;
}
