#include <mach/mach.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static pthread_key_t cleanup_key;

static void
slow_thread_cleanup(void *context)
{
	char path[4096];
	FILE *file;

	(void)context;
	/* Completion must not wait for slow native pthread teardown. */
	usleep(2000000);
	snprintf(path, sizeof(path), "%s.teardown",
	    getenv("MAK4_INJECT_TEST_MARKER"));
	if ((file = fopen(path, "w"))) {
		fputs("finished\n", file);
		fclose(file);
	}
}

__attribute__((constructor)) static void
loaded(void)
{
	FILE *file;

	usleep(25000);
	if (!pthread_self())
		abort();
	file = fopen(getenv("MAK4_INJECT_TEST_MARKER"), "w");
	if (!file)
		abort();
	fputs("loaded\n", file);
	fclose(file);
	if (pthread_key_create(&cleanup_key, slow_thread_cleanup) ||
	    pthread_setspecific(cleanup_key, (void *)1))
		abort();
}

const char *
mak4_offer_probe(const char *command, const char *argument)
{
	mach_port_t port = (mach_port_t)strtoul(argument, NULL, 10);
	char path[4096];
	FILE *file;

	if (mach_port_mod_refs(mach_task_self(), port, MACH_PORT_RIGHT_SEND,
	    1) != KERN_SUCCESS ||
	    pthread_setspecific(cleanup_key, (void *)1))
		return "ERROR: cannot retain offered session\n";
	if (!strcmp(command, "timeout")) {
		usleep(11000000);
		snprintf(path, sizeof(path), "%s.effect",
		    getenv("MAK4_INJECT_TEST_MARKER"));
		file = fopen(path, "w");
		if (!file)
			abort();
		fputs("late", file);
		fclose(file);
	}
	return "PASS: retained offered session\n";
}
