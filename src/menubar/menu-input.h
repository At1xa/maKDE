#ifndef MAK4_MENU_INPUT_H
#define MAK4_MENU_INPUT_H

/* Requires AppKit and native-events.h. Main-thread calls only. */
struct Mak4MenuInput {
	__unsafe_unretained NSArray<NSPanel *> *panels;
	__unsafe_unretained NSArray<NSView *> *views;
	__unsafe_unretained NSObject *model;
	const struct mak4_menu_sources *sources;
	int integrated;
	double height;
};

#ifdef __cplusplus
extern "C" {
#endif

void mak4_menu_input_configure(void (*read)(struct Mak4MenuInput *state));
extern const struct Mak4NativeEventCalls mak4_menu_input_events;

#ifdef __cplusplus
}
#endif
#endif
