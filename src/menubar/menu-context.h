struct mak4_menu_context_ops {
	void *queue;
	void (*debounce)(void *, double);
	void (*deschedule)(void *, void (*)(void *, double), void *);
};

unsigned mak4_menu_context_count(void (*walk)(void (^)(void *)));
int mak4_menu_context_clear(void *space, void (*destroy)(void *));
int mak4_menu_context_clear_ops(void *space,
    const struct mak4_menu_context_ops *ops);
