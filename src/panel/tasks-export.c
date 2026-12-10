#include <cairo.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#include "../kde-svg.h"
#include "../util.h"

char *argv0 = "tasks-export";

static void
export_tasks(const struct kde_svg *svg, const char *outdir)
{
	static const char *const edges[3] = { "", "north-", "south-" };
	static const char *const states[10] = {
		"normal",         "focus",       "minimized",
		"hover",          "attention",   "launcher-hover",
		"normal-hover",   "focus-hover", "minimized-hover",
		"attention-hover"
	};
	static const char *const positions[9] = {
		"center",  "top",      "bottom",     "left",       "right",
		"topleft", "topright", "bottomleft", "bottomright"
	};
	int tile_all = kde_svg_has(svg, "hint-tile-center");
	char *manifest;
	FILE *fp;
	int i, j, k;

	mkdir_p(outdir);
	manifest = pathf("%s/pieces.tsv", outdir);
	if (!(fp = fopen(manifest, "w")))
		die("fopen %s:", manifest);
	free(manifest);
	for (i = 0; i < 3; i++) {
		for (j = 0; j < 10; j++) {
			char prefix[64], probe[96], pfx[64], id[128];
			int compose, tile;

			snprintf(prefix, sizeof(prefix), "%s%s", edges[i],
			         states[j]);
			snprintf(probe, sizeof(probe), "%s-center", prefix);
			if (!kde_svg_has(svg, probe))
				continue;
			snprintf(probe, sizeof(probe),
			         "%s-hint-compose-over-border", prefix);
			compose = kde_svg_has(svg, probe);
			snprintf(probe, sizeof(probe), "mask-%s-center",
			         prefix);
			compose = compose && kde_svg_has(svg, probe);
			snprintf(probe, sizeof(probe), "%s-hint-tile-center",
			         prefix);
			tile = tile_all || kde_svg_has(svg, probe);
			fprintf(fp, "frame\t%s\t%d\n", prefix,
			        compose ? 1 : 0);
			if (tile)
				fprintf(fp, "tile\t%s\t1\n", prefix);
			for (k = 0; k < 9; k++) {
				int w = (!k && !tile) || k == 1 || k == 2 ?
				                512 :
				                0;
				int h = (!k && !tile) || k == 3 || k == 4 ?
				                128 :
				                0;

				snprintf(id, sizeof(id), "%s-%s", prefix,
				         positions[k]);
				if (!kde_svg_export_piece(svg, fp, outdir, id,
				                          id, w, h, 0) &&
				    k == 0)
					die("missing %s", id);
				if (compose) {
					snprintf(id, sizeof(id), "mask-%s-%s",
					         prefix, positions[k]);
					kde_svg_export_piece(svg, fp, outdir,
					                     id, id, w, h, 0);
				}
			}
			snprintf(pfx, sizeof(pfx), "%s-", prefix);
			kde_svg_write_hints(fp, svg, "margins", prefix, pfx,
			                    "margin", 0.0);
		}
	}
	if (ferror(fp) || fclose(fp) != 0)
		die("write pieces.tsv:");
	puts("Exported horizontal task frames and fixed margins.");
}

int
main(int argc, char **argv)
{
	const char *data_override = NULL, *colors = NULL;
	const char *scheme_colors = NULL, *accent = NULL, *pos[3];
	int i, npos = 0;
	struct kde_rgb rgb;
	struct kde_svg *svg;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--data-dir") && i + 1 < argc)
			data_override = argv[++i];
		else if (!strcmp(argv[i], "--colors") && i + 1 < argc)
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
		fputs("usage: tasks-export [--data-dir DIR] "
		      "[--colors FILE] [--scheme-colors FILE] "
		      "[--accent COLOR] SVG|THEME OUTPUT_DIRECTORY "
		      "[COLORS]\n",
		      stderr);
		return 2;
	}
	if (accent && *accent && !kde_svg_parse_color(accent, &rgb))
		die("invalid accent color: %s", accent);
	if ((!colors || !*colors) && npos == 3)
		colors = pos[2];
	svg = kde_svg_open_theme_layered(pos[0], "widgets/tasks",
	                                 data_override, colors, scheme_colors,
	                                 accent);
	export_tasks(svg, pos[1]);
	kde_svg_close(svg);
	return 0;
}
