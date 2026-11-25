#include <mach/mach.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../src/inject/api.h"

static void
fail(const char *msg)
{
	fprintf(stderr, "%s\n", msg);
	exit(1);
}

static void
require(int value, const char *msg)
{
	if (!value)
		fail(msg);
}

static double
now_sec(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void *
killer_thread(void *ctx)
{
	pid_t pid = (pid_t)(intptr_t)ctx;

	usleep(100000);
	kill(pid, SIGTERM);
	return NULL;
}

static int
run_offer(char **argv)
{
	int exiting = !strcmp(argv[3], "--offer-exit");
	int timeout = exiting || !strcmp(argv[3], "--offer-timeout");
	pid_t target_pid = atoi(argv[1]);
	task_t task = MACH_PORT_NULL;
	mach_port_t offered = MACH_PORT_NULL, local = MACH_PORT_NULL;
	mach_msg_type_name_t disposition = 0;
	int owned = -1, rejected = 0, timedout = 0, joined = 0;
	mach_port_urefs_t references = 0;
	double started, deadline;
	pthread_t killer;
	char arg[32], rbuf[512] = "", err[512] = "";
	char effect[4096] = { 0 };

	require(task_for_pid(mach_task_self(), target_pid, &task) ==
	                KERN_SUCCESS,
	        "offered-right ownership failed");
	require(mach_port_allocate(task, MACH_PORT_RIGHT_RECEIVE, &offered) ==
	                KERN_SUCCESS,
	        "offered-right ownership failed");
	require(mach_port_extract_right(task, offered, MACH_MSG_TYPE_MAKE_SEND,
	                                &local, &disposition) == KERN_SUCCESS,
	        "offered-right ownership failed");
	require(mach_port_insert_right(task, offered, local,
	                               MACH_MSG_TYPE_COPY_SEND) ==
	                KERN_SUCCESS,
	        "offered-right ownership failed");

	snprintf(arg, sizeof(arg), "%u", offered);
	if (mak4_inject_run_with_right(target_pid + 1, argv[2], "bind", arg,
	                               "", "mak4_offer_probe", task, offered,
	                               &owned, NULL, 0, err, sizeof(err)) != 0)
		rejected = 1;
	require(rejected && !owned, "offered-right ownership failed");

	require(mach_port_get_refs(task, offered, MACH_PORT_RIGHT_SEND,
	                           &references) == KERN_SUCCESS &&
	                references == 1,
	        "offered-right ownership failed");

	started = now_sec();
	if (exiting) {
		require(pthread_create(&killer, NULL, killer_thread,
		                       (void *)(intptr_t)target_pid) == 0,
		        "offered-right ownership failed");
		joined = 1;
	}

	err[0] = '\0';
	if (mak4_inject_run_with_right(
		    target_pid, argv[2], timeout ? "timeout" : "bind", arg, "",
		    "mak4_offer_probe", task, offered, &owned, rbuf,
		    sizeof(rbuf), err, sizeof(err)) != 0) {
		if (joined) {
			pthread_join(killer, NULL);
			joined = 0;
		}
		if (!timeout)
			fail(err[0] ? err : "runWithRight failed");
		timedout = exiting || strstr(err, "load timed out") != NULL;
	}
	if (joined)
		pthread_join(killer, NULL);
	require(owned && (timeout ? timedout : strncmp(rbuf, "PASS:", 5) == 0),
	        "offered-right ownership failed");

	if (exiting) {
		require(now_sec() - started < 2.0,
		        "offered-right ownership failed");
		require(mach_port_deallocate(mach_task_self(), local) ==
		                KERN_SUCCESS,
		        "offered-right ownership failed");
		require(mach_port_deallocate(mach_task_self(), task) ==
		                KERN_SUCCESS,
		        "offered-right ownership failed");
		puts("PASS: target exit ends unconfirmed-worker cleanup "
		     "promptly");
		return 0;
	}
	if (!timeout)
		require(now_sec() - started < 0.5,
		        "offered-right ownership failed");
	require(mach_port_get_refs(task, offered, MACH_PORT_RIGHT_SEND,
	                           &references) == KERN_SUCCESS &&
	                references == (timeout ? 1u : 2u),
	        "offered-right ownership failed");

	if (timeout) {
		const char *slash = strrchr(argv[2], '/');
		FILE *file;
		char text[32] = { 0 };

		require(slash != NULL, "offered-right ownership failed");
		snprintf(effect, sizeof(effect), "%.*s/marker.effect",
		         (int)(slash - argv[2]), argv[2]);
		file = fopen(effect, "r");
		require(file != NULL, "offered-right ownership failed");
		require(fread(text, 1, sizeof(text) - 1, file) == 4 &&
		                !strcmp(text, "late"),
		        "offered-right ownership failed");
		fclose(file);
		file = fopen(effect, "w");
		require(file != NULL, "offered-right ownership failed");
		fputs("restored", file);
		fclose(file);
	}

	deadline = now_sec() + 5.0;
	do {
		require(now_sec() < deadline,
		        "offered-right ownership failed");
		usleep(10000);
		require(mach_port_get_refs(task, offered, MACH_PORT_RIGHT_SEND,
		                           &references) == KERN_SUCCESS,
		        "offered-right ownership failed");
	} while (references == 2);
	require(references == 1, "offered-right ownership failed");

	if (timeout) {
		FILE *file = fopen(effect, "r");
		char text[32] = { 0 };

		require(file != NULL, "offered-right ownership failed");
		require(fread(text, 1, sizeof(text) - 1, file) == 8 &&
		                !strcmp(text, "restored"),
		        "offered-right ownership failed");
		fclose(file);
	}

	require(mach_port_deallocate(task, offered) == KERN_SUCCESS,
	        "offered-right ownership failed");
	require(mach_port_mod_refs(task, offered, MACH_PORT_RIGHT_RECEIVE,
	                           -1) == KERN_SUCCESS,
	        "offered-right ownership failed");
	require(mach_port_deallocate(mach_task_self(), local) == KERN_SUCCESS,
	        "offered-right ownership failed");
	require(mach_port_deallocate(mach_task_self(), task) == KERN_SUCCESS,
	        "offered-right ownership failed");
	puts(timeout ? "PASS: timed-out call returned only after worker exit "
	               "and "
	               "offered-reference cleanup" :
	               "PASS: injected completion released only the offered "
	               "reference "
	               "after delayed teardown");
	return 0;
}

int
main(int argc, char **argv)
{
	int i;

	if ((argc != 3 && argc != 4) ||
	    task_set_exc_guard_behavior(mach_task_self(),
	                                TASK_EXC_GUARD_MP_DELIVER |
	                                        TASK_EXC_GUARD_MP_FATAL) !=
	            KERN_SUCCESS)
		return 2;

	if (argc == 4 && (!strcmp(argv[3], "--offer") ||
	                  !strcmp(argv[3], "--offer-timeout") ||
	                  !strcmp(argv[3], "--offer-exit")))
		return run_offer(argv);

	for (i = 0; i < 64; i++) {
		char err[512] = "";

		if (mak4_inject_run(atoi(argv[1]), argv[2], "", "", "", "",
		                    "mak4_buttons_call", 0, NULL, 0, err,
		                    sizeof(err)) != 0)
			fail(err[0] ? err : "injection failed");
	}
	return 0;
}
