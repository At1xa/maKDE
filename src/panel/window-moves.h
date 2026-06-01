#ifndef MAK4_WINDOW_MOVES_H
#define MAK4_WINDOW_MOVES_H

/* Requires sys/types.h. All calls and change callbacks use the main queue. */
struct mak4_window_moves;

#ifdef __cplusplus
extern "C" {
#endif
struct mak4_window_moves *mak4_window_moves_create(void (^changed)(void));
void mak4_window_moves_watch(struct mak4_window_moves *moves, pid_t pid);
void mak4_window_moves_forget(struct mak4_window_moves *moves, pid_t pid);
size_t mak4_window_moves_count(const struct mak4_window_moves *moves);
void mak4_window_moves_destroy(struct mak4_window_moves *moves);
#ifdef __cplusplus
}
#endif
#endif
