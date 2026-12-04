/* Exercise real AppKit wire messages against our isolated Mach receiver. */
#define TEST_FOUNDATION
#define TEST_MACH
#include "helpers.h"
#include <bsm/libbsm.h>
#include <mach/ndr.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>

#include "../src/dock/label-protocol.h"

extern char **environ;

#define NEED(ok, msg)                    \
        do {                             \
                if (!(ok)) {             \
                        err_msg = (msg); \
                        goto cleanup;    \
                }                        \
        } while (0)

static char *
base64_encode(const unsigned char *in, size_t len)
{
	static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopq"
				  "rstuvwxyz0123456789+/";
	char *out;
	size_t i, j = 0;

	out = malloc(((len + 2) / 3) * 4 + 1);
	CHECK(out != NULL);
	for (i = 0; i < len; i += 3) {
		unsigned v = (unsigned)in[i] << 16;

		if (i + 1 < len)
			v |= (unsigned)in[i + 1] << 8;
		if (i + 2 < len)
			v |= (unsigned)in[i + 2];
		out[j++] = tbl[(v >> 18) & 63];
		out[j++] = tbl[(v >> 12) & 63];
		out[j++] = (i + 1 < len) ? tbl[(v >> 6) & 63] : '=';
		out[j++] = (i + 2 < len) ? tbl[v & 63] : '=';
	}
	out[j] = '\0';
	return out;
}

static char **
build_env(const char *dylib, const char *service)
{
	size_t count = 0, out = 0, i;
	char **env;

	while (environ && environ[count])
		count++;
	env = calloc(count + 3, sizeof(*env));
	CHECK(env != NULL);
	for (i = 0; i < count; i++) {
		if (!strncmp(environ[i], "DYLD_INSERT_LIBRARIES=", 22) ||
		    !strncmp(environ[i], "MAK4_DOCK_TEST_SERVICE=", 23))
			continue;
		env[out++] = strdup(environ[i]);
		CHECK(env[out - 1] != NULL);
	}
	env[out++] = test_aprintf("DYLD_INSERT_LIBRARIES=%s", dylib);
	env[out++] = test_aprintf("MAK4_DOCK_TEST_SERVICE=%s", service);
	env[out] = NULL;
	return env;
}

static void
free_env(char **env)
{
	size_t i;

	if (!env)
		return;
	for (i = 0; env[i]; i++)
		free(env[i]);
	free(env);
}

int
main(int argc, char **argv)
{
	const char *expected, *err_msg = NULL;
	char name[128] = "";
	char *b64 = NULL;
	char **env = NULL;
	char *args[4];
	CFStringRef expected_cf = NULL;
	mach_port_t port = MACH_PORT_NULL;
	pid_t client_pid = -1;
	int registered = 0, status = 0;
	unsigned received = 0;
	int set_seen = 0, clear_seen = 0;

	if (argc != 3 && argc != 4) {
		fputs("usage: dock-label-contract PROBE REDIRECT_DYLIB "
		      "[LABEL]\n",
		      stderr);
		return 2;
	}
	expected = argc == 4 ? argv[3] : "mak4-contract-probe";
	expected_cf = CFStringCreateWithCString(NULL, expected,
	                                        kCFStringEncodingUTF8);
	NEED(expected_cf != NULL, "encode expected label");
	port = test_mach_alloc_recv(1);
	snprintf(name, sizeof(name), "org.mak4.dock-contract.%d", getpid());
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	NEED(bootstrap_register(bootstrap_port, name, port) == KERN_SUCCESS,
	     "register isolated service");
#pragma clang diagnostic pop
	registered = 1;

	b64 = base64_encode((const unsigned char *)expected, strlen(expected));
	env = build_env(argv[2], name);
	args[0] = argv[1];
	args[1] = "--label-base64";
	args[2] = b64;
	args[3] = NULL;
	NEED(posix_spawn(&client_pid, args[0], NULL, NULL, args, env) == 0,
	     "launch own AppKit probe");

	while (received < 2) {
		_Alignas(8) unsigned char bytes[4096] = { 0 };
		mach_msg_header_t *header = (mach_msg_header_t *)bytes;
		mach_msg_option_t options =
			MACH_RCV_MSG | MACH_RCV_TIMEOUT |
			MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0) |
			MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT);
		struct mak4_label_request *req;
		mach_msg_audit_trailer_t *tr;
		CFStringRef decoded = NULL;
		const char *failure;
		char label_buf[1024];

		NEED(mach_msg(header, options, 0, sizeof(bytes), port, 10000,
		              MACH_PORT_NULL) == MACH_MSG_SUCCESS,
		     "receive real AppKit label request");
		req = (struct mak4_label_request *)bytes;
		tr = (mach_msg_audit_trailer_t *)(bytes +
		                                  round_msg(
							  header->msgh_size));
		if (header->msgh_size != sizeof(*req)) {
			mach_msg_destroy(header);
			err_msg = "label message size";
			goto cleanup;
		}
		if (tr->msgh_trailer_size < sizeof(*tr) ||
		    audit_token_to_pid(tr->msgh_audit) != client_pid) {
			mach_msg_destroy(header);
			err_msg = "kernel audit sender is our probe";
			goto cleanup;
		}
		failure = mak4_dock_label_decode(req, &decoded);
		if (failure) {
			if (decoded)
				CFRelease(decoded);
			mach_msg_destroy(header);
			err_msg = failure;
			goto cleanup;
		}
		if (received == 0) {
			if (!decoded || !CFEqual(decoded, expected_cf)) {
				if (decoded)
					CFRelease(decoded);
				mach_msg_destroy(header);
				err_msg = "native label text decoded exactly";
				goto cleanup;
			}
			set_seen = 1;
		} else {
			if (decoded != NULL) {
				CFRelease(decoded);
				mach_msg_destroy(header);
				err_msg = "native label clear decoded";
				goto cleanup;
			}
			clear_seen = 1;
		}
		if (decoded) {
			if (!CFStringGetCString(decoded, label_buf,
			                        sizeof(label_buf),
			                        kCFStringEncodingUTF8))
				snprintf(label_buf, sizeof(label_buf),
				         "<utf8>");
			CFRelease(decoded);
		}
		printf("label id=%d sender=%d slot=%u state=%s\n",
		       header->msgh_id, client_pid, req->flags,
		       received == 0 ? label_buf : "cleared");
		if (received == 0) {
			struct mak4_label_request invalid = *req;
			CFStringRef ignored = NULL;
			unsigned char truncated[16] = { 0x61, 0x6c, 0x65,
			                                0x61 };
			uint64_t length = UINT64_MAX;
			int ok = 1;

			invalid.length = UINT32_MAX;
			if (!mak4_dock_label_decode(&invalid, &ignored)) {
				err_msg = "oversized native payload is "
					  "rejected before dereference";
				ok = 0;
			}
			if (ok) {
				invalid = *req;
				invalid.flags = 999;
				if (!mak4_dock_label_decode(&invalid,
				                            &ignored)) {
					err_msg = "unsupported badge slots "
						  "are rejected";
					ok = 0;
				}
			}
			if (ok) {
				memcpy(truncated + 8, &length, 8);
				invalid = *req;
				invalid.data.address = truncated;
				invalid.length = invalid.data.size =
					sizeof(truncated);
				if (!mak4_dock_label_decode(&invalid,
				                            &ignored)) {
					err_msg = "overflowing character "
						  "count is rejected";
					ok = 0;
				}
			}
			if (ignored)
				CFRelease(ignored);
			if (!ok) {
				mach_msg_destroy(header);
				goto cleanup;
			}
		}
		mach_msg_destroy(header);
		++received;
	}

	status = test_wait_pid(client_pid);
	client_pid = -1;
	NEED(status == 0 && set_seen && clear_seen,
	     "probe set and clear received");
	puts("PASS: independent receiver decoded real AppKit badge set/clear "
	     "and authenticated both requests; no native endpoint was "
	     "replaced.");

cleanup:
	if (client_pid > 0) {
		kill(client_pid, SIGTERM);
		test_wait_pid(client_pid);
	}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	if (registered)
		(void)bootstrap_register(bootstrap_port, name, MACH_PORT_NULL);
	if (port != MACH_PORT_NULL)
		mach_port_destroy(mach_task_self(), port);
#pragma clang diagnostic pop
	if (expected_cf)
		CFRelease(expected_cf);
	free_env(env);
	free(b64);
	if (err_msg) {
		fprintf(stderr, "FAIL: %s\n", err_msg);
		return 1;
	}
	return 0;
}
