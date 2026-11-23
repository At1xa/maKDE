/*
 * Preserve upstream SVG bytes except the two substitutions used by our
 * exports. Sources may be .svg or gzip-compressed .svgz; zlib reads both.
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static void *
xrealloc(void *p, size_t size)
{
	void *r = realloc(p, size);

	if (!r) {
		free(p);
		fputs("svg-filter: out of memory\n", stderr);
		exit(1);
	}
	return r;
}

static char *
slurp(const char *path, size_t *length)
{
	gzFile file = gzopen(path, "rb");
	char *data = NULL, buffer[65536];
	size_t size = 0, capacity = 0;
	int n, error = 0, eof;
	const char *message;

	if (!file) {
		fprintf(stderr, "svg-filter: cannot read %s\n", path);
		exit(1);
	}
	while ((n = gzread(file, buffer, sizeof(buffer))) > 0) {
		while (size + (size_t)n + 1 > capacity)
			data = xrealloc(data,
			    capacity = capacity ? capacity * 2 : 65536);
		memcpy(data + size, buffer, (size_t)n);
		size += (size_t)n;
	}
	eof = gzeof(file);
	message = gzerror(file, &error);
	if (n < 0 || (!eof && error == Z_OK))
		error = error ? error : Z_DATA_ERROR;
	if (n < 0 || error != Z_OK || gzclose(file) != Z_OK) {
		fprintf(stderr, "svg-filter: %s: %s\n", path,
		    (message && *message) ? message
		                          : "corrupt or truncated input");
		if (n < 0 || error != Z_OK)
			gzclose(file);
		free(data);
		exit(1);
	}
	if (!data)
		data = xrealloc(NULL, 1);
	data[size] = '\0';
	*length = size;
	return data;
}

static int
word(char c)
{
	return isalnum((unsigned char)c) || c == '_';
}

static int
tag(const char *s, size_t len, size_t i, const char *name)
{
	size_t n = strlen(name);

	return i + n <= len && !memcmp(s + i, name, n) &&
	    (i + n == len || !word(s[i + n]));
}

static const char *
find_attr(const char *p, const char *gt, const char *s, const char *marker)
{
	const char *id;

	for (id = strstr(p, marker); id && id < gt;
	    id = strstr(id + 1, marker))
		if (id == s || !word(id[-1]))
			return id;
	return NULL;
}

struct span {
	const char *ptr;
	size_t len;
};

static struct span *
pattern_ids(const char *s, size_t len, size_t *count)
{
	struct span *ids = NULL;
	size_t n = 0, cap = 0;
	const char *p, *end, *id, *close;

	for (p = strstr(s, "<pattern"); p; p = strstr(p + 1, "<pattern")) {
		if (!tag(s, len, (size_t)(p - s) + 1, "pattern"))
			continue;
		if (!(end = strchr(p, '>')))
			break;
		id = find_attr(p, end, s, "id=\"");
		if (!id || !(close = strchr(id + 4, '"')) || close == id + 4)
			continue;
		if (n == cap)
			ids = xrealloc(ids, (cap = cap ? cap * 2 : 8) *
			    sizeof(*ids));
		ids[n].ptr = id + 4;
		ids[n].len = (size_t)(close - (id + 4));
		n++;
		p = close;
	}
	*count = n;
	return ids;
}

static int
has_url_ref(const char *slice, size_t slen, const struct span *id)
{
	const char *p = slice, *limit = slice + slen;

	while ((size_t)(limit - p) >= id->len + 6) {
		p = memchr(p, 'u', (size_t)(limit - p));
		if (!p || (size_t)(limit - p) < id->len + 6)
			return 0;
		if (!memcmp(p, "url(#", 5) &&
		    !memcmp(p + 5, id->ptr, id->len) && p[5 + id->len] == ')')
			return 1;
		p++;
	}
	return 0;
}

/* KDE 4's QtSvg skips pattern fills: drop self-closing shapes that use one. */
static void
qt4(const char *s, size_t len)
{
	static const char *const shapes[] = {
	    "path", "rect", "ellipse", "circle", "polygon"
	};
	size_t nids = 0, copied = 0, i, k, at, end;
	struct span *ids = pattern_ids(s, len, &nids);
	const char *p, *gt;

	for (p = strchr(s, '<'); p; p = strchr(p + 1, '<')) {
		at = (size_t)(p - s);
		for (i = 0; i < 5 && !tag(s, len, at + 1, shapes[i]); i++)
			;
		if (i == 5 || !(gt = strchr(p, '>')))
			continue;
		end = (size_t)(gt - s);
		if (end == 0 || s[end - 1] != '/')
			continue;
		for (k = 0; k < nids &&
		    !has_url_ref(s + at, end - at, &ids[k]); k++)
			;
		if (k < nids) {
			fwrite(s + copied, 1, at - copied, stdout);
			copied = end + 1;
		}
		p = gt;
	}
	fwrite(s + copied, 1, len - copied, stdout);
	free(ids);
}

static int
valid_color(const char *color)
{
	size_t i;

	for (i = 1; color[0] == '#' && i < 7 &&
	    isxdigit((unsigned char)color[i]); i++)
		;
	return i == 7 && !color[7];
}

static const char *
find_style(const char *s, size_t len, const char **close_end)
{
	const char *p, *gt, *end;

	for (p = strstr(s, "<style"); p; p = strstr(p + 1, "<style")) {
		if (!tag(s, len, (size_t)(p - s) + 1, "style"))
			continue;
		if (!(gt = strchr(p, '>')))
			return NULL;
		if (find_attr(p, gt, s, "id=\"current-color-scheme\"")) {
			if (!(end = strstr(gt + 1, "</style>")))
				return NULL;
			*close_end = end + 8;
			return p;
		}
	}
	return NULL;
}

static void
recolor(const char *color, const char *s, size_t len)
{
	const char *cursor = s, *match, *close_end;
	int found = 0;

	while ((match = find_style(cursor, len - (size_t)(cursor - s),
	    &close_end))) {
		found = 1;
		fwrite(cursor, 1, (size_t)(match - cursor), stdout);
		printf("<style id=\"current-color-scheme\" "
		    "type=\"text/css\">.ColorScheme-Text { color:%s; }"
		    "</style>", color);
		cursor = close_end;
	}
	if (!found) {
		fputs("svg-filter: no current-color-scheme in source SVG\n",
		    stderr);
		exit(1);
	}
	fwrite(cursor, 1, len - (size_t)(cursor - s), stdout);
}

int
main(int argc, char **argv)
{
	char *data;
	size_t len = 0;
	int color = argc == 4 && !strcmp(argv[1], "color");

	if (!(argc == 3 && !strcmp(argv[1], "qt4")) && !color) {
		fputs("usage: svg-filter qt4 FILE | color HEX FILE\n", stderr);
		return 2;
	}
	if (color && !valid_color(argv[2])) {
		fputs("svg-filter: invalid SVG text color\n", stderr);
		return 1;
	}
	data = slurp(argv[argc - 1], &len);
	color ? recolor(argv[2], data, len) : qt4(data, len);
	free(data);
	return ferror(stdout) || fflush(stdout) == EOF ? 1 : 0;
}
