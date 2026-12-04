/* Requires AppKit in Objective-C, or CoreGraphics, objc/runtime.h and
 * stdint.h in C. Calls use the main thread. */
#ifndef MAK4_PRESENTATION_CACHE_H
#define MAK4_PRESENTATION_CACHE_H

struct mak4_task_frame_key {
	uint64_t theme;
	unsigned state;
	int top;
	double width, height, scale;
};

struct mak4_task_frames {
	struct mak4_task_frame_key key;
	CFTypeRef images[2];
	/* Borrowed from the retained NSImage wrappers. */
	CGImageRef sources[2];
	int valid;
};

struct mak4_clock_label {
	CFStringRef date, time, label;
};

struct mak4_task_counts {
	unsigned long tasks;
	int launcher;
};

int mak4_task_frames_match(const struct mak4_task_frames *frames,
    const struct mak4_task_frame_key *key);
int mak4_task_frames_set(struct mak4_task_frames *frames,
    const struct mak4_task_frame_key *key, CGImageRef normal,
    CGImageRef hover);
void mak4_task_frames_clear(struct mak4_task_frames *frames);
void mak4_panel_clock_label_clear(struct mak4_clock_label *cache);
#ifdef __OBJC__
NSImage *mak4_task_frames_image(const struct mak4_task_frames *frames,
    int hover);
NSArray *mak4_task_button_array(NSArray *items, NSDictionary *buttons);
struct mak4_task_counts mak4_task_count_items(NSArray *items);
NSString *mak4_panel_clock_label(struct mak4_clock_label *cache,
    CFStringRef date, CFStringRef time);
#else
id mak4_task_frames_image(const struct mak4_task_frames *frames, int hover);
id mak4_task_button_array(id items, id buttons);
struct mak4_task_counts mak4_task_count_items(id items);
id mak4_panel_clock_label(struct mak4_clock_label *cache, CFStringRef date,
    CFStringRef time);
#endif

#endif
