#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/types.h>

#include "menu-notice.h"

static const char *
space(const char *p)
{
	while (isspace((unsigned char)*p))
		++p;
	return p;
}

int
mak4_menu_notice(const char *text, struct Mak4MenuNotice *notice)
{
	struct Mak4MenuNotice next = {0};
	const char *p;
	char *end;
	long pid;
	double legacy;
	int direct = 0;

	if (!text || !notice)
		return 0;
	errno = 0;
	pid = strtol(text, &end, 10);
	if (errno || end == text || !isspace((unsigned char)*end) ||
	    pid <= 0 || pid > INT_MAX)
		return 0;
	next.pid = (pid_t)pid;
	p = space(end);
	if (*p != 'r') {
		next.end = strtod(p, &end);
		if (errno || end == p || !isfinite(next.end) ||
		    (*end && !isspace((unsigned char)*end)))
			return 0;
		next.bounds = 1;
		p = space(end);
	}
	if (*p == 'r') {
		++p;
		next.reveal = 1;
		direct = 1;
	} else if (*p) {
		/* Older owners include an amount; the host reads its own. */
		legacy = strtod(p, &end);
		if (errno || end == p || !isfinite(legacy) ||
		    (*end && !isspace((unsigned char)*end)))
			return 0;
		p = space(end);
		next.reveal = *p != '\0';
	}
	if (next.reveal) {
		if (!isdigit((unsigned char)*p))
			return 0;
		next.space = strtoull(p, &end, 10);
		if (errno || end == p || (direct && !next.space) ||
		    *space(end))
			return 0;
		if (!next.space)
			next.reveal = 0;
	} else if (*p) {
		return 0;
	}
	*notice = next;
	return 1;
}
