#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "../src/panel/tray-art.h"
#include "../src/panel/icon-highlight.h"
#include "../src/panel/tray-battery.h"

#define CHECK(e) do { if (!(e)) { printf("%s:%d: failed %s\n", __FILE__, \
    __LINE__, #e); return 1; } } while (0)

int
main(int argc, char **argv)
{
	unsigned char px[8] = {64, 128, 255, 255, 0, 0, 0, 0};
	char icon[32], label[16];
	CGImageRef plain, active, cell;
	CGColorRef color;

	CHECK(argc == 2);
	tray_battery_read(icon, sizeof(icon), label, sizeof(label));
	CHECK(!strncmp(icon, "battery-", 8));
	tray_art_root(argv[1]);
	plain = tray_art(icon, 1, 0);
	active = tray_art(icon, 1, 1);
	CHECK(plain && CGImageGetWidth(plain) == 44);
	CHECK(active && active != plain && tray_art(icon, 1, 1) == active);
	CHECK(!tray_art("no-such-icon", 1, 0));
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
	mak4_icon_highlight(px, 2, 0.7);
	CHECK(px[0] > 64 && px[1] > 128 && px[2] == 255 && px[3] == 255);
	CHECK(!px[4] && !px[7]);
	printf("PASS: battery %s%s%s: Oxygen artwork loads and highlights\n",
	    icon, *label ? " " : "", label);
	return 0;
}
