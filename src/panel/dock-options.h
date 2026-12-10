/* Requires objc/runtime.h and stdint.h. */
struct mak4_task_model_state {
	uint64_t generation;
	int structural;
};
void mak4_task_model_changed(struct mak4_task_model_state *s);
void mak4_task_model_notice(struct mak4_task_model_state *s, id note);
int mak4_task_model_prepare(struct mak4_task_model_state *s, id src, id *out);
id mak4_dock_update_other_rows(id rows, id target, id k, id v, int rem);
