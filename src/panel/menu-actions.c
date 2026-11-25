#include <ApplicationServices/ApplicationServices.h>
#include <dispatch/dispatch.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "menu-actions.h"

struct mak4_menu_actions {
	pthread_mutex_t lock;
	dispatch_queue_t queue;
	dispatch_group_t work;
	AXUIElementRef pressed;
	uint64_t generation;
	int sent;
};

struct mak4_menu_actions *
mak4_menu_actions_create(dispatch_queue_t queue)
{
	struct mak4_menu_actions *actions = calloc(1, sizeof(*actions));
	if (!actions) return NULL;
	if (pthread_mutex_init(&actions->lock, NULL)) { free(actions); return NULL; }
	if (queue) {
		actions->queue = queue;
		dispatch_retain(actions->queue);
	} else {
		dispatch_queue_attr_t attr = dispatch_queue_attr_make_with_qos_class(
		    DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0);
		actions->queue = dispatch_queue_create("org.mak4.menu-actions", attr);
	}
	actions->work = dispatch_group_create();
	return actions;
}

void
mak4_menu_actions_cancel(struct mak4_menu_actions *actions)
{
	AXUIElementRef pressed;
	int sent;
	if (!actions) return;
	pthread_mutex_lock(&actions->lock);
	actions->generation++;
	pressed = actions->pressed; sent = actions->sent;
	actions->pressed = NULL; actions->sent = 0;
	pthread_mutex_unlock(&actions->lock);
	if (!pressed) return;
	if (!sent) { CFRelease(pressed); return; }
	dispatch_group_async(actions->work, actions->queue, ^{
		CFTypeRef children = NULL;
		CFIndex i;
		if (!AXUIElementCopyAttributeValue(pressed, kAXChildrenAttribute, &children) &&
		    children && CFGetTypeID(children) == CFArrayGetTypeID())
			for (i = 0; i < CFArrayGetCount(children); i++)
				AXUIElementPerformAction((AXUIElementRef)CFArrayGetValueAtIndex(children, i),
				    kAXCancelAction);
		if (children) CFRelease(children);
		CFRelease(pressed);
	});
}

void
mak4_menu_actions_press(struct mak4_menu_actions *actions, AXUIElementRef element)
{
	uint64_t generation;
	if (!actions || !element) return;
	mak4_menu_actions_cancel(actions);
	pthread_mutex_lock(&actions->lock);
	actions->pressed = (AXUIElementRef)CFRetain(element);
	generation = actions->generation;
	pthread_mutex_unlock(&actions->lock);
	CFRetain(element);
	dispatch_group_async(actions->work, actions->queue, ^{
		AXError result;
		int send;
		pthread_mutex_lock(&actions->lock);
		send = generation == actions->generation;
		if (send) actions->sent = 1;
		pthread_mutex_unlock(&actions->lock);
		if (send) {
			AXUIElementSetMessagingTimeout(element, 1.0);
			if ((result = AXUIElementPerformAction(element, kAXPressAction)))
				fprintf(stderr, "Global menu accessibility press failed: %d\n", result);
		}
		CFRelease(element);
	});
}

int
mak4_menu_actions_wait(struct mak4_menu_actions *actions, dispatch_time_t deadline)
{
	return !actions || !dispatch_group_wait(actions->work, deadline);
}

void
mak4_menu_actions_free(struct mak4_menu_actions *actions)
{
	if (!actions) return;
	mak4_menu_actions_cancel(actions);
	dispatch_group_notify(actions->work, actions->queue, ^{
		dispatch_release(actions->work);
		dispatch_release(actions->queue);
		pthread_mutex_destroy(&actions->lock);
		free(actions);
	});
}
