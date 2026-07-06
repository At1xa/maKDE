#include <CoreGraphics/CGGeometry.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "status-input.h"

static int
boundary(char c)
{
	return c == ' ' || c == '\0';
}

static int
integer(const char **cursor, uint64_t limit, uint64_t *value)
{
	const char *s = *cursor;
	uint64_t n = 0, digit;

	if (*s < '0' || *s > '9')
		return 0;
	do {
		digit = (unsigned)(*s++ - '0');
		if (n > limit / 10 || (n == limit / 10 && digit > limit % 10))
			return 0;
		n = n * 10 + digit;
	} while (*s >= '0' && *s <= '9');
	if (!boundary(*s))
		return 0;
	*cursor = s;
	*value = n;
	return 1;
}

static int
real(const char **cursor, double *value)
{
	const char *s = *cursor;
	char *end;
	double n;

	if (!((*s >= '0' && *s <= '9') || *s == '-' || *s == '+' ||
	    *s == '.'))
		return 0;
	errno = 0;
	n = strtod(s, &end);
	if (end == s || errno || !isfinite(n) || !boundary(*end))
		return 0;
	*cursor = end;
	*value = n;
	return 1;
}

static int
next(const char **cursor)
{
	if (**cursor != ' ')
		return 0;
	(*cursor)++;
	return **cursor && **cursor != ' ';
}

static int
eventtype(unsigned long type)
{
	switch (type) {
	case 1: case 2: case 3: case 4: case 5: case 6: case 7:
	case 8: case 9: case 10: case 11: case 12:
	case 22: case 25: case 26: case 27:
		return 1;
	}
	return 0;
}

int
mak4_status_input_parse(const char *text, struct mak4_status_input *out)
{
	struct mak4_status_input in = {0};
	const char *s = text;
	uint64_t n;
	double x, y;
	size_t length;

	if (!text || !out || !integer(&s, INT64_MAX, &in.identity) ||
	    !in.identity || !next(&s) || !integer(&s, ULONG_MAX, &n))
		return 0;
	in.type = (unsigned long)n;
	if (!eventtype(in.type) || !next(&s) || !real(&s, &x) ||
	    !next(&s) || !real(&s, &y) || !next(&s) ||
	    !real(&s, &in.time) || in.time < 0 || !next(&s) ||
	    !real(&s, &in.deltaY))
		return 0;
	in.point = CGPointMake(x, y);
	in.clicks = 1;
	if (!*s) {
		*out = in;
		return 1;
	}
	if (!next(&s) || !real(&s, &in.deltaX) || !next(&s) ||
	    !integer(&s, LONG_MAX, &n))
		return 0;
	in.clicks = (long)n;
	if (!next(&s) || !integer(&s, LONG_MAX, &n))
		return 0;
	in.button = (long)n;
	if (!next(&s) || !integer(&s, ULONG_MAX, &n))
		return 0;
	in.flags = (unsigned long)n;
	in.hasflags = 1;
	if (!next(&s) || !integer(&s, USHRT_MAX, &n))
		return 0;
	in.keycode = (unsigned)n;
	if (!next(&s))
		return 0;
	in.charshex = s;
	if (strcmp(s, "-")) {
		length = strspn(s, "0123456789abcdefABCDEF");
		if (!length || length > 128 || length % 2 || s[length])
			return 0;
	}
	*out = in;
	return 1;
}
