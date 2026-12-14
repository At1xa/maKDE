#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <mach-o/dyld_images.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach/ndr.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include "../inject/task-port.h"
#include "../menubar/arm64-match.h"
#include "app-menu.h"
#pragma pack(push, 4)
struct mak4_app_menu_cmd {
	mach_msg_header_t hdr;
	NDR_record_t ndr;
	uint32_t cmd;
	uint64_t tag;
	uint32_t mod, win;
	int32_t disp;
};
#pragma pack(pop)
_Static_assert(sizeof(struct mak4_app_menu_cmd) == 56, "56B");
static struct {
	pid_t pid;
	mach_port_t port;
} *ents;
static size_t nents, cap;
static void *
hisvc(const char *n)
{
	static void *img;
	if (!img)
		img = dlopen("/System/Library/Frameworks/"
		             "ApplicationServices.framework/Frameworks/"
		             "HIServices.framework/HIServices",
		             RTLD_NOW | RTLD_NOLOAD);
	return img ? dlsym(img, n) : 0;
}
const mach_port_t *
mak4_app_menu_client_port_slot(void)
{
	static int done;
	static const mach_port_t *cached;
	const uint32_t *c;
	const void *get;
	int i;
	if (done)
		return cached;
	done = 1;
	c = ptrauth_strip(hisvc("CoreDockRegisterClientWithRunLoop"),
	                  ptrauth_key_function_pointer);
	get = ptrauth_strip(hisvc("MSHGetMachPortFromSource"),
	                    ptrauth_key_function_pointer);
	for (i = 0; c && get && i < 80; i++) {
		unsigned reg = 0;
		uintptr_t b;
		uint32_t ins;
		if ((const void *)mak4_arm64_bl(&c[i]) != get)
			continue;
		if (!(b = mak4_arm64_adrp(&c[i + 1], &reg)))
			return 0;
		ins = c[i + 2];
		if ((ins & 0xFF800000u) == 0x91000000u &&
		    ((ins >> 5) & 31u) == reg) {
			b += (uintptr_t)((ins >> 10) & 0xFFFu)
			     << (((ins >> 22) & 1u) ? 12 : 0);
			reg = ins & 31u;
			ins = c[i + 3];
		}
		if ((ins & 0xFFC0001Fu) != 0xB9000000u ||
		    ((ins >> 5) & 31u) != reg)
			return 0;
		return cached = (const mach_port_t *)(b +
		                                      ((ins >> 10) & 0xFFFu) *
		                                              4);
	}
	return 0;
}
uint64_t
mak4_app_menu_adjust_slot(uint64_t s, uint64_t ss, uint64_t ts)
{
	return s ? s - ss + ts : 0;
}
uint32_t
mak4_app_menu_decode_dynamic_modifiers(uint32_t d)
{
	static const uint32_t m[4] = { 0x80000u, 0x100000u, 0x40000u,
	                               0x20000u };
	uint32_t f = 0;
	unsigned i;
	for (i = 0; i < 4; i++)
		if (d & (1u << i))
			f |= m[i];
	return f;
}
static int
dyld_cache(mach_port_t t, uint64_t *sl, uint8_t u[16])
{
	struct task_dyld_info ti;
	mach_msg_type_number_t cnt = TASK_DYLD_INFO_COUNT;
	struct dyld_all_image_infos ii = { 0 };
	mach_vm_size_t mn = offsetof(struct dyld_all_image_infos,
	                             sharedCacheUUID) +
	                    16,
		       w, rd = 0;
	if (task_info(t, TASK_DYLD_INFO, (task_info_t)&ti, &cnt) ||
	    ti.all_image_info_format != 1 || !ti.all_image_info_addr ||
	    ti.all_image_info_size < mn)
		return 0;
	w = ti.all_image_info_size < sizeof(ii) ? ti.all_image_info_size :
	                                          sizeof(ii);
	if (mach_vm_read_overwrite(t, ti.all_image_info_addr, w,
	                           (uintptr_t)(&ii), &rd) ||
	    rd != w || ii.version < 13)
		return 0;
	*sl = (uint64_t)ii.sharedCacheSlide;
	memcpy(u, ii.sharedCacheUUID, 16);
	return 1;
}
mach_port_t
mak4_app_menu_take_port(pid_t pid)
{
	static int chk, ok;
	static uint64_t ss;
	static uint8_t su[16];
	const mach_port_t *slot = mak4_app_menu_client_port_slot();
	mach_port_t t = 0, send = 0, nm = 0;
	uint64_t addr, ts = 0;
	uint8_t tu[16];
	mach_vm_size_t rd = 0;
	mach_port_type_t ty = 0;
	mach_msg_type_name_t acq = 0;
	if (!slot || pid <= 0 || mak4_task_for_pid(pid, &t))
		return 0;
	if (!chk) {
		chk = 1;
		ok = dyld_cache(mach_task_self(), &ss, su);
	}
	addr = (uint64_t)(uintptr_t)slot;
	if (ok && dyld_cache(t, &ts, tu) && !memcmp(su, tu, 16))
		addr = mak4_app_menu_adjust_slot(addr, ss, ts);
	if (!mach_vm_read_overwrite(t, addr, 4, (uintptr_t)(&nm), &rd) &&
	    rd == 4 && MACH_PORT_VALID(nm) && !mach_port_type(t, nm, &ty) &&
	    (ty & MACH_PORT_TYPE_RECEIVE))
		mach_port_extract_right(t, nm, 20, &send, &acq);
	mach_port_deallocate(mach_task_self(), t);
	return send;
}
static pthread_key_t rep_key;
static pthread_once_t rep_once = PTHREAD_ONCE_INIT;
static void
rep_dtor(void *v)
{
	mach_port_t p = (mach_port_t)(uintptr_t)v;
	if (MACH_PORT_VALID(p))
		mach_port_mod_refs(mach_task_self(), p, 1, -1);
}
static void
rep_init(void)
{
	pthread_key_create(&rep_key, rep_dtor);
}
static mach_port_t
rep_get(void)
{
	mach_port_t p;
	pthread_once(&rep_once, rep_init);
	p = (mach_port_t)(uintptr_t)pthread_getspecific(rep_key);
	if (MACH_PORT_VALID(p))
		return p;
	if (mach_port_allocate(mach_task_self(), 1, &p))
		return 0;
	pthread_setspecific(rep_key, (void *)(uintptr_t)p);
	return p;
}
CFArrayRef
mak4_app_menu_copy(mach_port_t port, mach_msg_timeout_t to)
{
	static int (*uns)(const void *, uint64_t, CFTypeRef *);
	static int uns_done;
	mach_port_t rep;
	union {
		mach_msg_header_t hdr;
		uint8_t b[256];
	} m = { 0 };
	kern_return_t rc;
	CFArrayRef arr = 0;
	if (!uns_done) {
		uns_done = 1;
		uns = hisvc("UnserializeCFType");
	}
	if (!port || !uns || !(rep = rep_get()))
		return 0;
	if (!to || to > 80)
		to = 80;
	m.hdr = (mach_msg_header_t){ .msgh_bits = MACH_MSGH_BITS(19, 21),
	                             .msgh_size = sizeof(m.hdr),
	                             .msgh_remote_port = port,
	                             .msgh_local_port = rep,
	                             .msgh_id = MAK4_APP_MENU_COPY_MSG };
	rc = mach_msg(&m.hdr, 0x113, sizeof(m.hdr), sizeof(m), rep, to, 0);
	if (rc) {
		mach_port_mod_refs(mach_task_self(), rep, 1, -1);
		pthread_setspecific(rep_key, 0);
		return 0;
	}
	if (m.hdr.msgh_id == MAK4_APP_MENU_COPY_MSG + 100 &&
	    (m.hdr.msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
	    m.hdr.msgh_size == 64) {
		mach_msg_body_t bd;
		mach_msg_ool_descriptor_t dt;
		uint32_t len;
		int32_t st;
		CFTypeRef dec = 0;
		memcpy(&bd, m.b + sizeof(m.hdr), sizeof(bd));
		memcpy(&dt, m.b + 28, sizeof(dt));
		memcpy(&len, m.b + 0x38, 4);
		memcpy(&st, m.b + 0x3c, 4);
		if (bd.msgh_descriptor_count == 1 &&
		    dt.type == MACH_MSG_OOL_DESCRIPTOR && dt.address && !st &&
		    len <= dt.size && !uns(dt.address, len, &dec) && dec) {
			if (CFGetTypeID(dec) == CFArrayGetTypeID())
				arr = (CFArrayRef)dec;
			else
				CFRelease(dec);
		}
	}
	mach_msg_destroy(&m.hdr);
	return arr;
}
int
mak4_app_menu_perform_with_display(mach_port_t port, uint32_t cmd,
                                   uint64_t tag, uint32_t mod, int32_t disp)
{
	struct mak4_app_menu_cmd m;
	if (!port)
		return 0;
	m = (struct mak4_app_menu_cmd){
		.hdr = { .msgh_bits = MACH_MSGH_BITS(19, 0),
		         .msgh_size = sizeof(m),
		         .msgh_remote_port = port,
		         .msgh_id = MAK4_APP_MENU_DO_COMMAND_MSG },
		.ndr = NDR_record,
		.cmd = cmd,
		.tag = tag,
		.mod = mod,
		.disp = disp
	};
	return !mach_msg(&m.hdr, 0x11, sizeof(m), 0, 0, 200, 0);
}
mach_port_t
mak4_app_menu_port_for_pid(pid_t pid)
{
	mach_port_t tk;
	size_t i;
	for (i = 0; i < nents; i++) {
		mach_port_type_t ty = 0;
		if (ents[i].pid != pid)
			continue;
		if (!mach_port_type(mach_task_self(), ents[i].port, &ty) &&
		    !(ty & MACH_PORT_TYPE_DEAD_NAME))
			return ents[i].port;
		mach_port_deallocate(mach_task_self(), ents[i].port);
		ents[i] = ents[--nents];
		break;
	}
	if (!(tk = mak4_app_menu_take_port(pid)))
		return 0;
	if (nents == cap) {
		size_t nx = cap ? cap * 2 : 16;
		void *p = realloc(ents, nx * sizeof(*ents));
		if (!p) {
			mach_port_deallocate(mach_task_self(), tk);
			return 0;
		}
		ents = p;
		cap = nx;
	}
	ents[nents].pid = pid;
	ents[nents++].port = tk;
	return tk;
}
void
mak4_app_menu_invalidate_pid(pid_t pid)
{
	size_t i;
	for (i = 0; i < nents; i++)
		if (ents[i].pid == pid) {
			(void)mach_port_deallocate(mach_task_self(),
			                           ents[i].port);
			ents[i] = ents[--nents];
			return;
		}
}
size_t
mak4_app_menu_port_count(void)
{
	return nents;
}
