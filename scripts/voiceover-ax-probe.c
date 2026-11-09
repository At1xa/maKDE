/*
 * Live VoiceOver / Accessibility verification for the running panel host.
 * Inspects the panel-items AX tree via AXUIElement (the exact API VoiceOver
 * reads) without changing the user's VoiceOver setting.
 */
#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int
copy_attr(AXUIElementRef elem, CFStringRef attr, CFTypeRef *out)
{
	*out = NULL;
	return AXUIElementCopyAttributeValue(elem, attr, out) ==
	    kAXErrorSuccess && *out;
}

static void
cfstr(CFTypeRef value, char *buf, size_t size)
{
	buf[0] = '\0';
	if (value && CFGetTypeID(value) == CFStringGetTypeID())
		CFStringGetCString((CFStringRef)value, buf, (CFIndex)size,
		    kCFStringEncodingUTF8);
}

struct stats {
	unsigned windows;
	unsigned interactive;
	unsigned tray_pressable;
	unsigned labeled;
	unsigned positioned;
	unsigned invalid_frames;
};

static void
walk(AXUIElementRef elem, unsigned depth, struct stats *s)
{
	CFTypeRef role = NULL, title = NULL, desc = NULL, pos = NULL;
	CFTypeRef size = NULL, enabled = NULL, children = NULL;
	CFArrayRef actions = NULL;
	char rbuf[64], tbuf[128], dbuf[128];
	CGPoint p = CGPointZero;
	CGSize sz = CGSizeZero;
	CFIndex i, n;
	int has_press = 0, is_interactive = 0;

	if (depth > 8)
		return;
	copy_attr(elem, kAXRoleAttribute, &role);
	cfstr(role, rbuf, sizeof(rbuf));
	if (AXUIElementCopyActionNames(elem, &actions) == kAXErrorSuccess &&
	    actions) {
		n = CFArrayGetCount(actions);
		for (i = 0; i < n; i++) {
			CFTypeRef act = CFArrayGetValueAtIndex(actions, i);
			if (CFGetTypeID(act) == CFStringGetTypeID() &&
			    CFEqual(act, kAXPressAction))
				has_press = 1;
		}
		CFRelease(actions);
	}
	if (!strcmp(rbuf, "AXButton") || !strcmp(rbuf, "AXCheckBox") ||
	    !strcmp(rbuf, "AXMenuButton") || !strcmp(rbuf, "AXPopUpButton") ||
	    !strcmp(rbuf, "AXMenuBarItem") || has_press)
		is_interactive = 1;
	if (is_interactive) {
		s->interactive++;
		copy_attr(elem, kAXTitleAttribute, &title);
		copy_attr(elem, kAXDescriptionAttribute, &desc);
		cfstr(title, tbuf, sizeof(tbuf));
		cfstr(desc, dbuf, sizeof(dbuf));
		if (tbuf[0] || dbuf[0])
			s->labeled++;
		if (copy_attr(elem, kAXPositionAttribute, &pos) &&
		    copy_attr(elem, kAXSizeAttribute, &size) &&
		    AXValueGetValue((AXValueRef)pos, kAXValueCGPointType,
		    &p) &&
		    AXValueGetValue((AXValueRef)size, kAXValueCGSizeType,
		    &sz)) {
			if (sz.width > 0 && sz.height > 0)
				s->positioned++;
			else
				s->invalid_frames++;
		}
		if (has_press)
			s->tray_pressable++;
		copy_attr(elem, kAXEnabledAttribute, &enabled);
		if (depth <= 5 && has_press)
			printf("  ax role=%s label=%s pos=%.0f,%.0f "
			    "size=%.0fx%.0f\n", rbuf,
			    dbuf[0] ? dbuf : (tbuf[0] ? tbuf : "(none)"),
			    p.x, p.y, sz.width, sz.height);
	}
	if (copy_attr(elem, kAXChildrenAttribute, &children) &&
	    CFGetTypeID(children) == CFArrayGetTypeID()) {
		n = CFArrayGetCount((CFArrayRef)children);
		for (i = 0; i < n; i++)
			walk((AXUIElementRef)CFArrayGetValueAtIndex(
			    (CFArrayRef)children, i), depth + 1, s);
	}
	if (role)
		CFRelease(role);
	if (title)
		CFRelease(title);
	if (desc)
		CFRelease(desc);
	if (pos)
		CFRelease(pos);
	if (size)
		CFRelease(size);
	if (enabled)
		CFRelease(enabled);
	if (children)
		CFRelease(children);
}

int
main(int argc, char **argv)
{
	pid_t pid;
	AXUIElementRef app;
	CFTypeRef windows = NULL;
	struct stats s = {0};
	CFIndex i, n;

	if (argc != 2 || (pid = (pid_t)atoi(argv[1])) <= 0) {
		fputs("usage: voiceover-ax-probe PANEL_PID\n", stderr);
		return 2;
	}
	if (!AXIsProcessTrusted()) {
		fputs("ERROR: accessibility API not trusted for this "
		    "process\n", stderr);
		return 1;
	}
	app = AXUIElementCreateApplication(pid);
	if (!app)
		return 1;
	if (!copy_attr(app, kAXWindowsAttribute, &windows) ||
	    CFGetTypeID(windows) != CFArrayGetTypeID()) {
		fprintf(stderr, "ERROR: cannot read AXWindows for pid %d\n",
		    pid);
		CFRelease(app);
		return 1;
	}
	n = CFArrayGetCount((CFArrayRef)windows);
	s.windows = (unsigned)n;
	for (i = 0; i < n; i++)
		walk((AXUIElementRef)CFArrayGetValueAtIndex(
		    (CFArrayRef)windows, i), 0, &s);
	CFRelease(windows);
	CFRelease(app);
	printf("windows=%u interactive=%u pressable=%u labeled=%u "
	    "positioned=%u invalid=%u\n", s.windows, s.interactive,
	    s.tray_pressable, s.labeled, s.positioned, s.invalid_frames);
	if (s.windows == 0 || s.tray_pressable == 0 ||
	    s.labeled < s.interactive || s.invalid_frames > 0) {
		fputs("FAIL: live panel AX tree incomplete for VoiceOver\n",
		    stderr);
		return 1;
	}
	puts("PASS: live panel AX tree exposes labeled, positioned, "
	    "pressable controls for VoiceOver");
	return 0;
}
