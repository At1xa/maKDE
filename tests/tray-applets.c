#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <string.h>

#include "../src/panel/tray-applets.h"
#include "../src/panel/tray-art.h"

#define CHECK(e) do { if (!(e)) { printf("%s:%d: failed %s\n", __FILE__, \
    __LINE__, #e); return 1; } } while (0)

static int drew(CGImageRef image);

static int
drew(CGImageRef image)
{
	if (!image)
		return 0;
	CGImageRelease(image);
	return 1;
}

int
main(int argc, char **argv)
{
	TrayCell *cell;
	CGColorRef white, black;

	CHECK(argc == 2);
	tray_art_root(argv[1]);
	CHECK(tray_applets_known("battery") && tray_applets_known("sound"));
	CHECK(tray_applets_known("nowplaying") && tray_applets_known("wifi"));
	CHECK(tray_applets_known("bluetooth") &&
	    tray_applets_known("controlcenter") && !tray_applets_known("clock"));
	CHECK(tray_applets_active("controlcenter") &&
	    !tray_applets_active("keyboard") && !tray_applets_active("clock"));
	white = CGColorCreateSRGB(1, 1, 1, 1);
	black = CGColorCreateSRGB(0, 0, 0, 1);
	CHECK((cell = tray_cell_new()) && !strcmp(tray_cell_icon(cell), ""));
	/* An applet without state yet draws nothing. */
	CHECK(!drew(tray_cell_draw(cell, "battery", NULL, NULL, 30, 48, 2, 0,
	    white)));
	/* The owner's icon draws once; identical inputs draw nothing. */
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", NULL,
	    30, 48, 2, 0, white)));
	CHECK(!strcmp(tray_cell_icon(cell), "network-wireless-off"));
	CHECK(!drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "",
	    30, 48, 2, 0, white)));
	/* Hover, colour, size, label and icon each draw again. */
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "",
	    30, 48, 2, 1, white)));
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "",
	    30, 48, 2, 1, black)));
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "",
	    30, 56, 2, 1, black)));
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-wireless-off", "x",
	    30, 56, 2, 1, black)));
	CHECK(drew(tray_cell_draw(cell, "wifi", "network-bluetooth", "x",
	    30, 56, 2, 1, black)));
	CHECK(!strcmp(tray_cell_icon(cell), "network-bluetooth"));
	/* A label alone draws, and names the cell. */
	CHECK(tray_applets_known("keyboard"));
	CHECK(drew(tray_cell_draw(cell, "keyboard", "", "en", 30, 56, 2, 1,
	    black)));
	CHECK(!strcmp(tray_cell_icon(cell), "en"));
	CHECK(!drew(tray_cell_draw(cell, "keyboard", "", "", 30, 56, 2, 1,
	    black)));
	tray_cell_free(cell);
	CGColorRelease(white);
	CGColorRelease(black);
	printf("PASS: tray cells draw once per change of icon, label, size, "
	    "hover or colour\n");
	return 0;
}
