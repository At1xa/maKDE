/* Extracts a Plasma theme's FrameSvg pieces using librsvg and cairo. */
#include <cairo.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../kde-svg.h"
#include "../util.h"

char *argv0 = "panel-export";

static void
flip_corner_name(const char *pos, char *out, size_t cap)
{
	size_t len = strlen(pos);

	if (len >= 4 && !strcmp(pos + len - 4, "left"))
		snprintf(out, cap, "%.*sright", (int)(len - 4), pos);
	else if (len >= 5 && !strcmp(pos + len - 5, "right"))
		snprintf(out, cap, "%.*sleft", (int)(len - 5), pos);
	else
		snprintf(out, cap, "%s", pos);
}

static void
export_side(const struct kde_svg *svg, FILE *fp, const char *outdir,
            const char *side)
{
	static const char *const positions[9] = {
		"center",  "top",      "bottom",     "left",       "right",
		"topleft", "topright", "bottomleft", "bottomright"
	};
	char p[64] = "", mask[64] = "mask-", probe[128], names[2][64];
	const char *sources[2];
	int compose, tile, j, k;

	snprintf(probe, sizeof(probe), "%s-center", side);
	if (kde_svg_has(svg, probe))
		snprintf(p, sizeof(p), "%s-", side);
	snprintf(probe, sizeof(probe), "mask-%scenter", p);
	if (kde_svg_has(svg, probe))
		snprintf(mask, sizeof(mask), "mask-%s", p);
	snprintf(probe, sizeof(probe), "%shint-compose-over-border", p);
	compose = kde_svg_has(svg, probe);
	snprintf(probe, sizeof(probe), "%scenter", mask);
	compose = compose && kde_svg_has(svg, probe);
	snprintf(probe, sizeof(probe), "%shint-tile-center", p);
	tile = kde_svg_has(svg, "hint-tile-center") || kde_svg_has(svg, probe);
	fprintf(fp, "frame\t%s\t%d\n", side, compose ? 1 : 0);
	if (tile)
		fprintf(fp, "tile\t%s\t1\n", side);

	sources[0] = p;
	snprintf(names[0], sizeof(names[0]), "%s-", side);
	sources[1] = mask;
	snprintf(names[1], sizeof(names[1]), "mask-%s-", side);
	for (j = 0; j < 2; j++)
		for (k = 0; k < 9; k++) {
			const char *pn = positions[k];
			char id[128], from[128], ppos[128], opp[64],
				ofrom[128];
			int corner = k >= 5, mirror = 0, w = 0, h = 0;

			snprintf(id, sizeof(id), "%s%s", names[j], pn);
			snprintf(from, sizeof(from), "%s%s", sources[j], pn);
			if (!kde_svg_has(svg, from) && corner &&
			    mak4_starts(names[j], "mask-")) {
				snprintf(ppos, sizeof(ppos), "%s%s", p, pn);
				flip_corner_name(pn, opp, sizeof(opp));
				snprintf(ofrom, sizeof(ofrom), "%s%s",
				         sources[j], opp);
				if (kde_svg_has(svg, ppos) &&
				    kde_svg_has(svg, ofrom)) {
					snprintf(from, sizeof(from), "%s",
					         ofrom);
					mirror = 1;
				}
			}
			if (!kde_svg_has(svg, from)) {
				if (corner)
					continue;
				die("missing %s", from);
			}
			if (!strcmp(pn, "center") && !tile)
				w = h = 1024;
			else if (!strcmp(pn, "top") || !strcmp(pn, "bottom"))
				w = 1024;
			else if (!strcmp(pn, "left") || !strcmp(pn, "right"))
				h = 1024;
			kde_svg_export_piece(svg, fp, outdir, id, from, w, h,
			                     mirror);
		}
}

int
main(int argc, char **argv)
{
	static const char *const sides[4] = { "south", "west", "east",
	                                      "north" };
	static const char *const positions[8] = {
		"top",     "bottom",   "left",       "right",
		"topleft", "topright", "bottomleft", "bottomright"
	};
	static const char *const margin_names[6] = {
		"south", "west", "east", "north", "thick", "shadow"
	};
	static const char *const rows[2] = { "margins", "insets" };
	static const char *const kinds[2] = { "margin", "inset" };
	static const double dflts[2] = { 0.0, -1.0 };
	int solid = 0, npos = 0, i, j;
	const char *data_override = NULL, *colors = NULL;
	const char *scheme_colors = NULL, *accent = NULL, *pos[3];
	char *manifest;
	struct kde_rgb rgb;
	struct kde_svg *svg;
	FILE *fp;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--solid"))
			solid = 1;
		else if (!strcmp(argv[i], "--data-dir") && i + 1 < argc)
			data_override = argv[++i];
		else if (!strcmp(argv[i], "--colors") && i + 1 < argc)
			colors = argv[++i];
		else if (!strcmp(argv[i], "--scheme-colors") && i + 1 < argc)
			scheme_colors = argv[++i];
		else if (!strcmp(argv[i], "--accent") && i + 1 < argc)
			accent = argv[++i];
		else if (npos < 3)
			pos[npos++] = argv[i];
		else
			npos++;
	}
	if (npos != 2 && npos != 3) {
		fputs("usage: panel-export [--solid] [--data-dir DIR] "
		      "[--colors FILE] [--scheme-colors FILE] "
		      "[--accent COLOR] PANEL.svg[z]|THEME OUTPUT_DIR "
		      "[COLORS]\n",
		      stderr);
		return 2;
	}
	if (accent && *accent && !kde_svg_parse_color(accent, &rgb))
		die("invalid accent color: %s", accent);
	if ((!colors || !*colors) && npos == 3)
		colors = pos[2];
	svg = kde_svg_open_theme_layered(
		pos[0],
		solid ? "solid/widgets/panel-background" :
			"widgets/panel-background",
		data_override, colors, scheme_colors, accent, 1);
	mkdir_p(pos[1]);
	manifest = pathf("%s/pieces.tsv", pos[1]);
	if (!(fp = fopen(manifest, "w")))
		die("fopen %s:", manifest);
	free(manifest);
	for (i = 0; i < 4; i++)
		export_side(svg, fp, pos[1], sides[i]);
	for (i = 0; i < 8; i++) {
		char id[64];

		snprintf(id, sizeof(id), "shadow-%s", positions[i]);
		kde_svg_export_piece(svg, fp, pos[1], id, id, 0, 0, 0);
	}
	for (i = 0; i < 6; i++) {
		char p[64] = "", probe[96];

		if (i < 4) {
			snprintf(probe, sizeof(probe), "%s-center",
			         margin_names[i]);
			if (kde_svg_has(svg, probe))
				snprintf(p, sizeof(p), "%s-", margin_names[i]);
		} else {
			snprintf(p, sizeof(p), "%s-", margin_names[i]);
		}
		for (j = 0; j < 2; j++)
			kde_svg_write_hints(fp, svg, rows[j], margin_names[i],
			                    p, kinds[j], dflts[j]);
	}
	if (ferror(fp) || fclose(fp) != 0)
		die("write pieces.tsv:");
	kde_svg_close(svg);
	puts("Exported four directional frames, their masks and shadows.");
	return 0;
}
