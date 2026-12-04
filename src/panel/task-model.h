/* Requires AppKit and stdint.h in Objective-C, or objc/runtime.h and
 * stdint.h in C. Model updates run on the main thread. */
struct mak4_task_model_state {
	uint64_t generation;
	int structural;
};

#ifdef __OBJC__
@protocol MAK4TaskModelSource
- (NSArray *)snapshot;
- (NSArray *)items;
- (NSUInteger)revision;
- (NSRunningApplication *)activeApplication;
@end

void mak4_task_model_changed(struct mak4_task_model_state *state);
void mak4_task_model_notice(struct mak4_task_model_state *state,
                            NSString *name);
int mak4_task_model_prepare(struct mak4_task_model_state *state,
                            id<MAK4TaskModelSource> source, NSArray **next);
#else
void mak4_task_model_changed(struct mak4_task_model_state *state);
void mak4_task_model_notice(struct mak4_task_model_state *state, id name);
int mak4_task_model_prepare(struct mak4_task_model_state *state, id source,
                            id *next);
#endif
