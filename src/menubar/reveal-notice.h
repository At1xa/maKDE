#ifndef MAK4_REVEAL_NOTICE_H
#define MAK4_REVEAL_NOTICE_H

struct mak4_reveal_notice_entry;
struct mak4_reveal_notices {
	struct mak4_reveal_notice_entry *entries;
	unsigned long posts, failures;
};

#ifdef __cplusplus
extern "C" {
#endif
/* Server event loop only. Amount is canonical Space reveal, not travel. */
int mak4_reveal_notice(struct mak4_reveal_notices *state, void *space,
    double amount, int (*post)(void));
void mak4_reveal_step(struct mak4_reveal_notices *state, void *space,
    unsigned connection, double (*read)(void *),
    void (*place)(void *, unsigned, double), int (*post)(void));
/* Frees remembered amounts; diagnostic counters remain available. */
void mak4_reveal_notices_clear(struct mak4_reveal_notices *state);
#ifdef __cplusplus
}
#endif
#endif
