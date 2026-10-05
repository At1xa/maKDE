#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "../src/panel/tray-keyboard.h"

#define CHECK(e) do { if (!(e)) { printf("%s:%d: failed %s\n", __FILE__, \
    __LINE__, #e); return 1; } } while (0)

static void changed(const char *icon, const char *label, void *context);

static int reports;
static char shown[16];

static void
changed(const char *icon, const char *label, void *context)
{
	(void)icon;
	(void)context;
	reports++;
	snprintf(shown, sizeof(shown), "%s", label);
}

int
main(void)
{
	char icon[32], label[16];

	/* A language code without its region, or the icon without one. */
	tray_keyboard_read(icon, sizeof(icon), label, sizeof(label));
	CHECK(!*label != !*icon && !strchr(label, '-'));
	CHECK(!*icon || !strcmp(icon, "input-keyboard"));
	/* Starting reports the current source once; stopping is repeatable. */
	tray_keyboard_start(changed, NULL);
	CHECK(reports == 1 && !strcmp(shown, label));
	tray_keyboard_stop();
	tray_keyboard_stop();
	printf("PASS: keyboard %s: language label, one report on start, "
	    "stop\n", *label ? label : icon);
	return 0;
}
