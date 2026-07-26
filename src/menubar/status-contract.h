#ifndef MAK4_STATUS_CONTRACT_H
#define MAK4_STATUS_CONTRACT_H

#ifdef __cplusplus
extern "C" {
#endif
int mak4_status_contract(void);
/* An NSStatusItem's saved position from the trailing edge; HUGE_VAL if none. */
double mak4_status_preferred_position(void *item);
#ifdef __cplusplus
}
#endif
#endif
