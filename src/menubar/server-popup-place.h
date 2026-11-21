/* Requires popup-place.h and popup-anchor-shm.h. */
/* The server measures down from the main display's top. Use that same
 * origin with an upward axis while applying the panel placement rules. */
static inline CGPoint
mkd_ws_popup_place(const struct mkd_ws_popup_anchor *a, CGSize size,
                   struct PopupMargin margin)
{
	struct mkd_popup_anchor slot = { { { a->slot_x, 0 }, { 0, 0 } },
	                                 { { a->scr_x, -a->scr_y - a->scr_h },
		                           { a->scr_w, a->scr_h } },
	                                 -a->edge_cg,
	                                 a->spacing,
	                                 a->top_panel,
	                                 MKD_POPUP_ALIGN_LEFT };
	CGPoint pt = mkd_popup_place(&slot, size, margin);

	return CGPointMake(pt.x, -pt.y);
}
