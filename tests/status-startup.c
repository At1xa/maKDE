#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/types.h>
#include <unistd.h>

#include "../src/panel/status-startup.h"
#include "../src/panel/status-record.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

int
main(void)
{
	static const char *invalid[] = {
		"missing", "0.1", "-1.1", "1.", "1.x", "1.2.x",
		"99999999999999999.1"
	};
	struct mak4_status_startup state;
	char token[64], notice[128];
	unsigned long long birth = mak4_status_owner_birth(getpid());
	unsigned i;

	CHECK(mak4_status_startup_begin(&state, NULL));
	CHECK(!mak4_status_startup_pending(&state));
	CHECK(!mak4_status_startup_finish(&state));
	snprintf(token, sizeof(token), "%d.%llu", getpid(), birth);
	snprintf(notice, sizeof(notice),
	    "org.mak4.panel.status-setup.%s", token);
	CHECK(mak4_status_startup_begin(&state, token));
	CHECK(state.controller == getpid());
	CHECK(!strcmp(state.notice, notice));
	CHECK(mak4_status_startup_pending(&state));
	CHECK(mak4_status_startup_finish(&state));
	CHECK(!mak4_status_startup_pending(&state));
	CHECK(!mak4_status_startup_finish(&state));
	snprintf(token, sizeof(token), "%d.%llu", getpid(), birth + 1);
	CHECK(mak4_status_startup_begin(&state, token));
	CHECK(!mak4_status_startup_pending(&state));
	for (i = 0; i < sizeof(invalid) / sizeof(*invalid); i++) {
		CHECK(!mak4_status_startup_begin(&state, invalid[i]));
		CHECK(!mak4_status_startup_pending(&state));
	}
	puts("PASS: initial status setup identity and idempotent completion");
	return 0;
}
