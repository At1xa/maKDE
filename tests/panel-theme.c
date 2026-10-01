#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "../src/menubar/panel-theme.h"

static int failed;

static void
expect(const char *dir, const char *text, int blur, int adaptive,
    const char *what)
{
	struct mak4_panel_theme theme;
	char path[1024];
	FILE *file;

	snprintf(path, sizeof(path), "%s/plasmarc", dir);
	unlink(path);
	if (text) {
		if (!(file = fopen(path, "w")))
			abort();
		fputs(text, file);
		fclose(file);
	}
	theme = mak4_panel_theme_read(dir);
	if (theme.blurBehind != blur || theme.adaptiveTransparency != adaptive) {
		printf("FAIL: %s: blur=%d adaptive=%d\n", what, theme.blurBehind,
		    theme.adaptiveTransparency);
		failed = 1;
	} else
		printf("PASS: %s\n", what);
}

int
main(void)
{
	char dir[] = "/tmp/mak4-panel-theme-XXXXXX";

	if (!mkdtemp(dir))
		return 2;
	expect(dir, NULL, 1, 1, "a tree without plasmarc keeps Oxygen's switches");
	expect(dir, "[Wallpaper]\ndefaultWidth=2560\n", 1, 0,
	    "absent groups take Plasma's defaults");
	expect(dir, "[ContrastEffect]\nenabled=true\n\n[AdaptiveTransparency]\n"
	    "enabled=true\n", 1, 1, "Oxygen's plasmarc enables adaptive opacity");
	expect(dir, "[BlurBehindEffect]\nenabled=false\r\n[AdaptiveTransparency]\n"
	    "enabled=0\n", 0, 0, "a theme turns both effects off");
	expect(dir, "[BlurBehindEffect]\nenabledX=false\nenabled=yes\n", 1, 0,
	    "only the exact enabled key counts");
	if (mak4_panel_theme_read(NULL).blurBehind != 1)
		failed = 1;
	expect(dir, NULL, 1, 1, "cleanup");
	rmdir(dir);
	return failed;
}
