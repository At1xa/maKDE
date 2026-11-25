/*
 * aurorae-export THEME_DIR OUTDIR [COLORS]: renders an Aurorae KWin
 * decoration's buttons.
 */
#include <cairo.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../kde-svg.h"
#include "../util.h"
#include "metrics.h"

char *argv0 = "aurorae-export";

static struct kde_svg *
load_button(const char *theme_dir, const char *name, const char *css)
{
	static const char *const exts[2] = { ".svgz", ".svg" };
	struct kde_svg *svg = NULL;
	int i;

	for (i = 0; i < 2 && !svg; i++) {
		char *path = pathf("%s/%s%s", theme_dir, name, exts[i]);

		svg = kde_svg_open_css(path, css);
		free(path);
	}
	return svg;
}

static char *
find_rc_file(const char *theme_dir)
{
	char *copy = copy_string(theme_dir), *slash = copy + strlen(copy),
	     *cand;
	const char *base;
	struct stat st;
	DIR *d;
	struct dirent *ent;
	char *best = NULL;

	while (slash > copy + 1 && slash[-1] == '/')
		*--slash = '\0';
	base = (slash = strrchr(copy, '/')) ? slash + 1 : copy;
	cand = pathf("%s/%src", theme_dir, base);
	free(copy);
	if (stat(cand, &st) == 0 && S_ISREG(st.st_mode))
		return cand;
	free(cand);
	if (!(d = opendir(theme_dir)))
		return NULL;
	while ((ent = readdir(d))) {
		size_t n = strlen(ent->d_name);

		if (n < 2 || strcmp(ent->d_name + n - 2, "rc") != 0)
			continue;
		cand = pathf("%s/%s", theme_dir, ent->d_name);
		if (stat(cand, &st) == 0 && S_ISREG(st.st_mode) &&
		    (!best || strcmp(cand, best) < 0)) {
			free(best);
			best = cand;
		} else {
			free(cand);
		}
	}
	closedir(d);
	return best;
}

int
main(int argc, char **argv)
{
	static const char *const kinds[4] = { "close", "minimize", "maximize",
	                                      "restore" };
	static const char *const states[5] = { "active", "inactive", "hover",
	                                       "pressed", "disabled" };
	static const char *const chains[5][4] = {
		{ "active-center", NULL, NULL, NULL },
		{ "inactive-center", "active-center", NULL, NULL },
		{ "hover-center", "active-center", NULL, NULL },
		{ "pressed-center", "hover-center", "active-center", NULL },
		{ "deactivated-center", "inactive-center", "active-center",
		  NULL }
	};
	static const char *const darks[2] = { "", "_dark" };
	char *css, *rc_path, val[128];
	double bw = MAK4_BUTTON_LOGICAL_SIZE, bh = MAK4_BUTTON_LOGICAL_SIZE;
	int k, s, scale, d;

	if (argc != 3 && argc != 4) {
		fputs("usage: aurorae-export THEME_DIR OUTDIR [COLORS]\n",
		      stderr);
		return 2;
	}
	css = argc == 4 ? kde_stylesheet(argv[3], 0) : NULL;
	if ((rc_path = find_rc_file(argv[1]))) {
		if (kde_ini_get(rc_path, "General", "ButtonWidth", val,
		                sizeof(val)))
			bw = strtod(val, NULL);
		if (kde_ini_get(rc_path, "General", "ButtonHeight", val,
		                sizeof(val)))
			bh = strtod(val, NULL);
		free(rc_path);
	}
	if (bw <= 0.0 || bh <= 0.0)
		die("invalid button size");
	mkdir_p(argv[2]);

	for (k = 0; k < 4; k++) {
		struct kde_svg *svg = load_button(argv[1], kinds[k], css);

		if (!svg && !strcmp(kinds[k], "restore"))
			svg = load_button(argv[1], "maximize", css);
		if (!svg)
			die("no %s button in %s", kinds[k], argv[1]);
		for (s = 0; s < 5; s++) {
			const char *el = NULL;
			int ci;

			for (ci = 0; chains[s][ci]; ci++) {
				if (kde_svg_has(svg, chains[s][ci])) {
					el = chains[s][ci];
					break;
				}
			}
			if (!el)
				die("%s has no %s element", kinds[k],
				    states[s]);
			for (scale = 1; scale <= 2; scale++) {
				double side =
					(double)MAK4_BUTTON_LOGICAL_SIZE *
					scale;
				double fit = fmin(side / bw, side / bh);
				struct kde_rect target = {
					(side - bw * fit) / 2.0,
					(side - bh * fit) / 2.0, bw * fit,
					bh * fit
				};

				for (d = 0; d < 2; d++) {
					char *path = pathf(
						"%s/%s_%s%s@%dx.png", argv[2],
						kinds[k], states[s], darks[d],
						scale);

					if (!kde_svg_render_png(
						    svg, el, (int)side,
						    (int)side, path, 0,
						    &target))
						die("cannot write %s", path);
					free(path);
				}
			}
		}
		kde_svg_close(svg);
	}
	free(css);
	printf("Exported Aurorae buttons from %s.\n", argv[1]);
	return 0;
}
