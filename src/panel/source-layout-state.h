/* Requires CoreFoundation. Snapshots retain keys and shallow values. */
#ifndef MAK4_SOURCE_LAYOUT_STATE_H
#define MAK4_SOURCE_LAYOUT_STATE_H

struct mak4_layout_snapshot;

#ifdef __cplusplus
extern "C" {
#endif

/* spacing, popup and cell may be NULL; other values are required. */
CFDictionaryRef mak4_layout_placement(CFTypeRef window, CFTypeRef frame,
    CFTypeRef scale, CFTypeRef spacing, CFTypeRef popup, CFTypeRef cell,
    int visible, int drawn) CF_RETURNS_RETAINED;
int mak4_layout_has_window(CFArrayRef placements, CFTypeRef window);
struct mak4_layout_snapshot *mak4_layout_snapshot_create(CFArrayRef frames);
int mak4_layout_snapshot_matches(const struct mak4_layout_snapshot *snapshot,
    CFArrayRef frames);
void mak4_layout_snapshot_free(struct mak4_layout_snapshot *snapshot);

#ifdef __cplusplus
}
#endif
#endif
