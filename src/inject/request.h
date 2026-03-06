/* Requires stdint.h. Shared with bootstrap.S. */
#ifndef MAK4_INJECT_REQUEST_H
#define MAK4_INJECT_REQUEST_H

struct mak4_inject_request {
	uint64_t create, worker, open, path, handle, pthread;
	uint32_t error, started, done, padding;
	uint64_t detach, self;
	uint64_t lookup, command, argument, consume, token1, token2, entry;
	uint64_t close, machThread;
	uint32_t workerPort, workerError, mode, reused;
	char reply[4096];
};
#endif
