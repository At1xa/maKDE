/*
 * Preserve upstream SVG bytes except the two substitutions used by our
 * exports. Sources may be .svg or gzip-compressed .svgz; zlib reads both.
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static char *
slurp(const char *path, size_t *length)
{
	gzFile file;
	char *data = NULL, *grown, buffer[65536];
	size_t size = 0, capacity = 0;
	int n, error = 0, eof, close_rc;
	const char *message;

	file = gzopen(path, "rb");
	if (!file) {
		fprintf(stderr, "svg-filter: cannot read %s\n", path);
		exit(1);
	}
	while ((n = gzread(file, buffer, sizeof(buffer))) > 0) {
		if (size + (size_t)n + 1 > capacity) {
			capacity = capacity ? capacity * 2 : 65536;
			while (capacity < size + (size_t)n + 1)
				capacity *= 2;
			grown = realloc(data, capacity);
			if (!grown) {
				gzclose(file);
				free(data);
				fputs("svg-filter: out of memory\n", stderr);
				exit(1);
			}
			data = grown;
		}
		memcpy(data + size, buffer, (size_t)n);
		size += (size_t)n;
	}
	eof = gzeof(file);
	message = gzerror(file, &error);
	if (n < 0 || (!eof && error == Z_OK))
		error = error ? error : Z_DATA_ERROR;
	if (n < 0 || error != Z_OK) {
		fprintf(stderr, "svg-filter: %s: %s\n", path,
		    (message && *message) ? message : "corrupt or truncated input");
		gzclose(file);
		free(data);
		exit(1);
	}
	close_rc = gzclose(file);
	if (close_rc != Z_OK) {
		fprintf(stderr, "svg-filter: %s: corrupt or truncated input\n",
		    path);
		free(data);
		exit(1);
	}
	if (!data) {
		data = malloc(1);
		if (!data) {
			fputs("svg-filter: out of memory\n", stderr);
			exit(1);
		}
	}
	data[size] = '\0';
	*length = size;
	return data;
}

static int
word(char c)
{
	unsigned char u = (unsigned char)c;

	return isalnum(u) || c == '_';
}

static int
tag(const char *s, size_t len, size_t i, const char *name)
{
	size_t n = strlen(name);

	return i + n <= len && !memcmp(s + i, name, n) &&
	    (i + n == len || !word(s[i + n]));
}

struct span {
	const char *ptr;
	size_t len;
};

static struct span *
pattern_ids(const char *s, size_t len, size_t *count)
{
	struct span *ids = NULL, *grown;
	size_t n = 0, cap = 0;
	const char *p, *end, *id, *close;

	for (p = strstr(s, "<pattern"); p; p = strstr(p + 1, "<pattern")) {
		if (!tag(s, len, (size_t)(p - s) + 1, "pattern"))
			continue;
		end = strchr(p, '>');
		if (!end)
			break;
		for (id = strstr(p, "id=\""); id && id < end;
		    id = strstr(id + 1, "id=\"")) {
			if (id > s && word(id[-1]))
				continue;
			close = strchr(id + 4, '"');
			if (!close || close == id + 4)
				continue;
			if (n == cap) {
				cap = cap ? cap * 2 : 8;
				grown = realloc(ids, cap * sizeof(*ids));
				if (!grown) {
					free(ids);
					fputs("svg-filter: out of memory\n",
					    stderr);
					exit(1);
				}
				ids = grown;
			}
			ids[n].ptr = id + 4;
			ids[n].len = (size_t)(close - (id + 4));
			n++;
			p = close;
			break;
		}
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
		    !memcmp(p + 5, id->ptr, id->len) &&
		    p[5 + id->len] == ')')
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
		"path", "rect", "ellipse", "circle", "polygon",
	};
	struct span *ids;
	size_t nids = 0, copied = 0, i, k, at, end;
	const char *p, *gt;
	int shape, drop;

	ids = pattern_ids(s, len, &nids);
	for (p = strchr(s, '<'); p; p = strchr(p + 1, '<')) {
		at = (size_t)(p - s);
		shape = 0;
		for (i = 0; i < sizeof(shapes) / sizeof(*shapes); i++)
			if (tag(s, len, at + 1, shapes[i])) {
				shape = 1;
				break;
			}
		if (!shape)
			continue;
		gt = strchr(p, '>');
		if (!gt)
			break;
		end = (size_t)(gt - s);
		if (end == 0 || s[end - 1] != '/')
			continue;
		drop = 0;
		for (k = 0; k < nids; k++)
			if (has_url_ref(s + at, end - at, &ids[k])) {
				drop = 1;
				break;
			}
		if (drop) {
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

	if (strlen(color) != 7 || color[0] != '#')
		return 0;
	for (i = 1; i < 7; i++)
		if (!isxdigit((unsigned char)color[i]))
			return 0;
	return 1;
}

static const char *
find_style(const char *s, size_t len, const char **close_end)
{
	const char *p, *gt, *id, *end;
	static const char marker[] = "id=\"current-color-scheme\"";

	for (p = strstr(s, "<style"); p; p = strstr(p + 1, "<style")) {
		if (!tag(s, len, (size_t)(p - s) + 1, "style"))
			continue;
		gt = strchr(p, '>');
		if (!gt)
			return NULL;
		for (id = strstr(p, marker); id && id < gt;
		    id = strstr(id + 1, marker)) {
			if (id > s && word(id[-1]))
				continue;
			end = strstr(gt + 1, "</style>");
			if (!end)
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

	if (argc == 3 && !strcmp(argv[1], "qt4")) {
		data = slurp(argv[2], &len);
		qt4(data, len);
		free(data);
	} else if (argc == 4 && !strcmp(argv[1], "color")) {
		if (!valid_color(argv[2])) {
			fputs("svg-filter: invalid SVG text color\n", stderr);
			return 1;
		}
		data = slurp(argv[3], &len);
		recolor(argv[2], data, len);
		free(data);
	} else {
		fputs("usage: svg-filter qt4 FILE | color HEX FILE\n", stderr);
		return 2;
	}
	return ferror(stdout) || fflush(stdout) == EOF ? 1 : 0;
}
