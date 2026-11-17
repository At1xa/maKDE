/* Requires CoreGraphics/CGGeometry.h and math.h; objc/runtime.h for ObjC
 * functions. */
#define MKD_POPUP_HOLD_MS 200

struct PopupMargin {
	double top, left, bottom, right;
};

enum mkd_popup_align {
	MKD_POPUP_ALIGN_LEFT = 0,
	MKD_POPUP_ALIGN_CENTER = 1,
	MKD_POPUP_ALIGN_RIGHT = 2,
};

struct mkd_popup_anchor {
	CGRect slot;
	CGRect screen;
	double edge;
	double spacing;
	int top;
	int align;
};

static inline double
popup_spacing_clamp(double spacing)
{
	return spacing > 0.0 && isfinite(spacing) ? spacing : 0.0;
}

static inline double
popup_edge_top(double edge, int toppanel, double height, double margin,
               double spacing)
{
	double sp = popup_spacing_clamp(spacing);
	return toppanel ? edge - sp + margin : edge + sp + height - margin;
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

struct mkd_popup_layout {
	CGRect frame, tray_frame;
	double edge, spacing;
	int has_frame, has_tray_frame;
};

struct mkd_popup_anchor mkd_popup_slot(CGRect, CGRect, double, double);
/* Top left of the window in upward-positive coordinates. Only the
 * visible content, excluding shadow margins, must fit the screen. */
static inline CGPoint
mkd_popup_place(const struct mkd_popup_anchor *a, CGSize size,
                struct PopupMargin m)
{
	double x, y, edge, width, spacing, left, right, top, bottom;

	if (!a)
		return (CGPoint){ 0, 0 };
	spacing = popup_spacing_clamp(a->spacing);
	edge = a->edge;
	if (!isfinite(edge))
		edge = a->slot.origin.y + (a->top ? 0 : a->slot.size.height);
	width = fmax(0, size.width - m.left - m.right);
	x = a->slot.origin.x;
	if (a->align == MKD_POPUP_ALIGN_CENTER)
		x += (a->slot.size.width - width) / 2;
	else if (a->align == MKD_POPUP_ALIGN_RIGHT)
		x += a->slot.size.width - width;
	x = round(x);
	y = popup_edge_top(edge, a->top, size.height,
	                   a->top ? m.top : m.bottom, spacing);
	if (a->screen.size.width > 0 && a->screen.size.height > 0) {
		left = a->screen.origin.x + spacing;
		right = a->screen.origin.x + a->screen.size.width - spacing -
		        width;
		bottom = a->screen.origin.y + spacing + size.height - m.bottom;
		top = a->screen.origin.y + a->screen.size.height - spacing +
		      m.top;
		x = fmax(left, fmin(x, right));
		y = fmin(top, fmax(y, bottom));
	}
	return CGPointMake(x - m.left, y);
}

CGPoint popup_place(CGRect slot, double edge, CGRect screen, CGSize size,
                    struct PopupMargin margin, double spacing);
#if defined(_OBJC_RUNTIME_H) || defined(_OBJC_OBJC_H_) || defined(__OBJC__)
int mkd_popup_rect_anchor(id view, CGRect rect, double edge, double spacing,
                          struct mkd_popup_anchor *out);
int mkd_popup_view_anchor(id, double, double, struct mkd_popup_anchor *);
struct PopupMargin mkd_popup_content(id window, int *ready);
void mkd_popup_layout_decode(id dict, struct mkd_popup_layout *out);
#endif
