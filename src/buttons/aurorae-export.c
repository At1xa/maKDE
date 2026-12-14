/* aurorae-export THEME_DIR OUTDIR [COLORS]: renders Aurorae KWin buttons. */
#include <cairo.h>
#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include "../kde-core.h"
#include "../kde-svg.h"
#include "../util.h"
#include "metrics.h"
#define SN(b, ...) snprintf((b), sizeof(b), __VA_ARGS__)
char *argv0 = "aurorae-export";
int
main(int argc, char **argv)
{
	static const char *const ks[4] = { "close", "minimize", "maximize",
	                                   "restore" };
	static const char *const ss[5] = { "active", "inactive", "hover",
	                                   "pressed", "disabled" };
	static const char *const ch[5][4] = {
		{ "active-center", 0 },
		{ "inactive-center", "active-center", 0 },
		{ "hover-center", "active-center", 0 },
		{ "pressed-center", "hover-center", "active-center", 0 },
		{ "deactivated-center", "inactive-center", "active-center", 0 }
	};
	static const char usg[] =
		"usage: aurorae-export [--colors FILE] [--scheme-colors FILE]"
		" [--accent COLOR] THEME_DIR OUTDIR [COLORS]\n";
	struct kde_cli c;
	struct vec es = { 0 };
	struct kde_svg *svg;
	struct kde_rect t;
	char *css = 0, *sl, rc[PATH_MAX], p[PATH_MAX], l[PATH_MAX],
	     d[PATH_MAX], v[128];
	double bs[2] = { MAK4_BUTTON_LOGICAL_SIZE, MAK4_BUTTON_LOGICAL_SIZE },
	       f;
	size_t i, n;
	int k, s, ei, st, r, ci, sd, hrc;
	if (kde_svg_cli(argc, argv, 0, usg, &c))
		return 2;
	if ((c.colors && *c.colors) || (c.scheme_colors && *c.scheme_colors) ||
	    (c.accent && *c.accent) || mak4_env_on("MAK4_COLOR_SCHEME") ||
	    mak4_env_on("MAK4_ACCENT_COLOR"))
		css = kde_stylesheet(c.colors, c.scheme_colors, c.accent, 0,
		                     0);
	SN(p, "%s", c.pos[0]);
	mak4_strip_slashes(p);
	SN(rc, "%s/%src", c.pos[0], (sl = strrchr(p, '/')) ? sl + 1 : p);
	if (!(hrc = mak4_file_exists(rc)) &&
	    !mak4_list_entries(c.pos[0], &es, 0)) {
		for (i = 0; i < es.n && !hrc; i++)
			hrc = (n = strlen(es.v[i])) >= 2 &&
			      !strcmp(es.v[i] + n - 2, "rc") &&
			      (SN(rc, "%s/%s", c.pos[0], es.v[i]),
			       mak4_file_exists(rc));
		vfree(&es);
	}
	for (k = 0; hrc && k < 2; k++)
		for (s = 0; s < 2; s++)
			if (kde_ini_get(rc, s ? "Layout" : "General",
			                k ? "ButtonHeight" : "ButtonWidth", v,
			                128)) {
				bs[k] = strtod(v, 0);
				s = 2;
			}
	if (bs[0] <= 0 || bs[1] <= 0)
		die("invalid button size");
	for (mkdir_p(c.pos[1]), k = 0; k < 4; k++) {
		for (svg = 0, ei = 0; ei < (k == 3 ? 4 : 2) && !svg; ei++) {
			SN(p, "%s/%s.%s", c.pos[0],
			   ei < 2 ? ks[k] : "maximize",
			   ei & 1 ? "svg" : "svgz");
			svg = kde_svg_open_css(p, css);
		}
		if (!svg)
			die("no %s button in %s", ks[k], c.pos[0]);
		for (s = 0; s < 10; s++) {
			st = s / 2;
			r = 1 + (s & 1);
			sd = MAK4_BUTTON_LOGICAL_SIZE * r;
			f = fmin(sd / bs[0], sd / bs[1]);
			t = (struct kde_rect){ (sd - bs[0] * f) / 2,
			                       (sd - bs[1] * f) / 2, bs[0] * f,
			                       bs[1] * f };
			for (ci = 0;
			     ch[st][ci] && !kde_svg_has(svg, ch[st][ci]); ci++)
				;
			if (!ch[st][ci])
				die("%s has no %s element", ks[k], ss[st]);
			SN(l, "%s/%s_%s@%dx.png", c.pos[1], ks[k], ss[st], r);
			SN(d, "%s/%s_%s_dark@%dx.png", c.pos[1], ks[k], ss[st],
			   r);
			if (!kde_svg_render_png(svg, ch[st][ci], sd, sd, l, 0,
			                        &t) ||
			    mak4_copy_file(l, d, 0644) < 0)
				die("cannot write %s", l);
		}
		kde_svg_close(svg);
	}
	free(css);
	printf("Exported Aurorae buttons from %s.\n", c.pos[0]);
	return 0;
}
