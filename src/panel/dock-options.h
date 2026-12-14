/* Requires objc/runtime.h and stdint.h. */
struct mkd_task_model_state {
	uint64_t generation;
	int structural;
};
void mkd_task_model_changed(struct mkd_task_model_state *s);
void mkd_task_model_notice(struct mkd_task_model_state *s, id note);
int mkd_task_model_prepare(struct mkd_task_model_state *s, id src, id *out);
id mkd_dock_update_other_rows(id rows, id target, id k, id v, int rem);
