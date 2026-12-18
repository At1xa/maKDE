#define TEST_MACH
#include "helpers.h"
#include <mach/mach_vm.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include "../src/inject/api.h"

#define REQ(e) REQUIRE((e), "offered-right ownership failed")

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
	usleep(30000);
	kill((pid_t)(intptr_t)ctx, SIGTERM);
	return NULL;
}

static void
snapshot_target_resources(task_t task, mach_msg_type_number_t *nports_out,
                          size_t *nregs_out)
{
	mach_port_name_array_t names = NULL;
	mach_port_type_array_t types = NULL;
	mach_msg_type_number_t nnames = 0, ntypes = 0;
	mach_vm_address_t addr = 0;
	mach_vm_size_t size = 0;
	size_t nregs = 0;

	CHECK(mach_port_names(task, &names, &nnames, &types, &ntypes) ==
	      KERN_SUCCESS);
	if (names)
		vm_deallocate(mach_task_self(), (vm_address_t)names,
		              nnames * sizeof(*names));
	if (types)
		vm_deallocate(mach_task_self(), (vm_address_t)types,
		              ntypes * sizeof(*types));
	for (;;) {
		vm_region_basic_info_data_64_t info;
		mach_msg_type_number_t cnt = VM_REGION_BASIC_INFO_COUNT_64;
		mach_port_t obj = MACH_PORT_NULL;
		kern_return_t kr = mach_vm_region(
			task, &addr, &size, VM_REGION_BASIC_INFO_64,
			(vm_region_info_t)&info, &cnt, &obj);

		if (obj != MACH_PORT_NULL)
			mach_port_deallocate(mach_task_self(), obj);
		if (kr != KERN_SUCCESS)
			break;
		nregs++;
		if (size == 0 || addr > UINT64_MAX - size)
			break;
		addr += size;
	}
	*nports_out = nnames;
	*nregs_out = nregs;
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
	mach_port_urefs_t refs = 0;
	double started, deadline;
	pthread_t killer;
	char arg[32], rbuf[512] = "", err[512] = "", effect[4096] = "";

	REQ(task_for_pid(mach_task_self(), target_pid, &task) == KERN_SUCCESS);
	REQ(mach_port_allocate(task, MACH_PORT_RIGHT_RECEIVE, &offered) ==
	    KERN_SUCCESS);
	REQ(mach_port_extract_right(task, offered, MACH_MSG_TYPE_MAKE_SEND,
	                            &local, &disposition) == KERN_SUCCESS);
	REQ(mach_port_insert_right(task, offered, local,
	                           MACH_MSG_TYPE_COPY_SEND) == KERN_SUCCESS);
	snprintf(arg, sizeof(arg), "%u", offered);
	if (mkd_inject_run_with_right(target_pid + 1, argv[2], "bind", arg, "",
	                              "mkd_offer_probe", task, offered, &owned,
	                              NULL, 0, err, sizeof(err)) != 0)
		rejected = 1;
	REQ(rejected && !owned);
	REQ(mach_port_get_refs(task, offered, MACH_PORT_RIGHT_SEND, &refs) ==
	            KERN_SUCCESS &&
	    refs == 1);

	started = now_sec();
	if (exiting) {
		REQ(pthread_create(&killer, NULL, killer_thread,
		                   (void *)(intptr_t)target_pid) == 0);
		joined = 1;
	}
	err[0] = '\0';
	if (mkd_inject_run_with_right(
		    target_pid, argv[2], timeout ? "timeout" : "bind", arg, "",
		    "mkd_offer_probe", task, offered, &owned, rbuf,
		    sizeof(rbuf), err, sizeof(err)) != 0) {
		if (joined) {
			pthread_join(killer, NULL);
			joined = 0;
		}
		if (!timeout)
			test_failf(__FILE__, __LINE__, "%s",
			           err[0] ? err : "runWithRight failed");
		timedout = exiting || strstr(err, "load timed out") != NULL;
	}
	if (joined)
		pthread_join(killer, NULL);
	REQ(owned && (timeout ? timedout : strncmp(rbuf, "PASS:", 5) == 0));

	if (exiting) {
		REQ(now_sec() - started < 2.0);
		REQ(mach_port_deallocate(mach_task_self(), local) ==
		    KERN_SUCCESS);
		REQ(mach_port_deallocate(mach_task_self(), task) ==
		    KERN_SUCCESS);
		puts("PASS: target exit ends unconfirmed-worker cleanup "
		     "promptly");
		return 0;
	}
	if (!timeout)
		REQ(now_sec() - started < 0.5);
	REQ(mach_port_get_refs(task, offered, MACH_PORT_RIGHT_SEND, &refs) ==
	            KERN_SUCCESS &&
	    refs == (timeout ? 1u : 2u));

	if (timeout) {
		const char *slash = strrchr(argv[2], '/');
		char text[32] = "";

		REQ(slash != NULL);
		snprintf(effect, sizeof(effect), "%.*s/marker.effect",
		         (int)(slash - argv[2]), argv[2]);
		test_read_buf(effect, text, sizeof(text));
		REQ(!strcmp(text, "late"));
		test_write_text(effect, "restored");
	}
	deadline = now_sec() + 5.0;
	do {
		REQ(now_sec() < deadline);
		usleep(2000);
		REQ(mach_port_get_refs(task, offered, MACH_PORT_RIGHT_SEND,
		                       &refs) == KERN_SUCCESS);
	} while (refs == 2);
	REQ(refs == 1);
	if (timeout) {
		char text[32] = "";

		test_read_buf(effect, text, sizeof(text));
		REQ(!strcmp(text, "restored"));
	}
	REQ(mach_port_deallocate(task, offered) == KERN_SUCCESS &&
	    mach_port_mod_refs(task, offered, MACH_PORT_RIGHT_RECEIVE, -1) ==
	            KERN_SUCCESS &&
	    mach_port_deallocate(mach_task_self(), local) == KERN_SUCCESS &&
	    mach_port_deallocate(mach_task_self(), task) == KERN_SUCCESS);
	puts(timeout ? "PASS: timed-out call returned only after worker exit "
	               "and offered-reference cleanup" :
	               "PASS: injected completion released only the offered "
	               "reference after delayed teardown");
	return 0;
}

static int
run_conservation(pid_t target_pid, const char *library)
{
	task_t task = MACH_PORT_NULL;
	mach_msg_type_number_t p0 = 0, p1 = 0;
	size_t r0 = 0, r1 = 0;
	double deadline;
	int i;

	CHECK(task_for_pid(mach_task_self(), target_pid, &task) ==
	      KERN_SUCCESS);
	/* Warm up once so dyld/image caches settle, then verify N=4 repeated
	 * calls conserve target Mach port count and VM region count. */
	{
		char err[512] = "";

		if (mkd_inject_run(target_pid, library, "", "", "", "",
		                   "mkd_buttons_call", 0, NULL, 0, err,
		                   sizeof(err)) != 0)
			test_failf(__FILE__, __LINE__, "%s",
			           err[0] ? err : "warm-up injection failed");
	}
	usleep(20000);
	snapshot_target_resources(task, &p0, &r0);
	for (i = 0; i < 4; i++) {
		char err[512] = "";

		if (mkd_inject_run(target_pid, library, "", "", "", "",
		                   "mkd_buttons_call", 0, NULL, 0, err,
		                   sizeof(err)) != 0)
			test_failf(__FILE__, __LINE__, "%s",
			           err[0] ? err : "injection failed");
	}
	deadline = now_sec() + 1.0;
	do {
		snapshot_target_resources(task, &p1, &r1);
		if (p1 == p0 && r1 == r0)
			break;
		usleep(2000);
	} while (now_sec() < deadline);
	CHECKF(p1 == p0 && r1 == r0,
	       "resource leak after N=4 injections: ports %u->%u regs "
	       "%zu->%zu",
	       (unsigned)p0, (unsigned)p1, r0, r1);
	CHECK(mach_port_deallocate(mach_task_self(), task) == KERN_SUCCESS);
	puts("PASS: N=4 repeated injection conserves target Mach ports and VM "
	     "regions");
	return 0;
}

int
main(int argc, char **argv)
{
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
	return run_conservation(atoi(argv[1]), argv[2]);
}
