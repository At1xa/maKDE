/* Passive native service queue census; not a replacement protocol receiver. */
#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "port.h"

struct service_sample {
	char name[BOOTSTRAP_MAX_NAME_LEN];
	mach_port_seqno_t sequence;
	mach_port_msgcount_t queued;
};

static struct service_sample *baseline;
static size_t baseline_count;

static int
cmp_strings(const void *a, const void *b)
{
	return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static struct service_sample *
find_baseline(const char *name)
{
	size_t i;
	for (i = 0; i < baseline_count; ++i)
		if (strcmp(baseline[i].name, name) == 0)
			return &baseline[i];
	return NULL;
}

static int
read_services(char ***out_names, size_t *out_count, struct mak4_port_buf *out)
{
	FILE *fp = fopen("/System/Library/LaunchAgents/com.apple.Dock.plist", "rb");
	long fsize;
	unsigned char *bytes;
	CFDataRef data;
	CFPropertyListRef plist;
	CFDictionaryRef names_dict;
	CFIndex count, i;
	const void **keys;
	char **result;
	size_t n = 0;

	if (!fp) {
		mak4_port_buf_printf(out, "ERROR: cannot read native Dock service manifest\n");
		return 1;
	}
	if (fseek(fp, 0, SEEK_END) != 0 || (fsize = ftell(fp)) < 0 || fseek(fp, 0, SEEK_SET) != 0) {
		fclose(fp);
		mak4_port_buf_printf(out, "ERROR: cannot read native Dock service manifest\n");
		return 1;
	}
	bytes = malloc((size_t)fsize + 1);
	if (!bytes || (fsize > 0 && fread(bytes, 1, (size_t)fsize, fp) != (size_t)fsize)) {
		free(bytes);
		fclose(fp);
		mak4_port_buf_printf(out, "ERROR: cannot read native Dock service manifest\n");
		return 1;
	}
	fclose(fp);
	data = CFDataCreate(NULL, bytes, fsize);
	free(bytes);
	plist = data ? CFPropertyListCreateWithData(NULL, data, kCFPropertyListImmutable, NULL, NULL) : NULL;
	if (data)
		CFRelease(data);
	if (!plist || CFGetTypeID(plist) != CFDictionaryGetTypeID()) {
		if (plist)
			CFRelease(plist);
		mak4_port_buf_printf(out, "ERROR: invalid Dock service manifest\n");
		return 1;
	}
	names_dict = (CFDictionaryRef)CFDictionaryGetValue((CFDictionaryRef)plist, CFSTR("MachServices"));
	if (!names_dict || CFGetTypeID(names_dict) != CFDictionaryGetTypeID()) {
		CFRelease(plist);
		mak4_port_buf_printf(out, "ERROR: missing MachServices\n");
		return 1;
	}
	count = CFDictionaryGetCount(names_dict);
	keys = count > 0 ? malloc((size_t)count * sizeof(*keys)) : NULL;
	result = count > 0 ? malloc((size_t)count * sizeof(*result)) : NULL;
	if (count > 0 && (!keys || !result)) {
		free(keys);
		free(result);
		CFRelease(plist);
		mak4_port_buf_printf(out, "ERROR: out of memory\n");
		return 1;
	}
	if (count > 0)
		CFDictionaryGetKeysAndValues(names_dict, keys, NULL);
	for (i = 0; i < count; ++i) {
		char name[BOOTSTRAP_MAX_NAME_LEN];
		if (CFGetTypeID(keys[i]) != CFStringGetTypeID())
			continue;
		if (CFStringGetCString((CFStringRef)keys[i], name, sizeof(name), kCFStringEncodingUTF8)) {
			char *dup = strdup(name);
			if (dup)
				result[n++] = dup;
		}
	}
	free(keys);
	CFRelease(plist);
	if (n > 1)
		qsort(result, n, sizeof(*result), cmp_strings);
	*out_names = result;
	*out_count = n;
	return 0;
}

static int
census(int reset, int advance, struct mak4_port_buf *out)
{
	char **names = NULL;
	size_t count = 0, i;
	unsigned owned = 0;
	struct service_sample *current = NULL;
	size_t current_count = 0;

	if (read_services(&names, &count, out) != 0)
		return 1;
	if (count > 0)
		current = malloc(count * sizeof(*current));
	mak4_port_buf_printf(out,
	    "Dock service census pid=%d; queue counters only, no request payloads or replacement claims.\n",
	    (int)getpid());
	for (i = 0; i < count; ++i) {
		mach_port_t port = MACH_PORT_NULL;
		kern_return_t lookup = bootstrap_look_up(bootstrap_port, names[i], &port);
		mak4_port_buf_printf(out, "%s", names[i]);
		if (lookup != KERN_SUCCESS) {
			mak4_port_buf_printf(out, " lookup=%d\n", lookup);
			continue;
		}
		mach_port_type_t type = 0;
		kern_return_t typed = mach_port_type(mach_task_self(), port, &type);
		if (typed != KERN_SUCCESS || !(type & MACH_PORT_TYPE_RECEIVE)) {
			mak4_port_buf_printf(out, " receive=not-owned\n");
		} else {
			mach_port_status_t status;
			mach_msg_type_number_t scount = MACH_PORT_RECEIVE_STATUS_COUNT;
			kern_return_t read_rc;
			memset(&status, 0, sizeof(status));
			read_rc = mach_port_get_attributes(mach_task_self(), port,
			    MACH_PORT_RECEIVE_STATUS, (mach_port_info_t)&status, &scount);
			if (read_rc != KERN_SUCCESS) {
				mak4_port_buf_printf(out, " status-error=%d\n", read_rc);
			} else {
				struct service_sample *prev;
				++owned;
				if (current) {
					snprintf(current[current_count].name, sizeof(current[current_count].name),
					    "%s", names[i]);
					current[current_count].sequence = status.mps_seqno;
					current[current_count].queued = status.mps_msgcount;
					++current_count;
				}
				mak4_port_buf_printf(out, " receive=owned sequence=%u queued=%u",
				    status.mps_seqno, status.mps_msgcount);
				prev = reset ? NULL : find_baseline(names[i]);
				if (prev)
					mak4_port_buf_printf(out, " received-since-snapshot=%u\n",
					    (mach_port_seqno_t)(status.mps_seqno - prev->sequence));
				else
					mak4_port_buf_printf(out, " received-since-snapshot=unknown\n");
			}
		}
		/* Drop only the send reference added by lookup. Never touch receive rights. */
		mach_port_deallocate(mach_task_self(), port);
	}
	if (reset || advance) {
		free(baseline);
		baseline = current;
		baseline_count = current_count;
	} else {
		free(current);
	}
	mak4_port_buf_printf(out,
	    "PASS: %u/%zu declared service receive rights observed in native Dock.\n",
	    owned, count);
	for (i = 0; i < count; ++i)
		free(names[i]);
	free(names);
	return 0;
}

/* Nothing hooked: released, the image unloads itself (unload.h). */
static void
runtime_release(void)
{
	free(baseline);
	baseline = NULL;
	baseline_count = 0;
	mak4_port_unload(NULL, NULL);
}

static int
runtime_handle(int argc, const char *const *argv, struct mak4_port_buf *out)
{
	if (argc != 1) {
		mak4_port_buf_printf(out, "ERROR: dock-services takes snapshot, diff, verify or restore\n");
		return 1;
	}
	if (strcmp(argv[0], "snapshot") == 0)
		return census(1, 1, out);
	if (strcmp(argv[0], "diff") == 0)
		return census(0, 1, out);
	if (strcmp(argv[0], "verify") == 0)
		return census(0, 0, out);
	if (strcmp(argv[0], "restore") == 0) {
		runtime_release();
		mak4_port_buf_printf(out, "PASS: service census baseline cleared; native endpoints unchanged.\n");
		return 0;
	}
	mak4_port_buf_printf(out, "ERROR: dock-services takes snapshot, diff, status or off\n");
	return 1;
}
