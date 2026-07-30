#import <Foundation/Foundation.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../src/panel/owner-watch.h"
#include "../src/panel/status-record.h"

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

static unsigned allocations, released;
static int refuse, force_birth;
static uint64_t forced_birth;

void *
fixture_calloc(size_t count, size_t size)
{
	++allocations;
	return refuse ? NULL : calloc(count, size);
}

void
fixture_free(void *value)
{
	++released;
	free(value);
}

uint64_t
fixture_birth(pid_t pid)
{
	return force_birth ? forced_birth : mak4_status_owner_birth(pid);
}

static pid_t
child(int *writer)
{
	int pipefd[2];
	pid_t pid;
	char byte;
	ssize_t count;

	CHECK(pipe(pipefd) == 0);
	CHECK((pid = fork()) >= 0);
	if (!pid) {
		close(pipefd[1]);
		do {
			count = read(pipefd[0], &byte, 1);
		} while (count > 0 || (count < 0 && errno == EINTR));
		_exit(count < 0);
	}
	close(pipefd[0]);
	*writer = pipefd[1];
	return pid;
}

static void
finish(pid_t pid, int writer)
{
	int status;
	pid_t result;

	CHECK(close(writer) == 0);
	do {
		result = waitpid(pid, &status, 0);
	} while (result < 0 && errno == EINTR);
	CHECK(result == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

static void
pump(unsigned count)
{
	CFAbsoluteTime deadline = CFAbsoluteTimeGetCurrent() + 2;

	while (released < count && CFAbsoluteTimeGetCurrent() < deadline)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, false);
	CHECK(released == count);
}

int
main(void)
{
	@autoreleasepool {
		__block struct mak4_owner_watch *current;
		struct mak4_owner_watch *previous;
		__block unsigned exits = 0;
		unsigned i;
		int writer;
		pid_t pid = child(&writer);
		void (^callback)(const struct mak4_owner_watch *) =
		    ^(const struct mak4_owner_watch *token) {
			CHECK(token == current);
			++exits;
			mak4_owner_watch_stop(current);
			current = NULL;
		};

		CHECK(mak4_status_owner_birth(pid));
		current = mak4_owner_watch_update(NULL, pid, callback);
		CHECK(current);
		previous = current;
		for (i = 0; i < 1000; i++)
			CHECK(mak4_owner_watch_update(current, pid, callback) == previous);
		CHECK(allocations == 1 && exits == 0);
		force_birth = 1;
		forced_birth = mak4_status_owner_birth(pid) + 1;
		current = mak4_owner_watch_update(current, pid, callback);
		CHECK(current && current != previous && allocations == 2);
		pump(1);
		refuse = 1;
		forced_birth++;
		current = mak4_owner_watch_update(current, pid, callback);
		CHECK(!current);
		refuse = 0;
		pump(2);
		force_birth = 0;
		current = mak4_owner_watch_update(NULL, pid, callback);
		CHECK(current && allocations == 4);
		finish(pid, writer);
		pump(3);
		CHECK(exits == 1 && !current);
		pid = child(&writer);
		force_birth = 1;
		forced_birth = 0;
		current = mak4_owner_watch_update(NULL, pid, callback);
		previous = current;
		current = mak4_owner_watch_update(current, pid, callback);
		CHECK(current && current != previous);
		pump(4);
		mak4_owner_watch_stop(current);
		current = NULL;
		pump(5);
		finish(pid, writer);
		CHECK(exits == 1);
		mak4_owner_watch_stop(NULL);
		puts("PASS: 1000 announcements reuse one native watch, birth changes "
		    "replace it, unknown births retry, failures recover and live exit "
		    "cancellation releases all watches");
	}
	return 0;
}
