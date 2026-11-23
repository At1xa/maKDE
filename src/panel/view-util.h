/* Shared NSView / CALayer / NSTrackingArea boilerplate for panel views.
 * Requires ../objc.h (and CGGeometry). */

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

static inline void
mkd_view_add_basic_anim(id layer, id keypath, id anim_key, id from, id to,
                        double dur, id timing)
{
	id an = MSG1(id, CLS("CABasicAnimation"), "animationWithKeyPath:", id,
	             keypath);

	if (!an)
		return;
	MV1(an, "setFromValue:", id, from);
	MV1(an, "setToValue:", id, to);
	MV1(an, "setDuration:", double, dur);
	if (timing)
		MV1(an, "setTimingFunction:", id, timing);
	MV2(layer, "addAnimation:forKey:", id, an, id, anim_key);
}
