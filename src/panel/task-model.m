#import <AppKit/AppKit.h>
#include <stdint.h>

#include "task-model.h"

void mak4_task_model_changed(struct mak4_task_model_state *s) { ++s->generation; s->structural = 1; }

void
mak4_task_model_notice(struct mak4_task_model_state *state, NSString *name)
{
	if (![name isEqual:NSWorkspaceDidActivateApplicationNotification] &&
	    ![name isEqual:NSWorkspaceDidDeactivateApplicationNotification])
		mak4_task_model_changed(state);
}

static int
known_application(NSArray *items, NSRunningApplication *app)
{
	NSNumber *pid = @(app.processIdentifier);
	NSString *path = app.bundleURL.URLByStandardizingPath.path;
	if (!path) return 0;
	for (NSDictionary *item in items) {
		if (![item[@"pids"] containsObject:pid]) continue;
		NSURL *prev = [NSURL URLWithString:item[@"url"] ?: @""];
		return [prev.URLByStandardizingPath.path isEqual:path];
	}
	return 0;
}

static NSArray *
select_application(NSArray *items, pid_t active)
{
	NSMutableArray *next = nil;
	NSNumber *pid = @(active);
	NSUInteger index = 0;

	for (NSDictionary *item in items) {
		BOOL selected = active > 0 && [item[@"pids"] containsObject:pid];
		if ([item[@"active"] boolValue] != selected) {
			if (!next) next = [items mutableCopy];
			NSMutableDictionary *copy = [item mutableCopy];
			copy[@"active"] = @(selected);
			next[index] = copy;
		}
		++index;
	}
	return next ? [next copy] : items;
}

int
mak4_task_model_prepare(struct mak4_task_model_state *state,
    id<MAK4TaskModelSource> source, NSArray **result)
{
	NSArray *previous = source.items, *next;
	NSUInteger revision = source.revision;
	uint64_t generation;
	pid_t active = 0;
	int structural;

	@try {
		if (!state->structural) {
			NSRunningApplication *app = source.activeApplication;
			if (app && app.activationPolicy == NSApplicationActivationPolicyRegular) {
				if (!known_application(previous, app))
					mak4_task_model_changed(state);
				active = app.processIdentifier;
			}
		}
		structural = state->structural;
		generation = state->generation;
		next = structural ? [source snapshot] : select_application(previous, active);
		if (!next || source.revision != revision)
			return 0;
		if (state->generation == generation)
			state->structural = 0;
		if (next == previous || (structural && [next isEqual:previous]))
			return 0;
		*result = next;
		return 1;
	} @catch (NSException *exception) {
		(void)exception;
		mak4_task_model_changed(state);
		return 0;
	}
}
