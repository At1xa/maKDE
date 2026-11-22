#include <dispatch/dispatch.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdatomic.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

extern void *objc_autoreleasePoolPush(void);

static dispatch_semaphore_t gate;
static _Atomic unsigned entered = 0;

static void *
fixture_pool_push(void)
{
	if (gate) {
		atomic_fetch_add(&entered, 1);
		dispatch_semaphore_wait(gate, DISPATCH_TIME_FOREVER);
	}
	return objc_autoreleasePoolPush();
}

static Class
fixture_class(const char *name)
{
	if (!strcmp(name, "ISIconFactory"))
		return Nil;
	return objc_getClass(name);
}

#define objc_getClass fixture_class
#define objc_autoreleasePoolPush fixture_pool_push
#include "../src/finder/preview.c"
#undef objc_autoreleasePoolPush
#undef objc_getClass

#include "check.h"

static uint64_t
now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
}

static int
wait_count(unsigned count)
{
	uint64_t deadline = now_ms() + 2000;

	for (;;) {
		unsigned cur;

		pthread_mutex_lock(&lock);
		cur = worker_count;
		pthread_mutex_unlock(&lock);
		if (cur == count)
			return 1;
		if (now_ms() >= deadline)
			return 0;
		usleep(1000);
	}
}

static int
wait_entered(unsigned count)
{
	uint64_t deadline = now_ms() + 2000;

	while (atomic_load(&entered) < count && now_ms() < deadline)
		usleep(1000);
	return atomic_load(&entered) >= count;
}

static void
queue_work(unsigned n)
{
	pthread_mutex_lock(&lock);
	for (unsigned i = 0; i < n; i++) {
		if (njobs == cap_jobs) {
			size_t next = cap_jobs ? cap_jobs * 2 : 32;
			struct job *grown = realloc(jobs, next * sizeof(*grown));
			if (!grown)
				abort();
			jobs = grown;
			cap_jobs = next;
		}
		jobs[njobs].path = strdup("absent-fixture-entry");
		jobs[njobs].bucket_idx = 0;
		jobs[njobs].gen = 0;
		njobs++;
	}
	add_workers_locked();
	pthread_cond_broadcast(&wake);
	pthread_mutex_unlock(&lock);
}

static _Atomic int stop_returned = 0;

static void *
stop_thread_fn(void *ctx)
{
	(void)ctx;
	stop_workers();
	atomic_store(&stop_returned, 1);
	return NULL;
}

int
main(void)
{
	unsigned cur_workers;
	int idle_empty, serial = 1, capped, nonblocking = 0, retired;
	int restarted = 1;
	uint64_t deadline;
	pthread_t stopper;

	pthread_mutex_lock(&lock);
	cur_workers = worker_count;
	pthread_mutex_unlock(&lock);
	check_that(!installed && cur_workers == 0,
	    "Loading a disabled preview runtime creates no workers or Finder hooks in the fixture");

	start_workers();
	idle_empty = wait_count(0);

	gate = dispatch_semaphore_create(0);
	for (unsigned want = 1; want <= 4; want++) {
		queue_work(1);
		serial &= wait_count(want) && wait_entered(want);
	}
	queue_work(1);
	pthread_mutex_lock(&lock);
	capped = (worker_count == 4);
	pthread_mutex_unlock(&lock);

	pthread_create(&stopper, NULL, stop_thread_fn, NULL);
	deadline = now_ms() + 2000;
	while (!atomic_load(&stop_returned) && now_ms() < deadline)
		usleep(1000);
	nonblocking = atomic_load(&stop_returned);
	for (unsigned i = 0; i < 4; i++)
		dispatch_semaphore_signal(gate);
	pthread_join(stopper, NULL);
	retired = wait_count(0);

	pthread_mutex_lock(&lock);
	for (size_t i = 0; i < njobs; i++)
		free(jobs[i].path);
	njobs = 0;
	pthread_mutex_unlock(&lock);

	for (unsigned cycle = 0; cycle < 3; cycle++) {
		start_workers();
		restarted &= wait_count(0);
		stop_workers();
		restarted &= wait_count(0);
	}

	check_that(idle_empty, "Starting with no queued work creates no workers");
	check_that(serial, "Workers grow one per queued job, so a single job uses a serial path");
	check_that(capped, "The pool never exceeds four workers");
	check_that(nonblocking, "Stopping returns while workers are still inside a slow operation");
	check_that(restarted && retired, "Stopping retires idle workers and an empty restart stays idle");

	dispatch_group_wait(work, DISPATCH_TIME_FOREVER);
	dispatch_release(gate);
	return check_finish("Folder worker lifecycle");
}
