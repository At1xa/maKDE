/* Requires CoreGraphics/CGGeometry.h; objc/runtime.h for ObjC functions. */
struct PopupMargin {
	double top, left, bottom, right;
};

enum mak4_popup_align {
	MAK4_POPUP_ALIGN_LEFT = 0,
	MAK4_POPUP_ALIGN_CENTER = 1,
};

struct mak4_popup_anchor {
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
	return spacing > 0.0 && (spacing - spacing) == 0.0 ? spacing : 0.0;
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

struct mak4_popup_layout {
	CGRect frame;
	double edge, spacing;
	int has_frame;
};

struct mak4_popup_anchor mak4_popup_slot(CGRect, CGRect, double, double);
CGPoint mak4_popup_place(const struct mak4_popup_anchor *a, CGSize size,
                         struct PopupMargin margin);
CGPoint popup_place(CGRect slot, double edge, CGRect screen, CGSize size,
                    struct PopupMargin margin, double spacing);
#if defined(_OBJC_RUNTIME_H) || defined(_OBJC_OBJC_H_) || defined(__OBJC__)
int mak4_popup_view_anchor(id, double, double, struct mak4_popup_anchor *);
struct PopupMargin mak4_popup_content(id window, int *ready);
int mak4_popup_menu_present_anchored(id menu,
                                     const struct mak4_popup_anchor *a);
void mak4_popup_layout_decode(id dict, struct mak4_popup_layout *out);
#endif
