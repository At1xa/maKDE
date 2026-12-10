/* Preserve upstream SVG bytes except qt4 pattern stripping and CSS recolor. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include "kde-core.h"
#include "util.h"
#define I(c, x) ((c) ? (void)(x) : (void)0)
char *argv0 = "svg-filter";
int
main(int argc, char **argv)
{
	static const char *const fl[3] = { "--colors", "--scheme-colors",
	                                   "--accent" };
	const char *a[3] = { 0 }, *pos[4];
	char *data, *out, *css;
	size_t len = 0, olen = 0;
	int i, j, np = 0, qt4, isc, iss;
	struct kde_rgb rgb;
	for (i = 1; i < argc; i++) {
		for (j = 0; j < 3 && strcmp(argv[i], fl[j]); j++)
			;
		if (j < 3 && i + 1 < argc)
			a[j] = argv[++i];
		else if (argv[i][0] == '-')
			np = 99;
		else
			pos[np < 4 ? np : 0] = argv[i], np++;
	}
	qt4 = np == 2 && !strcmp(pos[0], "qt4");
	isc = np == 3 && !strcmp(pos[0], "color");
	iss = np == 2 && !strcmp(pos[0], "scheme");
	if (!qt4 && !isc && !iss)
		return fputs("usage: svg-filter qt4 FILE | {color HEX | "
		             "scheme} "
		             "[--colors FILE] [--scheme-colors FILE] "
		             "[--accent COLOR] FILE\n",
		             stderr),
		       2;
	I(a[2] && *a[2] && !kde_parse_color(a[2], &rgb),
	  die("invalid accent color"));
	I(isc && (pos[1][0] != '#' || strlen(pos[1]) != 7 ||
	          !kde_parse_color(pos[1], &rgb)),
	  die("invalid SVG text color"));
	I(!(data = kde_read_gz(pos[np - 1], 0, &len)),
	  die("cannot read %s", pos[np - 1]));
	if (qt4)
		out = kde_svg_strip_qt4(data, len, &olen);
	else
		css = kde_stylesheet(a[0], a[1], a[2], 0, isc ? pos[1] : 0),
		out = kde_svg_apply_css(data, len, css, isc, &olen), free(css),
		I(!out, die("no current-color-scheme in source SVG"));
	fwrite(out, 1, olen, stdout), free(out), free(data);
	return ferror(stdout) || fflush(stdout) == EOF ? 1 : 0;
}
