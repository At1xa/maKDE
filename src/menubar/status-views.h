#ifndef MAK4_STATUS_VIEWS_H
#define MAK4_STATUS_VIEWS_H

/* Requires AppKit/AppKit.h. */

/* What the status runtime knows about its converted (windowless) items. */
struct StatusViewCalls {
	/* The converted item root holding view, and its panel slot; nil if none. */
	NSView *(*root)(NSView *view, NSRect *slot);
	/* view's item needs a new render. */
	void (*mark)(NSView *root);
};

#ifdef __cplusplus
extern "C" {
#endif
void mak4_status_views_hook(const struct StatusViewCalls *calls);
int mak4_status_views_hooked(void);
void mak4_status_views_unhook(void);
/* The runtime's own render focuses views into their surface itself. */
void mak4_status_views_rendering(int rendering);
/* root's slot moved: its popover anchor follows. */
void mak4_status_views_slot(NSView *root, NSRect slot);
#ifdef __cplusplus
}
#endif
#endif
