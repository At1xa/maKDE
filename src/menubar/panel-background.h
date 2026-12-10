/* Requires CoreGraphics, objc/runtime.h, objc.h, panel-geometry.h, spaces.h
 * and surface.h in C, or AppKit/AppKit.h in Objective-C. */
#ifdef __OBJC__
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import "../objc.h"
#import "panel-geometry.h"
#import "spaces.h"
#import "surface.h"
#endif

enum {
	MAK4_PANEL_BG_SHADOW_LAYERS = 8,
	MAK4_PANEL_BG_LEVEL = kCGStatusWindowLevel + 1,
	MAK4_PANEL_BG_MENU_LEVEL = kCGStatusWindowLevel + 2,
	MAK4_PANEL_BG_STATUS_LEVEL = kCGStatusWindowLevel + 3
};

void mak4_panel_bg_set_docked(BOOL docked);
double mak4_panel_bg_floatingness(void);
void mak4_panel_bg_set_floatingness(double floatingness);

#ifdef __OBJC__
NSColor *mak4_panel_bg_color(NSDictionary *config);
const char *mak4_panel_bg_location(NSDictionary *config);
struct mak4_panel_insets
mak4_panel_bg_fixed_margins(NSDictionary *config,
                            NSString *__autoreleasing *error);
NSDictionary *mak4_panel_bg_presentation_config(NSDictionary *config,
                                                BOOL fullscreen);
struct mak4_surface mak4_panel_bg_surface(NSDictionary *config,
                                          NSScreen *screen, BOOL fullscreen);
NSRect mak4_panel_bg_coverage_region(NSDictionary *config, NSScreen *screen,
                                     BOOL fullscreen);
NSString *mak4_panel_bg_validate(NSDictionary *config);
void mak4_panel_bg_animate_opacity(CALayer *translucent, CALayer *opaque,
                                   double target, BOOL animate);
void mak4_panel_bg_set_visible(NSPanel *panel, BOOL visible);

__attribute__((objc_subclassing_restricted, objc_class_stub))
@interface MAK4PanelBackground : NSObject
@property(nonatomic, readonly) NSMutableArray<NSPanel *> *windows;
@property(nonatomic, readonly) NSMutableArray<NSValue *> *regions;
@property(nonatomic, readonly) size_t targetCount;
@property(nonatomic, readonly) const struct mak4_space_target *spaceTargets;

- (void)addTarget:(const struct mak4_space_target *)target;
- (NSRect)baseFrameAtIndex:(size_t)index;
- (NSRect)panelFrameAtIndex:(size_t)index;
- (void)setPoses:(const double *)poses count:(size_t)count;
- (BOOL)updatePoses:(const double *)poses count:(size_t)count;

- (NSView *)contentInPanel:(NSPanel *)panel;

- (BOOL)updateWithConfig:(NSDictionary *)config
		 targets:(const struct mak4_space_target *)targets
		   count:(size_t)count
		   hosts:(NSArray<NSPanel *> *)hosts
	updateAppearance:(BOOL)updateAppearance
		   error:(NSString **)error;

+ (NSArray *)coverage:(NSDictionary *)config;
- (void)applyAppearance:(NSDictionary *)config;
- (void)applyAppearance:(NSDictionary *)config
	       coverage:(NSArray *)coverage
		indices:(NSIndexSet *)indices
		covered:(BOOL (^)(NSRect region, uint64_t space))covered
		animate:(BOOL)animate;
- (void)clear;
- (double)panelOpacity;
@end
#else
/* Autoreleased MAK4PanelBackground instance. */
id mak4_panel_bg_create(void);
id mak4_panel_bg_color(id config);
const char *mak4_panel_bg_location(id config);
struct mak4_panel_insets mak4_panel_bg_fixed_margins(id config, id *error);
id mak4_panel_bg_presentation_config(id config, BOOL fullscreen);
struct mak4_surface mak4_panel_bg_surface(id config, id screen,
                                          BOOL fullscreen);
CGRect mak4_panel_bg_coverage_region(id config, id screen, BOOL fullscreen);
id mak4_panel_bg_validate(id config);
void mak4_panel_bg_animate_opacity(id translucent, id opaque, double target,
                                   BOOL animate);
void mak4_panel_bg_set_visible(id panel, BOOL visible);
#endif
