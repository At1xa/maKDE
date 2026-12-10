struct mak4_buttons_vp_contract {
	Method layout, layout_anim, update_layer, update_subviews;
	Method update_subviews_anim, remove_subviews, has_subviews;
	Method button_cell;
};
int mak4_buttons_update_matches(Method m);
Method mak4_buttons_update_method(void);
int mak4_buttons_vp_named_contract(const char *n,
                                   struct mak4_buttons_vp_contract *o);
int mak4_buttons_vp_contract(struct mak4_buttons_vp_contract *o);
