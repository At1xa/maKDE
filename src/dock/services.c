/* Passive native service queue census; not a replacement protocol receiver. */
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../inject/unload.h"
#include "port.h"
#define PF(...) mak4_port_buf_printf(out, __VA_ARGS__)
#define PR(c, ...) mak4_port_reply(out, c, __VA_ARGS__)
struct sample {
	char name[BOOTSTRAP_MAX_NAME_LEN];
	mach_port_seqno_t seq;
	mach_port_msgcount_t q;
};
static struct sample *base;
static size_t bcnt;
static int
cmps(const void *a, const void *b)
{
	return strcmp(*(const char *const *)a, *(const char *const *)b);
}
static int
census(int rst, int adv, struct mak4_port_buf *out)
{
	FILE *fp = fopen("/System/Library/LaunchAgents/com.apple.Dock.plist",
	                 "rb");
	long fz;
	unsigned char *by;
	CFDataRef d;
	CFPropertyListRef pl;
	CFDictionaryRef di;
	CFIndex cnt, k;
	const void **ks;
	char **nms;
	size_t n = 0, cn = 0, i, j;
	unsigned own = 0;
	struct sample *cur = 0;
	if (!fp || fseek(fp, 0, SEEK_END) || (fz = ftell(fp)) < 0 ||
	    fseek(fp, 0, SEEK_SET))
		return fp ? fclose(fp) : 0,
		       PR(1, "ERROR: cannot read manifest\n");
	by = malloc((size_t)fz + 1);
	if (!by || (fz > 0 && fread(by, 1, (size_t)fz, fp) != (size_t)fz)) {
		free(by);
		fclose(fp);
		return PR(1, "ERROR: cannot read manifest\n");
	}
	fclose(fp);
	d = CFDataCreate(0, by, fz);
	free(by);
	pl = d ? CFPropertyListCreateWithData(0, d, 0, 0, 0) : 0;
	if (d)
		CFRelease(d);
	if (!pl || CFGetTypeID(pl) != CFDictionaryGetTypeID())
		return pl ? CFRelease(pl) : (void)0,
		       PR(1, "ERROR: invalid manifest\n");
	di = (CFDictionaryRef)CFDictionaryGetValue(pl, CFSTR("MachServices"));
	if (!di || CFGetTypeID(di) != CFDictionaryGetTypeID()) {
		CFRelease(pl);
		return PR(1, "ERROR: missing MachServices\n");
	}
	cnt = CFDictionaryGetCount(di);
	ks = cnt > 0 ? malloc((size_t)cnt * sizeof(*ks)) : 0;
	nms = cnt > 0 ? malloc((size_t)cnt * sizeof(*nms)) : 0;
	if (cnt > 0 && (!ks || !nms)) {
		free(ks);
		free(nms);
		CFRelease(pl);
		return PR(1, "ERROR: out of memory\n");
	}
	if (cnt > 0)
		CFDictionaryGetKeysAndValues(di, ks, 0);
	for (k = 0; k < cnt; k++) {
		char nm[BOOTSTRAP_MAX_NAME_LEN], *dp;
		if (CFGetTypeID(ks[k]) == CFStringGetTypeID() &&
		    CFStringGetCString(ks[k], nm, sizeof(nm),
		                       kCFStringEncodingUTF8) &&
		    (dp = strdup(nm)))
			nms[n++] = dp;
	}
	free(ks);
	CFRelease(pl);
	if (n > 1)
		qsort(nms, n, sizeof(*nms), cmps);
	cur = n ? malloc(n * sizeof(*cur)) : 0;
	PF("Dock service census pid=%d; queue counters only, no request "
	   "payloads or replacement claims.\n",
	   (int)getpid());
	for (i = 0; i < n; i++) {
		mach_port_t pt = 0;
		mach_port_type_t ty = 0;
		kern_return_t lk =
			bootstrap_look_up(bootstrap_port, nms[i], &pt);
		if (PF("%s", nms[i]), lk) {
			PF(" lookup=%d\n", lk);
			continue;
		}
		if (mach_port_type(mach_task_self(), pt, &ty) ||
		    !(ty & MACH_PORT_TYPE_RECEIVE))
			PF(" receive=not-owned\n");
		else {
			mach_port_status_t st = { 0 };
			mach_msg_type_number_t sc =
				MACH_PORT_RECEIVE_STATUS_COUNT;
			kern_return_t rc = mach_port_get_attributes(
				mach_task_self(), pt, MACH_PORT_RECEIVE_STATUS,
				(mach_port_info_t)&st, &sc);
			if (rc)
				PF(" status-error=%d\n", rc);
			else {
				struct sample *pr = 0;
				for (j = 0; !rst && j < bcnt; j++)
					if (!strcmp(base[j].name, nms[i]))
						pr = &base[j];
				if (own++, cur) {
					snprintf(cur[cn].name,
					         sizeof(cur[cn].name), "%s",
					         nms[i]);
					cur[cn].seq = st.mps_seqno;
					cur[cn++].q = st.mps_msgcount;
				}
				PF(" receive=owned sequence=%u queued=%u",
				   st.mps_seqno, st.mps_msgcount);
				if (pr)
					PF(" received-since-snapshot=%u\n",
					   st.mps_seqno - pr->seq);
				else
					PF(" received-since-snapshot="
					   "unknown\n");
			}
		}
		mach_port_deallocate(mach_task_self(), pt);
	}
	if (rst || adv) {
		free(base);
		base = cur;
		bcnt = cn;
	} else
		free(cur);
	PF("PASS: %u/%zu declared service receive rights observed in native "
	   "Dock.\n",
	   own, n);
	for (i = 0; i < n; i++)
		free(nms[i]);
	free(nms);
	return 0;
}
static void
runtime_release(void)
{
	free(base);
	base = 0;
	bcnt = 0;
	mak4_port_unload(0, 0);
}
static int
runtime_handle(int ac, const char *const *av, struct mak4_port_buf *out)
{
	if (ac != 1)
		return PR(1, "ERROR: dock-services takes snapshot, diff, "
		             "verify or restore\n");
	if (!strcmp(av[0], "snapshot"))
		return census(1, 1, out);
	if (!strcmp(av[0], "diff"))
		return census(0, 1, out);
	if (!strcmp(av[0], "verify"))
		return census(0, 0, out);
	if (!strcmp(av[0], "restore")) {
		runtime_release();
		return PR(0, "PASS: service census baseline cleared; native "
		             "endpoints unchanged.\n");
	}
	return PR(1, "ERROR: dock-services takes snapshot, diff, status or "
	             "off\n");
}
