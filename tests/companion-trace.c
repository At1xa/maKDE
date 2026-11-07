#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../src/menubar/companion-trace.h"

int
main(void)
{
	struct mak4_companion_trace trace = {0};
	unsigned i;

	for (i = 0; i < MAK4_COMPANION_TRACE_LIMIT + 3; ++i)
		mak4_companion_trace_add(&trace, "placement %u reveal=%.3f",
		    i, i / 1024.0);
	assert(trace.count == MAK4_COMPANION_TRACE_LIMIT);
	assert(!strcmp(trace.lines[0], "placement 0 reveal=0.000"));
	assert(!strcmp(trace.lines[1023], "placement 1023 reveal=0.999"));
	mak4_companion_trace_clear(&trace);
	assert(!trace.count);
	for (i = 0; i < MAK4_COMPANION_TRACE_LIMIT; ++i)
		assert(!trace.lines[i]);
	mak4_companion_trace_add(&trace, "next gesture");
	assert(trace.count == 1);
	assert(!strcmp(trace.lines[0], "next gesture"));
	mak4_companion_trace_clear(&trace);
	mak4_companion_trace_clear(&trace);
	puts("PASS: companion traces drain and admit the next gesture");
	return 0;
}
