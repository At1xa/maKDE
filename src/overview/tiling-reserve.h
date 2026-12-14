/* Requires stddef.h and stdint.h. WindowManager tiling work-area reserves. */
struct mkd_tiling_sites {
	size_t guard;
	size_t reconfig;
	size_t reconfig_dock;
	size_t hiding;
	size_t setdock;
	size_t dsc;
};

int mkd_tiling_reserve_parse(const char *arg, uint32_t *top, uint32_t *bottom,
                              int *no_dock);
int mkd_tiling_reserve_admit(const uint32_t *text, size_t count,
                              struct mkd_tiling_sites *out);
int mkd_tiling_reserve_apply(uint32_t top, uint32_t bottom, int no_dock);
void mkd_tiling_reserve_restore(void);
int mkd_tiling_reserve_active(void);
size_t mkd_tiling_reserve_status(char *buf, size_t len);
