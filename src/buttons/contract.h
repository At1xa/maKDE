/* Requires <objc/runtime.h>. */
#ifndef MAK4_BUTTONS_CONTRACT_H
#define MAK4_BUTTONS_CONTRACT_H

struct mak4_buttons_vp_contract {
	Method layout;
	Method layout_anim;
	Method update_layer;
	Method update_subviews;
	Method update_subviews_anim;
	Method remove_subviews;
	Method has_subviews;
	Method button_cell;
};

int mak4_buttons_update_matches(Method method);
Method mak4_buttons_update_method(void);
int mak4_buttons_vp_named_contract(const char *name,
    struct mak4_buttons_vp_contract *out);
int mak4_buttons_vp_contract(struct mak4_buttons_vp_contract *out);

#endif
