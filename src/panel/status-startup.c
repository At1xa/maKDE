#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "status-startup.h"
#include "status-record.h"

int mak4_status_startup_begin(struct mak4_status_startup *s, const char *token) {
	char *end;
	long pid;
	unsigned long long birth;
	int len;
	memset(s, 0, sizeof(*s));
	if (!token || !*token) return 1;
	if (token[0] < '1' || token[0] > '9') return 0;
	errno = 0; pid = strtol(token, &end, 10);
	if (errno || pid <= 0 || pid > INT_MAX || *end++ != '.' || !*end || strspn(end, "0123456789") != strlen(end)) return 0;
	errno = 0; birth = strtoull(end, NULL, 10);
	if (errno || !birth) return 0;
	if (mak4_status_owner_birth((int)pid) != birth) return 1;
	len = snprintf(s->notice, sizeof(s->notice), "org.mak4.panel.status-setup.%s", token);
	if (len < 0 || (size_t)len >= sizeof(s->notice)) { s->notice[0] = '\0'; return 0; }
	s->controller = (int)pid; s->pending = 1;
	return 1;
}

int mak4_status_startup_pending(const struct mak4_status_startup *s) { return s->pending; }
int mak4_status_startup_finish(struct mak4_status_startup *s) { if (!s->pending) return 0; s->pending = 0; return 1; }
