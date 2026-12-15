#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>

#include "../objc.h"
#include "status-ax.h"
#include "status-events.h"

enum status_event_type {
	EV_LEFT_DOWN = 1,
	EV_LEFT_UP = 2,
	EV_RIGHT_DOWN = 3,
	EV_RIGHT_UP = 4,
	EV_MOUSE_MOVED = 5,
	EV_LEFT_DRAG = 6,
	EV_RIGHT_DRAG = 7,
	EV_MOUSE_ENTERED = 8,
	EV_MOUSE_EXITED = 9,
	EV_KEY_DOWN = 10,
	EV_KEY_UP = 11,
	EV_FLAGS_CHANGED = 12,
	EV_SCROLL_WHEEL = 22,
	EV_OTHER_DOWN = 25,
	EV_OTHER_UP = 26,
	EV_OTHER_DRAG = 27
};

#define EV_BIT(t) (1ULL << (t))

SEL
mkd_status_event_sel(unsigned long type)
{
	switch (type) {
	case EV_LEFT_DOWN:
		return MKD_SEL("mouseDown:");
	case EV_LEFT_UP:
		return MKD_SEL("mouseUp:");
	case EV_LEFT_DRAG:
		return MKD_SEL("mouseDragged:");
	case EV_MOUSE_MOVED:
		return MKD_SEL("mouseMoved:");
	case EV_RIGHT_DOWN:
		return MKD_SEL("rightMouseDown:");
	case EV_RIGHT_UP:
		return MKD_SEL("rightMouseUp:");
	case EV_RIGHT_DRAG:
		return MKD_SEL("rightMouseDragged:");
	case EV_OTHER_DOWN:
		return MKD_SEL("otherMouseDown:");
	case EV_OTHER_UP:
		return MKD_SEL("otherMouseUp:");
	case EV_OTHER_DRAG:
		return MKD_SEL("otherMouseDragged:");
	case EV_MOUSE_ENTERED:
		return MKD_SEL("mouseEntered:");
	case EV_MOUSE_EXITED:
		return MKD_SEL("mouseExited:");
	case EV_KEY_DOWN:
		return MKD_SEL("keyDown:");
	case EV_KEY_UP:
		return MKD_SEL("keyUp:");
	case EV_FLAGS_CHANGED:
		return MKD_SEL("flagsChanged:");
	default:
		return MKD_SEL("scrollWheel:");
	}
}

static id
decode_hex_chars(const char *hex)
{
	unsigned char out[65];
	size_t i, len = hex ? strlen(hex) : 0;
	unsigned byte;
	id s;

	if (!len || !strcmp(hex, "-") || (len % 2) || len / 2 > 64)
		return STR("");
	for (i = 0; i < len / 2; i++) {
		if (sscanf(hex + i * 2, "%2x", &byte) != 1)
			return STR("");
		out[i] = (unsigned char)byte;
	}
	out[i] = 0;
	s = MSG1(id, CLS("NSString"), "stringWithUTF8String:", const char *,
	         (const char *)out);
	return s ? s : STR("");
}

id
mkd_status_make_event(long window_number, const struct mkd_status_input *in)
{
	typedef id (*ee_fn)(id, SEL, unsigned long, CGPoint, unsigned long,
	                    double, long, id, long, long, void *);
	typedef id (*ke_fn)(id, SEL, unsigned long, CGPoint, unsigned long,
	                    double, long, id, id, id, BOOL, unsigned short);
	typedef id (*me_fn)(id, SEL, unsigned long, CGPoint, unsigned long,
	                    double, long, id, long, long, float);
	static const uint64_t MASK_EE =
		EV_BIT(EV_MOUSE_ENTERED) | EV_BIT(EV_MOUSE_EXITED);
	static const uint64_t MASK_KEY = EV_BIT(EV_KEY_DOWN) |
	                                 EV_BIT(EV_KEY_UP) |
	                                 EV_BIT(EV_FLAGS_CHANGED);
	static const uint64_t MASK_DOWN = EV_BIT(EV_LEFT_DOWN) |
	                                  EV_BIT(EV_RIGHT_DOWN) |
	                                  EV_BIT(EV_OTHER_DOWN);
	long clicks = in->clicks > 0 ? in->clicks : 1;
	unsigned long flags = in->hasflags ? in->flags :
	                                     MSG(unsigned long, CLS("NSEvent"),
	                                         "modifierFlags");
	uint64_t bit = in->type < 64 ? EV_BIT(in->type) : 0;
	CGEventRef scroll;
	id ev, chars;

	if (bit & MASK_EE)
		return ((ee_fn)objc_msgSend)(
			CLS("NSEvent"),
			MKD_SEL("enterExitEventWithType:location:"
			        "modifierFlags:"
			        "timestamp:windowNumber:context:eventNumber:"
			        "trackingNumber:userData:"),
			in->type, in->point, flags, in->time, window_number, 0,
			0L, 0L, NULL);
	if (in->type == EV_SCROLL_WHEEL) {
		scroll = CGEventCreateScrollWheelEvent(
			NULL, kCGScrollEventUnitLine, 2, 0, 0);
		if (!scroll)
			return 0;
		CGEventSetDoubleValueField(
			scroll, kCGScrollWheelEventFixedPtDeltaAxis1,
			in->deltaY);
		CGEventSetDoubleValueField(
			scroll, kCGScrollWheelEventFixedPtDeltaAxis2,
			in->deltaX);
		ev = MSG1(id, CLS("NSEvent"), "eventWithCGEvent:", CGEventRef,
		          scroll);
		CFRelease(scroll);
		return ev;
	}
	if (bit & MASK_KEY) {
		chars = decode_hex_chars(in->charshex);
		return ((ke_fn)objc_msgSend)(
			CLS("NSEvent"),
			MKD_SEL("keyEventWithType:location:"
			        "modifierFlags:timestamp:"
			        "windowNumber:context:characters:"
			        "charactersIgnoringModifiers:"
			        "isARepeat:keyCode:"),
			in->type, in->point, flags, in->time, window_number, 0,
			chars, chars, NO, (unsigned short)in->keycode);
	}
	return ((me_fn)objc_msgSend)(
		CLS("NSEvent"),
		MKD_SEL("mouseEventWithType:location:modifierFlags:timestamp:"
		        "windowNumber:context:eventNumber:clickCount:"
		        "pressure:"),
		in->type, in->point, flags, in->time, window_number, 0,
		in->button, clicks, (bit & MASK_DOWN) ? 1.f : 0.f);
}
