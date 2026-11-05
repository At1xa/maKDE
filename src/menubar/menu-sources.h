/*
 * Requires CoreGraphics/CoreGraphics.h, stdint.h and stddef.h.
 * Calls must be serialized; start from a zeroed set.
 *
 * The Global Menu sources of an integrated owner: one per panel Space target,
 * drawn by the panel host. A source has no window; its identity is a number
 * the host echoes in remote-open and remote-layout.
 */
#ifndef MAK4_MENU_SOURCES_H
#define MAK4_MENU_SOURCES_H

#define MAK4_MENU_SOURCE_KEY 96

struct mak4_menu_source {
	uint32_t id;
	char key[MAK4_MENU_SOURCE_KEY];
	CGRect screen; /* the target's display, Cocoa screen points */
	CGRect slot;   /* where the host shows it; empty when not shown */
	double popup;  /* the host's popup edge (screen y); NaN without one */
};

struct mak4_menu_sources {
	struct mak4_menu_source *v;
	size_t n;
	uint32_t next;
};

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Makes the sources the targets KEYS, in that order. A key already present
 * keeps its id and slot; others get new ids. Returns 1 when the set changed,
 * 0 when not, -1 on allocation failure with the set unchanged.
 */
int mak4_menu_sources_sync(struct mak4_menu_sources *sources,
    const char *const *keys, const CGRect *screens, size_t n);
struct mak4_menu_source *mak4_menu_sources_find(
    struct mak4_menu_sources *sources, uint32_t id);
/* Clears every slot; place() then sets the listed ones. */
void mak4_menu_sources_unplace(struct mak4_menu_sources *sources);
int mak4_menu_sources_place(struct mak4_menu_sources *sources, uint32_t id,
    CGRect slot, double popup);
/* First placed source containing POINT; LOCAL is relative to its slot. */
const struct mak4_menu_source *mak4_menu_sources_at(
    const struct mak4_menu_sources *sources, CGPoint point, CGPoint *local);
/*
 * The title under a screen point: titles are X[i]..X[i]+WIDTH[i] across the
 * slot, from its left edge, and HEIGHT tall. Returns the index and sets
 * *SOURCE, or returns -1.
 */
long mak4_menu_sources_hit(const struct mak4_menu_sources *sources,
    CGPoint point, const double *x, const double *width, size_t count,
    double height, uint32_t *source);
void mak4_menu_sources_free(struct mak4_menu_sources *sources);

#ifdef __cplusplus
}
#endif
#endif
