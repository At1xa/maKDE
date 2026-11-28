#include "preference-protocol.h"

int mak4_dock_bool_preference(uint32_t key, int32_t *value, int32_t *status) {
	*value = (key == 7); *status = (key >= 8) ? -50 : 0;
	return key == 1 || key == 5 || key >= 7;
}

int mak4_dock_set_bool_preference(uint32_t key, int32_t *status) {
	*status = (key >= 8) ? -50 : 0;
	return key == 1 || key >= 5;
}
