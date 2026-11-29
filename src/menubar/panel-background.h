#ifndef MAK4_PANEL_BACKGROUND_H
#define MAK4_PANEL_BACKGROUND_H

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include "../objc.h"
#include "panel-geometry.h"
#include "spaces.h"
#include "surface.h"

enum {
	MAK4_PANEL_BG_SHADOW_LAYERS = 8,
	MAK4_PANEL_BG_LEVEL = NSStatusWindowLevel + 1,
	MAK4_PANEL_BG_MENU_LEVEL = NSStatusWindowLevel + 2,
	MAK4_PANEL_BG_STATUS_LEVEL = NSStatusWindowLevel + 3
};

BOOL mak4_panel_bg_docked(void);
void mak4_panel_bg_set_docked(BOOL docked);
double mak4_panel_bg_floatingness(void);
void mak4_panel_bg_set_floatingness(double floatingness);

NSColor *mak4_panel_bg_color(NSDictionary *config);
const char *mak4_panel_bg_location(NSDictionary *config);
struct mak4_panel_insets mak4_panel_bg_fixed_margins(NSDictionary *config,
    NSString **error);
NSDictionary *mak4_panel_bg_presentation_config(NSDictionary *config,
    BOOL fullscreen);
struct mak4_surface mak4_panel_bg_surface(NSDictionary *config,
    NSScreen *screen, BOOL fullscreen);
NSRect mak4_panel_bg_coverage_region(NSDictionary *config, NSScreen *screen,
    BOOL fullscreen);
NSString *mak4_panel_bg_validate(NSDictionary *config);
void mak4_panel_bg_animate_opacity(CALayer *translucent, CALayer *opaque,
    double target, BOOL animate);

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

+ (dispatch_group_t)prepareAsync:(NSDictionary *)config;
- (void)prepare:(NSDictionary *)config;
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

#endif
