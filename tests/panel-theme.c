#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "../src/menubar/panel-theme.h"

static int failed;

static int
same_opt(double a, double b)
{
	if (isnan(b))
		return isnan(a);
	return !isnan(a) && fabs(a - b) < 1e-9;
}

static void
expect(const char *dir, const char *text, int blur, int adaptive, int contrast,
       double c, double i, double s, const char *what)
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
	if (theme.blurBehind != blur ||
	    theme.adaptiveTransparency != adaptive ||
	    theme.contrastEnabled != contrast ||
	    !same_opt(theme.contrast, c) || !same_opt(theme.intensity, i) ||
	    !same_opt(theme.saturation, s)) {
		printf("FAIL: %s: blur=%d adaptive=%d contrast=%d "
		       "c=%g i=%g s=%g\n",
		       what, theme.blurBehind, theme.adaptiveTransparency,
		       theme.contrastEnabled, theme.contrast, theme.intensity,
		       theme.saturation);
		failed = 1;
	} else {
		printf("PASS: %s\n", what);
	}
}

int
main(void)
{
	char dir[] = "/tmp/mak4-panel-theme-XXXXXX";
	struct mak4_panel_theme null_theme;

	if (!mkdtemp(dir))
		return 2;
	expect(dir, NULL, 1, 1, 0, NAN, NAN, NAN,
	       "a tree without plasmarc keeps default theme switches");
	expect(dir, "[Wallpaper]\ndefaultWidth=2560\n", 1, 0, 0, NAN, NAN, NAN,
	       "absent groups take Plasma's defaults");
	expect(dir,
	       "[ContrastEffect]\nenabled=true\ncontrast=0.3\nintensity=0.5\n"
	       "saturation=1.9\n\n[AdaptiveTransparency]\nenabled=true\n",
	       1, 1, 1, 0.3, 0.5, 1.9,
	       "Oxygen plasmarc enables contrast and adaptive opacity");
	expect(dir,
	       "[ContrastEffect]\nenabled=true\ncontrast=0.2\nsaturation=10\n",
	       1, 0, 1, 0.2, NAN, 10.0,
	       "Breeze plasmarc leaves omitted intensity as NaN");
	expect(dir,
	       "# comment\n; another\n[ ContrastEffect ]\n"
	       "  enabled = yes \n  contrast = 0.45 \n  intensity = 0.6 \n"
	       "  saturation = 1.7 \n",
	       1, 0, 1, 0.45, 0.6, 1.7,
	       "comments and whitespace around keys and values are trimmed");
	expect(dir,
	       "[BlurBehindEffect]\nenabled=false\r\n"
	       "[AdaptiveTransparency]\nenabled=0\n",
	       0, 0, 0, NAN, NAN, NAN, "a theme turns both effects off");
	expect(dir, "[BlurBehindEffect]\nenabledX=false\nenabled=yes\n", 1, 0,
	       0, NAN, NAN, NAN, "only the exact enabled key counts");
	null_theme = mak4_panel_theme_read(NULL);
	if (null_theme.blurBehind != 1 ||
	    null_theme.adaptiveTransparency != 1 ||
	    null_theme.contrastEnabled != 0 || !isnan(null_theme.contrast) ||
	    !isnan(null_theme.intensity) || !isnan(null_theme.saturation))
		failed = 1;
	expect(dir, NULL, 1, 1, 0, NAN, NAN, NAN, "cleanup");
	rmdir(dir);
	return failed;
}
