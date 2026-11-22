/*
 * icon-lookup [-d basedir]... [-s scale] theme name size
 * Prints the file the freedesktop Icon Theme Specification (0.13) selects:
 * exact-size directories first, then the closest size, through the theme,
 * its Inherits chain and hicolor. A missing name falls back by dropping its
 * last dash part; NAME-symbolic tries the symbolic names before the regular
 * ones. THEME is a theme directory or a theme name found under a basedir.
 */
#define _POSIX_C_SOURCE 200809L
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "arg.h"

#define MAXBASES 8
#define MAXTHEMES 16
#define MAXDIRS 1024

enum { FIXED, SCALABLE, THRESHOLD };

typedef struct {
	char *path;
	int size, scale, type, min, max, threshold;
} Dir;

typedef struct {
	char root[PATH_MAX];
	char inherits[512];
	Dir dirs[MAXDIRS];
	int ndirs;
} Theme;

static void die(const char *message);
static int load(const char *name);
static int matches(const Dir *dir, int size, int scale);
static int distance(const Dir *dir, int size, int scale);
static int find(const Theme *theme, const char *name, int size, int scale,
    int exact, char *out);
static int lookup(const char *name, int size, int scale, char *out);

char *argv0;
static const char *bases[MAXBASES];
static int nbases;
static Theme themes[MAXTHEMES];
static int nthemes;

static void
die(const char *message)
{
	fprintf(stderr, "icon-lookup: %s\n", message);
	exit(2);
}

static char *
trim(char *s)
{
	size_t n;

	while (*s == ' ' || *s == '\t')
		++s;
	n = strlen(s);
	while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t'))
		s[--n] = '\0';
	return s;
}

static void
strip_slashes(char *s)
{
	size_t n = strlen(s);

	while (n > 1 && s[n - 1] == '/')
		s[--n] = '\0';
}

static int
loaded(const char *root)
{
	int i;

	for (i = 0; i < nthemes; ++i)
		if (!strcmp(themes[i].root, root))
			return 1;
	return 0;
}

static int
loaded_name(const char *name)
{
	int i;

	for (i = 0; i < nthemes; ++i) {
		const char *slash = strrchr(themes[i].root, '/');
		const char *base = slash ? slash + 1 : themes[i].root;

		if (!strcmp(base, name))
			return 1;
	}
	return 0;
}

/* Adds the theme NAME (a directory, or a name under a basedir) and the themes
 * it inherits, depth first as the specification orders them. */
static int
load(const char *name)
{
	char root[PATH_MAX], path[PATH_MAX], line[8192], group[512] = "";
	char *key, *value, *part, *save;
	Theme *theme;
	Dir *dir = NULL;
	FILE *file = NULL;
	int i;

	if (!name || !*name || nthemes == MAXTHEMES)
		return 0;
	for (i = -1; i < nbases && !file; ++i) {
		if (i < 0 && !strchr(name, '/'))
			continue;
		snprintf(root, sizeof(root), i < 0 ? "%s%s" : "%s/%s",
		    i < 0 ? "" : bases[i], name);
		strip_slashes(root);
		if (loaded(root))
			return 1;
		snprintf(path, sizeof(path), "%s/index.theme", root);
		file = fopen(path, "r");
	}
	if (!file)
		return 0;
	theme = &themes[nthemes++];
	memset(theme, 0, sizeof(*theme));
	snprintf(theme->root, sizeof(theme->root), "%s", root);
	while (fgets(line, sizeof(line), file)) {
		line[strcspn(line, "\r\n")] = '\0';
		if (line[0] == '[') {
			snprintf(group, sizeof(group), "%.*s",
			    (int)strcspn(line + 1, "]"), line + 1);
			dir = NULL;
			for (i = 0; i < theme->ndirs; ++i)
				if (!strcmp(theme->dirs[i].path, group))
					dir = &theme->dirs[i];
			continue;
		}
		if (!(value = strchr(line, '=')))
			continue;
		*value++ = '\0';
		key = trim(line);
		value = trim(value);
		if (!strcmp(group, "Icon Theme")) {
			if (!strcmp(key, "Inherits"))
				snprintf(theme->inherits, sizeof(theme->inherits),
				    "%s", value);
			if (strcmp(key, "Directories") &&
			    strcmp(key, "ScaledDirectories"))
				continue;
			for (part = strtok_r(value, ",", &save); part;
			    part = strtok_r(NULL, ",", &save)) {
				part = trim(part);
				if (!*part)
					continue;
				if (theme->ndirs == MAXDIRS)
					break;
				dir = &theme->dirs[theme->ndirs++];
				dir->path = strdup(part);
				dir->scale = 1;
				dir->type = THRESHOLD;
				dir->threshold = 2;
				dir->min = dir->max = 0;
			}
			dir = NULL;
		} else if (dir) {
			if (!strcmp(key, "Size"))
				dir->size = atoi(value);
			else if (!strcmp(key, "Scale"))
				dir->scale = atoi(value);
			else if (!strcmp(key, "MinSize"))
				dir->min = atoi(value);
			else if (!strcmp(key, "MaxSize"))
				dir->max = atoi(value);
			else if (!strcmp(key, "Threshold"))
				dir->threshold = atoi(value);
			else if (!strcmp(key, "Type"))
				dir->type = !strcmp(value, "Fixed") ? FIXED :
				    !strcmp(value, "Scalable") ? SCALABLE :
				    THRESHOLD;
		}
	}
	fclose(file);
	for (i = 0; i < theme->ndirs; ++i) {
		if (!theme->dirs[i].min)
			theme->dirs[i].min = theme->dirs[i].size;
		if (!theme->dirs[i].max)
			theme->dirs[i].max = theme->dirs[i].size;
	}
	snprintf(line, sizeof(line), "%s", theme->inherits);
	for (part = strtok_r(line, ",", &save); part;
	    part = strtok_r(NULL, ",", &save)) {
		part = trim(part);
		if (*part)
			load(part);
	}
	return 1;
}

static int
matches(const Dir *dir, int size, int scale)
{
	if (dir->scale != scale)
		return 0;
	if (dir->type == FIXED)
		return dir->size == size;
	if (dir->type == SCALABLE)
		return dir->min <= size && size <= dir->max;
	return dir->size - dir->threshold <= size &&
	    size <= dir->size + dir->threshold;
}

static int
distance(const Dir *dir, int size, int scale)
{
	int want = size * scale, low, high;

	if (dir->type == FIXED)
		return abs(dir->size * dir->scale - want);
	if (dir->type == SCALABLE) {
		low = dir->min * dir->scale;
		high = dir->max * dir->scale;
	} else {
		low = (dir->size - dir->threshold) * dir->scale;
		high = (dir->size + dir->threshold) * dir->scale;
	}
	return want < low ? low - want : want > high ? want - high : 0;
}

/* The specification's LookupIcon: an exact match pass, then the closest. */
static int
find(const Theme *theme, const char *name, int size, int scale, int exact,
    char *out)
{
	static const char *const extensions[] = {"png", "svg", "svgz"};
	char path[PATH_MAX];
	int i, e, best = INT_MAX, d;

	for (i = 0; i < theme->ndirs; ++i) {
		const Dir *dir = &theme->dirs[i];

		if (exact && !matches(dir, size, scale))
			continue;
		d = exact ? 0 : distance(dir, size, scale);
		if (d >= best)
			continue;
		for (e = 0; e < 3; ++e) {
			snprintf(path, sizeof(path), "%s/%s/%s.%s", theme->root,
			    dir->path, name, extensions[e]);
			if (!access(path, R_OK)) {
				strcpy(out, path);
				if (exact)
					return 1;
				best = d;
				break;
			}
		}
	}
	return best != INT_MAX;
}

static int
lookup(const char *name, int size, int scale, char *out)
{
	int i;

	for (i = 0; i < nthemes; ++i)
		if (find(&themes[i], name, size, scale, 1, out) ||
		    find(&themes[i], name, size, scale, 0, out))
			return 1;
	return 0;
}

static void
usage(void)
{
	fprintf(stderr, "usage: %s [-d basedir]... [-s scale] theme name size\n",
	    argv0);
	exit(2);
}

int
main(int argc, char *argv[])
{
	char name[512], regular[512], out[PATH_MAX], parent[PATH_MAX], *dash;
	int scale = 1, size, symbolic, pass;
	size_t n;

	ARGBEGIN {
	case 'd':
		if (nbases == MAXBASES)
			die("too many basedirs");
		bases[nbases++] = EARGF(usage());
		break;
	case 's':
		scale = atoi(EARGF(usage()));
		break;
	default:
		usage();
	} ARGEND
	if (argc != 3 || (size = atoi(argv[2])) <= 0 || scale <= 0)
		usage();
	/* Themes a theme directory inherits usually sit beside it. */
	if (strchr(argv[0], '/') && nbases < MAXBASES) {
		snprintf(parent, sizeof(parent), "%s", argv[0]);
		strip_slashes(parent);
		if ((dash = strrchr(parent, '/')) && dash != parent) {
			*dash = '\0';
			bases[nbases++] = parent;
		}
	}
	if (!load(argv[0]))
		die("theme not found");
	if (!loaded_name("hicolor"))
		load("hicolor");
	if (!loaded_name("oxygen"))
		load("oxygen");
	n = strlen(argv[1]);
	symbolic = n > 9 && !strcmp(argv[1] + n - 9, "-symbolic");
	snprintf(regular, sizeof(regular), "%.*s", (int)(symbolic ? n - 9 : n),
	    argv[1]);
	/* Symbolic names first (keeping the suffix), then the regular ones. */
	for (pass = symbolic ? 0 : 1; pass < 2; ++pass) {
		snprintf(name, sizeof(name), "%s", regular);
		for (;;) {
			char want[600];

			snprintf(want, sizeof(want), "%s%s", name,
			    pass ? "" : "-symbolic");
			if (lookup(want, size, scale, out)) {
				puts(out);
				return 0;
			}
			if (!(dash = strrchr(name, '-')))
				break;
			*dash = '\0';
		}
	}
	return 1;
}
