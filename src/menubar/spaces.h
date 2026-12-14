/* Native Spaces topology, window-space binding, coverage (clients only).
 * Requires CoreGraphics, stddef/stdint/sys/types, objc/runtime.h, objc.h. */
struct mak4_space_target {
	OBJ(NSScreen) screen;
	CGRect frame;
	uint32_t display;
	uint64_t parent, space;
	int fullscreen;
};
#define mak4_screen_display(s) ((uint32_t)mak4_sc(3, (uintptr_t)(s), 0))
#define mak4_coverage_primary_height() \
        CGRectGetMaxY(mak4_frame(MID(mak4_screens(), "firstObject")))
#define mak4_native_fullscreen(d) (!!mak4_sc(0, (d), 0))
#define mak4_native_space() mak4_sc(1, 0, 0)
#define mak4_native_fullscreen_space(s, n) mak4_sc(2, (uintptr_t)(s), (n))
#define mak4_space_key(t, k)                               \
        snprintf(k, 48, "%u:%llu", (unsigned)(t)->display, \
                 (unsigned long long)(t)->space)
void mak4_space_clear_display_cache(void);
uint64_t mak4_sc(int, uintptr_t, const char *);
int mak4_native_menubar_height(uint32_t);
id mak4_native_managed_displays(void);
size_t mak4_space_targets(id, struct mak4_space_target *, size_t);
struct mak4_space_target *mak4_space_copy_targets(id topology, size_t *count, int active_only, BOOL *deferred);
struct mak4_space_active {
	id topology;
	uint32_t display[16];
	uint64_t parent[16];
	size_t count;
};
int mak4_space_current(const struct mak4_space_target *, id);
void mak4_space_active_init(struct mak4_space_active *, id,
                            const struct mak4_space_target *, size_t);
int mak4_space_target_active(const struct mak4_space_target *,
                             const struct mak4_space_active *);
int mak4_space_targets_equal(const struct mak4_space_target *, size_t,
                             const struct mak4_space_target *, size_t);
void mak4_space_binding(id, struct mak4_space_target *);
int mak4_space_bind(id, const struct mak4_space_target *);
CFArrayRef mak4_space_coverage_windows(uint64_t) CF_RETURNS_RETAINED;
int mak4_coverage_owner_eligible(pid_t);
CGRect mak4_coverage_region(CGRect, CGRect, const char *, double);
int mak4_coverage_needed(CFDictionaryRef);
CFArrayRef mak4_background_coverage(CFDictionaryRef) CF_RETURNS_RETAINED;
int mak4_window_covers(CFDictionaryRef, CGRect, double);
int mak4_windows_cover(CFArrayRef, CGRect, double);
