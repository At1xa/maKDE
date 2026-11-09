#include "preference-protocol.h"

int
mak4_dock_bool_preference(uint32_t key, int32_t *value, int32_t *status)
{
	*value = 0;
	*status = 0;
	if (key == 1 || key == 5)
		return 1;
	if (key == 7) {
		*value = 1;
		return 1;
	}
	if (key >= 8) {
		*status = -50;
		return 1;
	}
	return 0;
}

int
mak4_dock_set_bool_preference(uint32_t key, int32_t *status)
{
	*status = 0;
	if (key == 1 || key == 5 || key == 6 || key == 7)
		return 1;
	if (key >= 8) {
		*status = -50;
		return 1;
	}
	return 0;
}
