/* icon-lookup [-d basedir]... [-s scale] theme name size */
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include "icon-theme.h"
#include "util.h"
#define U() (fputs(usg, stderr), exit(2))
char *argv0;
static const char usg[] =
	"usage: icon-lookup [-d basedir]... [-s scale] theme name size\n";
int
main(int argc, char *argv[])
{
	struct icon_theme_store *st = icon_theme_new();
	char out[PATH_MAX];
	int sc = 1, sz, ok;
	argv0 = *argv++;
	argc--;
	while (argc > 0 && argv[0][0] == '-' && argv[0][1]) {
		char o = argv[0][1];
		const char *v = argv[0] + 2;
		argv++;
		argc--;
		if (o == '-' && !*v)
			break;
		if ((o != 'd' && o != 's') || (!*v && !argc))
			U();
		if (!*v) {
			v = *argv++;
			argc--;
		}
		if (o == 'd')
			icon_theme_add(st, v, 0);
		else
			sc = atoi(v);
	}
	if (argc != 3 || (sz = atoi(argv[2])) <= 0 || sc <= 0)
		U();
	if (strchr(argv[0], '/'))
		icon_theme_add(st, argv[0], 1);
	if (!icon_theme_load(st, argv[0]))
		die("theme not found");
	icon_theme_finish(st, 0);
	ok = icon_theme_lookup(st, argv[1], sz, sc, out, sizeof(out));
	return icon_theme_free(st), ok ? (puts(out), 0) : 1;
}
