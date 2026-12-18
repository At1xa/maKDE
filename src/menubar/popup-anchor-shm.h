/* Shared popup anchor slot between panel and WindowServer.
 * Requires fcntl.h, stdint.h, sys/mman.h, sys/stat.h, time.h, unistd.h. */

#define MKD_POPUP_ANCHOR_PATH \
        "/Library/GPUBundles/poc-menubar/popup-anchor.bin"

struct mkd_ws_popup_anchor {
	uint64_t seq; /* seqlock: even = stable, odd = write in progress */
	int32_t pid;
	int32_t top_panel;
	double slot_x;
	double edge_cg;
	double spacing;
	double scr_x;
	double scr_y;
	double scr_w;
	double scr_h;
	double panel_x;
	double panel_y;
	double panel_w;
	double panel_h;
	int32_t switching;
	int32_t pad0;
	uint64_t deadline_ns;
	uint64_t hold_deadline_ns;
};

static inline volatile struct mkd_ws_popup_anchor *
mkd_ws_popup_anchor_map(int writable)
{
	struct stat st;
	int fd = open(MKD_POPUP_ANCHOR_PATH,
	              (writable ? O_RDWR : O_RDONLY) | O_CLOEXEC);
	void *p;

	if (fd < 0)
		return NULL;
	if (fstat(fd, &st) != 0) {
		close(fd);
		return NULL;
	}
	if (st.st_size < (off_t)sizeof(struct mkd_ws_popup_anchor)) {
		if (!writable || ftruncate(fd, 4096) != 0) {
			close(fd);
			return NULL;
		}
	}
	p = mmap(NULL, sizeof(struct mkd_ws_popup_anchor),
	         writable ? (PROT_READ | PROT_WRITE) : PROT_READ, MAP_SHARED,
	         fd, 0);
	close(fd);
	return p == MAP_FAILED ? NULL :
	                         (volatile struct mkd_ws_popup_anchor *)p;
}

static inline void
mkd_ws_popup_anchor_unmap(volatile struct mkd_ws_popup_anchor *shm)
{
	if (shm)
		munmap((void *)(uintptr_t)shm, sizeof(*shm));
}

static inline void
mkd_ws_popup_anchor_arm(volatile struct mkd_ws_popup_anchor *shm, pid_t pid,
                        int top_panel, double slot_x, double edge_cg,
                        double spacing, double sx, double sy, double sw,
                        double sh, double px, double py, double pw, double ph,
                        int switching, uint64_t ttl_ns, uint64_t hold_ns)
{
	uint64_t s, now;

	if (!shm)
		return;
	now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
	s = __atomic_load_n(&shm->seq, __ATOMIC_RELAXED);
	s = (s & ~1ULL) + 1ULL;
	__atomic_store_n(&shm->seq, s, __ATOMIC_RELEASE);
	__atomic_thread_fence(__ATOMIC_RELEASE);
	shm->pid = (int32_t)pid;
	shm->top_panel = top_panel ? 1 : 0;
	shm->slot_x = slot_x;
	shm->edge_cg = edge_cg;
	shm->spacing = spacing;
	shm->scr_x = sx;
	shm->scr_y = sy;
	shm->scr_w = sw;
	shm->scr_h = sh;
	shm->panel_x = px;
	shm->panel_y = py;
	shm->panel_w = pw;
	shm->panel_h = ph;
	shm->switching = switching ? 1 : 0;
	shm->pad0 = 0;
	shm->deadline_ns = now + ttl_ns;
	shm->hold_deadline_ns = switching ? now + hold_ns : 0;
	__atomic_store_n(&shm->seq, s + 1ULL, __ATOMIC_RELEASE);
}

static inline void
mkd_ws_popup_anchor_disarm(volatile struct mkd_ws_popup_anchor *shm)
{
	uint64_t s;

	if (!shm)
		return;
	s = __atomic_load_n(&shm->seq, __ATOMIC_RELAXED);
	s = (s & ~1ULL) + 1ULL;
	__atomic_store_n(&shm->seq, s, __ATOMIC_RELEASE);
	__atomic_thread_fence(__ATOMIC_RELEASE);
	shm->pid = 0;
	shm->panel_w = 0.0;
	shm->panel_h = 0.0;
	shm->switching = 0;
	shm->deadline_ns = 0;
	shm->hold_deadline_ns = 0;
	__atomic_store_n(&shm->seq, s + 1ULL, __ATOMIC_RELEASE);
}

static inline int
mkd_ws_popup_anchor_read(const volatile struct mkd_ws_popup_anchor *shm,
                         struct mkd_ws_popup_anchor *out)
{
	uint64_t s0, s1;
	int tries;

	if (!shm || !out)
		return 0;
	for (tries = 0; tries < 4; tries++) {
		s0 = __atomic_load_n(&shm->seq, __ATOMIC_ACQUIRE);
		if (!s0)
			return 0;
		if (s0 & 1ULL)
			continue;
		out->seq = s0;
		out->pid = shm->pid;
		out->top_panel = shm->top_panel;
		out->slot_x = shm->slot_x;
		out->edge_cg = shm->edge_cg;
		out->spacing = shm->spacing;
		out->scr_x = shm->scr_x;
		out->scr_y = shm->scr_y;
		out->scr_w = shm->scr_w;
		out->scr_h = shm->scr_h;
		out->panel_x = shm->panel_x;
		out->panel_y = shm->panel_y;
		out->panel_w = shm->panel_w;
		out->panel_h = shm->panel_h;
		out->switching = shm->switching;
		out->pad0 = shm->pad0;
		out->deadline_ns = shm->deadline_ns;
		out->hold_deadline_ns = shm->hold_deadline_ns;
		__atomic_thread_fence(__ATOMIC_ACQUIRE);
		s1 = __atomic_load_n(&shm->seq, __ATOMIC_RELAXED);
		if (s0 == s1)
			return 1;
	}
	return 0;
}
