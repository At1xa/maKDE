#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <signal.h>
#include <spawn.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../objc-class.h"
#include "../objc.h"
#include "dock-badges.h"

extern char **environ;
extern id NSPOSIXErrorDomain;

struct badge_owner {
	int pid;
	int version;
	CFStringRef label;
};

struct badge_data;

struct badge_run {
	struct badge_data *owner;
	unsigned long generation;
	pid_t child;
	int fd;
	int reaped;
	unsigned refs;
	dispatch_source_t read_src;
	dispatch_source_t proc_src;
};

struct badge_data {
	char *daemon;
	char *service;
	struct badge_run *run;
	char *pending;
	size_t pending_len;
	size_t pending_cap;
	struct badge_owner *owners;
	size_t owner_count;
	size_t owner_cap;
	unsigned long generation;
	int serving;
	void (^changed_blk)(id);
	void (^ready_blk)(void);
	void (^died_blk)(BOOL);
	Mak4DockBadgesChangedFn changed_fn;
	void *changed_ctx;
	Mak4DockBadgesReadyFn ready_fn;
	void *ready_ctx;
	Mak4DockBadgesDiedFn died_fn;
	void *died_ctx;
};

struct badge_event {
	CFStringRef event;
	CFStringRef label;
	int has_label_str;
	int has_pid;
	int has_version;
	long long pid;
	long long version;
};

struct objc_class_stub {
	uintptr_t isa;
	Class (*__ptrauth(ptrauth_key_function_pointer, 1, 0xc671)
	               initializer)(void *, uintptr_t);
};

static Class badges_class;
static ptrdiff_t badges_offset;

static struct badge_data *
state(id self)
{
	return (struct badge_data *)((char *)self + badges_offset);
}

static void
require_main_thread(void)
{
	if (!mak4_mainthread())
		mak4_raise(STR("NSInternalInconsistencyException"),
		           "Badges run on the main thread");
}

static char *
dup_cstr(const char *s)
{
	size_t n;
	char *copy;

	if (!s)
		return NULL;
	n = strlen(s) + 1;
	if (!(copy = malloc(n)))
		return NULL;
	memcpy(copy, s, n);
	return copy;
}

static void
skip_ws(const char **pp, const char *end)
{
	const char *p = *pp;

	while (p < end &&
	       (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
		p++;
	*pp = p;
}

static int
hex_digit(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return 10 + (c - 'a');
	if (c >= 'A' && c <= 'F')
		return 10 + (c - 'A');
	return -1;
}

static int
u16_push(UniChar **buf, size_t *len, size_t *cap, UniChar *stack, UniChar ch)
{
	size_t next;
	UniChar *grown;

	if (*len >= *cap) {
		next = *cap * 2;
		if (*buf == stack) {
			if (!(grown = malloc(next * sizeof(UniChar))))
				return 0;
			memcpy(grown, stack, *len * sizeof(UniChar));
		} else {
			if (!(grown = realloc(*buf, next * sizeof(UniChar))))
				return 0;
		}
		*buf = grown;
		*cap = next;
	}
	(*buf)[(*len)++] = ch;
	return 1;
}

static int
parse_json_string(const char **pp, const char *end, CFStringRef *out)
{
	UniChar stack[128];
	UniChar *buf = stack;
	size_t len = 0, cap = 128;
	const char *p = *pp;
	unsigned char b;
	unsigned int val, cp;
	int d, i, extra;

	if (p >= end || *p != '"')
		return 0;
	p++;
	while (p < end) {
		b = (unsigned char)*p++;
		if (b == '"') {
			*pp = p;
			if (out)
				*out = CFStringCreateWithCharacters(
					NULL, buf, (CFIndex)len);
			if (buf != stack)
				free(buf);
			return !out || *out != NULL;
		}
		if (b == '\\') {
			if (p >= end)
				goto fail;
			b = (unsigned char)*p++;
			if (b == '"' || b == '\\' || b == '/')
				val = b;
			else if (b == 'b')
				val = '\b';
			else if (b == 'f')
				val = '\f';
			else if (b == 'n')
				val = '\n';
			else if (b == 'r')
				val = '\r';
			else if (b == 't')
				val = '\t';
			else if (b == 'u') {
				if (end - p < 4)
					goto fail;
				val = 0;
				for (i = 0; i < 4; i++) {
					if ((d = hex_digit(p[i])) < 0)
						goto fail;
					val = (val << 4) | (unsigned int)d;
				}
				p += 4;
			} else {
				goto fail;
			}
			if (out &&
			    !u16_push(&buf, &len, &cap, stack, (UniChar)val))
				goto fail;
		} else if (b < 0x20) {
			goto fail;
		} else if (b < 0x80) {
			if (out &&
			    !u16_push(&buf, &len, &cap, stack, (UniChar)b))
				goto fail;
		} else {
			if ((b & 0xe0) == 0xc0) {
				cp = b & 0x1f;
				extra = 1;
			} else if ((b & 0xf0) == 0xe0) {
				cp = b & 0x0f;
				extra = 2;
			} else if ((b & 0xf8) == 0xf0) {
				cp = b & 0x07;
				extra = 3;
			} else {
				goto fail;
			}
			if (end - p < extra)
				goto fail;
			for (i = 0; i < extra; i++) {
				b = (unsigned char)*p++;
				if ((b & 0xc0) != 0x80)
					goto fail;
				cp = (cp << 6) | (b & 0x3f);
			}
			if (out) {
				if (cp <= 0xffff) {
					if (!u16_push(&buf, &len, &cap, stack,
					              (UniChar)cp))
						goto fail;
				} else if (cp <= 0x10ffff) {
					cp -= 0x10000;
					if (!u16_push(&buf, &len, &cap, stack,
					              (UniChar)(0xd800 +
					                        (cp >> 10))) ||
					    !u16_push(&buf, &len, &cap, stack,
					              (UniChar)(0xdc00 +
					                        (cp & 0x3ff))))
						goto fail;
				} else {
					goto fail;
				}
			}
		}
	}
fail:
	if (buf != stack)
		free(buf);
	return 0;
}

static int
parse_json_number(const char **pp, const char *end, long long *out,
                  int *is_int)
{
	const char *p = *pp;
	int neg = 0, frac = 0;
	unsigned long long acc = 0;

	if (p < end && *p == '-') {
		neg = 1;
		p++;
	}
	if (p >= end || *p < '0' || *p > '9')
		return 0;
	if (*p == '0') {
		p++;
	} else {
		while (p < end && *p >= '0' && *p <= '9') {
			if (acc <= (unsigned long long)LLONG_MAX / 10)
				acc = acc * 10 +
				      (unsigned long long)(*p - '0');
			p++;
		}
	}
	if (p < end && *p == '.') {
		frac = 1;
		p++;
		if (p >= end || *p < '0' || *p > '9')
			return 0;
		while (p < end && *p >= '0' && *p <= '9')
			p++;
	}
	if (p < end && (*p == 'e' || *p == 'E')) {
		frac = 1;
		p++;
		if (p < end && (*p == '+' || *p == '-'))
			p++;
		if (p >= end || *p < '0' || *p > '9')
			return 0;
		while (p < end && *p >= '0' && *p <= '9')
			p++;
	}
	*pp = p;
	if (is_int)
		*is_int = !frac;
	if (out && !frac)
		*out = neg ? -(long long)acc : (long long)acc;
	return 1;
}

static int
skip_json_value(const char **pp, const char *end, int depth)
{
	const char *p;

	if (depth > 16)
		return 0;
	skip_ws(pp, end);
	p = *pp;
	if (p >= end)
		return 0;
	if (*p == '"')
		return parse_json_string(pp, end, NULL);
	if (*p == '-' || (*p >= '0' && *p <= '9'))
		return parse_json_number(pp, end, NULL, NULL);
	if (end - p >= 4 && !memcmp(p, "null", 4)) {
		*pp = p + 4;
		return 1;
	}
	if (end - p >= 4 && !memcmp(p, "true", 4)) {
		*pp = p + 4;
		return 1;
	}
	if (end - p >= 5 && !memcmp(p, "false", 5)) {
		*pp = p + 5;
		return 1;
	}
	if (*p == '[') {
		*pp = p + 1;
		skip_ws(pp, end);
		if (*pp < end && **pp == ']') {
			(*pp)++;
			return 1;
		}
		for (;;) {
			if (!skip_json_value(pp, end, depth + 1))
				return 0;
			skip_ws(pp, end);
			if (*pp >= end)
				return 0;
			if (**pp == ']') {
				(*pp)++;
				return 1;
			}
			if (**pp != ',')
				return 0;
			(*pp)++;
		}
	}
	if (*p == '{') {
		*pp = p + 1;
		skip_ws(pp, end);
		if (*pp < end && **pp == '}') {
			(*pp)++;
			return 1;
		}
		for (;;) {
			skip_ws(pp, end);
			if (!parse_json_string(pp, end, NULL))
				return 0;
			skip_ws(pp, end);
			if (*pp >= end || **pp != ':')
				return 0;
			(*pp)++;
			if (!skip_json_value(pp, end, depth + 1))
				return 0;
			skip_ws(pp, end);
			if (*pp >= end)
				return 0;
			if (**pp == '}') {
				(*pp)++;
				return 1;
			}
			if (**pp != ',')
				return 0;
			(*pp)++;
		}
	}
	return 0;
}

static void
event_cleanup(struct badge_event *ev)
{
	if (ev->event)
		CFRelease(ev->event);
	if (ev->label)
		CFRelease(ev->label);
	memset(ev, 0, sizeof(*ev));
}

static int
parse_badge_event(const char *line, size_t len, struct badge_event *ev)
{
	const char *p = line, *end = line + len;
	CFStringRef key = NULL, val;
	long long num;
	int is_int;

	memset(ev, 0, sizeof(*ev));
	skip_ws(&p, end);
	if (p >= end || *p != '{')
		return 0;
	p++;
	skip_ws(&p, end);
	if (p < end && *p == '}') {
		p++;
		skip_ws(&p, end);
		return p == end;
	}
	for (;;) {
		skip_ws(&p, end);
		key = NULL;
		if (!parse_json_string(&p, end, &key))
			goto fail;
		skip_ws(&p, end);
		if (p >= end || *p != ':')
			goto fail;
		p++;
		skip_ws(&p, end);
		if (p >= end)
			goto fail;
		if (CFEqual(key, CFSTR("event"))) {
			if (*p == '"') {
				val = NULL;
				if (!parse_json_string(&p, end, &val))
					goto fail;
				if (ev->event)
					CFRelease(ev->event);
				ev->event = val;
			} else if (!skip_json_value(&p, end, 1)) {
				goto fail;
			}
		} else if (CFEqual(key, CFSTR("pid"))) {
			if (*p == '-' || (*p >= '0' && *p <= '9')) {
				if (!parse_json_number(&p, end, &num, &is_int))
					goto fail;
				if (is_int) {
					ev->pid = num;
					ev->has_pid = 1;
				}
			} else if (!skip_json_value(&p, end, 1)) {
				goto fail;
			}
		} else if (CFEqual(key, CFSTR("pidVersion"))) {
			if (*p == '-' || (*p >= '0' && *p <= '9')) {
				if (!parse_json_number(&p, end, &num, &is_int))
					goto fail;
				if (is_int) {
					ev->version = num;
					ev->has_version = 1;
				}
			} else if (!skip_json_value(&p, end, 1)) {
				goto fail;
			}
		} else if (CFEqual(key, CFSTR("label"))) {
			if (*p == '"') {
				val = NULL;
				if (!parse_json_string(&p, end, &val))
					goto fail;
				if (ev->label)
					CFRelease(ev->label);
				ev->label = val;
				ev->has_label_str = 1;
			} else if (!skip_json_value(&p, end, 1)) {
				goto fail;
			} else {
				if (ev->label) {
					CFRelease(ev->label);
					ev->label = NULL;
				}
				ev->has_label_str = 0;
			}
		} else {
			if (!skip_json_value(&p, end, 1))
				goto fail;
		}
		CFRelease(key);
		key = NULL;
		skip_ws(&p, end);
		if (p >= end)
			goto fail;
		if (*p == '}') {
			p++;
			skip_ws(&p, end);
			return p == end;
		}
		if (*p != ',')
			goto fail;
		p++;
	}
fail:
	if (key)
		CFRelease(key);
	event_cleanup(ev);
	return 0;
}

static id
badges_dict(struct badge_data *s)
{
	id dict = MSG1(id, CLS("NSMutableDictionary"),
	               "dictionaryWithCapacity:", unsigned long,
	               (unsigned long)s->owner_count);
	size_t i;

	for (i = 0; i < s->owner_count; i++)
		MSG2(void, dict, "setObject:forKey:", id,
		     (id)s->owners[i].label, id,
		     MSG1(id, CLS("NSNumber"), "numberWithInt:", int,
		          s->owners[i].pid));
	return dict;
}

static void
publish(struct badge_data *s)
{
	id labels;

	if (!s->changed_blk && !s->changed_fn)
		return;
	labels = badges_dict(s);
	if (s->changed_blk)
		s->changed_blk(labels);
	if (s->changed_fn)
		s->changed_fn(labels, s->changed_ctx);
}

static void
clear_owners(struct badge_data *s)
{
	size_t i;

	if (!s->owner_count)
		return;
	for (i = 0; i < s->owner_count; i++)
		CFRelease(s->owners[i].label);
	s->owner_count = 0;
	publish(s);
}

static struct badge_owner *
find_owner(struct badge_data *s, int pid)
{
	size_t i;

	for (i = 0; i < s->owner_count; i++) {
		if (s->owners[i].pid == pid)
			return &s->owners[i];
	}
	return NULL;
}

static void
receive_bytes(struct badge_data *s, const char *line, size_t len)
{
	struct badge_event ev;
	struct badge_owner *cur, *grown;
	size_t next, idx;

	require_main_thread();
	if (!line || !parse_badge_event(line, len, &ev))
		return;
	if (!ev.event) {
		event_cleanup(&ev);
		return;
	}
	if (CFEqual(ev.event, CFSTR("listening"))) {
		event_cleanup(&ev);
		if (s->ready_blk)
			s->ready_blk();
		if (s->ready_fn)
			s->ready_fn(s->ready_ctx);
		return;
	}
	if (CFEqual(ev.event, CFSTR("serving"))) {
		s->serving = 1;
		event_cleanup(&ev);
		return;
	}
	if (!ev.has_pid || ev.pid <= 0 || ev.pid > INT_MAX ||
	    !ev.has_version) {
		event_cleanup(&ev);
		return;
	}
	cur = find_owner(s, (int)ev.pid);
	if (CFEqual(ev.event, CFSTR("set")) && ev.has_label_str && ev.label) {
		if (cur && cur->version == (int)ev.version &&
		    CFEqual(cur->label, ev.label)) {
			event_cleanup(&ev);
			return;
		}
		if (cur) {
			CFRelease(cur->label);
			cur->version = (int)ev.version;
			cur->label = (CFStringRef)CFRetain(ev.label);
		} else {
			if (s->owner_count >= s->owner_cap) {
				next = s->owner_cap ? s->owner_cap * 2 : 8;
				if (!(grown = realloc(
					      s->owners,
					      next * sizeof(*s->owners)))) {
					event_cleanup(&ev);
					return;
				}
				s->owners = grown;
				s->owner_cap = next;
			}
			cur = &s->owners[s->owner_count++];
			cur->pid = (int)ev.pid;
			cur->version = (int)ev.version;
			cur->label = (CFStringRef)CFRetain(ev.label);
		}
	} else if (CFEqual(ev.event, CFSTR("clear")) ||
	           CFEqual(ev.event, CFSTR("exit"))) {
		if (!cur || cur->version != (int)ev.version) {
			event_cleanup(&ev);
			return;
		}
		CFRelease(cur->label);
		idx = (size_t)(cur - s->owners);
		s->owners[idx] = s->owners[--s->owner_count];
	} else {
		event_cleanup(&ev);
		return;
	}
	event_cleanup(&ev);
	publish(s);
}

static void
consume_bytes(struct badge_data *s, const char *data, size_t len)
{
	unsigned long gen = s->generation;
	size_t need, cap, off = 0, line_len;
	char *grown, *nl;

	if (!data || !len)
		return;
	need = s->pending_len + len;
	if (need > s->pending_cap) {
		cap = s->pending_cap ? s->pending_cap : 1024;
		while (cap < need)
			cap *= 2;
		if (!(grown = realloc(s->pending, cap)))
			return;
		s->pending = grown;
		s->pending_cap = cap;
	}
	memcpy(s->pending + s->pending_len, data, len);
	s->pending_len = need;
	while (off < s->pending_len &&
	       (nl = memchr(s->pending + off, '\n', s->pending_len - off))) {
		line_len = (size_t)(nl - (s->pending + off));
		receive_bytes(s, s->pending + off, line_len);
		off = (size_t)(nl - s->pending) + 1;
		if (s->generation != gen)
			return;
	}
	if (off) {
		s->pending_len -= off;
		if (s->pending_len)
			memmove(s->pending, s->pending + off, s->pending_len);
	}
	if (s->pending_len > 64 * 1024)
		s->pending_len = 0;
}

static void
run_release(struct badge_run *run)
{
	if (--run->refs)
		return;
	free(run);
}

static void
drain_pipe(struct badge_run *run)
{
	char buf[4096];
	ssize_t n;

	if (run->fd < 0)
		return;
	for (;;) {
		n = read(run->fd, buf, sizeof(buf));
		if (n > 0) {
			if (run->owner &&
			    run->owner->generation == run->generation)
				consume_bytes(run->owner, buf, (size_t)n);
			if (!run->owner ||
			    run->owner->generation != run->generation)
				return;
		} else if (n == 0) {
			if (run->read_src)
				dispatch_source_cancel(run->read_src);
			return;
		} else if (errno == EINTR) {
			continue;
		} else {
			return;
		}
	}
}

static void
on_read_event(void *arg)
{
	struct badge_run *run = arg;

	if (!run->owner || run->owner->generation != run->generation)
		return;
	drain_pipe(run);
}

static void
on_read_cancel(void *arg)
{
	struct badge_run *run = arg;

	if (run->fd >= 0) {
		close(run->fd);
		run->fd = -1;
	}
	dispatch_release(run->read_src);
	run->read_src = NULL;
	run_release(run);
}

static void
on_proc_cancel(void *arg)
{
	struct badge_run *run = arg;

	dispatch_release(run->proc_src);
	run->proc_src = NULL;
	run_release(run);
}

static void
on_proc_exit(void *arg)
{
	struct badge_run *run = arg;
	struct badge_data *s = run->owner;
	int status = 0, code = 1, served;

	if (!s || s->generation != run->generation)
		return;
	drain_pipe(run);
	if (!run->owner || run->owner->generation != run->generation)
		return;
	if (!run->reaped) {
		run->reaped = 1;
		while (waitpid(run->child, &status, 0) < 0 && errno == EINTR)
			;
		if (WIFEXITED(status))
			code = WEXITSTATUS(status);
		else if (WIFSIGNALED(status))
			code = 128 + WTERMSIG(status);
	}
	s->run = NULL;
	run->owner = NULL;
	if (run->read_src)
		dispatch_source_cancel(run->read_src);
	if (run->proc_src)
		dispatch_source_cancel(run->proc_src);
	run_release(run);
	fprintf(stderr,
	        "Panel badges: mak4-dockd exited (%d); badges cleared\n",
	        code);
	s->pending_len = 0;
	clear_owners(s);
	served = s->serving;
	s->serving = 0;
	if (s->died_blk)
		s->died_blk(served != 0);
	if (s->died_fn)
		s->died_fn(served, s->died_ctx);
}

static int
wait_child_exit(pid_t child, int timeout_ms)
{
	int waited = 0, status = 0;
	pid_t r;

	while (waited < timeout_ms) {
		r = waitpid(child, &status, WNOHANG);
		if (r == child || (r < 0 && errno == ECHILD))
			return 1;
		usleep(5000);
		waited += 5;
	}
	r = waitpid(child, &status, WNOHANG);
	return r == child || (r < 0 && errno == ECHILD);
}

static void
stop_internal(struct badge_data *s, int synchronous)
{
	struct badge_run *run = s->run;

	++s->generation;
	s->run = NULL;
	if (run) {
		run->owner = NULL;
		if (run->read_src)
			dispatch_source_cancel(run->read_src);
		if (run->proc_src)
			dispatch_source_cancel(run->proc_src);
		if (!run->reaped && run->child > 0) {
			kill(run->child, SIGTERM);
			if (synchronous) {
				if (!wait_child_exit(run->child, 1000)) {
					fprintf(stderr,
					        "Panel badges: mak4-dockd %d "
					        "ignored SIGTERM for 1s; "
					        "sending SIGKILL\n",
					        run->child);
					kill(run->child, SIGKILL);
					wait_child_exit(run->child, 1000);
				}
				run->reaped = 1;
			}
		}
		run_release(run);
	}
	s->pending_len = 0;
	s->serving = 0;
	if (synchronous)
		clear_owners(s);
}

static char **
build_envp(const char *parent_entry)
{
	size_t n = 0, i, out = 0;
	int replaced = 0;
	char **envp;

	if (environ) {
		while (environ[n])
			n++;
	}
	if (!(envp = malloc((n + 2) * sizeof(char *))))
		return NULL;
	for (i = 0; i < n; i++) {
		if (!strncmp(environ[i], "MAK4_DOCK_PARENT_PID=", 21)) {
			envp[out++] = (char *)parent_entry;
			replaced = 1;
		} else {
			envp[out++] = environ[i];
		}
	}
	if (!replaced)
		envp[out++] = (char *)parent_entry;
	envp[out] = NULL;
	return envp;
}

static int
start_internal(struct badge_data *s, id *error)
{
	char parent_env[64];
	char *argv[3];
	char **envp;
	int pfd[2] = { -1, -1 }, devnull = -1, err, fl;
	posix_spawn_file_actions_t actions;
	pid_t child = 0;
	struct badge_run *run;
	unsigned long gen;

	require_main_thread();
	if (s->run && !s->run->reaped)
		return 1;
	if (s->run)
		stop_internal(s, 1);
	if (!s->daemon || !s->service) {
		err = EINVAL;
		goto fail_err;
	}
	s->serving = 0;
	if (pipe(pfd) < 0) {
		err = errno;
		goto fail_err;
	}
	fcntl(pfd[0], F_SETFD, FD_CLOEXEC);
	fcntl(pfd[1], F_SETFD, FD_CLOEXEC);
	fl = fcntl(pfd[0], F_GETFL, 0);
	if (fl >= 0)
		fcntl(pfd[0], F_SETFL, fl | O_NONBLOCK);
	devnull = open("/dev/null", O_RDONLY);
	snprintf(parent_env, sizeof(parent_env), "MAK4_DOCK_PARENT_PID=%d",
	         (int)getpid());
	if (!(envp = build_envp(parent_env))) {
		err = ENOMEM;
		goto fail_fd;
	}
	posix_spawn_file_actions_init(&actions);
	if (devnull >= 0)
		posix_spawn_file_actions_adddup2(&actions, devnull,
		                                 STDIN_FILENO);
	posix_spawn_file_actions_adddup2(&actions, pfd[1], STDOUT_FILENO);
	posix_spawn_file_actions_addclose(&actions, pfd[0]);
	posix_spawn_file_actions_addclose(&actions, pfd[1]);
	if (devnull >= 0)
		posix_spawn_file_actions_addclose(&actions, devnull);
	argv[0] = s->daemon;
	argv[1] = s->service;
	argv[2] = NULL;
	err = posix_spawn(&child, s->daemon, &actions, NULL, argv, envp);
	posix_spawn_file_actions_destroy(&actions);
	free(envp);
	if (devnull >= 0) {
		close(devnull);
		devnull = -1;
	}
	close(pfd[1]);
	pfd[1] = -1;
	if (err)
		goto fail_fd;
	gen = ++s->generation;
	if (!(run = calloc(1, sizeof(*run)))) {
		kill(child, SIGKILL);
		wait_child_exit(child, 1000);
		err = ENOMEM;
		goto fail_fd;
	}
	run->owner = s;
	run->generation = gen;
	run->child = child;
	run->fd = pfd[0];
	run->refs = 1;
	run->read_src = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ,
	                                       (uintptr_t)pfd[0], 0,
	                                       dispatch_get_main_queue());
	run->proc_src = dispatch_source_create(
		DISPATCH_SOURCE_TYPE_PROC, (uintptr_t)child,
		DISPATCH_PROC_EXIT, dispatch_get_main_queue());
	if (!run->read_src || !run->proc_src) {
		if (run->read_src)
			dispatch_release(run->read_src);
		if (run->proc_src)
			dispatch_release(run->proc_src);
		free(run);
		kill(child, SIGKILL);
		wait_child_exit(child, 1000);
		err = ENOMEM;
		goto fail_fd;
	}
	s->run = run;
	run->refs += 2;
	dispatch_set_context(run->read_src, run);
	dispatch_source_set_event_handler_f(run->read_src, on_read_event);
	dispatch_source_set_cancel_handler_f(run->read_src, on_read_cancel);
	dispatch_set_context(run->proc_src, run);
	dispatch_source_set_event_handler_f(run->proc_src, on_proc_exit);
	dispatch_source_set_cancel_handler_f(run->proc_src, on_proc_cancel);
	dispatch_resume(run->read_src);
	dispatch_resume(run->proc_src);
	return 1;
fail_fd:
	if (pfd[0] >= 0)
		close(pfd[0]);
	if (pfd[1] >= 0)
		close(pfd[1]);
	if (devnull >= 0)
		close(devnull);
fail_err:
	if (error)
		*error = MSG3(id, CLS("NSError"),
		              "errorWithDomain:code:userInfo:", id,
		              NSPOSIXErrorDomain, long, (long)err, id, nil);
	return 0;
}

static id
badges_init_with(id self, SEL cmd, id path, id service)
{
	struct objc_super super = { self, objc_getClass("NSObject") };
	struct badge_data *s;

	(void)cmd;
	self = ((id (*)(struct objc_super *, SEL))objc_msgSendSuper)(
		&super, sel_registerName("init"));
	if (!self)
		return nil;
	s = state(self);
	s->daemon =
		dup_cstr(path ? MSG(const char *, path, "UTF8String") : NULL);
	s->service = dup_cstr(
		service ? MSG(const char *, service, "UTF8String") : NULL);
	return self;
}

static void
badges_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSObject") };
	struct badge_data *s = state(self);
	size_t i;

	stop_internal(s, 0);
	for (i = 0; i < s->owner_count; i++)
		CFRelease(s->owners[i].label);
	free(s->owners);
	free(s->pending);
	free(s->daemon);
	free(s->service);
	if (s->changed_blk)
		Block_release(s->changed_blk);
	if (s->ready_blk)
		Block_release(s->ready_blk);
	if (s->died_blk)
		Block_release(s->died_blk);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static BOOL
get_running(id self, SEL cmd)
{
	struct badge_data *s = state(self);

	(void)cmd;
	return s->run != NULL && !s->run->reaped;
}

static id
get_badges(id self, SEL cmd)
{
	(void)cmd;
	return badges_dict(state(self));
}

static void (^get_changed(id self, SEL cmd))(id)
{
	(void)cmd;
	return state(self)->changed_blk;
}

static void
set_changed(id self, SEL cmd, void (^blk)(id))
{
	struct badge_data *s = state(self);
	void (^copy)(id) = blk ? Block_copy(blk) : NULL;

	(void)cmd;
	if (s->changed_blk)
		Block_release(s->changed_blk);
	s->changed_blk = copy;
}

static void (^get_ready(id self, SEL cmd))(void)
{
	(void)cmd;
	return state(self)->ready_blk;
}

static void
set_ready(id self, SEL cmd, void (^blk)(void))
{
	struct badge_data *s = state(self);
	void (^copy)(void) = blk ? Block_copy(blk) : NULL;

	(void)cmd;
	if (s->ready_blk)
		Block_release(s->ready_blk);
	s->ready_blk = copy;
}

static void (^get_died(id self, SEL cmd))(BOOL)
{
	(void)cmd;
	return state(self)->died_blk;
}

static void
set_died(id self, SEL cmd, void (^blk)(BOOL))
{
	struct badge_data *s = state(self);
	void (^copy)(BOOL) = blk ? Block_copy(blk) : NULL;

	(void)cmd;
	if (s->died_blk)
		Block_release(s->died_blk);
	s->died_blk = copy;
}

static BOOL
objc_start(id self, SEL cmd, id *error)
{
	(void)cmd;
	return start_internal(state(self), error) != 0;
}

static void
objc_stop(id self, SEL cmd)
{
	(void)cmd;
	require_main_thread();
	stop_internal(state(self), 1);
}

static void
objc_receive(id self, SEL cmd, id line)
{
	const char *bytes;
	unsigned long len;

	(void)cmd;
	bytes = line ? MSG(const char *, line, "bytes") : NULL;
	len = line ? MSG(unsigned long, line, "length") : 0;
	receive_bytes(state(self), bytes, (size_t)len);
}

static void
objc_consume(id self, SEL cmd, id data)
{
	const char *bytes;
	unsigned long len;

	(void)cmd;
	bytes = data ? MSG(const char *, data, "bytes") : NULL;
	len = data ? MSG(unsigned long, data, "length") : 0;
	consume_bytes(state(self), bytes, (size_t)len);
}

static Class
init_badges_class(void *stub, uintptr_t arg)
{
	Class type;

	(void)stub;
	(void)arg;
	if (badges_class)
		return badges_class;
	if ((type = objc_lookUpClass("MAK4DockBadges"))) {
		badges_offset = ivar_getOffset(
			class_getInstanceVariable(type, "data"));
		badges_class = type;
		return type;
	}
	type = objc_allocateClassPair(objc_getClass("NSObject"),
	                              "MAK4DockBadges", 0);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct badge_data),
	                     "{Mak4DockBadges=}") ||
	    !mak4_class_method(type, "initWithDaemon:service:",
	                       (IMP)badges_init_with, "@@:@@") ||
	    !mak4_class_method(type, "dealloc", (IMP)badges_dealloc, NULL) ||
	    !mak4_class_method(type, "running", (IMP)get_running, "B@:") ||
	    !mak4_class_method(type, "badges", (IMP)get_badges, "@@:") ||
	    !mak4_class_method(type, "changed", (IMP)get_changed, "@?@:") ||
	    !mak4_class_method(type, "setChanged:", (IMP)set_changed,
	                       "v@:@?") ||
	    !mak4_class_method(type, "ready", (IMP)get_ready, "@?@:") ||
	    !mak4_class_method(type, "setReady:", (IMP)set_ready, "v@:@?") ||
	    !mak4_class_method(type, "died", (IMP)get_died, "@?@:") ||
	    !mak4_class_method(type, "setDied:", (IMP)set_died, "v@:@?") ||
	    !mak4_class_method(type, "start:", (IMP)objc_start, "B@:^@") ||
	    !mak4_class_method(type, "stop", (IMP)objc_stop, "v@:") ||
	    !mak4_class_method(type, "receive:", (IMP)objc_receive, "v@:@") ||
	    !mak4_class_method(type, "consume:", (IMP)objc_consume, "v@:@")) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	badges_offset =
		ivar_getOffset(class_getInstanceVariable(type, "data"));
	badges_class = type;
	return type;
}

id
mak4_dock_badges_create(const char *daemon, const char *service)
{
	Class cls = init_badges_class(NULL, 0);
	id obj;

	if (!cls)
		return nil;
	obj = MSG2(id, MSG(id, (id)cls, "alloc"),
	           "initWithDaemon:service:", id, daemon ? STR(daemon) : nil,
	           id, service ? STR(service) : nil);
	return obj ? MSG(id, obj, "autorelease") : nil;
}

void
mak4_dock_badges_set_changed(id obj, Mak4DockBadgesChangedFn fn, void *ctx)
{
	struct badge_data *s;

	if (!obj)
		return;
	s = state(obj);
	s->changed_fn = fn;
	s->changed_ctx = ctx;
}

void
mak4_dock_badges_set_ready(id obj, Mak4DockBadgesReadyFn fn, void *ctx)
{
	struct badge_data *s;

	if (!obj)
		return;
	s = state(obj);
	s->ready_fn = fn;
	s->ready_ctx = ctx;
}

void
mak4_dock_badges_set_died(id obj, Mak4DockBadgesDiedFn fn, void *ctx)
{
	struct badge_data *s;

	if (!obj)
		return;
	s = state(obj);
	s->died_fn = fn;
	s->died_ctx = ctx;
}

id
mak4_dock_badges_copy(id obj)
{
	return obj ? badges_dict(state(obj)) : nil;
}

int
mak4_dock_badges_running(id obj)
{
	struct badge_data *s;

	if (!obj)
		return 0;
	s = state(obj);
	return s->run != NULL && !s->run->reaped;
}

int
mak4_dock_badges_start(id obj, id *error)
{
	return obj ? start_internal(state(obj), error) : 0;
}

void
mak4_dock_badges_stop(id obj)
{
	if (!obj)
		return;
	require_main_thread();
	stop_internal(state(obj), 1);
}

void
mak4_dock_badges_receive(id obj, const char *line, size_t len)
{
	if (obj)
		receive_bytes(state(obj), line, len);
}

void
mak4_dock_badges_consume(id obj, const char *data, size_t len)
{
	if (obj)
		consume_bytes(state(obj), data, len);
}

const struct objc_class_stub mak4_dock_badges_stub __asm(
	"_OBJC_CLASS_$_MAK4DockBadges") = { 1, init_badges_class };
