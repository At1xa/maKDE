/* Requires CoreGraphics/CGGeometry.h; objc/runtime.h for mak4_popup_content.
 */
struct PopupMargin {
	double top, left, bottom, right;
};

static inline double
popup_edge_top(double edge, int toppanel, double height, double margin)
{
	return toppanel ? edge + margin : edge + height - margin;
}

static inline void
popup_backdrop_extend(CGRect raw_b, CGPoint raw_p, CGPoint anchor, double ext,
                      int y_up, CGRect *out_b, CGPoint *out_p)
{
	*out_b = raw_b, out_b->size.height += ext;
	*out_p = raw_p,
	out_p->y += y_up ? ext * anchor.y : -ext * (1.0 - anchor.y);
}

static inline double
popup_top_pad_target(int is_bento, double orig_top)
{
	double want = is_bento ? 182.0 : 32.0;
	return orig_top < want ? want : orig_top;
}

CGPoint popup_place(CGRect slot, double edge, CGRect screen, CGSize size,
                    struct PopupMargin margin, double spacing);
#ifdef _OBJC_RUNTIME_H
struct PopupMargin mak4_popup_content(id window, int *ready);
#endif
