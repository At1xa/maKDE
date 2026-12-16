#include <mach/mach.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static pthread_key_t cleanup_key;

static unsigned
env_delay_ms(const char *name, unsigned fallback_ms)
{
	const char *v = getenv(name);
	char *end = NULL;
	unsigned long ms;

	if (!v || !*v)
		return fallback_ms;
	ms = strtoul(v, &end, 10);
	if (end == v || *end || ms > 15000)
		return fallback_ms;
	return (unsigned)ms;
}

static void
slow_thread_cleanup(void *context)
{
	char path[4096];
	FILE *file;

	(void)context;
	/* Completion must not wait for slow native pthread teardown. */
	usleep(env_delay_ms("MKD_TEST_TEARDOWN_MS", 40) * 1000u);
	snprintf(path, sizeof(path), "%s.teardown",
	         getenv("MKD_INJECT_TEST_MARKER"));
	if ((file = fopen(path, "w"))) {
		fputs("finished\n", file);
		fclose(file);
	}
}

__attribute__((constructor)) static void
loaded(void)
{
	FILE *file;

	usleep(10000);
	if (!pthread_self())
		abort();
	file = fopen(getenv("MKD_INJECT_TEST_MARKER"), "w");
	if (!file)
		abort();
	fputs("loaded\n", file);
	fclose(file);
	if (pthread_key_create(&cleanup_key, slow_thread_cleanup) ||
	    pthread_setspecific(cleanup_key, (void *)1))
		abort();
}

const char *
mkd_offer_probe(const char *command, const char *argument)
{
	mach_port_t port = (mach_port_t)strtoul(argument, NULL, 10);
	char path[4096];
	FILE *file;

	if (mach_port_mod_refs(mach_task_self(), port, MACH_PORT_RIGHT_SEND,
	                       1) != KERN_SUCCESS ||
	    pthread_setspecific(cleanup_key, (void *)1))
		return "ERROR: cannot retain offered session\n";
	if (!strcmp(command, "timeout")) {
		usleep(env_delay_ms("MKD_TEST_TIMEOUT_MS", 120) * 1000u);
		snprintf(path, sizeof(path), "%s.effect",
		         getenv("MKD_INJECT_TEST_MARKER"));
		file = fopen(path, "w");
		if (!file)
			abort();
		fputs("late", file);
		fclose(file);
	}
	return "PASS: retained offered session\n";
}
