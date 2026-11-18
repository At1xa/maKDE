/* Independent Dock compatibility daemon: badges, registration and verified getters.
 * Receives HIServices requests on its own org.mak4.dockd* service, authenticated by
 * the kernel audit trailer, and reports badge state as JSON lines on stdout. It never
 * claims or looks up native Dock services; the Dock may hand it com.apple.dock.server
 * (server-handoff.c), whose requests it answers or forwards back to the Dock.
 * Event driven only: Mach receive, process exit and signal dispatch sources. */
#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <bsm/libbsm.h>
#include <ctype.h>
#include <dispatch/dispatch.h>
#include <mach/mach.h>
#include <mach/mig_errors.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <libproc.h>

#include "handoff-protocol.h"
#include "label-protocol.h"
#include "native-geometry.h"
#include "native-spaces.h"
#include "preference-protocol.h"
#include "registration-protocol.h"
#include "spring-preferences.h"

/* bootstrap_register is deprecated but is the unprivileged way to publish our own name. */
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

enum {
	INLINE_LIMIT = 4096,
	DRAIN_BATCH = 64
};

static const char service_prefix[] = "org.mak4.dockd";

typedef struct {
	pid_t pid;
	int version;
} Owner;

typedef struct {
	Owner owner;
	CFStringRef label;
	dispatch_source_t watcher;
	audit_token_t audit;
} BadgeEntry;

typedef struct {
	Owner owner;
	mach_port_t port;
	dispatch_source_t death;
	uint64_t generation;
} ClientEntry;

static BadgeEntry *badges = NULL;
static size_t badge_count = 0, badge_cap = 0;

static ClientEntry *clients = NULL;
static size_t client_count = 0, client_cap = 0;

static uint64_t client_generation = 0;
static struct mak4_spring_preferences spring_preferences;
static char service_name[sizeof(name_t)];
static mach_port_t server_port = MACH_PORT_NULL;
static bool registered = false, stopping = false;
static dispatch_source_t receiver = NULL, terminate_src = NULL, interrupt_src = NULL;
static dispatch_source_t parent_watch = NULL;
/* com.apple.dock.server, handed over by the Dock (server-handoff.c), and the
 * Dock's private source for every request answered there. */
static mach_port_t dock_port = MACH_PORT_NULL, dock_forward = MACH_PORT_NULL;
static dispatch_source_t dock_receiver = NULL;
static mach_port_t reply_port = MACH_PORT_NULL;
static int exit_status = 0;

static void stop_daemon(int status);
static void finish_stop(void);

static bool owner_equal(Owner a, Owner b)
{
	return a.pid == b.pid && a.version == b.version;
}

static BadgeEntry *find_badge(Owner owner)
{
	size_t i;
	for (i = 0; i < badge_count; ++i)
		if (owner_equal(badges[i].owner, owner))
			return &badges[i];
	return NULL;
}

static ClientEntry *find_client(Owner owner)
{
	size_t i;
	for (i = 0; i < client_count; ++i)
		if (owner_equal(clients[i].owner, owner))
			return &clients[i];
	return NULL;
}

static bool read_dock_geometry(struct mak4_dock_client_geometry *out)
{
	struct mak4_dock_geometry geometry;
	if (!mak4_dock_geometry_read(&geometry))
		return false;
	memset(out, 0, sizeof *out);
	out->ndr = NDR_record;
	out->x = geometry.frame.origin.x;
	out->y = geometry.frame.origin.y;
	out->width = geometry.frame.size.width;
	out->height = geometry.frame.size.height;
	out->reason = geometry.reason;
	out->orientation = geometry.orientation;
	return true;
}

static bool write_json_string(FILE *fp, CFStringRef text)
{
	CFIndex i, len = CFStringGetLength(text);
	if (fputc('"', fp) == EOF)
		return false;
	for (i = 0; i < len; ++i) {
		UniChar c = CFStringGetCharacterAtIndex(text, i);
		if (c == '"' || c == '\\') {
			if (fputc('\\', fp) == EOF || fputc((char)c, fp) == EOF)
				return false;
		} else if (c < 0x20 || c > 0x7e) {
			if (fprintf(fp, "\\u%04x", (unsigned)c) < 0)
				return false;
		} else {
			if (fputc((char)c, fp) == EOF)
				return false;
		}
	}
	return fputc('"', fp) != EOF;
}

static void emit(Owner owner, CFStringRef label, const char *event)
{
	bool ok = fprintf(stdout, "{\"pid\":%d,\"pidVersion\":%d,\"label\":",
	                  (int)owner.pid, owner.version) >= 0;
	if (ok) {
		if (label)
			ok = write_json_string(stdout, label);
		else
			ok = fputs("null", stdout) != EOF;
	}
	if (ok)
		ok = fprintf(stdout, ",\"event\":\"%s\"}\n", event) >= 0;
	/* A closed consumer is a shutdown request, not a reason to keep stale state. */
	if (!ok || fflush(stdout))
		stop_daemon(1);
}

static void drop_badge(Owner owner, const char *event)
{
	BadgeEntry *found = find_badge(owner);
	if (!found)
		return;
	dispatch_source_cancel(found->watcher);
	dispatch_release(found->watcher);
	if (found->label)
		CFRelease(found->label);
	*found = badges[--badge_count];
	emit(owner, NULL, event);
}

/* True while the process at owner.pid is still the audited incarnation. */
static bool process_alive(const audit_token_t *audit)
{
	CFDataRef token = CFDataCreate(NULL, (const UInt8 *)audit, sizeof *audit);
	const void *key = kSecGuestAttributeAudit;
	const void *value = token;
	CFDictionaryRef attributes = CFDictionaryCreate(NULL, &key, &value, 1,
	                                                &kCFTypeDictionaryKeyCallBacks,
	                                                &kCFTypeDictionaryValueCallBacks);
	SecCodeRef guest = NULL;
	OSStatus result = SecCodeCopyGuestWithAttributes(NULL, attributes, kSecCSDefaultFlags, &guest);
	if (guest)
		CFRelease(guest);
	CFRelease(attributes);
	CFRelease(token);
	return result == errSecSuccess;
}

static bool watch_badge(Owner owner, BadgeEntry *badge)
{
	badge->watcher = dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC, (uintptr_t)owner.pid,
	                                        DISPATCH_PROC_EXIT, dispatch_get_main_queue());
	if (!badge->watcher)
		return false;
	/* Handlers capture the full owner, so an exit for one incarnation can never
	 * remove state stored for a later process that reused the pid. */
	dispatch_source_set_event_handler(badge->watcher, ^{
		drop_badge(owner, "exit");
	});
	/* Runs once the kernel watch is installed. If the audited process is already
	 * gone (or the pid was reused before installation), the watch may belong to
	 * someone else, so the badge is removed instead of trusted. */
	dispatch_source_set_registration_handler(badge->watcher, ^{
		BadgeEntry *found = find_badge(owner);
		if (found && !process_alive(&found->audit))
			drop_badge(owner, "exit");
	});
	dispatch_resume(badge->watcher);
	return true;
}

static void store_badge(Owner owner, CFStringRef text, const audit_token_t *audit)
{
	BadgeEntry *found;
	if (!text) {
		if (find_badge(owner))
			drop_badge(owner, "clear");
		else
			emit(owner, NULL, "clear");
		return;
	}
	found = find_badge(owner);
	if (!found) {
		if (!process_alive(audit)) {
			fprintf(stderr, "mak4-dockd: label from exited pid %d ignored\n", owner.pid);
			return;
		}
		if (badge_count == badge_cap) {
			size_t next = badge_cap ? badge_cap * 2 : 16;
			BadgeEntry *grown = realloc(badges, next * sizeof *badges);
			if (!grown) {
				fprintf(stderr, "mak4-dockd: out of memory for pid %d\n", owner.pid);
				return;
			}
			badges = grown;
			badge_cap = next;
		}
		found = &badges[badge_count++];
		memset(found, 0, sizeof *found);
		found->owner = owner;
		found->audit = *audit;
		/* Without an exit watch the badge could outlive its owner, so it is not kept. */
		if (!watch_badge(owner, found)) {
			--badge_count;
			fprintf(stderr, "mak4-dockd: cannot watch pid %d\n", owner.pid);
			return;
		}
	}
	if (found->label)
		CFRelease(found->label);
	found->label = CFStringCreateCopy(NULL, text);
	emit(owner, found->label, "set");
}

/* Consume the reply right exactly once, for both typed replies and MIG errors. */
static void send_reply(mach_msg_header_t *request, mach_msg_header_t *reply, mach_msg_size_t size)
{
	mach_msg_bits_t disposition = MACH_MSGH_BITS_REMOTE(request->msgh_bits);
	mach_msg_return_t sent;
	if (!MACH_PORT_VALID(request->msgh_remote_port) ||
	    (disposition != MACH_MSG_TYPE_PORT_SEND_ONCE && disposition != MACH_MSG_TYPE_PORT_SEND))
		return;
	reply->msgh_bits = MACH_MSGH_BITS(disposition == MACH_MSG_TYPE_PORT_SEND_ONCE
	                                      ? MACH_MSG_TYPE_MOVE_SEND_ONCE
	                                      : MACH_MSG_TYPE_MOVE_SEND,
	                                  0);
	reply->msgh_size = size;
	reply->msgh_remote_port = request->msgh_remote_port;
	reply->msgh_id = (mach_msg_id_t)((uint32_t)request->msgh_id + 100u);
	request->msgh_remote_port = MACH_PORT_NULL;
	request->msgh_bits &= ~MACH_MSGH_BITS_REMOTE_MASK;
	/* A zero send timeout never waits; a full or dead client loses its reply. */
	sent = mach_msg(reply, MACH_SEND_MSG | MACH_SEND_TIMEOUT, size, 0, MACH_PORT_NULL, 0, MACH_PORT_NULL);
	if (sent != MACH_MSG_SUCCESS)
		mach_msg_destroy(reply);
}

static void fail_request(mach_msg_header_t *request, kern_return_t code)
{
	mig_reply_error_t reply;
	memset(&reply, 0, sizeof reply);
	reply.NDR = NDR_record;
	reply.RetCode = code;
	send_reply(request, &reply.Head, sizeof reply);
}

static void forget_client(Owner owner)
{
	ClientEntry *found = find_client(owner);
	if (!found)
		return;
	/* The cancellation handler releases the send right after the source has
	 * stopped using it. No scan or process-liveness timer is needed. */
	dispatch_source_cancel(found->death);
	dispatch_release(found->death);
	*found = clients[--client_count];
}

static void register_client(struct mak4_dock_client_registration *request, Owner owner, const audit_token_t *audit)
{
	ProcessSerialNumber serial;
	pid_t pid = 0;
	struct mak4_dock_client_geometry geometry;
	mach_port_t callback;
	dispatch_source_t death;
	uint64_t generation;

	if (!mak4_dock_client_registration_valid(request)) {
		fail_request(&request->header, MIG_BAD_ARGUMENTS);
		return;
	}
	memcpy(&serial, &request->processSerial, sizeof serial);
	if (GetProcessPID(&serial, &pid) != noErr || pid != owner.pid || !process_alive(audit)) {
		fail_request(&request->header, KERN_NO_ACCESS);
		return;
	}
	if (!read_dock_geometry(&geometry)) {
		fail_request(&request->header, KERN_NOT_SUPPORTED);
		return;
	}
	callback = request->callback.name;
	death = dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_SEND, callback,
	                               DISPATCH_MACH_SEND_DEAD, dispatch_get_main_queue());
	if (!death) {
		fail_request(&request->header, KERN_RESOURCE_SHORTAGE);
		return;
	}
	generation = ++client_generation;
	dispatch_source_set_event_handler(death, ^{
		ClientEntry *found = find_client(owner);
		if (found && found->generation == generation)
			forget_client(owner);
	});
	dispatch_source_set_cancel_handler(death, ^{
		mach_port_deallocate(mach_task_self(), callback);
	});
	forget_client(owner);
	if (client_count == client_cap) {
		size_t next = client_cap ? client_cap * 2 : 16;
		ClientEntry *grown = realloc(clients, next * sizeof *clients);
		if (!grown) {
			dispatch_source_cancel(death);
			dispatch_release(death);
			fail_request(&request->header, KERN_RESOURCE_SHORTAGE);
			return;
		}
		clients = grown;
		client_cap = next;
	}
	clients[client_count].owner = owner;
	clients[client_count].port = callback;
	clients[client_count].death = death;
	clients[client_count].generation = generation;
	++client_count;
	request->callback.name = MACH_PORT_NULL; /* our source now owns the received right */
	dispatch_resume(death);
	/* Native Dock queues the initial callback off its main loop with a 2000 ms
	 * send deadline (0x100018e18). A full client's queue cannot block our server. */
	if (mach_port_mod_refs(mach_task_self(), callback, MACH_PORT_RIGHT_SEND, 1) != KERN_SUCCESS) {
		forget_client(owner);
		fail_request(&request->header, KERN_INVALID_RIGHT);
		return;
	}
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{
		struct mak4_dock_client_geometry message = geometry;
		mach_msg_return_t sent;
		message.header.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0);
		message.header.msgh_remote_port = callback;
		message.header.msgh_size = sizeof message;
		message.header.msgh_id = MAK4_DOCK_CLIENT_GEOMETRY_MSG;
		sent = mach_msg(&message.header, MACH_SEND_MSG | MACH_SEND_TIMEOUT,
		                sizeof message, 0, MACH_PORT_NULL, 2000, MACH_PORT_NULL);
		mach_port_deallocate(mach_task_self(), callback);
		if (sent != MACH_MSG_SUCCESS) {
			dispatch_async(dispatch_get_main_queue(), ^{
				ClientEntry *found = find_client(owner);
				if (found && found->generation == generation)
					forget_client(owner);
			});
		}
	});
	fail_request(&request->header, KERN_SUCCESS); /* optional synchronous MIG acknowledgment */
}

static int32_t read_dock_int_pref(CFStringRef key, int32_t fallback)
{
	CFPropertyListRef v = CFPreferencesCopyAppValue(key, CFSTR("com.apple.dock"));
	int32_t out = fallback;
	if (v) {
		if (CFGetTypeID(v) == CFNumberGetTypeID()) {
			int32_t raw = 0;
			if (CFNumberGetValue((CFNumberRef)v, kCFNumberSInt32Type, &raw) && raw > 0)
				out = raw;
		}
		CFRelease(v);
	}
	return out;
}

static bool forward_to_dock(mach_msg_header_t *header);
static mach_port_t relay_port(void);
static void accept_handoff(mach_msg_header_t *header, const audit_token_t *audit);
static void drop_dock(void);

/* True when the message went on to the Dock: its rights are no longer ours. */
static bool handle_message(mach_msg_header_t *header, size_t capacity, bool dock)
{
	size_t offset = round_msg(header->msgh_size);
	const mach_msg_audit_trailer_t *trailer = (const mach_msg_audit_trailer_t *)((const char *)header + offset);
	Owner owner;
	CFStringRef text = NULL;
	const char *failure;

	if (header->msgh_size < sizeof *header || offset + sizeof *trailer > capacity ||
	    trailer->msgh_trailer_type != MACH_MSG_TRAILER_FORMAT_0 ||
	    trailer->msgh_trailer_size < sizeof *trailer) {
		fprintf(stderr, "mak4-dockd: message 0x%x without audit trailer rejected\n", header->msgh_id);
		fail_request(header, KERN_NO_ACCESS);
		return false;
	}
	owner.pid = audit_token_to_pid(trailer->msgh_audit);
	owner.version = audit_token_to_pidversion(trailer->msgh_audit);
	/* System senders such as WindowServer use the Dock server too; only the
	 * two requests answered here need an audited client of ours. */
	if (dock) {
		if ((header->msgh_id != MAK4_DOCK_REGISTER_CLIENT_MSG &&
		     header->msgh_id != MAK4_PROCESS_LABEL_MESSAGE) ||
		    audit_token_to_euid(trailer->msgh_audit) != geteuid() || owner.pid <= 0)
			return forward_to_dock(header);
	}
	if (audit_token_to_euid(trailer->msgh_audit) != geteuid() || owner.pid <= 0) {
		fprintf(stderr, "mak4-dockd: message 0x%x from foreign sender pid %d rejected\n",
		        header->msgh_id, owner.pid);
		fail_request(header, KERN_NO_ACCESS);
		return false;
	}
	if (header->msgh_id == MAK4_DOCK_HANDOFF_MSG && !dock) {
		accept_handoff(header, &trailer->msgh_audit);
		return false;
	}
	if (header->msgh_id == MAK4_DOCK_REGISTER_CLIENT_MSG) {
		if (header->msgh_size != sizeof(struct mak4_dock_client_registration)) {
			fail_request(header, MIG_BAD_ARGUMENTS);
			return false;
		}
		register_client((struct mak4_dock_client_registration *)header, owner, &trailer->msgh_audit);
		return false;
	}
	if (header->msgh_id == MAK4_DOCK_EXPOSE_CORNERS_MSG) {
		struct mak4_dock_expose_corners_reply reply;
		static const CFStringRef keys[4] = {
			CFSTR("wvous-tl-corner"), CFSTR("wvous-bl-corner"),
			CFSTR("wvous-tr-corner"), CFSTR("wvous-br-corner")
		};
		int i;
		if (header->msgh_size != sizeof(mach_msg_header_t) || (header->msgh_bits & MACH_MSGH_BITS_COMPLEX)) {
			fail_request(header, MIG_BAD_ARGUMENTS);
			return false;
		}
		memset(&reply, 0, sizeof reply);
		reply.ndr = NDR_record;
		CFPreferencesAppSynchronize(CFSTR("com.apple.dock"));
		for (i = 0; i < 4; ++i)
			reply.corners[i] = read_dock_int_pref(keys[i], 1);
		send_reply(header, &reply.header, sizeof reply);
		return false;
	}
	if (header->msgh_id == MAK4_DOCK_EXPOSE_CORNERS_MOD_MSG) {
		struct mak4_dock_expose_corners_mod_reply reply;
		static const CFStringRef corner_keys[4] = {
			CFSTR("wvous-tl-corner"), CFSTR("wvous-bl-corner"),
			CFSTR("wvous-tr-corner"), CFSTR("wvous-br-corner")
		};
		static const CFStringRef mod_keys[4] = {
			CFSTR("wvous-tl-modifier"), CFSTR("wvous-bl-modifier"),
			CFSTR("wvous-tr-modifier"), CFSTR("wvous-br-modifier")
		};
		int i;
		if (header->msgh_size != sizeof(mach_msg_header_t) || (header->msgh_bits & MACH_MSGH_BITS_COMPLEX)) {
			fail_request(header, MIG_BAD_ARGUMENTS);
			return false;
		}
		memset(&reply, 0, sizeof reply);
		reply.ndr = NDR_record;
		CFPreferencesAppSynchronize(CFSTR("com.apple.dock"));
		for (i = 0; i < 4; ++i) {
			reply.corners[i] = read_dock_int_pref(corner_keys[i], 1);
			reply.modifiers[i] = read_dock_int_pref(mod_keys[i], 0);
		}
		send_reply(header, &reply.header, sizeof reply);
		return false;
	}
	if (header->msgh_id == MAK4_DOCK_WORKSPACE_COUNT_MSG) {
		struct mak4_dock_workspace_count_reply reply;
		if (header->msgh_size != sizeof(mach_msg_header_t) || (header->msgh_bits & MACH_MSGH_BITS_COMPLEX)) {
			fail_request(header, MIG_BAD_ARGUMENTS);
			return false;
		}
		memset(&reply, 0, sizeof reply);
		reply.ndr = NDR_record;
		if (!mak4_dock_workspace_read(&reply.count)) {
			fail_request(header, KERN_NOT_SUPPORTED);
			return false;
		}
		reply.enabled = 1;
		send_reply(header, &reply.header, sizeof reply);
		return false;
	}
	if (header->msgh_id == MAK4_DOCK_ORIENTATION_PREF_MSG) {
		struct mak4_dock_client_geometry geometry;
		struct mak4_dock_orientation_pref_reply reply;
		if (header->msgh_size != sizeof(mach_msg_header_t) || (header->msgh_bits & MACH_MSGH_BITS_COMPLEX)) {
			fail_request(header, MIG_BAD_ARGUMENTS);
			return false;
		}
		if (!read_dock_geometry(&geometry)) {
			fail_request(header, KERN_NOT_SUPPORTED);
			return false;
		}
		memset(&reply, 0, sizeof reply);
		reply.ndr = NDR_record;
		reply.orientation = geometry.orientation;
		reply.pinning = 2; /* Native Dock 0x1000658e4 always returns center pinning. */
		send_reply(header, &reply.header, sizeof reply);
		return false;
	}
	if (header->msgh_id == MAK4_DOCK_FLOAT_PREF_MSG) {
		const struct mak4_dock_bool_pref_req *request = (const struct mak4_dock_bool_pref_req *)header;
		struct mak4_dock_float_pref_reply reply;
		if (header->msgh_size != sizeof *request || (header->msgh_bits & MACH_MSGH_BITS_COMPLEX)) {
			fail_request(header, MIG_BAD_ARGUMENTS);
			return false;
		}
		if (memcmp(&request->ndr, &NDR_record, sizeof NDR_record)) {
			fail_request(header, MIG_BAD_ARGUMENTS);
			return false;
		}
		memset(&reply, 0, sizeof reply);
		reply.ndr = NDR_record;
		if (request->key == 2) {
			if (!spring_preferences.available) {
				fail_request(header, KERN_NOT_SUPPORTED);
				return false;
			}
			reply.value = spring_preferences.delay;
		} else if (request->key <= 2) {
			fail_request(header, KERN_NOT_SUPPORTED);
			return false;
		}
		/* Native 0x100065548: out-of-range float keys return zero and noErr. */
		send_reply(header, &reply.header, sizeof reply);
		return false;
	}
	if (header->msgh_id == MAK4_DOCK_SET_FLOAT_PREF_MSG) {
		const struct mak4_dock_set_float_pref_req *request = (const struct mak4_dock_set_float_pref_req *)header;
		struct mak4_dock_set_bool_pref_reply reply;
		if (header->msgh_size != sizeof *request || (header->msgh_bits & MACH_MSGH_BITS_COMPLEX)) {
			fail_request(header, MIG_BAD_ARGUMENTS);
			return false;
		}
		if (memcmp(&request->ndr, &NDR_record, sizeof NDR_record)) {
			fail_request(header, MIG_BAD_ARGUMENTS);
			return false;
		}
		/* 0x100378d38 key 2 -> 0x1000662bc (ret): ignores value and persist. */
		if (request->key < 2) {
			fail_request(header, KERN_NOT_SUPPORTED);
			return false;
		}
		memset(&reply, 0, sizeof reply);
		reply.ndr = NDR_record;
		send_reply(header, &reply.header, sizeof reply);
		return false;
	}
	if (header->msgh_id == MAK4_DOCK_SET_BOOL_PREF_MSG) {
		const struct mak4_dock_set_bool_pref_req *request = (const struct mak4_dock_set_bool_pref_req *)header;
		struct mak4_dock_set_bool_pref_reply reply;
		if (header->msgh_size != sizeof *request || (header->msgh_bits & MACH_MSGH_BITS_COMPLEX)) {
			fail_request(header, MIG_BAD_ARGUMENTS);
			return false;
		}
		if (memcmp(&request->ndr, &NDR_record, sizeof NDR_record)) {
			fail_request(header, MIG_BAD_ARGUMENTS);
			return false;
		}
		memset(&reply, 0, sizeof reply);
		reply.ndr = NDR_record;
		if (!mak4_dock_set_bool_preference(request->key, &reply.status)) {
			fail_request(header, KERN_NOT_SUPPORTED);
			return false;
		}
		send_reply(header, &reply.header, sizeof reply);
		return false;
	}
	if (header->msgh_id == MAK4_DOCK_ENUM_PREF_MSG) {
		const struct mak4_dock_bool_pref_req *request = (const struct mak4_dock_bool_pref_req *)header;
		struct mak4_dock_bool_pref_reply reply;
		CFPropertyListRef effect;
		if (header->msgh_size != sizeof *request || (header->msgh_bits & MACH_MSGH_BITS_COMPLEX)) {
			fail_request(header, MIG_BAD_ARGUMENTS);
			return false;
		}
		if (memcmp(&request->ndr, &NDR_record, sizeof NDR_record)) {
			fail_request(header, MIG_BAD_ARGUMENTS);
			return false;
		}
		memset(&reply, 0, sizeof reply);
		reply.ndr = NDR_record;
		/* Native Dock 0x100065830: mineffect enum (1=genie, 2=scale, 3=suck). */
		reply.value = 1;
		CFPreferencesAppSynchronize(CFSTR("com.apple.dock"));
		effect = CFPreferencesCopyAppValue(CFSTR("mineffect"), CFSTR("com.apple.dock"));
		if (effect) {
			if (CFGetTypeID(effect) == CFStringGetTypeID()) {
				if (CFStringCompare((CFStringRef)effect, CFSTR("scale"), 0) == kCFCompareEqualTo)
					reply.value = 2;
				else if (CFStringCompare((CFStringRef)effect, CFSTR("suck"), 0) == kCFCompareEqualTo)
					reply.value = 3;
			}
			CFRelease(effect);
		}
		send_reply(header, &reply.header, sizeof reply);
		return false;
	}
	if (header->msgh_id == MAK4_DOCK_BOOL_PREF_MSG) {
		const struct mak4_dock_bool_pref_req *request = (const struct mak4_dock_bool_pref_req *)header;
		struct mak4_dock_bool_pref_reply reply;
		if (header->msgh_size != sizeof *request || (header->msgh_bits & MACH_MSGH_BITS_COMPLEX)) {
			fail_request(header, MIG_BAD_ARGUMENTS);
			return false;
		}
		if (memcmp(&request->ndr, &NDR_record, sizeof NDR_record)) {
			fail_request(header, MIG_BAD_ARGUMENTS);
			return false;
		}
		memset(&reply, 0, sizeof reply);
		reply.ndr = NDR_record;
		if (request->key == 6) {
			if (!spring_preferences.available) {
				fail_request(header, KERN_NOT_SUPPORTED);
				return false;
			}
			reply.value = spring_preferences.enabled;
		} else if (!mak4_dock_bool_preference(request->key, &reply.value, &reply.status)) {
			fail_request(header, KERN_NOT_SUPPORTED);
			return false;
		}
		send_reply(header, &reply.header, sizeof reply);
		return false;
	}
	if (header->msgh_id != MAK4_PROCESS_LABEL_MESSAGE) {
		fprintf(stderr, "mak4-dockd: unimplemented message 0x%x from pid %d\n", header->msgh_id, owner.pid);
		fail_request(header, MIG_BAD_ID);
		return false;
	}
	/* Native label sends are one-way; a reply right means a different contract. */
	if (header->msgh_size != sizeof(struct mak4_label_request) || MACH_PORT_VALID(header->msgh_remote_port)) {
		fprintf(stderr, "mak4-dockd: malformed label message from pid %d\n", owner.pid);
		fail_request(header, MIG_BAD_ARGUMENTS);
		return false;
	}
	/* The request's process serial is client supplied; ownership is the audited sender. */
	failure = mak4_dock_label_decode((const struct mak4_label_request *)header, &text);
	if (failure) {
		fprintf(stderr, "mak4-dockd: label from pid %d rejected: %s\n", owner.pid, failure);
		return false;
	}
	store_badge(owner, text, &trailer->msgh_audit);
	if (text)
		CFRelease(text);
	return false;
}

static void drain_queue(mach_port_t port)
{
	static union {
		uint64_t align;
		unsigned char bytes[INLINE_LIMIT + MAX_TRAILER_SIZE];
	} buf;
	mach_msg_header_t *header = (mach_msg_header_t *)buf.bytes;
	mach_msg_option_t options = MACH_RCV_MSG | MACH_RCV_TIMEOUT |
	                            MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0) |
	                            MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT);
	unsigned count;
	for (count = 0; count < DRAIN_BATCH && !stopping; ++count) {
		mach_msg_return_t received;
		memset(buf.bytes, 0, sizeof buf.bytes);
		/* Zero timeout is a non-blocking poll of a queue the kernel reported ready. */
		received = mach_msg(header, options, 0, sizeof buf.bytes, port, 0, MACH_PORT_NULL);
		if (received == MACH_RCV_TIMED_OUT)
			return;
		if (received == MACH_RCV_TOO_LARGE) {
			fputs("mak4-dockd: oversized message discarded\n", stderr);
			continue;
		}
		if (received != MACH_MSG_SUCCESS) {
			fprintf(stderr, "mak4-dockd: receive failed: 0x%x\n", received);
			return;
		}
		/* Releases transferred rights and OOL memory, including the label payload. */
		if (!handle_message(header, sizeof buf.bytes, port == dock_port))
			mach_msg_destroy(header);
	}
}

/*
 * A client's reply right cannot move to another task (reply port semantics
 * raise EXC_GUARD ILLEGAL_MOVE), so a request with a reply goes to the Dock
 * on our reply port and the Dock's reply is sent on to the client.
 */
static void relay_reply(mach_port_t client, mach_msg_bits_t disposition, mach_msg_id_t id)
{
	static union {
		uint64_t align;
		unsigned char bytes[INLINE_LIMIT + MAX_TRAILER_SIZE];
	} buf;
	mach_msg_header_t *reply = (mach_msg_header_t *)buf.bytes;
	mach_msg_return_t got;
	mig_reply_error_t error;

	relay_port();
	got = MACH_RCV_INVALID_NAME;
	if (MACH_PORT_VALID(reply_port))
		got = mach_msg(reply, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof buf.bytes,
		               reply_port, 500, MACH_PORT_NULL);
	if (got == MACH_MSG_SUCCESS) {
		reply->msgh_remote_port = client;
		reply->msgh_local_port = MACH_PORT_NULL;
		reply->msgh_voucher_port = MACH_PORT_NULL;
		reply->msgh_bits = MACH_MSGH_BITS(disposition, 0) | (reply->msgh_bits & MACH_MSGH_BITS_COMPLEX);
		if (mach_msg(reply, MACH_SEND_MSG | MACH_SEND_TIMEOUT, reply->msgh_size, 0,
		             MACH_PORT_NULL, 100, MACH_PORT_NULL) != MACH_MSG_SUCCESS)
			mach_msg_destroy(reply);
		return;
	}
	fprintf(stderr, "mak4-dockd: no Dock reply to 0x%x: 0x%x\n", id, got);
	memset(&error, 0, sizeof error);
	error.Head.msgh_bits = MACH_MSGH_BITS(disposition, 0);
	error.Head.msgh_size = sizeof error;
	error.Head.msgh_remote_port = client;
	error.Head.msgh_id = id + 100;
	error.NDR = NDR_record;
	error.RetCode = MIG_SERVER_DIED;
	if (mach_msg(&error.Head, MACH_SEND_MSG | MACH_SEND_TIMEOUT, sizeof error, 0,
	             MACH_PORT_NULL, 100, MACH_PORT_NULL) != MACH_MSG_SUCCESS)
		mach_port_deallocate(mach_task_self(), client);
	/* A late reply must never answer the next request. */
	if (MACH_PORT_VALID(reply_port)) {
		mach_port_mod_refs(mach_task_self(), reply_port,
		    MACH_PORT_RIGHT_RECEIVE, -1);
		reply_port = MACH_PORT_NULL;
	}
}

static mach_port_t relay_port(void)
{
	if (reply_port == MACH_PORT_NULL &&
	    mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
	    &reply_port) != KERN_SUCCESS)
		reply_port = MACH_PORT_NULL;
	return reply_port;
}

static bool forward_to_dock(mach_msg_header_t *header)
{
	mach_port_t voucher = MACH_PORT_NULL, client = MACH_PORT_NULL, relay = MACH_PORT_NULL;
	mach_msg_bits_t disposition = 0;
	mach_msg_id_t id = header->msgh_id;
	mach_msg_return_t sent;

	if (MACH_PORT_VALID(header->msgh_remote_port)) {
		client = header->msgh_remote_port;
		disposition = MACH_MSGH_BITS_REMOTE(header->msgh_bits);
		header->msgh_remote_port = MACH_PORT_NULL;
		header->msgh_bits &= ~MACH_MSGH_BITS_REMOTE_MASK;
	}
	if (!mak4_dock_forward_rewrite(header, dock_forward, &voucher)) {
		fprintf(stderr, "mak4-dockd: malformed Dock request 0x%x dropped\n", header->msgh_id);
		header->msgh_remote_port = client;
		header->msgh_bits |= disposition;
		return false;
	}
	if (MACH_PORT_VALID(voucher))
		mach_port_deallocate(mach_task_self(), voucher);
	if (client) {
		relay = relay_port();
		header->msgh_local_port = relay;
		header->msgh_bits |= MACH_MSGH_BITS(0, MACH_MSG_TYPE_MAKE_SEND_ONCE);
	}
	/* msgh_size excludes the received trailer; a full Dock queue loses the request. */
	sent = mach_msg(header, MACH_SEND_MSG | MACH_SEND_TIMEOUT, header->msgh_size, 0,
	                MACH_PORT_NULL, 100, MACH_PORT_NULL);
	if (sent == MACH_MSG_SUCCESS) {
		if (client)
			relay_reply(client, disposition, id);
		return true;
	}
	if (client)
		mach_port_deallocate(mach_task_self(), client);
	/* The Dock died: its notify port is gone too, so the right just ends here. */
	if (sent == MACH_SEND_INVALID_DEST) {
		fputs("mak4-dockd: the Dock is gone; releasing com.apple.dock.server\n", stderr);
		drop_dock();
	}
	/* Pseudo-receive errors leave the rights in the message for the caller to destroy. */
	fprintf(stderr, "mak4-dockd: forward 0x%x to the Dock: 0x%x\n", header->msgh_id, sent);
	return false;
}

static void accept_handoff(mach_msg_header_t *header, const audit_token_t *audit)
{
	static const char dock_path[] = "/System/Library/CoreServices/Dock.app/Contents/MacOS/Dock";
	struct mak4_dock_handoff *m = (struct mak4_dock_handoff *)header;
	char path[PROC_PIDPATHINFO_MAXSIZE];
	mach_port_limits_t limits = { 1024 };
	audit_token_t token = *audit;
	mach_port_t port, fwd, back;

	if (header->msgh_size != sizeof *m || !(header->msgh_bits & MACH_MSGH_BITS_COMPLEX) ||
	    m->body.msgh_descriptor_count != 3 ||
	    m->back.type != MACH_MSG_PORT_DESCRIPTOR ||
	    m->back.disposition != MACH_MSG_TYPE_PORT_SEND ||
	    m->server.type != MACH_MSG_PORT_DESCRIPTOR ||
	    m->server.disposition != MACH_MSG_TYPE_PORT_RECEIVE ||
	    m->forward.type != MACH_MSG_PORT_DESCRIPTOR ||
	    m->forward.disposition != MACH_MSG_TYPE_PORT_SEND) {
		fputs("mak4-dockd: malformed Dock handoff rejected\n", stderr);
		return;
	}
	if (proc_pidpath_audittoken(&token, path, sizeof path) <= 0 || strcmp(path, dock_path)) {
		fprintf(stderr, "mak4-dockd: Dock handoff from pid %d rejected\n", audit_token_to_pid(*audit));
		return;
	}
	/* Only the current Dock may offer its server endpoint. */
	if (dock_port != MACH_PORT_NULL) {
		fputs("mak4-dockd: Dock server already held\n", stderr);
		return;
	}
	dock_receiver = dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_RECV, m->server.name, 0,
	                                       dispatch_get_main_queue());
	if (!dock_receiver)
		return;
	dock_port = m->server.name;
	dock_forward = m->forward.name;
	back = m->back.name;
	m->server.name = MACH_PORT_NULL;
	m->forward.name = MACH_PORT_NULL;
	m->back.name = MACH_PORT_NULL;
	mach_port_set_attributes(mach_task_self(), dock_port, MACH_PORT_LIMITS_INFO,
	                         (mach_port_info_t)&limits, MACH_PORT_LIMITS_INFO_COUNT);
	dispatch_source_set_event_handler(dock_receiver, ^{
		drain_queue(dock_port);
	});
	/* Stopping sends the right back with its queued requests; a crash
	 * destroys it and the panel restarts the Dock. */
	port = dock_port;
	fwd = dock_forward;
	dispatch_source_set_cancel_handler(dock_receiver, ^{
		struct mak4_dock_return r;
		kern_return_t sent;

		memset(&r, 0, sizeof r);
		r.header.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_MOVE_SEND, 0) | MACH_MSGH_BITS_COMPLEX;
		r.header.msgh_size = sizeof r;
		r.header.msgh_remote_port = back;
		r.header.msgh_id = MAK4_DOCK_RETURN_MSG;
		r.body.msgh_descriptor_count = 1;
		r.server.name = port;
		r.server.disposition = MACH_MSG_TYPE_MOVE_RECEIVE;
		r.server.type = MACH_MSG_PORT_DESCRIPTOR;
		sent = mach_msg(&r.header, MACH_SEND_MSG | MACH_SEND_TIMEOUT, sizeof r, 0,
		                MACH_PORT_NULL, 1000, MACH_PORT_NULL);
		if (sent != MACH_MSG_SUCCESS) {
			fprintf(stderr, "mak4-dockd: return the Dock server: 0x%x\n", sent);
			if (sent == MACH_SEND_TIMED_OUT || sent == MACH_SEND_INVALID_DEST)
				mach_port_mod_refs(mach_task_self(), port, MACH_PORT_RIGHT_RECEIVE, -1);
		}
		mach_port_deallocate(mach_task_self(), fwd);
		if (dock_port == port)
			dock_port = dock_forward = MACH_PORT_NULL;
		if (stopping)
			finish_stop();
	});
	dispatch_resume(dock_receiver);
	fputs("mak4-dockd: serving com.apple.dock.server\n", stderr);
	fputs("{\"event\":\"serving\"}\n", stdout);
	fflush(stdout);
}

static void drop_dock(void)
{
	if (!dock_receiver)
		return;
	dispatch_source_cancel(dock_receiver);
	dispatch_release(dock_receiver);
	dock_receiver = NULL;
}

static void release_and_exit(void)
{
	if (server_port != MACH_PORT_NULL) {
		mach_port_mod_refs(mach_task_self(), server_port, MACH_PORT_RIGHT_RECEIVE, -1);
		mach_port_deallocate(mach_task_self(), server_port); /* our make-send right; the name dies with it */
		server_port = MACH_PORT_NULL;
	}
	free(badges);
	badges = NULL;
	free(clients);
	clients = NULL;
	fflush(stdout);
	exit(exit_status);
}

static void stop_daemon(int status)
{
	size_t i;
	if (stopping)
		return;
	stopping = true;
	exit_status = status;
	mak4_spring_stop(&spring_preferences);
	if (registered) {
		/* Clears only our own name; the native Dock namespace is never touched. */
		kern_return_t result = bootstrap_register(bootstrap_port, service_name, MACH_PORT_NULL);
		if (result != KERN_SUCCESS)
			fprintf(stderr, "mak4-dockd: unregister %s: 0x%x\n", service_name, result);
		registered = false;
	}
	for (i = 0; i < badge_count; ++i) {
		dispatch_source_cancel(badges[i].watcher);
		dispatch_release(badges[i].watcher);
		if (badges[i].label)
			CFRelease(badges[i].label);
	}
	badge_count = 0;
	while (client_count > 0)
		forget_client(clients[0].owner);
	if (terminate_src) {
		dispatch_source_cancel(terminate_src);
		dispatch_release(terminate_src);
		terminate_src = NULL;
	}
	if (interrupt_src) {
		dispatch_source_cancel(interrupt_src);
		dispatch_release(interrupt_src);
		interrupt_src = NULL;
	}
	if (parent_watch) {
		dispatch_source_cancel(parent_watch);
		dispatch_release(parent_watch);
		parent_watch = NULL;
	}
	/* The Dock server right goes back first: its cancel handler sends it
	 * and then finishes the stop. */
	if (dock_receiver)
		drop_dock();
	else
		finish_stop();
}

static void finish_stop(void)
{
	/* The receive right is destroyed only after its source has stopped using it. */
	if (receiver) {
		dispatch_source_cancel(receiver);
		dispatch_release(receiver);
		receiver = NULL;
	} else {
		release_and_exit();
	}
}

static dispatch_source_t on_signal(int number)
{
	dispatch_source_t source;
	signal(number, SIG_IGN);
	source = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL, (uintptr_t)number, 0,
	                                dispatch_get_main_queue());
	dispatch_source_set_event_handler(source, ^{
		stop_daemon(0);
	});
	dispatch_resume(source);
	return source;
}

static bool valid_name(const char *name)
{
	size_t prefix = sizeof service_prefix - 1;
	size_t length = strlen(name);
	size_t i;
	if (length >= sizeof(name_t) || strncmp(name, service_prefix, prefix))
		return false;
	if (length > prefix && (name[prefix] != '.' || length == prefix + 1))
		return false;
	for (i = prefix; i < length; ++i) {
		char c = name[i];
		if (!(isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_'))
			return false;
	}
	return true;
}

int main(int argc, char **argv)
{
	kern_return_t result;
	const char *parent_env;

	if (argc != 2) {
		fprintf(stderr, "usage: %s SERVICE_NAME  (org.mak4.dockd or org.mak4.dockd.<suffix>)\n", argv[0]);
		return 2;
	}
	if (!valid_name(argv[1])) {
		fprintf(stderr, "mak4-dockd: service name must be %s or %s.<suffix>\n", service_prefix, service_prefix);
		return 2;
	}
	snprintf(service_name, sizeof service_name, "%s", argv[1]);
	signal(SIGPIPE, SIG_IGN);
	setvbuf(stdout, NULL, _IOLBF, 0);
	terminate_src = on_signal(SIGTERM);
	interrupt_src = on_signal(SIGINT);
	result = mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &server_port);
	if (result != KERN_SUCCESS) {
		fprintf(stderr, "mak4-dockd: allocate receiver: 0x%x\n", result);
		server_port = MACH_PORT_NULL;
		stop_daemon(1);
	}
	result = mach_port_insert_right(mach_task_self(), server_port, server_port, MACH_MSG_TYPE_MAKE_SEND);
	if (result != KERN_SUCCESS) {
		fprintf(stderr, "mak4-dockd: create send right: 0x%x\n", result);
		mach_port_mod_refs(mach_task_self(), server_port, MACH_PORT_RIGHT_RECEIVE, -1);
		server_port = MACH_PORT_NULL;
		stop_daemon(1);
	}
	/* bootstrap_register refuses names that are already active, so an existing
	 * owner of SERVICE_NAME is never displaced. */
	result = bootstrap_register(bootstrap_port, service_name, server_port);
	if (result != KERN_SUCCESS) {
		fprintf(stderr, "mak4-dockd: register %s: 0x%x\n", service_name, result);
		stop_daemon(1);
	}
	registered = true;
	receiver = dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_RECV, server_port, 0,
	                                  dispatch_get_main_queue());
	dispatch_source_set_event_handler(receiver, ^{
		drain_queue(server_port);
	});
	dispatch_source_set_cancel_handler(receiver, ^{
		release_and_exit();
	});
	dispatch_resume(receiver);
	parent_env = getenv("MAK4_DOCK_PARENT_PID");
	if (parent_env) {
		char *end = NULL;
		long parsed = strtol(parent_env, &end, 10);
		pid_t parent;
		if (!end || *end || parsed <= 1 || parsed > INT32_MAX || parsed != getppid()) {
			fputs("mak4-dockd: invalid parent\n", stderr);
			stop_daemon(1);
			dispatch_main();
		}
		parent = (pid_t)parsed;
		parent_watch = dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC, (uintptr_t)parent,
		                                      DISPATCH_PROC_EXIT, dispatch_get_main_queue());
		if (!parent_watch) {
			stop_daemon(1);
			dispatch_main();
		}
		dispatch_source_set_event_handler(parent_watch, ^{
			stop_daemon(0);
		});
		dispatch_source_set_registration_handler(parent_watch, ^{
			if (getppid() != parent)
				stop_daemon(0);
		});
		dispatch_resume(parent_watch);
	}
	mak4_spring_init(&spring_preferences);
	if (!mak4_spring_start(&spring_preferences, CFSTR("com.apple.springing.prefchanged")))
		fputs("mak4-dockd: spring preferences unavailable\n", stderr);
	fprintf(stderr, "mak4-dockd: listening on %s\n", service_name);
	fputs("{\"event\":\"listening\"}\n", stdout);
	fflush(stdout);
	/* CF distributed notifications require the native run loop. It also services
	 * the existing main-queue Mach/process/signal dispatch sources on macOS. */
	CFRunLoopRun();
	stop_daemon(1);
	dispatch_main();
}
