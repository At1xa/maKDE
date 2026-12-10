/* aurorae-export THEME_DIR OUTDIR [COLORS]: renders Aurorae KWin buttons. */
#include <cairo.h>
#include <dirent.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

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
	     *cand, *best = NULL;
	const char *base;
	struct stat st;
	DIR *d;
	struct dirent *ent;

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
		} else
			free(cand);
	}
	closedir(d);
	return best;
}

static double
read_dim(const char *rc, const char *key, double dflt)
{
	static const char *const grps[2] = { "General", "Layout" };
	char val[128];
	int i;

	for (i = 0; i < 2; i++)
		if (kde_ini_get(rc, grps[i], key, val, sizeof(val)))
			return strtod(val, NULL);
	return dflt;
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
	const char *colors = NULL, *scheme_colors = NULL, *accent = NULL;
	const char *pos[3];
	char *css = NULL, *rc_path;
	struct kde_rgb rgb;
	double bw = MAK4_BUTTON_LOGICAL_SIZE, bh = MAK4_BUTTON_LOGICAL_SIZE;
	int i, npos = 0, k, s, scale;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--colors") && i + 1 < argc)
			colors = argv[++i];
		else if (!strcmp(argv[i], "--scheme-colors") && i + 1 < argc)
			scheme_colors = argv[++i];
		else if (!strcmp(argv[i], "--accent") && i + 1 < argc)
			accent = argv[++i];
		else if (argv[i][0] == '-')
			npos = 99;
		else if (npos < 3)
			pos[npos++] = argv[i];
		else
			npos++;
	}
	if (npos != 2 && npos != 3) {
		fputs("usage: aurorae-export [--colors FILE] "
		      "[--scheme-colors FILE] [--accent COLOR] "
		      "THEME_DIR OUTDIR [COLORS]\n",
		      stderr);
		return 2;
	}
	if (accent && *accent && !kde_svg_parse_color(accent, &rgb))
		die("invalid accent color: %s", accent);
	if ((!colors || !*colors) && npos == 3)
		colors = pos[2];
	if ((colors && *colors) || (scheme_colors && *scheme_colors) ||
	    (accent && *accent) || mak4_env_on("MAK4_COLOR_SCHEME") ||
	    mak4_env_on("MAK4_ACCENT_COLOR"))
		css = kde_svg_stylesheet_layered(colors, scheme_colors,
		                                 accent);
	if ((rc_path = find_rc_file(pos[0]))) {
		bw = read_dim(rc_path, "ButtonWidth", bw);
		bh = read_dim(rc_path, "ButtonHeight", bh);
		free(rc_path);
	}
	if (bw <= 0.0 || bh <= 0.0)
		die("invalid button size");
	mkdir_p(pos[1]);
	for (k = 0; k < 4; k++) {
		struct kde_svg *svg = load_button(pos[0], kinds[k], css);

		if (!svg && !strcmp(kinds[k], "restore"))
			svg = load_button(pos[0], "maximize", css);
		if (!svg)
			die("no %s button in %s", kinds[k], pos[0]);
		for (s = 0; s < 5; s++) {
			const char *el;
			int ci;

			for (ci = 0;
			     chains[s][ci] && !kde_svg_has(svg, chains[s][ci]);
			     ci++)
				;
			if (!(el = chains[s][ci]))
				die("%s has no %s element", kinds[k],
				    states[s]);
			for (scale = 1; scale <= 2; scale++) {
				int sd = MAK4_BUTTON_LOGICAL_SIZE * scale;
				double f =
					fmin((double)sd / bw, (double)sd / bh);
				struct kde_rect t = { (sd - bw * f) / 2.0,
				                      (sd - bh * f) / 2.0,
				                      bw * f, bh * f };
				char l[4096], d[4096];

				snprintf(l, sizeof(l), "%s/%s_%s@%dx.png",
				         pos[1], kinds[k], states[s], scale);
				snprintf(d, sizeof(d), "%s/%s_%s_dark@%dx.png",
				         pos[1], kinds[k], states[s], scale);
				if (!kde_svg_render_png(svg, el, sd, sd, l, 0,
				                        &t))
					die("cannot write %s", l);
				if (mak4_copy_file(l, d, 0644) < 0)
					die("cannot write %s", d);
			}
		}
		kde_svg_close(svg);
	}
	free(css);
	printf("Exported Aurorae buttons from %s.\n", pos[0]);
	return 0;
}
