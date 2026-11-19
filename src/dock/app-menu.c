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
struct mkd_app_menu_cmd {
	mach_msg_header_t hdr;
	NDR_record_t ndr;
	uint32_t cmd;
	uint64_t tag;
	uint32_t mod, win;
	int32_t disp;
};
#pragma pack(pop)
_Static_assert(sizeof(struct mkd_app_menu_cmd) == 56, "56B");
static struct {
	pid_t pid;
	mach_port_t port;
} *ents;
static size_t nents, cap;
static pthread_mutex_t ents_lk = PTHREAD_MUTEX_INITIALIZER;
static void *hisvc_img;
static pthread_once_t hisvc_once = PTHREAD_ONCE_INIT;
static void
hisvc_init(void)
{
	hisvc_img = dlopen("/System/Library/Frameworks/"
	                   "ApplicationServices.framework/Frameworks/"
	                   "HIServices.framework/HIServices",
	                   RTLD_NOW | RTLD_NOLOAD);
}
static void *
hisvc(const char *n)
{
	pthread_once(&hisvc_once, hisvc_init);
	return hisvc_img ? dlsym(hisvc_img, n) : 0;
}
static const mach_port_t *slot_cached;
static pthread_once_t slot_once = PTHREAD_ONCE_INIT;
static void
slot_init(void)
{
	const uint32_t *c;
	const void *get;
	int i;
	c = ptrauth_strip(hisvc("CoreDockRegisterClientWithRunLoop"),
	                  ptrauth_key_function_pointer);
	get = ptrauth_strip(hisvc("MSHGetMachPortFromSource"),
	                    ptrauth_key_function_pointer);
	for (i = 0; c && get && i < 80; i++) {
		unsigned reg = 0;
		uintptr_t b;
		uint32_t ins;
		if ((const void *)mkd_arm64_bl(&c[i]) != get)
			continue;
		if (!(b = mkd_arm64_adrp(&c[i + 1], &reg)))
			return;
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
			return;
		slot_cached =
			(const mach_port_t *)(b + ((ins >> 10) & 0xFFFu) * 4);
		return;
	}
}
static const mach_port_t *
mkd_app_menu_client_port_slot(void)
{
	pthread_once(&slot_once, slot_init);
	return slot_cached;
}
uint64_t
mkd_app_menu_adjust_slot(uint64_t s, uint64_t ss, uint64_t ts)
{
	return s ? s - ss + ts : 0;
}
uint32_t
mkd_app_menu_decode_dynamic_modifiers(uint32_t d)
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
static int self_cache_ok;
static uint64_t self_cache_slide;
static uint8_t self_cache_uuid[16];
static pthread_once_t self_cache_once = PTHREAD_ONCE_INIT;
static void
self_cache_init(void)
{
	self_cache_ok = dyld_cache(mach_task_self(), &self_cache_slide,
	                           self_cache_uuid);
}
static mach_port_t
mkd_app_menu_take_port(pid_t pid)
{
	const mach_port_t *slot = mkd_app_menu_client_port_slot();
	mach_port_t t = 0, send = 0, nm = 0;
	uint64_t addr, ts = 0;
	uint8_t tu[16];
	mach_vm_size_t rd = 0;
	mach_port_type_t ty = 0;
	mach_msg_type_name_t acq = 0;
	if (!slot || pid <= 0 || mkd_task_for_pid(pid, &t))
		return 0;
	pthread_once(&self_cache_once, self_cache_init);
	addr = (uint64_t)(uintptr_t)slot;
	if (self_cache_ok && dyld_cache(t, &ts, tu) &&
	    !memcmp(self_cache_uuid, tu, 16))
		addr = mkd_app_menu_adjust_slot(addr, self_cache_slide, ts);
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
static int (*uns_fn)(const void *, uint64_t, CFTypeRef *);
static pthread_once_t uns_once = PTHREAD_ONCE_INIT;
static void
uns_init(void)
{
	uns_fn = hisvc("UnserializeCFType");
}
CFArrayRef
mkd_app_menu_copy(mach_port_t port, mach_msg_timeout_t to)
{
	mach_port_t rep;
	union {
		mach_msg_header_t hdr;
		uint8_t b[256];
	} m = { 0 };
	kern_return_t rc;
	CFArrayRef arr = 0;
	pthread_once(&uns_once, uns_init);
	if (!port || !uns_fn || !(rep = rep_get()))
		return 0;
	if (!to || to > 80)
		to = 80;
	m.hdr = (mach_msg_header_t){ .msgh_bits = MACH_MSGH_BITS(19, 21),
	                             .msgh_size = sizeof(m.hdr),
	                             .msgh_remote_port = port,
	                             .msgh_local_port = rep,
	                             .msgh_id = MKD_APP_MENU_COPY_MSG };
	rc = mach_msg(&m.hdr, 0x113, sizeof(m.hdr), sizeof(m), rep, to, 0);
	if (rc) {
		mach_port_mod_refs(mach_task_self(), rep, 1, -1);
		pthread_setspecific(rep_key, 0);
		return 0;
	}
	if (m.hdr.msgh_id == MKD_APP_MENU_COPY_MSG + 100 &&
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
		    len <= dt.size && !uns_fn(dt.address, len, &dec) && dec) {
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
mkd_app_menu_perform_with_display(mach_port_t port, uint32_t cmd,
                                   uint64_t tag, uint32_t mod, int32_t disp)
{
	struct mkd_app_menu_cmd m;
	if (!port)
		return 0;
	m = (struct mkd_app_menu_cmd){
		.hdr = { .msgh_bits = MACH_MSGH_BITS(19, 0),
		         .msgh_size = sizeof(m),
		         .msgh_remote_port = port,
		         .msgh_id = MKD_APP_MENU_DO_COMMAND_MSG },
		.ndr = NDR_record,
		.cmd = cmd,
		.tag = tag,
		.mod = mod,
		.disp = disp
	};
	return !mach_msg(&m.hdr, 0x11, sizeof(m), 0, 0, 200, 0);
}
mach_port_t
mkd_app_menu_port_for_pid(pid_t pid)
{
	mach_port_t tk, found = 0;
	size_t i;
	pthread_mutex_lock(&ents_lk);
	for (i = 0; i < nents;) {
		mach_port_type_t ty = 0;
		if (mach_port_type(mach_task_self(), ents[i].port, &ty) ||
		    (ty & MACH_PORT_TYPE_DEAD_NAME)) {
			mach_port_deallocate(mach_task_self(), ents[i].port);
			ents[i] = ents[--nents];
			continue;
		}
		if (ents[i].pid == pid)
			found = ents[i].port;
		i++;
	}
	pthread_mutex_unlock(&ents_lk);
	if (found)
		return found;
	if (!(tk = mkd_app_menu_take_port(pid)))
		return 0;
	pthread_mutex_lock(&ents_lk);
	for (i = 0; i < nents; i++) {
		if (ents[i].pid == pid) {
			mach_port_deallocate(mach_task_self(), tk);
			found = ents[i].port;
			pthread_mutex_unlock(&ents_lk);
			return found;
		}
	}
	if (nents == cap) {
		size_t nx = cap ? cap * 2 : 16;
		void *p = realloc(ents, nx * sizeof(*ents));
		if (!p) {
			pthread_mutex_unlock(&ents_lk);
			mach_port_deallocate(mach_task_self(), tk);
			return 0;
		}
		ents = p;
		cap = nx;
	}
	ents[nents].pid = pid;
	ents[nents++].port = tk;
	pthread_mutex_unlock(&ents_lk);
	return tk;
}
void
mkd_app_menu_invalidate_pid(pid_t pid)
{
	size_t i;
	pthread_mutex_lock(&ents_lk);
	for (i = 0; i < nents; i++)
		if (ents[i].pid == pid) {
			(void)mach_port_deallocate(mach_task_self(),
			                           ents[i].port);
			ents[i] = ents[--nents];
			break;
		}
	pthread_mutex_unlock(&ents_lk);
}
size_t
mkd_app_menu_port_count(void)
{
	size_t n;
	pthread_mutex_lock(&ents_lk);
	n = nents;
	pthread_mutex_unlock(&ents_lk);
	return n;
}
