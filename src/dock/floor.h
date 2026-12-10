/* Requires stddef.h and stdint.h. */
struct mak4_floor_swift_ops {
	void *empty_array;
	void (*bridge_release)(void *);
	void (*objc_release_fn)(void *);
};
void mak4_background_detach(unsigned slot, void *layer);
void mak4_background_restore(void);
int mak4_background_detached(void);
void mak4_background_dispose_sublayers(void *layer);
int mak4_background_sublayers_empty(void *layer);
int mak4_floor_producer_gate_dock(char *err, size_t err_size);
int mak4_floor_producer_gate_site(uint32_t *site, uint32_t expected, char *err,
                                  size_t err_size);
int mak4_floor_producer_restore_gate(char *err, size_t err_size);
int mak4_floor_producer_gated(void);
int mak4_floor_controller_dispose(void *controller, void *root_layer,
                                  const struct mak4_floor_swift_ops *ops,
                                  char *err, size_t err_size);
int mak4_floor_controller_disposed(void *controller, void *root_layer,
                                   const struct mak4_floor_swift_ops *ops,
                                   char *err, size_t err_size);
