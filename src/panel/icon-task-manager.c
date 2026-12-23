#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <ImageIO/ImageIO.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../dock/frame.h"
#include "../image.h"
#include "../lru.h"
#include "../menubar/panel-geometry.h"
#include "../menubar/popup-anchor.h"
#include "../menubar/popup-place.h"
#include "../menubar/surface.h"
#include "../raster-cache.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../text-line.h"
#include "dock-items.h"
#include "dock-menu-icons.h"
#include "icon-highlight.h"
#include "icon-task-manager.h"
#include "view-util.h"

/* Event modifier flags: Control opens the menu, Command alone asks
 * the model for its alternate action. */
#define CONTROL_KEY_MASK (1UL << 18)
#define OPTION_COMMAND_MASK (3UL << 19)
#define COMMAND_KEY_MASK (1UL << 20)

extern id NSAccessibilityGroupRole;
extern const id kCAGravityResize, kCAFilterLanczos;

typedef void (^ErrorHandler)(id);
#include "task-manager-internal.h"

/* Field by field: the padding after valid holds no defined value. */
static int
frame_key_equal(const struct frame_key *a, const struct frame_key *b)
{
	return a->valid && b->valid &&
	       a->artwork_revision == b->artwork_revision &&
	       a->state == b->state && a->top == b->top &&
	       a->width == b->width && a->height == b->height &&
	       a->scale == b->scale;
}

struct task_applet {
	struct badge_colors colors;
	id model, buttons, ordered_buttons, assets_dir, items, active_pid,
		finder_icon, finder_icon_dir;
	struct task_artwork *artwork;
	mkd_wbox weak;
	uint64_t artwork_revision, mirror_rev;
	size_t task_count;
	int has_launcher, top, icon_spacing, show_badges, show_tooltips,
		middle_click_action;
	CGFloat rendering_scale, launcher_inset;
	ErrorHandler activation_failed;
	BOOL (^popup_open)(id, double);
	void (^popup_prepare)(id);
};

/* Per-applet sizes shared by each button's layout. */
struct layout_metrics {
	double height, width, scale, icon_size;
	CGRect icon_box;
};

static Class task_button_type, task_applet_type;
static ptrdiff_t task_button_offset, task_applet_offset;

static inline struct task_button *
button_data(id button)
{
	return mkd_class_data(button, task_button_offset);
}

static inline struct task_applet *
applet_data(id applet)
{
	return mkd_class_data(applet, task_applet_offset);
}

static int
is_finder(id item)
{
	return mkd_eq(mkd_get(item, "bundleIdentifier"),
	               (id)CFSTR("com.apple.finder"));
}

static int
is_item_active(const struct task_applet *s, id item)
{
	if (!s->active_pid)
		return mkd_flag(mkd_get(item, "active"));
	return MSG(int, s->active_pid, "intValue") > 0 &&
	       mkd_has(mkd_get(item, "pids"), s->active_pid);
}

static id
button_init_with_frame(id self, SEL cmd, CGRect frame)
{
	id cell;

	if (!(self = MSUPER1(id, self, CLS("NSButton"), cmd, CGRect, frame)))
		return 0;
	MV1(self, "setWantsLayer:", BOOL, YES);
	MV1(self, "setBordered:", BOOL, NO);
	MV1(self, "setLayerContentsRedrawPolicy:", long, 1);
	MV1(self, "setFocusRingType:", size_t, 1);
	MV1(self, "setTitle:", id, STR(""));
	MV1(self, "setImage:", id, 0);
	if ((cell = MID(self, "cell")))
		MV1(cell, "setHighlightsBy:", size_t, 0);
	return self;
}

static void
button_dealloc(id self, SEL cmd)
{
	struct task_button *b = button_data(self);
	id *fields[9] = { &b->item_id,   &b->icon_image,  &b->icon_url,
	                  &b->icon_dir,  &b->badge_value, &b->tracking_area,
	                  &b->layers[0], &b->layers[1],   &b->layers[2] };
	int i;

	objc_destroyWeak(&b->owner);
	clear_image(&b->frame_images[0]);
	clear_image(&b->frame_images[1]);
	drop_rendered(b, 1);
	badge_locale_clear(b);
	for (i = 0; i < (int)(sizeof(fields) / sizeof(*fields)); i++)
		mkd_assign(fields[i], 0);
	MSUPER(void, self, CLS("NSButton"), cmd);
}

static int
button_ensure_layers(id self)
{
	struct task_button *b = button_data(self);
	id root = MID(self, "layer");
	id layer;
	int i, created = 0;

	if (!root)
		return 0;
	for (i = 0; i < 3; i++) {
		if (b->layers[i])
			continue;
		layer = mkd_view_make_layer();
		MV1(layer, "setContentsGravity:", id, kCAGravityResize);
		MV1(layer, "setMinificationFilter:", id, kCAFilterLanczos);
		MV1(root, "addSublayer:", id, layer);
		mkd_assign(&b->layers[i], layer);
		created = 1;
	}
	return created;
}

static void
button_update_tracking_areas(id self, SEL cmd)
{
	struct task_button *b = button_data(self);

	if (!b->tracking_area)
		mkd_assign(&b->tracking_area,
		           mkd_view_add_tracking_area(self, CGRectZero,
		                                      0x281UL, 0));
	MSUPER(void, self, CLS("NSButton"), cmd);
}

static void
layer_slot_update(id sub, CGRect frame, CGImageRef img, CGFloat scale)
{
	BOOL hidden = !img;

	if (!CGRectEqualToRect(MRECT(sub, "frame"), frame))
		MV1(sub, "setFrame:", CGRect, frame);
	if (MID(sub, "contents") != (id)img)
		MV1(sub, "setContents:", id, (id)img);
	if (MD(sub, "contentsScale") != scale)
		MV1(sub, "setContentsScale:", CGFloat, scale);
	if (MB(sub, "isHidden") != hidden)
		MV1(sub, "setHidden:", BOOL, hidden);
}

static void
button_update_layer(id self, SEL cmd)
{
	struct task_button *b = button_data(self);
	CGFloat scale = button_scale(b);
	const struct badge *badge;
	CGImageRef images[3];
	CGRect frames[3];
	int i, hl = b->hovered || b->menu_open;

	(void)cmd;
	if (b->cache_trim_gen != task_cache_trim_gen && !hl) {
		clear_image(&b->frame_images[1]);
		clear_image(&b->icon_images[1]);
		b->cache_trim_gen = task_cache_trim_gen;
	}
	/* Resolve badge before icon so badge changes cannot free images[1]. */
	badge = button_badge(b);
	images[0] = b->frame_images[hl];
	images[1] = button_icon_image(b, hl);
	images[2] = badge->line ? button_badge_image(b) : 0;
	frames[0] = mkd_bounds(self);
	frames[1] = b->icon_rect;
	frames[2] = b->badge_frame;
	button_ensure_layers(self);
	mkd_tx_begin();
	for (i = 0; i < 3; i++) {
		if (!b->layers[i])
			continue;
		layer_slot_update(b->layers[i], frames[i], images[i], scale);
	}
	mkd_tx_commit();
}

static int
is_task_button(id button)
{
	return button && task_button_type &&
	       MSG1(BOOL, button, "isKindOfClass:", id, (id)task_button_type);
}

id
mkd_icon_task_button_popup(id btn, struct mkd_popup_anchor *anchor_out)
{
	struct task_button *b;
	id owner, win, screen = nil, number, model, menu = nil;
	uint32_t display = 0;

	if (!is_task_button(btn))
		return 0;
	b = button_data(btn);
	if (!(owner = objc_loadWeakRetained(&b->owner)))
		return 0;
	model = applet_data(owner)->model;
	win = MID(btn, "window");
	if (win)
		screen = MID(win, "screen");
	if (screen && (number = mkd_get(MID(screen, "deviceDescription"),
	                                 "NSScreenNumber")))
		display = MSG(unsigned int, number, "unsignedIntValue");
	if (model && display &&
	    mkd_responds(model, "contextMenuForItem:displayID:"))
		menu = MSG2(id, model, "contextMenuForItem:displayID:", id,
		            b->item_id, uint32_t, display);
	else if (model)
		menu = MSG1(id, model, "contextMenuForItem:", id, b->item_id);
	if (menu &&
	    (!ML(menu, "numberOfItems") ||
	     (anchor_out && !mkd_popup_view_anchor(btn, NAN, 0, anchor_out))))
		menu = nil;
	CFRelease(owner);
	return menu;
}

static void
button_run_popup_prepare(id self)
{
	struct task_button *b = button_data(self);
	id owner = objc_loadWeakRetained(&b->owner);
	void (^prepare)(id) = NULL;

	if (!owner)
		return;
	if (applet_data(owner)->popup_prepare)
		prepare = Block_copy(applet_data(owner)->popup_prepare);
	CFRelease(owner);
	if (prepare) {
		prepare(self);
		Block_release(prepare);
	}
}

static BOOL
button_show_menu(id self, id event, const char *tag)
{
	__block BOOL ok = NO;

	mkd_try_log(tag, ^{
	  struct task_button *b = button_data(self);
	  struct mkd_popup_anchor anchor;
	  id owner, menu;
	  BOOL (^open_popup)(id, double) = NULL;

	  if (!event && !MB(self, "isEnabled"))
		  return;
	  if ((owner = objc_loadWeakRetained(&b->owner))) {
		  if (applet_data(owner)->popup_open)
			  open_popup =
				  Block_copy(applet_data(owner)->popup_open);
		  CFRelease(owner);
	  }
	  if (open_popup) {
		  ok = open_popup(self, event ? MD(event, "timestamp") : 0.0);
		  Block_release(open_popup);
		  return;
	  }
	  memset(&anchor, 0, sizeof(anchor));
	  if (!(menu = mkd_icon_task_button_popup(self, &anchor)))
		  return;
	  ok = mkd_popup_menu_present_anchored(menu, &anchor) != 0;
	});
	return ok;
}

/* Run fn with next as the pending modifiers, then leave rest. */
static void
button_with_modifiers(struct task_button *b, size_t next, size_t rest,
                      void (^fn)(void))
{
	b->pending_modifiers = next;
	mkd_try_rethrow(fn, ^{
	  b->pending_modifiers = rest;
	});
}

static BOOL
button_accessibility_show_menu(id self, SEL cmd)
{
	(void)cmd;
	return button_show_menu(self, 0, "task accessibilityPerformShowMenu");
}

static BOOL
button_accessibility_press(id self, SEL cmd)
{
	struct task_button *b = button_data(self);
	__block BOOL ok = NO;

	(void)cmd;
	if (!MB(self, "isEnabled"))
		return NO;
	button_run_popup_prepare(self);
	button_with_modifiers(b, 0, b->pending_modifiers, ^{
	  ok = MSG2(BOOL, self, "sendAction:to:", SEL,
		    MSG(SEL, self, "action"), id, MID(self, "target"));
	});
	return ok;
}

static BOOL
button_is_accessibility_selected(id self, SEL cmd)
{
	(void)cmd;
	return button_data(self)->active != 0;
}

static CGRect
button_icon_rect(id self, SEL cmd)
{
	(void)cmd;
	return button_data(self)->icon_rect;
}

static void
button_layout(id self, SEL cmd)
{
	(void)cmd;
	if (button_ensure_layers(self))
		MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
button_detach(id button)
{
	button_data(button)->menu_open = 0;
	MV1(button, "setEnabled:", BOOL, NO);
	MV1(button, "setTarget:", id, 0);
	MV1(button, "setAction:", SEL, 0);
}

static void
button_set_icon_source(id button, id img, id dir, id url)
{
	struct task_button *b = button_data(button);

	if (b->icon_image == img && objects_equal(b->icon_dir, dir) &&
	    objects_equal(b->icon_url, url))
		return;
	mkd_assign(&b->icon_image, img);
	mkd_assign_copy(&b->icon_dir, dir);
	mkd_assign_copy(&b->icon_url, url);
	clear_image(&b->icon_images[0]);
	clear_image(&b->icon_images[1]);
	MV1(button, "setNeedsDisplay:", BOOL, YES);
}

static void
button_set_badge_value(id button, id value)
{
	struct task_button *b = button_data(button);

	if (value == b->badge_value ||
	    (value && mkd_eq(value, b->badge_value)))
		return;
	mkd_assign_copy(&b->badge_value, value);
	drop_rendered(b, 0);
	MV1(button, "setNeedsDisplay:", BOOL, YES);
}

static void
button_set_icon_image(id self, SEL cmd, id img)
{
	(void)cmd;
	button_set_icon_source(self, img, 0, 0);
}

static void
button_set_badge_text(id self, SEL cmd, id text)
{
	(void)cmd;
	button_set_badge_value(self, text);
}

static void applet_middle_click_task(id self, id button);

static void
button_right_mouse_down(id self, SEL cmd, id event)
{
	(void)cmd;
	button_show_menu(self, event, "task rightMouseDown");
}

static void
button_other_mouse_down(id self, SEL cmd, id event)
{
	id owner;

	(void)cmd;
	if (!event || ML(event, "buttonNumber") != 2) {
		MSUPER1(void, self, CLS("NSButton"),
		        MKD_SEL("otherMouseDown:"), id, event);
		return;
	}
	button_run_popup_prepare(self);
	if ((owner = objc_loadWeakRetained(&button_data(self)->owner))) {
		applet_middle_click_task(owner, self);
		CFRelease(owner);
	}
}

static void
button_ensure_hover_frame(id self)
{
	struct task_button *b = button_data(self);
	const struct frame_key *key = &b->frame_key;
	id owner;

	if (b->cache_trim_gen != task_cache_trim_gen) {
		clear_image(&b->frame_images[1]);
		clear_image(&b->icon_images[1]);
		b->cache_trim_gen = task_cache_trim_gen;
	}
	if (!b->frame_images[1] && key->valid && key->state < ARTWORK_STATES &&
	    (owner = objc_loadWeakRetained(&b->owner))) {
		b->frame_images[1] = artwork_image(
			applet_data(owner)->artwork, key->top, key->state, 1,
			key->width, key->height, key->scale);
		CFRelease(owner);
	}
}

static void
button_mouse_entered(id self, SEL cmd, id event)
{
	struct task_button *b = button_data(self);

	(void)cmd;
	(void)event;
	if (b->hovered)
		return;
	b->hovered = 1;
	button_ensure_hover_frame(self);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
button_mouse_exited(id self, SEL cmd, id event)
{
	struct task_button *b = button_data(self);

	(void)cmd;
	(void)event;
	if (!b->hovered)
		return;
	b->hovered = 0;
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
button_super_with_modifiers(id self, SEL cmd, id event, size_t next,
                            size_t rest)
{
	button_with_modifiers(button_data(self), next, rest, ^{
	  MSUPER1(void, self, CLS("NSButton"), cmd, id, event);
	});
}

static void
button_mouse_down(id self, SEL cmd, id event)
{
	size_t mods = MSG(size_t, event, "modifierFlags");

	if (mods & CONTROL_KEY_MASK) {
		button_show_menu(self, event, "task rightMouseDown");
		return;
	}
	button_run_popup_prepare(self);
	button_super_with_modifiers(self, cmd, event, mods, 0);
}

static void
button_perform_click(id self, SEL cmd, id sender)
{
	button_super_with_modifiers(self, cmd, sender, 0,
	                            button_data(self)->pending_modifiers);
}

static void
button_sync_colors(id button, const struct badge_colors *colors)
{
	struct task_button *b = button_data(button);

	if (!memcmp(&b->colors, colors, sizeof(*colors)))
		return;
	b->colors = *colors;
	drop_rendered(b, 1);
	MV1(button, "setNeedsDisplay:", BOOL, YES);
}

static void
button_set_string_if_changed(id button, SEL getter, SEL setter, id value)
{
	id current = MSG_SEL(id, button, getter);

	if (current != value && !mkd_eq(current, value))
		MSG1_SEL(void, button, setter, id, value);
}

Class
mkd_icon_task_button_class(void)
{
	static const struct mkd_method_desc methods[] = {
		{ "initWithFrame:", (IMP)button_init_with_frame, NULL },
		{ "dealloc", (IMP)button_dealloc, NULL },
		{ "iconRect", (IMP)button_icon_rect, MKD_ENC_RECT "@:" },
		{ "setIconImage:", (IMP)button_set_icon_image, "v@:@" },
		{ "setBadgeText:", (IMP)button_set_badge_text, "v@:@" },
		{ "mouseEntered:", (IMP)button_mouse_entered, "v@:@" },
		{ "mouseExited:", (IMP)button_mouse_exited, "v@:@" },
		{ "mouseDown:", (IMP)button_mouse_down, "v@:@" },
		{ "performClick:", (IMP)button_perform_click, "v@:@" },
		{ "rightMouseDown:", (IMP)button_right_mouse_down, "v@:@" },
		{ "otherMouseDown:", (IMP)button_other_mouse_down, "v@:@" },
		{ "updateTrackingAreas", (IMP)button_update_tracking_areas,
		  NULL },
		{ "isFlipped", (IMP)mkd_view_return_yes, "B@:" },
		{ "wantsUpdateLayer", (IMP)mkd_view_return_yes, "B@:" },
		{ "isOpaque", (IMP)mkd_view_return_no, "B@:" },
		{ "isAccessibilitySelected",
		  (IMP)button_is_accessibility_selected, "B@:" },
		{ "layout", (IMP)button_layout, NULL },
		{ "updateLayer", (IMP)button_update_layer, NULL },
		{ "acceptsFirstMouse:", (IMP)mkd_view_accepts_first_mouse,
		  NULL },
		{ "accessibilityPerformShowMenu",
		  (IMP)button_accessibility_show_menu, "B@:" },
		{ "accessibilityPerformPress", (IMP)button_accessibility_press,
		  "B@:" }
	};

	if (!task_button_type)
		task_button_type =
			mkd_define_class("NSButton", "MKDIconTaskButton",
			                 sizeof(struct task_button), methods,
			                 sizeof(methods) / sizeof(*methods),
			                 &task_button_offset);
	return task_button_type;
}

static id
applet_init_with_assets(id self, SEL cmd, id dir, id model)
{
	struct task_applet *s;

	(void)cmd;
	if (!(self = MSUPER1(id, self, CLS("NSView"),
	                     MKD_SEL("initWithFrame:"), CGRect,
	                     CGRectMake(0, 0, 0, 24))))
		return 0;
	mkd_view_enable_layer(self);
	s = applet_data(self);
	s->weak = mkd_wbox_new(self);
	s->colors = load_badge_colors(0);
	s->top = 1;
	s->show_badges = 1;
	s->show_tooltips = 1;
	s->middle_click_action = 1;
	s->artwork = artwork_open(mkd_fsrep(dir), s->top);
	mkd_assign_copy(&s->assets_dir, dir);
	mkd_assign(&s->model, model);
	s->buttons = MC("NSMutableDictionary", "new");
	mkd_assign(&s->items, MC("NSArray", "array"));
	MV1(self, "setAccessibilityRole:", id, NSAccessibilityGroupRole);
	MV1(self, "setAccessibilityLabel:", id, STR("Applications"));
	return self;
}

static id
applet_button_for_item(struct task_applet *s, id item)
{
	id key = mkd_get(item, "id");

	return key ? MSG1(id, s->buttons, "objectForKey:", id, key) : 0;
}

static void
button_sync_icon(id button, id item, id finder_icon, id finder_icon_dir)
{
	id url = mkd_get(item, "url");
	int finder = is_finder(item);

	if (!url)
		url = STR("");
	if (finder && finder_icon)
		button_set_icon_source(button, finder_icon, 0, 0);
	else if (finder && finder_icon_dir)
		button_set_icon_source(button, 0, finder_icon_dir, url);
	else
		button_set_icon_source(button, 0, 0, url);
}

static void
applet_sync_finder_icons(struct task_applet *s)
{
	size_t i, n = mkd_count(s->items);
	id item, button;

	for (i = 0; i < n; i++) {
		item = mkd_at(s->items, i);
		if (is_finder(item) &&
		    (button = applet_button_for_item(s, item)))
			button_sync_icon(button, item, s->finder_icon,
			                 s->finder_icon_dir);
	}
	s->mirror_rev++;
}

static id
applet_assets_directory(id self, SEL cmd)
{
	(void)cmd;
	return applet_data(self)->assets_dir;
}

static id
applet_items(id self, SEL cmd)
{
	(void)cmd;
	return applet_data(self)->items;
}

static id
applet_task_buttons(id self, SEL cmd)
{
	struct task_applet *s = applet_data(self);

	(void)cmd;
	return s->ordered_buttons ? s->ordered_buttons :
	                            MC("NSArray", "array");
}

static void
applet_set_launcher_inset(id self, SEL cmd, CGFloat inset)
{
	struct task_applet *s = applet_data(self);

	(void)cmd;
	if (s->launcher_inset == inset)
		return;
	s->launcher_inset = inset;
	MV(self, "invalidateIntrinsicContentSize");
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static void
applet_set_rendering_scale(id self, SEL cmd, CGFloat scale)
{
	struct task_applet *s = applet_data(self);

	(void)cmd;
	if ((scale != 0 && scale != 1 && scale != 2) ||
	    s->rendering_scale == scale)
		return;
	s->rendering_scale = scale;
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static void
applet_reload_artwork(id self, id dir, int top)
{
	struct task_applet *s = applet_data(self);
	struct task_artwork *artwork = artwork_open(mkd_fsrep(dir), top);

	s->top = top;
	if (dir != s->assets_dir)
		mkd_assign_copy(&s->assets_dir, dir);
	artwork_close(s->artwork);
	s->artwork = artwork;
	s->artwork_revision++;
	s->mirror_rev++;
	MV(self, "invalidateIntrinsicContentSize");
	MV1(self, "setNeedsLayout:", BOOL, YES);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
applet_set_top_edge(id self, SEL cmd, BOOL top)
{
	struct task_applet *s = applet_data(self);

	(void)cmd;
	if (s->top != (top != 0))
		applet_reload_artwork(self, s->assets_dir, top != 0);
}

static void
applet_set_frame_size(id self, SEL cmd, CGSize size)
{
	MSUPER1(void, self, CLS("NSView"), cmd, CGSize, size);
	MV(self, "invalidateIntrinsicContentSize");
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static id
applet_create_button(id self, id item_id)
{
	struct task_applet *s = applet_data(self);
	Class type = mkd_icon_task_button_class();
	id button;

	if (!type)
		return 0;
	button = MSG1(id, MID((id)type, "alloc"), "initWithFrame:", CGRect,
	              CGRectZero);
	mkd_assign_copy(&button_data(button)->item_id, item_id);
	objc_initWeak(&button_data(button)->owner, self);
	MV1(button, "setTarget:", id, self);
	MV1(button, "setAction:", SEL, MKD_SEL("openTask:"));
	mkd_set(s->buttons, item_id, button);
	MV1(self, "addSubview:", id, button);
	CFRelease(button);
	return button;
}

static void
applet_set_items(id self, SEL cmd, id items)
{
	struct task_applet *s = applet_data(self);
	id keep, keys, item, role, item_id, button, label, ordered;
	size_t i, n;

	(void)cmd;
	if (s->items && mkd_eq(s->items, items))
		return;
	mkd_assign_copy(&s->items, items);
	s->has_launcher = 0;
	s->task_count = 0;
	keep = MC("NSMutableSet", "new");
	ordered = mkd_arr();
	n = mkd_count(s->items);
	for (i = 0; i < n; i++) {
		item = mkd_at(s->items, i);
		if (is_finder(item))
			s->has_launcher = 1;
		else
			s->task_count++;
		if ((role = mkd_get(item, "role")) &&
		    mkd_eq(role, (id)CFSTR("spacer")))
			continue;
		item_id = mkd_get(item, "id");
		mkd_add(keep, item_id);
		if (!(button = MSG1(id, s->buttons, "objectForKey:", id,
		                    item_id)) &&
		    !(button = applet_create_button(self, item_id)))
			continue;
		button_set_badge_value(
			button, s->show_badges ? mkd_get(item, "badge") : nil);
		button_sync_colors(button, &s->colors);
		button_data(button)->active = is_item_active(s, item);
		label = mkd_get(item, "label");
		button_set_string_if_changed(
			button, MKD_SEL("accessibilityLabel"),
			MKD_SEL("setAccessibilityLabel:"), label);
		button_set_string_if_changed(button, MKD_SEL("toolTip"),
		                             MKD_SEL("setToolTip:"),
		                             s->show_tooltips ? label : nil);
		button_sync_icon(button, item, s->finder_icon,
		                 s->finder_icon_dir);
		mkd_add(ordered, button);
	}
	keys = mkd_copy(MID(s->buttons, "allKeys"));
	n = mkd_count(keys);
	for (i = 0; i < n; i++) {
		item_id = mkd_at(keys, i);
		if (mkd_has(keep, item_id))
			continue;
		button = MSG1(id, s->buttons, "objectForKey:", id, item_id);
		button_detach(button);
		MV(button, "removeFromSuperview");
		mkd_del(s->buttons, item_id);
	}
	CFRelease(keys);
	CFRelease(keep);
	mkd_assign_copy(&s->ordered_buttons, ordered);
	s->mirror_rev++;
	MV(self, "invalidateIntrinsicContentSize");
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static void
applet_set_activation_failed(id self, SEL cmd, id handler)
{
	(void)cmd;
	mkd_assign_block(&applet_data(self)->activation_failed, handler);
}

static void
applet_set_popup_open(id self, SEL cmd, id handler)
{
	(void)cmd;
	mkd_assign_block(&applet_data(self)->popup_open, handler);
}

static void
applet_set_popup_prepare(id self, SEL cmd, id handler)
{
	(void)cmd;
	mkd_assign_block(&applet_data(self)->popup_prepare, handler);
}

static void
applet_set_menu_open_button(id self, SEL cmd, id button)
{
	struct task_applet *s = applet_data(self);
	size_t i, n = mkd_count(s->ordered_buttons);

	(void)cmd;
	for (i = 0; i < n; i++) {
		id btn = mkd_at(s->ordered_buttons, i);
		struct task_button *b = button_data(btn);
		int open = btn == button;

		if (b->menu_open == open)
			continue;
		b->menu_open = open;
		if (open)
			button_ensure_hover_frame(btn);
		MV1(btn, "setNeedsDisplay:", BOOL, YES);
	}
}

static void
applet_set_assets_directory(id self, SEL cmd, id dir)
{
	struct task_applet *s = applet_data(self);

	(void)cmd;
	if (!s->assets_dir || !mkd_eq(s->assets_dir, dir))
		applet_reload_artwork(self, dir, s->top);
}

static void
applet_set_assets_dir_top_edge(id self, SEL cmd, id dir, BOOL top)
{
	struct task_applet *s = applet_data(self);
	int t = top != 0;

	(void)cmd;
	if (!s->assets_dir || !mkd_eq(s->assets_dir, dir) || s->top != t)
		applet_reload_artwork(self, dir, t);
}

static void
applet_set_active_pid(id self, SEL cmd, id pid)
{
	struct task_applet *s = applet_data(self);
	size_t i, n;
	id item, button;

	(void)cmd;
	if (s->active_pid == pid ||
	    (s->active_pid && mkd_eq(s->active_pid, pid)))
		return;
	mkd_assign_copy(&s->active_pid, pid);
	n = mkd_count(s->items);
	for (i = 0; i < n; i++) {
		item = mkd_at(s->items, i);
		if ((button = applet_button_for_item(s, item)))
			button_data(button)->active = is_item_active(s, item);
	}
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static void
applet_set_finder_icon(id self, SEL cmd, id icon)
{
	struct task_applet *s = applet_data(self);

	(void)cmd;
	mkd_assign(&s->finder_icon, icon);
	applet_sync_finder_icons(s);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
applet_set_finder_icon_directory(id self, SEL cmd, id dir)
{
	struct task_applet *s = applet_data(self);

	(void)cmd;
	if (objects_equal(s->finder_icon_dir, dir))
		return;
	mkd_assign_copy(&s->finder_icon_dir, dir);
	applet_sync_finder_icons(s);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
applet_sync_item_props(struct task_applet *s)
{
	size_t i, n = mkd_count(s->items);

	for (i = 0; i < n; i++) {
		id item = mkd_at(s->items, i);
		id button = applet_button_for_item(s, item);
		id label;

		if (!button)
			continue;
		button_set_badge_value(
			button, s->show_badges ? mkd_get(item, "badge") : nil);
		label = mkd_get(item, "label");
		button_set_string_if_changed(button, MKD_SEL("toolTip"),
		                             MKD_SEL("setToolTip:"),
		                             s->show_tooltips ? label : nil);
	}
}

static void
applet_set_icon_spacing(id self, SEL cmd, int spacing)
{
	struct task_applet *s = applet_data(self);
	int v = spacing < 0 ? 0 : (spacing > 2 ? 2 : spacing);

	(void)cmd;
	if (s->icon_spacing == v)
		return;
	s->icon_spacing = v;
	MV(self, "invalidateIntrinsicContentSize");
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static void
applet_set_show_badges(id self, SEL cmd, BOOL on)
{
	struct task_applet *s = applet_data(self);
	int v = on != 0;

	(void)cmd;
	if (s->show_badges == v)
		return;
	s->show_badges = v;
	s->mirror_rev++;
	applet_sync_item_props(s);
}

static void
applet_set_show_tooltips(id self, SEL cmd, BOOL on)
{
	struct task_applet *s = applet_data(self);
	int v = on != 0;

	(void)cmd;
	if (s->show_tooltips == v)
		return;
	s->show_tooltips = v;
	applet_sync_item_props(s);
}

static void
applet_set_middle_click_action(id self, SEL cmd, int action)
{
	struct task_applet *s = applet_data(self);

	(void)cmd;
	s->middle_click_action = action >= 0 && action <= 3 ? action : 1;
}

static double
applet_task_gap(const struct task_applet *s)
{
	if (s->icon_spacing <= 0)
		return 0.0;
	return (double)(s->icon_spacing > 2 ? 2 : s->icon_spacing) * 4.0;
}

static void
applet_set_colors_file(id self, SEL cmd, id path)
{
	struct task_applet *s = applet_data(self);
	size_t i, n;
	id buttons;

	(void)cmd;
	s->colors = load_badge_colors(mkd_fsrep(path));
	buttons = MID(s->buttons, "allValues");
	n = mkd_count(buttons);
	for (i = 0; i < n; i++)
		button_sync_colors(mkd_at(buttons, i), &s->colors);
	s->mirror_rev++;
}

/* Width of the launcher slot plus its gap, or 0 without a launcher. */
static double
applet_launcher_width(id self)
{
	struct task_applet *s = applet_data(self);
	double h = mkd_bounds(self).size.height;
	double slot;
	double width;
	struct insets m;

	if (!s->has_launcher)
		return 0;
	slot = fmax(0, h - fmax(0, s->launcher_inset) * 2);
	if (s->artwork) {
		m = artwork_margins(s->artwork, s->top);
		width = frame_width(h, m);
		slot = fmax(slot, icon_box(width, h, width, m).size.width);
	}
	return slot + 4;
}

static CGSize
applet_intrinsic_content_size(id self, SEL cmd)
{
	struct task_applet *s = applet_data(self);
	double h = mkd_bounds(self).size.height;
	double width = 0;

	(void)cmd;
	if (s->artwork) {
		double gap = applet_task_gap(s);
		double total_gap = s->task_count > 1 ?
		                           gap * (double)(s->task_count - 1) :
		                           0.0;

		width = applet_launcher_width(self) +
		        frame_width(h, artwork_margins(s->artwork, s->top)) *
		                (double)s->task_count +
		        total_gap;
	}
	return CGSizeMake(width, h);
}

static CGFloat
applet_rendering_scale(id self, SEL cmd)
{
	(void)cmd;
	return applet_data(self)->rendering_scale;
}

static CGFloat
applet_minimum_content_width(id self, SEL cmd)
{
	struct task_applet *s = applet_data(self);
	double h, height, available;
	struct insets m;

	(void)cmd;
	h = mkd_bounds(self).size.height;
	height = fmin(h, 48);
	if (!s->artwork || height <= 0)
		return 0;
	m = artwork_margins(s->artwork, s->top);
	available = height - m.top - m.bottom;
	{
		double gap = applet_task_gap(s);
		double total_gap = s->task_count > 1 ?
		                           gap * (double)(s->task_count - 1) :
		                           0.0;

		return applet_launcher_width(self) +
		       fmax(0, height + m.left + m.right -
		                       minimum_margin(m.top, available) -
		                       minimum_margin(m.bottom, available)) *
		               (double)s->task_count +
		       total_gap;
	}
}

static unsigned
item_frame_state(id item, int active, int finder)
{
	if (finder)
		return UINT_MAX;
	if (mkd_flag(mkd_get(item, "attention")))
		return 4;
	if (!mkd_flag(mkd_get(item, "running")))
		return 0;
	if (mkd_flag(mkd_get(item, "hidden")) ||
	    mkd_flag(mkd_get(item, "minimized")))
		return 3;
	if (active)
		return 2;
	return 1;
}

static unsigned
button_frame_state(const struct task_button *b, id item, int finder)
{
	return item_frame_state(item, b->active, finder);
}

static void
applet_layout_button(struct task_applet *s, const struct layout_metrics *lm,
                     id button, id item, int finder, double x, double slot)
{
	struct task_button *b = button_data(button);
	double h = lm->height;
	double offset = finder ? (slot - lm->width) / 2 : 0;
	unsigned state = button_frame_state(b, item, finder);
	struct frame_key key = {
		s->artwork_revision, state, s->top, 1, slot, h, lm->scale
	};
	/* Native icons paint about four fifths of the Dock canvas. */
	double side = finder ? lm->icon_size :
	                       fmin(round(lm->icon_size * 1.25),
	                            floor(fmin(slot, h)));
	CGRect icon_rect =
		CGRectMake((slot - side) / 2,
		           fmin(h - side, fmax(0, CGRectGetMidY(lm->icon_box) -
		                                          side / 2)),
		           side, side);
	CGRect box = CGRectOffset(lm->icon_box, offset, 0);

	if (!CGRectEqualToRect(mkd_frame(button), CGRectMake(x, 0, slot, h))) {
		mkd_setframe(button, CGRectMake(x, 0, slot, h));
		s->mirror_rev++;
	}
	if (!frame_key_equal(&b->frame_key, &key)) {
		clear_image(&b->frame_images[0]);
		clear_image(&b->frame_images[1]);
		if (!finder) {
			b->frame_images[0] =
				artwork_image(s->artwork, s->top, state, 0,
				              slot, h, lm->scale);
			if (b->hovered || b->menu_open)
				b->frame_images[1] = artwork_image(
					s->artwork, s->top, state, 1, slot, h,
					lm->scale);
		}
		b->frame_key = key;
		s->mirror_rev++;
		MV1(button, "setNeedsDisplay:", BOOL, YES);
	}
	if (!CGRectEqualToRect(b->icon_box, box) ||
	    !CGRectEqualToRect(b->icon_rect, icon_rect)) {
		b->icon_box = box;
		b->icon_rect = icon_rect;
		drop_rendered(b, 1);
		s->mirror_rev++;
		MV1(button, "setNeedsDisplay:", BOOL, YES);
	}
	if (b->scale != lm->scale) {
		b->scale = lm->scale;
		drop_rendered(b, 0);
		s->mirror_rev++;
		MV1(button, "setNeedsDisplay:", BOOL, YES);
	}
}

static void
applet_layout(id self, SEL cmd)
{
	struct task_applet *s = applet_data(self);
	struct layout_metrics lm;
	struct insets m;
	CGRect bounds = mkd_bounds(self);
	double x = 0, launcher, slot, gap, total_gap;
	size_t i, n;
	id item, button;
	int finder;

	MSUPER(void, self, CLS("NSView"), cmd);
	lm.height = bounds.size.height;
	if (!s->artwork || lm.height <= 0)
		return;
	m = artwork_margins(s->artwork, s->top);
	lm.width = frame_width(lm.height, m);
	launcher = applet_launcher_width(self);
	gap = applet_task_gap(s);
	total_gap =
		s->task_count > 1 ? gap * (double)(s->task_count - 1) : 0.0;
	if (s->task_count)
		lm.width =
			fmin(lm.width, fmax(0, bounds.size.width - launcher -
			                               total_gap) /
			                       (double)s->task_count);
	lm.scale = mkd_backing_scale(self, s->rendering_scale);
	if (lm.scale != 1 && lm.scale != 2)
		lm.scale = 2;
	lm.icon_box = icon_box(lm.width, lm.height, lm.width, m);
	lm.icon_size = task_icon_size(lm.icon_box);
	n = mkd_count(s->items);
	for (i = 0; i < n; i++) {
		item = mkd_at(s->items, i);
		button = applet_button_for_item(s, item);
		finder = is_finder(item);
		slot = finder ? launcher - 4 : lm.width;
		if (button)
			applet_layout_button(s, &lm, button, item, finder, x,
			                     slot);
		x += finder ? launcher : lm.width + gap;
	}
}

static void
applet_middle_click_task(id self, id button)
{
	struct task_applet *s = applet_data(self);
	id item_id = button_data(button)->item_id;
	MKDDockAction act;
	mkd_wbox weak = s->weak;
	ErrorHandler completion;

	if (!item_id ||
	    MSG1(id, s->buttons, "objectForKey:", id, item_id) != button ||
	    !s->model || s->middle_click_action <= 0)
		return;
	switch (s->middle_click_action) {
	case 1:
		act = MKDDockActionNewInstance;
		break;
	case 2:
		act = MKDDockActionClose;
		break;
	case 3:
		act = MKDDockActionToggleMinimized;
		break;
	default:
		return;
	}
	completion = ^(id err) {
	  id owner = mkd_wbox_load(weak);

	  if (err && owner && applet_data(owner)->activation_failed)
		  applet_data(owner)->activation_failed(err);
	  mkd_rel(owner);
	};
	MSG3(void, s->model, "performAction:item:completion:", size_t,
	     (size_t)act, id, item_id, ErrorHandler, completion);
}

static void
applet_open_task(id self, SEL cmd, id button)
{
	struct task_applet *s = applet_data(self);
	id item_id = button_data(button)->item_id;
	mkd_wbox weak = s->weak;
	ErrorHandler completion = ^(id err) {
	  id owner = mkd_wbox_load(weak);

	  if (err && owner && applet_data(owner)->activation_failed)
		  applet_data(owner)->activation_failed(err);
	  mkd_rel(owner);
	};

	(void)cmd;
	if (!item_id ||
	    MSG1(id, s->buttons, "objectForKey:", id, item_id) != button ||
	    !s->model)
		return;
	MSG3(void, s->model, "performAction:item:completion:", size_t,
	     (button_data(button)->pending_modifiers & OPTION_COMMAND_MASK) ==
	             COMMAND_KEY_MASK,
	     id, item_id, ErrorHandler, completion);
}

void
mkd_icon_task_button_activate(id btn, unsigned long mods)
{
	struct task_button *b;
	id owner;

	if (!is_task_button(btn) || !MB(btn, "isEnabled"))
		return;
	b = button_data(btn);
	if (!(owner = objc_loadWeakRetained(&b->owner)))
		return;
	button_with_modifiers(b, (size_t)mods, 0, ^{
	  applet_open_task(owner, NULL, btn);
	});
	CFRelease(owner);
}

static void
applet_update_layer(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
}

static void
applet_view_did_change_backing_properties(id self, SEL cmd)
{
	MSUPER(void, self, CLS("NSView"), cmd);
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static void
applet_dealloc(id self, SEL cmd)
{
	struct task_applet *s = applet_data(self);
	id buttons = s->buttons ? MID(s->buttons, "allValues") : 0;
	id *fields[8] = { &s->model,           &s->buttons,
	                  &s->ordered_buttons, &s->assets_dir,
	                  &s->items,           &s->active_pid,
	                  &s->finder_icon,     &s->finder_icon_dir };
	size_t i, n = mkd_count(buttons);

	artwork_close(s->artwork);
	s->artwork = 0;
	for (i = 0; i < n; i++)
		button_detach(mkd_at(buttons, i));
	for (i = 0; i < sizeof(fields) / sizeof(*fields); i++)
		mkd_assign(fields[i], 0);
	mkd_assign_block(&s->activation_failed, 0);
	mkd_assign_block(&s->popup_open, 0);
	mkd_assign_block(&s->popup_prepare, 0);
	if (s->weak) {
		mkd_rel((id)s->weak);
		s->weak = 0;
	}
	MSUPER(void, self, CLS("NSView"), cmd);
}

uint64_t
mkd_icon_task_manager_mirror_rev(id applet)
{
	if (!applet || !task_applet_type ||
	    !MSG1(BOOL, applet, "isKindOfClass:", id, (id)task_applet_type))
		return 0;
	return applet_data(applet)->mirror_rev;
}

void
mkd_icon_task_manager_mirror_to_layer(id applet, id container,
                                      pid_t active_pid)
{
	struct task_applet *s;
	id pid_obj, subs, item, button, sub;
	size_t i, n, need = 0, have;
	int k;

	if (!applet || !container || !task_applet_type ||
	    !MSG1(BOOL, applet, "isKindOfClass:", id, (id)task_applet_type))
		return;
	s = applet_data(applet);
	pid_obj = active_pid > 0 ? mkd_integer(active_pid) : 0;
	n = mkd_count(s->items);
	mkd_tx_begin();
	subs = MID(container, "sublayers");
	have = mkd_count(subs);
	for (i = 0; i < n; i++) {
		struct task_button *b;
		const struct badge *badge;
		CGRect bf, frames[3];
		CGImageRef images[3];
		CGFloat scale;
		int finder, active, own_frame = 0;
		unsigned state;

		item = mkd_at(s->items, i);
		if (!(button = applet_button_for_item(s, item)))
			continue;
		b = button_data(button);
		bf = mkd_frame(button);
		scale = button_scale(b);
		finder = is_finder(item);
		active = active_pid < 0 ?
		                 mkd_flag(mkd_get(item, "active")) != 0 :
		                 (pid_obj ?
		                          mkd_has(mkd_get(item, "pids"),
		                                  pid_obj) != 0 :
		                          0);
		state = item_frame_state(item, active, finder);
		if (!finder && s->artwork) {
			struct frame_key want = {
				s->artwork_revision, state,          s->top, 1,
				bf.size.width,       bf.size.height, scale
			};

			if (b->frame_images[0] &&
			    frame_key_equal(&b->frame_key, &want)) {
				images[0] = b->frame_images[0];
			} else {
				images[0] = artwork_image(
					s->artwork, s->top, state, 0,
					bf.size.width, bf.size.height, scale);
				own_frame = images[0] != 0;
			}
		} else {
			images[0] = 0;
		}
		badge = button_badge(b);
		images[1] = button_icon_image(b, 0);
		images[2] = badge->line ? button_badge_image(b) : 0;
		frames[0] = bf;
		frames[1] = CGRectMake(bf.origin.x + b->icon_rect.origin.x,
		                       bf.origin.y + bf.size.height -
		                               CGRectGetMaxY(b->icon_rect),
		                       b->icon_rect.size.width,
		                       b->icon_rect.size.height);
		frames[2] = CGRectMake(bf.origin.x + b->badge_frame.origin.x,
		                       bf.origin.y + bf.size.height -
		                               CGRectGetMaxY(b->badge_frame),
		                       b->badge_frame.size.width,
		                       b->badge_frame.size.height);
		for (k = 0; k < 3; k++) {
			if (need < have) {
				sub = mkd_at(subs, need);
			} else {
				sub = mkd_view_make_layer();
				MV1(sub, "setContentsGravity:", id,
				    kCAGravityResize);
				MV1(sub, "setMinificationFilter:", id,
				    kCAFilterLanczos);
				MV1(container, "addSublayer:", id, sub);
			}
			layer_slot_update(sub, frames[k], images[k], scale);
			need++;
		}
		if (own_frame)
			CGImageRelease(images[0]);
	}
	if (have > need) {
		while (have > need) {
			have--;
			MV(mkd_at(subs, have), "removeFromSuperlayer");
		}
	}
	mkd_tx_commit();
}

Class
mkd_icon_task_manager_class(void)
{
	static const struct mkd_method_desc methods[] = {
		{ "initWithAssets:model:", (IMP)applet_init_with_assets,
		  "@@:@@" },
		{ "isOpaque", (IMP)mkd_view_return_no, "B@:" },
		{ "wantsUpdateLayer", (IMP)mkd_view_return_yes, "B@:" },
		{ "dealloc", (IMP)applet_dealloc, "v@:" },
		{ "updateLayer", (IMP)applet_update_layer, "v@:" },
		{ "viewDidChangeBackingProperties",
		  (IMP)applet_view_did_change_backing_properties, "v@:" },
		{ "accessibilityChildren", (IMP)applet_task_buttons, "@@:" },
		{ "taskButtons", (IMP)applet_task_buttons, "@@:" },
		{ "assetsDirectory", (IMP)applet_assets_directory, "@@:" },
		{ "items", (IMP)applet_items, "@@:" },
		{ "setAssetsDirectory:", (IMP)applet_set_assets_directory,
		  "v@:@" },
		{ "setAssetsDirectory:topEdge:",
		  (IMP)applet_set_assets_dir_top_edge, "v@:@B" },
		{ "setMenuOpenButton:", (IMP)applet_set_menu_open_button,
		  "v@:@" },
		{ "setActivePID:", (IMP)applet_set_active_pid, "v@:@" },
		{ "setFinderIcon:", (IMP)applet_set_finder_icon, "v@:@" },
		{ "setFinderIconDirectory:",
		  (IMP)applet_set_finder_icon_directory, "v@:@" },
		{ "setColorsFile:", (IMP)applet_set_colors_file, "v@:@" },
		{ "setActivationFailed:", (IMP)applet_set_activation_failed,
		  "v@:@?" },
		{ "setPopupOpen:", (IMP)applet_set_popup_open, "v@:@?" },
		{ "setPopupPrepare:", (IMP)applet_set_popup_prepare, "v@:@?" },
		{ "setItems:", (IMP)applet_set_items, "v@:@" },
		{ "renderingScale", (IMP)applet_rendering_scale, "d@:" },
		{ "minimumContentWidth", (IMP)applet_minimum_content_width,
		  "d@:" },
		{ "setRenderingScale:", (IMP)applet_set_rendering_scale,
		  "v@:d" },
		{ "setLauncherInset:", (IMP)applet_set_launcher_inset,
		  "v@:d" },
		{ "setTopEdge:", (IMP)applet_set_top_edge, "v@:B" },
		{ "setIconSpacing:", (IMP)applet_set_icon_spacing, "v@:i" },
		{ "setShowBadges:", (IMP)applet_set_show_badges, "v@:B" },
		{ "setShowToolTips:", (IMP)applet_set_show_tooltips, "v@:B" },
		{ "setMiddleClickAction:", (IMP)applet_set_middle_click_action,
		  "v@:i" },
		{ "intrinsicContentSize", (IMP)applet_intrinsic_content_size,
		  NULL },
		{ "setFrameSize:", (IMP)applet_set_frame_size, NULL },
		{ "layout", (IMP)applet_layout, NULL },
		{ "openTask:", (IMP)applet_open_task, "v@:@" }
	};

	if (!task_applet_type)
		task_applet_type =
			mkd_define_class("NSView", "MKDIconTaskManager",
			                 sizeof(struct task_applet), methods,
			                 sizeof(methods) / sizeof(*methods),
			                 &task_applet_offset);
	return task_applet_type;
}
