#define TEST_FOUNDATION
#include "helpers.h"
#include <pthread.h>

#include "../src/menubar/command-reply.h"

static void *
worker(void *unused)
{
	void *pool;

	(void)unused;
	pool = objc_autoreleasePoolPush();
	CHECK(!strcmp(mak4_command_reply("bar", "worker"), "worker"));
	objc_autoreleasePoolPop(pool);
	return NULL;
}

int
main(void)
{
	const char *bar, *status;
	pthread_t thread;
	void *outer, *inner;

	outer = objc_autoreleasePoolPush();
	inner = objc_autoreleasePoolPush();
	bar = mak4_command_reply("bar", "menu response");
	status = mak4_command_reply("status", "tray response");
	objc_autoreleasePoolPop(inner);
	CHECK(!pthread_create(&thread, NULL, worker, NULL));
	CHECK(!pthread_join(thread, NULL));
	CHECK(!strcmp(bar, "menu response"));
	CHECK(!strcmp(status, "tray response"));
	CHECK(!strcmp(mak4_command_reply("bar", ""), ""));
	CHECK(!strcmp(status, "tray response"));
	objc_autoreleasePoolPop(outer);
	puts("PASS: command replies survive pool drains and independent "
	     "callers");
	return 0;
}
