/* Requires stddef.h, stdint.h and sys/types.h. */

enum {
	MAK4_DRIFT_NONE,
	MAK4_DRIFT_MATCH,
	MAK4_DRIFT_DIFF
};

pid_t mak4_diag_exe_pid(const char *path);
int mak4_diag_ping_root(const char *sock_path, char *err, size_t err_sz);
int mak4_diag_binary_drift(const char *self_path, const char *build_path);
int mak4_diag_bootarg_has(const char *args, const char *token);
void mak4_diag_format_uuid(const uint8_t uuid[16], char out[37]);
int mak4_diag_macho_uuid(const void *image, size_t size, uint8_t out[16]);
int mak4_diag_file_uuid(const char *path, uint8_t out[16]);
int mak4_diag_libval_disabled(const char *plist_path);
void mak4_diag_print_verbose(const char *self_path, const char *build_path);
