#ifndef MAK4_STATUS_INPUT_H
#define MAK4_STATUS_INPUT_H

/* Requires CoreGraphics and stdint.h. */
struct mak4_status_input {
	uint64_t identity;
	unsigned long type, flags;
	CGPoint point;
	double time;
	CGFloat deltaY, deltaX;
	long clicks, button;
	unsigned keycode;
	int hasflags;
	const char *charshex;
};

/* Six legacy fields or twelve extended fields, separated by one space.
 * charshex borrows the final token; output is unchanged on failure. */
int mak4_status_input_parse(const char *, struct mak4_status_input *);

#endif
