#import <AppKit/AppKit.h>
#include <stdint.h>
#include "task-model.h"

void mak4_task_model_changed(struct mak4_task_model_state *s) { ++s->generation; s->structural = 1; }

void mak4_task_model_notice(struct mak4_task_model_state *s, NSString *name) {
	if (![name isEqual:NSWorkspaceDidActivateApplicationNotification] &&
	    ![name isEqual:NSWorkspaceDidDeactivateApplicationNotification])
		mak4_task_model_changed(s);
}

static int known_application(NSArray *items, NSRunningApplication *app) {
	NSNumber *pid = @(app.processIdentifier);
	NSString *path = app.bundleURL.URLByStandardizingPath.path;
	if (!path) return 0;
	for (NSDictionary *item in items) {
		if (![item[@"pids"] containsObject:pid]) continue;
		return [[NSURL URLWithString:item[@"url"] ?: @""].URLByStandardizingPath.path isEqual:path];
	}
	return 0;
}

static NSArray *select_application(NSArray *items, pid_t active) {
	NSMutableArray *next = nil;
	NSNumber *pid = @(active);
	NSUInteger idx = 0;
	for (NSDictionary *item in items) {
		BOOL sel = active > 0 && [item[@"pids"] containsObject:pid];
		if ([item[@"active"] boolValue] != sel) {
			if (!next) next = [items mutableCopy];
			NSMutableDictionary *copy = [item mutableCopy]; copy[@"active"] = @(sel); next[idx] = copy;
		}
		++idx;
	}
	return next ? [next copy] : items;
}

int mak4_task_model_prepare(struct mak4_task_model_state *s, id<MAK4TaskModelSource> src, NSArray **result) {
	NSArray *prev = src.items, *next;
	NSUInteger rev = src.revision;
	uint64_t gen;
	pid_t active = 0;
	int structural;
	@try {
		if (!s->structural) {
			NSRunningApplication *app = src.activeApplication;
			if (app && app.activationPolicy == NSApplicationActivationPolicyRegular) {
				if (!known_application(prev, app)) mak4_task_model_changed(s);
				active = app.processIdentifier;
			}
		}
		structural = s->structural; gen = s->generation;
		next = structural ? [src snapshot] : select_application(prev, active);
		if (!next || src.revision != rev) return 0;
		if (s->generation == gen) s->structural = 0;
		if (next == prev || (structural && [next isEqual:prev])) return 0;
		*result = next;
		return 1;
	} @catch (NSException *e) { (void)e; mak4_task_model_changed(s); return 0; }
}
