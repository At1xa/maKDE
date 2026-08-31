#include <assert.h>
#include <stddef.h>
#include <stdio.h>

#include "../src/dock/preference-protocol.h"

int
main(void)
{
	int32_t value, status;

	assert(sizeof(struct mak4_dock_bool_pref_req) == 36);
	assert(offsetof(struct mak4_dock_bool_pref_req, key) == 32);
	assert(sizeof(struct mak4_dock_bool_pref_reply) == 44);
	assert(offsetof(struct mak4_dock_bool_pref_reply, value) == 36);
	assert(sizeof(struct mak4_dock_set_bool_pref_req) == 40);
	assert(offsetof(struct mak4_dock_set_bool_pref_req, value) == 36);
	assert(sizeof(struct mak4_dock_set_bool_pref_reply) == 40);
	assert(offsetof(struct mak4_dock_set_bool_pref_reply, status) == 36);
	assert(sizeof(struct mak4_dock_float_pref_reply) == 44);
	assert(offsetof(struct mak4_dock_float_pref_reply, value) == 36);
	assert(sizeof(struct mak4_dock_set_float_pref_req) == 44);
	assert(offsetof(struct mak4_dock_set_float_pref_req, persist) == 40);
	assert(sizeof(struct mak4_dock_orientation_pref_reply) == 48);
	assert(offsetof(struct mak4_dock_orientation_pref_reply, orientation) == 36);
	assert(sizeof(struct mak4_dock_workspace_count_reply) == 44);
	assert(offsetof(struct mak4_dock_workspace_count_reply, count) == 40);

	assert(mak4_dock_bool_preference(1, &value, &status) == 1 && value == 0 && status == 0);
	assert(mak4_dock_bool_preference(5, &value, &status) == 1 && value == 0 && status == 0);
	assert(mak4_dock_bool_preference(7, &value, &status) == 1 && value == 1 && status == 0);
	assert(mak4_dock_bool_preference(8, &value, &status) == 1 && value == 0 && status == -50);
	assert(mak4_dock_bool_preference(2, &value, &status) == 0 && value == 0 && status == 0);

	assert(mak4_dock_set_bool_preference(1, &status) == 1 && status == 0);
	assert(mak4_dock_set_bool_preference(5, &status) == 1 && status == 0);
	assert(mak4_dock_set_bool_preference(6, &status) == 1 && status == 0);
	assert(mak4_dock_set_bool_preference(7, &status) == 1 && status == 0);
	assert(mak4_dock_set_bool_preference(8, &status) == 1 && status == -50);
	assert(mak4_dock_set_bool_preference(2, &status) == 0 && status == 0);

	puts("PASS: native Dock preference message layouts and constant dispatch");
	return 0;
}
