/* Shared NSView / CALayer / NSTrackingArea boilerplate for panel views.
 * Requires ../objc.h (and CGGeometry). */
#ifndef MKD_PANEL_VIEW_UTIL_H
#define MKD_PANEL_VIEW_UTIL_H

__attribute__((unused)) static BOOL
mkd_view_return_yes(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return YES;
}

__attribute__((unused)) static BOOL
mkd_view_return_no(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return NO;
}

__attribute__((unused)) static BOOL
mkd_view_accepts_first_mouse(id self, SEL cmd, id event)
{
	(void)self;
	(void)cmd;
	(void)event;
	return YES;
}

static inline void
mkd_view_enable_layer(id view)
{
	MV1(view, "setWantsLayer:", BOOL, YES);
	MV1(view, "setLayerContentsRedrawPolicy:", long, 1);
}

static inline id
mkd_view_make_layer(void)
{
	id layer = MC("CALayer", "layer");

	MV1(layer, "setActions:", id, mkd_no_layer_actions());
	return layer;
}

static inline void
mkd_view_set_layer_image(id layer, id image, id gravity, double scale)
{
	MV1(layer, "setContents:", id, image);
	if (gravity)
		MV1(layer, "setContentsGravity:", id, gravity);
	MV1(layer, "setContentsScale:", CGFloat, scale);
}

static inline void
mkd_view_remove_own_tracking_areas(id view)
{
	id areas = MID(view, "trackingAreas"), area;
	unsigned long i, n = mkd_count(areas);

	for (i = 0; i < n; i++) {
		area = mkd_at(areas, i);
		if (MID(area, "owner") == view)
			MV1(view, "removeTrackingArea:", id, area);
	}
}

static inline id
mkd_view_add_tracking_area(id view, CGRect rect, unsigned long opts, id info)
{
	id area = MSG4(id, MID(CLS("NSTrackingArea"), "alloc"),
	               "initWithRect:options:owner:userInfo:", CGRect, rect,
	               unsigned long, opts, id, view, id, info);

	if (area) {
		MV1(view, "addTrackingArea:", id, area);
		CFRelease(area);
	}
	return area;
}

#endif
