/* Native Spaces topology, window-space binding, coverage (clients only).
 * Requires CoreGraphics, stddef/stdint/sys/types, objc/runtime.h, objc.h. */
struct mkd_space_target {
	OBJ(NSScreen) screen;
	CGRect frame;
	uint32_t display;
	uint64_t parent, space;
	int fullscreen;
};
#define mkd_screen_display(s) ((uint32_t)mkd_sc(3, (uintptr_t)(s), 0))
#define mkd_coverage_primary_height() \
        CGRectGetMaxY(mkd_frame(MID(mkd_screens(), "firstObject")))
#define mkd_native_fullscreen(d) (!!mkd_sc(0, (d), 0))
#define mkd_native_space() mkd_sc(1, 0, 0)
#define mkd_space_key(t, k)                                \
        snprintf(k, 48, "%u:%llu", (unsigned)(t)->display, \
                 (unsigned long long)(t)->space)
void mkd_space_clear_display_cache(void);
uint64_t mkd_sc(int, uintptr_t, const char *);
int mkd_native_menubar_height(uint32_t);
id mkd_native_managed_displays(void);
size_t mkd_space_targets(id, struct mkd_space_target *, size_t);
struct mkd_space_target *mkd_space_copy_targets(id topology, size_t *count,
                                                int active_only,
                                                BOOL *deferred);
struct mkd_space_active {
	id topology;
	uint32_t display[16];
	uint64_t parent[16];
	size_t count;
};
int mkd_space_current(const struct mkd_space_target *, id);
void mkd_space_active_init(struct mkd_space_active *, id,
                            const struct mkd_space_target *, size_t);
int mkd_space_target_active(const struct mkd_space_target *,
                             const struct mkd_space_active *);
int mkd_space_targets_equal(const struct mkd_space_target *, size_t,
                             const struct mkd_space_target *, size_t);
void mkd_space_binding(id, struct mkd_space_target *);
int mkd_space_bind(id, const struct mkd_space_target *);
CFArrayRef mkd_space_coverage_windows(uint64_t) CF_RETURNS_RETAINED;
int mkd_coverage_owner_eligible(pid_t);
CGRect mkd_coverage_region(CGRect, CGRect, const char *, double);
int mkd_coverage_needed(CFDictionaryRef);
CFArrayRef mkd_background_coverage(CFDictionaryRef) CF_RETURNS_RETAINED;
int mkd_window_covers(CFDictionaryRef, CGRect, double);
int mkd_windows_cover(CFArrayRef, CGRect, double);
