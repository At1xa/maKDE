#import <AppKit/AppKit.h>

#include "tray-accessibility.h"

@implementation MAK4TrayAccessibleView
- (BOOL)isAccessibilityElement
{
	return self.trayPress && self.accessibilityLabel.length &&
	    !self.hiddenOrHasHiddenAncestor &&
	    self.window.visible && self.window.onActiveSpace &&
	    !NSIsEmptyRect(self.bounds);
}

- (NSString *)accessibilityRole
{
	return NSAccessibilityButtonRole;
}

- (BOOL)accessibilityPerformPress
{
	BOOL (^press)(void) = self.trayPress;

	return self.isAccessibilityElement && self.accessibilityEnabled &&
	    press && press();
}
@end
