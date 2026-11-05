#import <Foundation/Foundation.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/command-reply.h"

#define CHECK(x) do { if (!(x)) { \
	fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
	exit(1); \
} } while (0)

static void *
worker(void *unused)
{
	(void)unused;
	@autoreleasepool {
		CHECK(!strcmp(mak4_command_reply("bar", "worker"), "worker"));
	}
	return NULL;
}

int
main(void)
{
	const char *bar, *status;
	pthread_t thread;

	@autoreleasepool {
		@autoreleasepool {
			bar = mak4_command_reply("bar", "menu response");
			status = mak4_command_reply("status", "tray response");
		}
		CHECK(!pthread_create(&thread, NULL, worker, NULL));
		CHECK(!pthread_join(thread, NULL));
		CHECK(!strcmp(bar, "menu response"));
		CHECK(!strcmp(status, "tray response"));
		CHECK(!strcmp(mak4_command_reply("bar", ""), ""));
		CHECK(!strcmp(status, "tray response"));
	}
	puts("PASS: command replies survive pool drains and independent callers");
	return 0;
}
