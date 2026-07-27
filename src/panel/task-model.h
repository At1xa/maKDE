/* Requires AppKit and stdint.h. Model updates run on the main thread. */
#ifndef MAK4_TASK_MODEL_H
#define MAK4_TASK_MODEL_H

struct mak4_task_model_state {
	uint64_t generation;
	int structural;
};

@protocol MAK4TaskModelSource
- (NSArray *)snapshot;
- (NSArray *)items;
- (NSUInteger)revision;
- (NSRunningApplication *)activeApplication;
@end

#ifdef __cplusplus
extern "C" {
#endif

void mak4_task_model_changed(struct mak4_task_model_state *state);
void mak4_task_model_notice(struct mak4_task_model_state *state,
    NSString *name);
int mak4_task_model_prepare(struct mak4_task_model_state *state,
    id<MAK4TaskModelSource> source, NSArray **next);

#ifdef __cplusplus
}
#endif
#endif
