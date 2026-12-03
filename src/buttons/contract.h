struct mkd_buttons_vp_contract {
	Method layout, layout_anim, update_layer, update_subviews;
	Method update_subviews_anim, remove_subviews, has_subviews;
	Method button_cell;
};
int mkd_buttons_update_matches(Method m);
Method mkd_buttons_update_method(void);
int mkd_buttons_vp_named_contract(const char *n,
                                   struct mkd_buttons_vp_contract *o);
int mkd_buttons_vp_contract(struct mkd_buttons_vp_contract *o);
