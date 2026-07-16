#ifdef __cplusplus
extern "C" {
#endif

/* Returns 0 for publication, 1 for replacement, -1 for error.
 * Replacement retains the previous directory at temporary for active readers.
 */
int cache_publish(const char *temporary, const char *target);

#ifdef __cplusplus
}
#endif
