/* Extracts a Plasma theme's FrameSvg pieces using librsvg and cairo. */
#include <cairo.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include "../kde-core.h"
#include "../kde-svg.h"
#include "../util.h"
#define SN(b, ...) snprintf((b), sizeof(b), __VA_ARGS__)
char *argv0 = "panel-export";
int
main(int argc, char **argv)
{
	static const char *const sd[6] = { "south", "west",  "east",
	                                   "north", "thick", "shadow" };
	static const char *const sp[8] = { "top",        "bottom",
	                                   "left",       "right",
	                                   "topleft",    "topright",
	                                   "bottomleft", "bottomright" };
	static const char usg[] =
		"usage: panel-export [--solid] [--data-dir DIR] [--colors "
		"FILE]"
		" [--scheme-colors FILE] [--accent COLOR] PANEL.svg[z]|THEME"
		" OUTPUT_DIR [COLORS]\n";
	struct kde_cli c;
	struct kde_svg *g;
	char m[PATH_MAX], id[64], p[64], pr[96];
	FILE *fp;
	int i, h, has;
	if (kde_svg_cli(argc, argv, 1, usg, &c))
		return 2;
	g = kde_svg_open_theme_layered(
		c.pos[0],
		c.solid ? "solid/widgets/panel-background" :
			  "widgets/panel-background",
		c.data_dir, c.colors, c.scheme_colors, c.accent);
	mkdir_p(c.pos[1]), SN(m, "%s/pieces.tsv", c.pos[1]);
	if (!(fp = fopen(m, "w")))
		die("fopen %s:", m);
	for (i = 0; i < 6; i++) {
		h = !i || i == 3;
		has = i >= 4 ||
		      (SN(pr, "%s-center", sd[i]), kde_svg_has(g, pr));
		SN(p, "%s%s", has ? sd[i] : "", has ? "-" : "");
		if (i < 4)
			kde_svg_export_frame(g, fp, c.pos[1], sd[i], p,
			                     h ? 2048 : 256, h ? 256 : 2048,
			                     1);
		kde_svg_write_hints(fp, g, "margins", sd[i], p, "margin", 0);
		kde_svg_write_hints(fp, g, "insets", sd[i], p, "inset", -1);
	}
	for (i = 0; i < 8; i++)
		SN(id, "shadow-%s", sp[i]),
			kde_svg_export_piece(g, fp, c.pos[1], id, id, 0, 0, 0);
	if (ferror(fp) || fclose(fp))
		die("write pieces.tsv:");
	return kde_svg_close(g),
	       puts("Exported four directional frames, their masks and "
	            "shadows."),
	       0;
}
