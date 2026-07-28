/* Requires CoreFoundation. Snapshots retain keys and shallow values. */
#ifndef MAK4_SOURCE_LAYOUT_STATE_H
#define MAK4_SOURCE_LAYOUT_STATE_H

struct mak4_layout_snapshot;

struct mak4_layout_snapshot *mak4_layout_snapshot_create(CFArrayRef frames);
int mak4_layout_snapshot_matches(const struct mak4_layout_snapshot *snapshot,
    CFArrayRef frames);
void mak4_layout_snapshot_free(struct mak4_layout_snapshot *snapshot);

#endif
