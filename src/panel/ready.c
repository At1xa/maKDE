#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ready.h"

static pthread_mutex_t ready_lock = PTHREAD_MUTEX_INITIALIZER;
static int pending, holds, dock_pending, closed;

static void
acknowledge(char message)
{
	const char *value;
	ssize_t written;

	if (closed)
		return;
	value = getenv("MKD_PANEL_READY_FD");
	if (!value)
		return;
	if (strcmp(value, "3")) {
		fputs("panel readiness: invalid descriptor\n", stderr);
		exit(1);
	}
	do {
		written = write(3, &message, 1);
	} while (written < 0 && errno == EINTR);
	if (message == 'R') {
		closed = 1;
		unsetenv("MKD_PANEL_READY_FD");
		close(3);
	}
	if (written != 1) {
		fputs("panel readiness: acknowledgement failed\n", stderr);
		exit(1);
	}
}

static void
finish_if_ready(void)
{
	if (!pending || holds || dock_pending)
		return;
	pending = 0;
	acknowledge('R');
}

void
mkd_panel_owners(void)
{
	pthread_mutex_lock(&ready_lock);
	acknowledge('O');
	pthread_mutex_unlock(&ready_lock);
}

void
mkd_panel_transport(void)
{
	pthread_mutex_lock(&ready_lock);
	acknowledge('T');
	pthread_mutex_unlock(&ready_lock);
}

void
mkd_panel_serving(void)
{
	pthread_mutex_lock(&ready_lock);
	acknowledge('S');
	pthread_mutex_unlock(&ready_lock);
}

void
mkd_panel_ready_hold(void)
{
	pthread_mutex_lock(&ready_lock);
	holds++;
	pthread_mutex_unlock(&ready_lock);
}

void
mkd_panel_ready_dock(int waiting)
{
	pthread_mutex_lock(&ready_lock);
	dock_pending = waiting;
	finish_if_ready();
	pthread_mutex_unlock(&ready_lock);
}

void
mkd_panel_ready_release(void)
{
	pthread_mutex_lock(&ready_lock);
	if (holds)
		holds--;
	finish_if_ready();
	pthread_mutex_unlock(&ready_lock);
}

void
mkd_panel_ready(void)
{
	pthread_mutex_lock(&ready_lock);
	pending = 1;
	finish_if_ready();
	pthread_mutex_unlock(&ready_lock);
}
