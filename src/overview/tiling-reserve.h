/* Requires stddef.h and stdint.h. WindowManager tiling work-area reserves. */
struct mak4_tiling_sites {
	size_t guard;
	size_t reconfig;
	size_t reconfig_dock;
	size_t hiding;
	size_t setdock;
	size_t dsc;
};

int mak4_tiling_reserve_parse(const char *arg, uint32_t *top, uint32_t *bottom,
                              int *no_dock);
int mak4_tiling_reserve_admit(const uint32_t *text, size_t count,
                              struct mak4_tiling_sites *out);
int mak4_tiling_reserve_apply(uint32_t top, uint32_t bottom, int no_dock);
void mak4_tiling_reserve_restore(void);
int mak4_tiling_reserve_active(void);
size_t mak4_tiling_reserve_status(char *buf, size_t len);
