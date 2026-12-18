/* Extracts Plasma Task.qml or tabbar FrameSvg pieces via librsvg & cairo. */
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
char *argv0 = "tasks-export";
int
main(int argc, char **argv)
{
	static const char *const ed[3] = { "", "north-", "south-" };
	static const char *const st[10] = {
		"normal",         "focus",       "minimized",
		"hover",          "attention",   "launcher-hover",
		"normal-hover",   "focus-hover", "minimized-hover",
		"attention-hover"
	};
	static const char usg[] =
		"usage: tasks-export [--tabbar] [--data-dir DIR] "
		"[--colors FILE] [--scheme-colors FILE] [--accent COLOR] "
		"SVG|THEME OUTPUT_DIRECTORY [COLORS]\n";
	struct kde_cli c;
	struct kde_svg *g;
	char **av;
	char m[PATH_MAX], lb[64], pf[64], pr[96];
	FILE *fp;
	int i, nf = 0, tabbar = 0, nst;
	if (!(av = calloc((size_t)argc + 1, sizeof(*av))))
		die("calloc:");
	for (i = 0; i < argc; i++) {
		if (!strcmp(argv[i], "--tabbar"))
			tabbar = 1;
		else
			av[nf++] = argv[i];
	}
	if (kde_svg_cli(nf, av, 0, usg, &c)) {
		free(av);
		return 2;
	}
	free(av);
	g = kde_svg_open_theme_layered(
		c.pos[0], tabbar ? "widgets/tabbar" : "widgets/tasks",
		c.data_dir, c.colors, c.scheme_colors, c.accent);
	mkdir_p(c.pos[1]);
	SN(m, "%s/pieces.tsv", c.pos[1]);
	if (!(fp = fopen(m, "w")))
		die("fopen %s:", m);
	nst = tabbar ? 3 : 30;
	for (i = 0; i < nst; i++) {
		if (tabbar)
			SN(lb, "%sactive-tab", ed[i]);
		else
			SN(lb, "%s%s", ed[i / 10], st[i % 10]);
		SN(pr, "%s-center", lb);
		if (!kde_svg_has(g, pr))
			continue;
		SN(pf, "%s-", lb);
		kde_svg_export_frame(g, fp, c.pos[1], lb, pf, 512, 128, 0);
		kde_svg_write_hints(fp, g, "margins", lb, pf, "margin", 0);
	}
	if (ferror(fp) || fclose(fp))
		die("write pieces.tsv:");
	kde_svg_close(g);
	puts(tabbar ? "Exported active tabbar frames and fixed margins." :
	              "Exported horizontal task frames and fixed margins.");
	return 0;
}
