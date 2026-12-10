#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "../src/panel/tray-applets.h"

#define CHECK(e) do { if (!(e)) { printf("%s:%d: failed %s\n", __FILE__, \
    __LINE__, #e); return 1; } } while (0)

static void changed(const char *icon, const char *label, void *context);

static int reports;
static char shownicon[32], shown[16];

static void
changed(const char *icon, const char *label, void *context)
{
	(void)context;
	reports++;
	snprintf(shownicon, sizeof(shownicon), "%s", icon);
	snprintf(shown, sizeof(shown), "%s", label);
}

int
main(void)
{
	char icon[32], label[16];
	size_t count;

	/* Zero or one input source produces no keyboard applet state. */
	tray_keyboard_format(0, "en-US", icon, sizeof(icon), label,
	    sizeof(label));
	CHECK(!*icon && !*label);
	tray_keyboard_format(1, "tr", icon, sizeof(icon), label,
	    sizeof(label));
	CHECK(!*icon && !*label);
	/* More than one source shows the language code without its region. */
	tray_keyboard_format(2, "en-US", icon, sizeof(icon), label,
	    sizeof(label));
	CHECK(!*icon && !strcmp(label, "en"));
	tray_keyboard_format(2, "tr", icon, sizeof(icon), label,
	    sizeof(label));
	CHECK(!*icon && !strcmp(label, "tr"));
	/* Without a language tag, fall back to the keyboard icon. */
	tray_keyboard_format(2, "", icon, sizeof(icon), label, sizeof(label));
	CHECK(!strcmp(icon, "input-keyboard") && !*label);
	tray_keyboard_format(2, NULL, icon, sizeof(icon), label,
	    sizeof(label));
	CHECK(!strcmp(icon, "input-keyboard") && !*label);
	/* Live state matches the enabled input source count. */
	count = tray_keyboard_count();
	tray_keyboard_read(icon, sizeof(icon), label, sizeof(label));
	if (count <= 1) {
		CHECK(!*icon && !*label);
	} else {
		CHECK(!*label != !*icon && !strchr(label, '-'));
		CHECK(!*icon || !strcmp(icon, "input-keyboard"));
	}
	/* Starting reports the current state once; stopping is repeatable. */
	tray_keyboard_start(changed, NULL);
	CHECK(reports == 1 && !strcmp(shownicon, icon) &&
	    !strcmp(shown, label));
	tray_keyboard_stop();
	tray_keyboard_stop();
	printf("PASS: keyboard (%zu sources, %s): omitted at <= 1, "
	    "language label at > 1, one report on start, stop\n", count,
	    *label ? label : *icon ? icon : "none");
	return 0;
}
