#ifndef MAK4_SERVER_OUTPUTS_H
#define MAK4_SERVER_OUTPUTS_H

/* Requires stddef.h, stdint.h and stdio.h. */
enum {
	MAK4_OUTPUT_NATIVE = 0x39454108,
	MAK4_OUTPUT_RETIRED = 0x52800028
};

#ifdef __cplusplus
extern "C" {
#endif
void mak4_server_patch_clear(void);
const char *mak4_server_patch_error(void);
void mak4_server_patch(uint32_t *target, const uint32_t *words, size_t count);
uint32_t *mak4_server_outputs_site(const char **error);
int mak4_server_outputs_gated(const char **error);
const char *mak4_server_outputs_write(uint32_t word);
const char *mak4_server_outputs_retire(const float background[3], double bar,
    FILE *out);
const char *mak4_server_outputs_restore(FILE *out);
const char *mak4_server_outputs_report(FILE *out);
const char *mak4_server_outputs_trace(FILE *out);
const char *mak4_server_tracking_report(FILE *out);
#ifdef __cplusplus
}
#endif

#endif
